#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "clock.h"
#include "log.h"
#include "passenger_generator.h"
#include "random.h"
#include "stages/check_in.h"
#include "telemetry.h"


/* Macros ----------------------------------------------------------------------------------------*/
// Backoff between retries while the flight's check-in lanes are full.
#define PASSENGER_GENERATOR_RETRY_TICKS	SIMULATION_MS_TO_TICKS(10000u)


/* Private functions -----------------------------------------------------------------------------*/
/**
 * @brief Returns ticks from @p now to @p target, negative once the target has passed.
 */
static int32_t generator_ticks_until(tick_t target, tick_t now) {
	return (int32_t)target - (int32_t)now;
}

/**
 * @brief Waits until @p target_tick, returning false if the clock rejects an alarm.
 */
static bool generator_wait_until(tick_t target_tick) {
	for (;;) {
		int32_t ticks = generator_ticks_until(target_tick, clock_get_tick_count());
		if (ticks <= 0) {
			return true;
		}
		if (clock_set_alarm((tick_t)ticks) != CLOCK_STATUS_OK) {
			return false;
		}
	}
}

/**
 * @brief Sorts the small fixed-capacity arrival schedule in ascending tick order.
 */
static void generator_sort_arrivals(passenger_generator_t* generator) {
	for (uint8_t i = 1u; i < generator->passenger_count; i++) {
		const tick_t arrival_time = generator->arrival_times[i];
		uint8_t j = i;
		while ((j > 0u) && (generator->arrival_times[j - 1u] > arrival_time)) {
			generator->arrival_times[j] = generator->arrival_times[j - 1u];
			j--;
		}
		generator->arrival_times[j] = arrival_time;
	}
}

/**
 * @brief Runs the flight's check-in arrival schedule, routing each passenger as it arrives.
 */
static void* passenger_generator_worker(void* params) {
	passenger_generator_t* generator = params;
	assert(generator != NULL);

	const tick_t close_tick = (tick_t)((int64_t)generator->flight->departure_time -
			(int64_t)STAGE_CHECK_IN_CLOSES_T_MINUS_TICKS);
	generator->result = PASSENGER_GENERATOR_STATUS_OK;

	for (uint8_t i = 0u; i < generator->passenger_count; i++) {
		if (generator_wait_until(generator->arrival_times[i]) == false) {
			generator->result = PASSENGER_GENERATOR_STATUS_CLOCK_ERROR;
			return NULL;
		}
		telemetry_require_ok(telemetry_passenger_created(&generator->passengers[i]),
			"passenger arrival");

		// Retry while the flight's check-in lanes are full, and give up at T-60.
		for (;;) {
			if (generator_ticks_until(close_tick, clock_get_tick_count()) <= 0) {
				telemetry_require_ok(telemetry_passenger_removed(&generator->passengers[i],
					EVENT_LOG_MISSED_AT_CHECK_IN), "unrouted check-in passenger");
				LOG_INFO("passenger %u was not routed to check-in (flight %u)",
					(unsigned)generator->passengers[i].id,
					(unsigned)generator->flight->id);
				generator->unrouted_count++;
				break;
			}
			if (generator->check_in_stage->router(generator->check_in_stage,
					&generator->passengers[i], NULL) == ROUTER_STATUS_OK) {
				generator->routed_count++;
				break;
			}

			// Back off rather than polling every tick; never sleep past the close.
			int32_t wake = (int32_t)clock_get_tick_count()
				+ (int32_t)PASSENGER_GENERATOR_RETRY_TICKS;
			if (wake > (int32_t)close_tick) {
				wake = (int32_t)close_tick;
			}
			if (generator_wait_until((tick_t)wake) == false) {
				generator->result = PASSENGER_GENERATOR_STATUS_CLOCK_ERROR;
				return NULL;
			}
		}
	}

	return NULL;
}


/* Public functions ------------------------------------------------------------------------------*/
passenger_generator_status_e passenger_generator_init(passenger_generator_t* generator,
		flight_t* flight, passenger_t* passengers, stage_t* check_in_target) {
	if (generator == NULL) {
		return PASSENGER_GENERATOR_STATUS_INVALID;
	}

	// Leave a defined state even when the arguments below are rejected.
	generator->flight = NULL;
	generator->started = false;
	generator->finished = false;

	if ((flight == NULL) || (passengers == NULL)
			|| (check_in_target == NULL) || (check_in_target->router == NULL)
			|| (flight->registrations_count > FLIGHT_MAX_REGISTRATIONS)
			|| (flight->departure_time < STAGE_CHECK_IN_OPENS_T_MINUS_TICKS)) {
		return PASSENGER_GENERATOR_STATUS_INVALID;
	}

	generator->flight = flight;
	generator->passengers = passengers;
	generator->check_in_stage = check_in_target;
	generator->passenger_count = flight->registrations_count;
	generator->routed_count = 0u;
	generator->unrouted_count = 0u;
	generator->result = PASSENGER_GENERATOR_STATUS_OK;

	const uint32_t early_start =
		(uint32_t)(flight->departure_time - STAGE_CHECK_IN_OPENS_T_MINUS_TICKS);
	const uint32_t rush_start =
		(uint32_t)(flight->departure_time - STAGE_MINUTES_TO_TICKS(150u));
	const uint32_t late_start =
		(uint32_t)(flight->departure_time - STAGE_MINUTES_TO_TICKS(90u));
	const uint32_t early_span =
		(uint32_t)(STAGE_MINUTES_TO_TICKS(180u) - STAGE_MINUTES_TO_TICKS(150u));
	const uint32_t rush_span =
		(uint32_t)(STAGE_MINUTES_TO_TICKS(150u) - STAGE_MINUTES_TO_TICKS(90u));
	const uint32_t late_span =
		(uint32_t)(STAGE_MINUTES_TO_TICKS(90u) - STAGE_CHECK_IN_CLOSES_T_MINUS_TICKS);

	for (uint8_t i = 0u; i < generator->passenger_count; i++) {
		uint16_t passenger_id = (uint16_t)(((uint16_t)flight->id
			* (uint16_t)FLIGHT_MAX_REGISTRATIONS) + (uint16_t)i);
		passenger_init(&passengers[i], passenger_id, flight);

		uint32_t arrival;
		const uint32_t phase = random_uniform_uint(8u);
		if (phase == 0u) {
			arrival = early_start + random_uniform_uint(early_span);
		} else if (phase < 7u) {
			arrival = rush_start + random_uniform_uint(rush_span);
		} else {
			arrival = late_start + random_uniform_uint(late_span);
		}
		generator->arrival_times[i] = (tick_t)arrival;
	}

	generator_sort_arrivals(generator);
	return PASSENGER_GENERATOR_STATUS_OK;
}

passenger_generator_status_e passenger_generator_start(passenger_generator_t* generator) {
	if ((generator == NULL) || (generator->flight == NULL) || (generator->started == true)
			|| (generator->finished == true)) {
		return PASSENGER_GENERATOR_STATUS_INVALID;
	}

	if (pthread_create(&generator->thread, NULL, passenger_generator_worker, generator) != 0) {
		return PASSENGER_GENERATOR_STATUS_THREAD_ERROR;
	}
	generator->started = true;
	return PASSENGER_GENERATOR_STATUS_OK;
}

passenger_generator_status_e passenger_generator_join(passenger_generator_t* generator) {
	if ((generator == NULL) || (generator->started == false)) {
		return PASSENGER_GENERATOR_STATUS_INVALID;
	}

	if (pthread_join(generator->thread, NULL) != 0) {
		return PASSENGER_GENERATOR_STATUS_THREAD_ERROR;
	}
	generator->started = false;
	generator->finished = true;
	return generator->result;
}
