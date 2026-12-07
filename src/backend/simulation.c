#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "arrival_simulation.h"
#include "clock.h"
#include "flight.h"
#include "flight_generator.h"
#include "gui_protocol.h"
#include "flight_runtime.h"
#include "log.h"
#include "stages/check_in.h"
#include "stages/runway.h"
#include "stages/taxi.h"

#include "simulation.h"


/* Macros ----------------------------------------------------------------------------------------*/
#ifndef BUILD_TESTING
#define STATIC					static
#else /* defined(BUILD_TESTING) */
#define STATIC
#endif /* BUILD_TESTING */

// Marks a lane group that holds no flight.
#define SIMULATION_NO_FLIGHT	(0xFFu)

_Static_assert(SIMULATION_MAX_FLIGHTS <= FLIGHT_RUNTIME_PASSENGER_CHUNKS,
	"every scheduled flight needs its own passenger chunk");


/* Private variables -----------------------------------------------------------------------------*/
// The schedule and the runtimes live for the whole run: the stage servers keep pointers into them.
STATIC flight_t simulation_flights[SIMULATION_MAX_FLIGHTS];
STATIC flight_runtime_t simulation_runtimes[SIMULATION_MAX_FLIGHTS];

// The independent arrival schedule, paced onto the landing runway by its feeder thread.
STATIC flight_t simulation_arrivals[SIMULATION_MAX_FLIGHTS];
STATIC uint8_t simulation_arrival_count;
STATIC uint8_t simulation_departure_count;

// The aircraft feeder threads and their stored outcomes.
STATIC pthread_t simulation_arrival_feeder_thread;
STATIC pthread_t simulation_departure_feeder_thread;
STATIC bool simulation_arrival_feeder_started;
STATIC bool simulation_departure_feeder_started;
STATIC bool simulation_consumer_started;
STATIC simulation_status_e simulation_arrival_feeder_result;
STATIC simulation_status_e simulation_departure_feeder_result;

// A run cannot be repeated: the stage servers may still hold pointers into the storage above,
// and telemetry keeps the flight identifiers it has already seen.
STATIC bool simulation_ran;


/* Private functions -----------------------------------------------------------------------------*/
/**
 * @brief Waits until the clock reaches @p target.
 *
 * @param target: tick to wait for
 *
 * @return @c true once the clock has reached @p target, @c false if the clock refused the alarm
 */
STATIC bool simulation_wait_until(tick_t target) {
	while (clock_get_tick_count() < target) {
		if (clock_set_alarm_until(target) != CLOCK_STATUS_OK) {
			return false;
		}
	}
	return true;
}

/**
 * @brief Arrival feeder timeline: pushes each arriving flight onto the landing runway at its
 * scheduled landing tick (held in its @c departure_time field).
 *
 * @param params: unused
 *
 * @return @c NULL, always; the outcome is stored in @c simulation_arrival_feeder_result
 */
STATIC void* simulation_arrival_feeder(void* params) {
	(void)params;

	for (uint8_t i = 0u; i < simulation_arrival_count; i++) {
		if (simulation_wait_until(simulation_arrivals[i].departure_time) == false) {
			simulation_arrival_feeder_result = SIMULATION_STATUS_CLOCK_ERROR;
			return NULL;
		}
		aircraft_stage_report(&simulation_arrivals[i], GUI_AIRCRAFT_APPROACH, 0u);
		lane_forward_flight(&runway_landing_stage.lanes[0], &simulation_arrivals[i]);
	}

	simulation_arrival_feeder_result = SIMULATION_STATUS_OK;
	return NULL;
}

/**
 * @brief Departure feeder timeline: pushes each departing flight onto taxi-out at its
 * scheduled departure tick T (off-block; the gate closed at T-15, so the sequential order
 * holds by construction).
 *
 * @param params: unused
 *
 * @return @c NULL, always; the outcome is stored in @c simulation_departure_feeder_result
 */
STATIC void* simulation_departure_feeder(void* params) {
	(void)params;

	for (uint8_t i = 0u; i < simulation_departure_count; i++) {
		if (simulation_wait_until(simulation_flights[i].departure_time) == false) {
			simulation_departure_feeder_result = SIMULATION_STATUS_CLOCK_ERROR;
			return NULL;
		}
		lane_forward_flight(&taxi_out_stage.lanes[0], &simulation_flights[i]);
	}

	simulation_departure_feeder_result = SIMULATION_STATUS_OK;
	return NULL;
}

/**
 * @brief Joins every started feeder and reports the first feeder failure, if any.
 *
 * @return @c SIMULATION_STATUS_OK when both feeders (that started) completed, else their result
 */
STATIC simulation_status_e simulation_join_feeders(void) {
	simulation_status_e status = SIMULATION_STATUS_OK;

	if (simulation_arrival_feeder_started == true) {
		(void)pthread_join(simulation_arrival_feeder_thread, NULL);
		simulation_arrival_feeder_started = false;
		status = simulation_arrival_feeder_result;
	}
	if (simulation_departure_feeder_started == true) {
		(void)pthread_join(simulation_departure_feeder_thread, NULL);
		simulation_departure_feeder_started = false;
		if (status == SIMULATION_STATUS_OK) {
			status = simulation_departure_feeder_result;
		}
	}
	return status;
}

/**
 * @brief Starts the arrival and departure feeder threads.
 *
 * @return @c true when both threads were created; on failure any started feeder is joined
 * before returning @c false
 */
STATIC bool simulation_start_feeders(void) {
	simulation_arrival_feeder_started = false;
	simulation_departure_feeder_started = false;
	simulation_arrival_feeder_result = SIMULATION_STATUS_OK;
	simulation_departure_feeder_result = SIMULATION_STATUS_OK;

	if (pthread_create(&simulation_arrival_feeder_thread, NULL,
			simulation_arrival_feeder, NULL) != 0) {
		return false;
	}
	simulation_arrival_feeder_started = true;

	if (pthread_create(&simulation_departure_feeder_thread, NULL,
			simulation_departure_feeder, NULL) != 0) {
		(void)simulation_join_feeders();
		return false;
	}
	simulation_departure_feeder_started = true;
	return true;
}

/**
 * @brief Joins the flight in @p index and maps its result to a simulation status.
 *
 * @param index: index of the flight in the schedule
 *
 * @return @c SIMULATION_STATUS_OK when the flight ran to its gate close, otherwise the status of
 * the flight's runtime
 */
STATIC simulation_status_e simulation_join_flight(uint8_t index) {
	switch (flight_runtime_join(&simulation_runtimes[index])) {
		case FLIGHT_RUNTIME_STATUS_OK:
			return SIMULATION_STATUS_OK;
		case FLIGHT_RUNTIME_STATUS_CLOCK_ERROR:
			return SIMULATION_STATUS_CLOCK_ERROR;
		case FLIGHT_RUNTIME_STATUS_THREAD_ERROR:
			return SIMULATION_STATUS_THREAD_ERROR;
		case FLIGHT_RUNTIME_STATUS_INVALID:
		default:
			return SIMULATION_STATUS_INVALID;
	}
}

/**
 * @brief Joins the flights that are still running and reports @p status.
 *
 * @param status: the failure to report
 * @param count: number of flights in the schedule
 *
 * @return @p status, always
 */
STATIC simulation_status_e simulation_fail(simulation_status_e status, uint8_t count) {
	// No feeder may touch the schedules or the lanes after the run returns, as with the flights.
	(void)simulation_join_feeders();
	if (simulation_consumer_started == true) {
		arrival_simulation_consumer_abort();
		(void)arrival_simulation_consumer_join();
		simulation_consumer_started = false;
	}
	for (uint8_t i = 0u; i < count; i++) {
		if (simulation_runtimes[i].started == true) {
			(void)flight_runtime_join(&simulation_runtimes[i]);
		}
	}
	clock_set_tick_limit_enabled(false);
	return status;
}


/* Public functions ------------------------------------------------------------------------------*/
simulation_status_e simulation_run(const flight_generator_config_t* config) {
	if ((config == NULL) || (config->flight_count == 0u)
			|| (config->flight_count > SIMULATION_MAX_FLIGHTS) || (simulation_ran == true)) {
		return SIMULATION_STATUS_INVALID;
	}
	simulation_ran = true;

	const FlightGeneratorStatus_e schedule = flight_generator_generate(config,
		simulation_flights, SIMULATION_MAX_FLIGHTS);
	switch (schedule) {
		case FLIGHT_GENERATOR_STATUS_OK:
			break;
		case FLIGHT_GENERATOR_STATUS_INVALID:
			return SIMULATION_STATUS_INVALID;
		case FLIGHT_GENERATOR_STATUS_CAPACITY_EXCEEDED:
		default:
			return SIMULATION_STATUS_SCHEDULE_ERROR;
	}

	// The aircraft paths are independent of the passenger schedule: arrivals are generated with
	// the defaults, then both feeders pace their flights onto the taxi/runway lanes.
	arrival_generator_config_t arrival_config;
	flight_generator_arrival_config_default(&arrival_config);
	simulation_arrival_count = arrival_config.arrival_count;
	switch (flight_generator_generate_arrivals(&arrival_config, simulation_arrivals,
			SIMULATION_MAX_FLIGHTS)) {
		case FLIGHT_GENERATOR_STATUS_OK:
			break;
		case FLIGHT_GENERATOR_STATUS_INVALID:
			return SIMULATION_STATUS_INVALID;
		case FLIGHT_GENERATOR_STATUS_CAPACITY_EXCEEDED:
		default:
			return SIMULATION_STATUS_SCHEDULE_ERROR;
	}
	simulation_departure_count = config->flight_count;
	if (simulation_start_feeders() == false) {
		return SIMULATION_STATUS_THREAD_ERROR;
	}

	// A lane group holds one flight at a time, so the previous one is joined before the next starts.
	uint8_t group_flight[FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT];
	for (uint8_t group = 0u; group < FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT; group++) {
		group_flight[group] = SIMULATION_NO_FLIGHT;
	}

	for (uint8_t i = 0u; i < config->flight_count; i++) {
		flight_t* flight = &simulation_flights[i];
		const tick_t activation = (tick_t)(flight->departure_time
			- (tick_t)STAGE_CHECK_IN_OPENS_T_MINUS_TICKS);

		if (simulation_wait_until(activation) == false) {
			return simulation_fail(SIMULATION_STATUS_CLOCK_ERROR, config->flight_count);
		}

		const uint8_t group = flight->lane_group_idx;
		const uint8_t previous = group_flight[group];
		group_flight[group] = SIMULATION_NO_FLIGHT;

		if (previous != SIMULATION_NO_FLIGHT) {
			const simulation_status_e joined = simulation_join_flight(previous);
			if (joined != SIMULATION_STATUS_OK) {
				return simulation_fail(joined, config->flight_count);
			}
		}

		if (flight_runtime_init(&simulation_runtimes[i], flight) != FLIGHT_RUNTIME_STATUS_OK) {
			return simulation_fail(SIMULATION_STATUS_INVALID, config->flight_count);
		}
		if (flight_runtime_start(&simulation_runtimes[i]) != FLIGHT_RUNTIME_STATUS_OK) {
			return simulation_fail(SIMULATION_STATUS_THREAD_ERROR, config->flight_count);
		}
		group_flight[group] = i;
	}

	for (uint8_t group = 0u; group < FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT; group++) {
		if (group_flight[group] != SIMULATION_NO_FLIGHT) {
			const simulation_status_e joined = simulation_join_flight(group_flight[group]);
			if (joined != SIMULATION_STATUS_OK) {
				return simulation_fail(joined, config->flight_count);
			}
		}
	}

	// The arriving-passenger consumer starts only now: every on-block event is already queued
	// (the FIFO holds the whole run), and its passport threads must not perturb the flight
	// worker creation pattern above. It drains the FIFO and runs each arrival to its exit.
	if (arrival_simulation_consumer_start(simulation_arrivals, simulation_arrival_count)
			!= ARRIVAL_SIMULATION_OK) {
		return simulation_fail(SIMULATION_STATUS_THREAD_ERROR, config->flight_count);
	}
	simulation_consumer_started = true;

	const simulation_status_e feeders = simulation_join_feeders();
	if (feeders != SIMULATION_STATUS_OK) {
		// A dead feeder may never deliver the events the consumer is waiting for.
		arrival_simulation_consumer_abort();
	}
	const arrival_simulation_status_e consumer = arrival_simulation_consumer_join();
	simulation_consumer_started = false;
	if (feeders != SIMULATION_STATUS_OK) {
		return feeders;
	}
	if (consumer != ARRIVAL_SIMULATION_OK) {
		return (consumer == ARRIVAL_SIMULATION_CLOCK_ERROR)
			? SIMULATION_STATUS_CLOCK_ERROR : SIMULATION_STATUS_THREAD_ERROR;
	}

	clock_set_tick_limit_enabled(false);
	LOG_INFO("simulation finished: %u flights ran to their gate close",
		(unsigned)config->flight_count);
	return SIMULATION_STATUS_OK;
}
