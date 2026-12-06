#include <assert.h>
#include <stddef.h>

#include "clock.h"
#include "passenger_generator.h"


/* Private functions -----------------------------------------------------------------------------*/
/**
 * @brief Sorts the small fixed-capacity arrival schedule in ascending tick order.
 */
static void passenger_generator_sort_arrivals(passenger_generator_t* generator) {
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
 * @brief Returns ticks from @p now to @p target within the configured simulation horizon.
 */
static int32_t passenger_generator_ticks_until(tick_t target, tick_t now) {
	return (int32_t)target - (int32_t)now;
}

/**
 * @brief Waits until @p target_tick, returning false if the clock rejects an alarm.
 */
static bool passenger_generator_wait_until(tick_t target_tick) {
	for (;;) {
		const int32_t ticks = passenger_generator_ticks_until(target_tick,
				clock_get_tick_count());
		if (ticks <= 0) {
			return true;
		}
		if (clock_set_alarm((tick_t)ticks) != CLOCK_STATUS_OK) {
			return false;
		}
	}
}

/**
 * @brief Runs the flight's check-in arrival schedule.
 */
static void* passenger_generator_worker(void* params) {
	passenger_generator_t* generator = params;
	assert(generator != NULL);

	generator->result = PASSENGER_GENERATOR_STATUS_OK;
	const tick_t close_tick = (tick_t)(generator->flight->departure_time -
			STAGE_CHECK_IN_CLOSES_T_MINUS_TICKS);
	for (uint8_t i = 0u; i < generator->passenger_count; i++) {
		if (passenger_generator_wait_until(generator->arrival_times[i]) == false) {
			generator->result = PASSENGER_GENERATOR_STATUS_CLOCK_ERROR;
			return NULL;
		}

		for (;;) {
			if (passenger_generator_ticks_until(close_tick,
						clock_get_tick_count()) <= 0) {
				flight_record_missed_at_check_in(generator->flight);
				generator->missed_count++;
				break;
			}

			const router_status_e route_status = stage_route_passenger(
					generator->check_in_stage, &generator->passengers[i]);
			if (route_status == ROUTER_STATUS_OK) {
				generator->routed_count++;
				break;
			}
			if (route_status == ROUTER_STATUS_INVALID) {
				generator->result = PASSENGER_GENERATOR_STATUS_ROUTER_ERROR;
				return NULL;
			}
			if (clock_set_alarm(1u) != CLOCK_STATUS_OK) {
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
	if ((generator == NULL) || (flight == NULL) || (passengers == NULL)
			|| (check_in_target == NULL) || (check_in_target->lanes == NULL)
			|| (check_in_target->router == NULL) || (check_in_target->lanes_per_flight == 0u)
			|| (flight->gate_slot >= FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT)
			|| (flight->registrations_count > GATE_WAITING_AREA_CAPACITY)
			|| (flight->departure_time < STAGE_CHECK_IN_OPENS_T_MINUS_TICKS)) {
		return PASSENGER_GENERATOR_STATUS_INVALID;
	}

	generator->flight = flight;
	generator->passengers = passengers;
	generator->check_in_stage = check_in_target;
	generator->passenger_count = flight->registrations_count;
	generator->routed_count = 0u;
	generator->missed_count = 0u;
	generator->started = false;
	generator->result = PASSENGER_GENERATOR_STATUS_OK;

	const tick_t early_start = (tick_t)(flight->departure_time -
			STAGE_CHECK_IN_OPENS_T_MINUS_TICKS);
	const tick_t early_span = (tick_t)(STAGE_CHECK_IN_OPENS_T_MINUS_TICKS -
			STAGE_MINUTES_TO_TICKS(150u));
	const tick_t rush_start = (tick_t)(flight->departure_time -
			STAGE_MINUTES_TO_TICKS(150u));
	const tick_t rush_span = (tick_t)(STAGE_MINUTES_TO_TICKS(150u) -
			STAGE_MINUTES_TO_TICKS(90u));
	const tick_t late_start = (tick_t)(flight->departure_time -
			STAGE_MINUTES_TO_TICKS(90u));
	const tick_t late_span = (tick_t)(STAGE_MINUTES_TO_TICKS(90u) -
			STAGE_CHECK_IN_CLOSES_T_MINUS_TICKS);

	for (uint8_t i = 0u; i < generator->passenger_count; i++) {
		passengers[i].id = i;
		passengers[i].flight = flight;

		const uint32_t phase = random_generator_bounded(&flight->random_generator, 8u);
		if (phase == 0u) {
			generator->arrival_times[i] = (tick_t)(early_start +
					random_generator_bounded(&flight->random_generator, early_span));
		} else if (phase < 7u) {
			generator->arrival_times[i] = (tick_t)(rush_start +
					random_generator_bounded(&flight->random_generator, rush_span));
		} else {
			generator->arrival_times[i] = (tick_t)(late_start +
					random_generator_bounded(&flight->random_generator, late_span));
		}
	}

	passenger_generator_sort_arrivals(generator);
	return PASSENGER_GENERATOR_STATUS_OK;
}

passenger_generator_status_e passenger_generator_start(passenger_generator_t* generator) {
	if ((generator == NULL) || (generator->flight == NULL) || (generator->started == true)) {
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
	return generator->result;
}
