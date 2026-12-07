#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "clock.h"
#include "flight.h"
#include "flight_generator.h"
#include "flight_runtime.h"
#include "log.h"
#include "stages/check_in.h"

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
	for (uint8_t i = 0u; i < count; i++) {
		if (simulation_runtimes[i].started == true) {
			(void)flight_runtime_join(&simulation_runtimes[i]);
		}
	}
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

	LOG_INFO("simulation finished: %u flights ran to their gate close",
		(unsigned)config->flight_count);
	return SIMULATION_STATUS_OK;
}
