#include "flight_runtime.h"

#include <stdint.h>

#include "clock.h"
#include "stage.h"


/* Private functions -----------------------------------------------------------------------------*/
/**
 * @brief Waits until @p target_tick, returning false if the clock rejects an alarm.
 */
static bool flight_runtime_wait_until(tick_t target_tick) {
	for (;;) {
		const int32_t ticks = (int32_t)target_tick -
			(int32_t)clock_get_tick_count();
		if (ticks <= 0) {
			return true;
		}
		if (clock_set_alarm((tick_t)ticks) != CLOCK_STATUS_OK) {
			return false;
		}
	}
}

/**
 * @brief Closes and joins the timeline, accepting normal completion or cutoff cancellation.
 */
static bool flight_runtime_close_timeline(flight_runtime_t* runtime) {
	boarding_timeline_close(&runtime->boarding_timeline);
	const boarding_timeline_status_e status =
			boarding_timeline_join(&runtime->boarding_timeline);
	return (status == BOARDING_TIMELINE_STATUS_OK)
		|| (status == BOARDING_TIMELINE_STATUS_CLOSED);
}


/* Public functions ------------------------------------------------------------------------------*/
flight_runtime_status_e flight_runtime_init(flight_runtime_t* runtime, uint8_t flight_id,
		uint8_t registrations_count, tick_t departure_time, uint32_t random_seed,
		uint8_t gate_slot) {
	if ((runtime == NULL) || (runtime->initialized == true)
			|| (registrations_count > GATE_WAITING_AREA_CAPACITY)
			|| (gate_slot >= FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT)) {
		return FLIGHT_RUNTIME_STATUS_INVALID;
	}

	flight_init(&runtime->flight, flight_id, registrations_count, departure_time, random_seed);
	if (flight_assign_gate_slot(&runtime->flight, gate_slot) == false) {
		flight_deinit(&runtime->flight);
		return FLIGHT_RUNTIME_STATUS_SLOT_UNAVAILABLE;
	}

	if (passenger_generator_init(&runtime->passenger_generator, &runtime->flight,
			runtime->passengers, &check_in_stage) != PASSENGER_GENERATOR_STATUS_OK) {
		flight_deinit(&runtime->flight);
		return FLIGHT_RUNTIME_STATUS_PASSENGER_GENERATOR_ERROR;
	}

	if (boarding_timeline_init(&runtime->boarding_timeline, &runtime->flight,
			&gate_stage) != BOARDING_TIMELINE_STATUS_OK) {
		flight_deinit(&runtime->flight);
		return FLIGHT_RUNTIME_STATUS_BOARDING_TIMELINE_ERROR;
	}

	runtime->initialized = true;
	runtime->start_attempted = false;
	runtime->started = false;
	runtime->finished = false;
	return FLIGHT_RUNTIME_STATUS_OK;
}

flight_runtime_status_e flight_runtime_start(flight_runtime_t* runtime) {
	if ((runtime == NULL) || (runtime->initialized == false)
			|| (runtime->start_attempted == true)
			|| (runtime->passenger_generator.started == true)
			|| (runtime->boarding_timeline.started == true)) {
		return FLIGHT_RUNTIME_STATUS_INVALID;
	}

	runtime->start_attempted = true;
	const boarding_timeline_status_e timeline_status =
			boarding_timeline_start(&runtime->boarding_timeline);
	if (timeline_status != BOARDING_TIMELINE_STATUS_OK) {
		return FLIGHT_RUNTIME_STATUS_BOARDING_THREAD_ERROR;
	}

	const passenger_generator_status_e generator_status =
			passenger_generator_start(&runtime->passenger_generator);
	if (generator_status == PASSENGER_GENERATOR_STATUS_OK) {
		runtime->started = true;
		return FLIGHT_RUNTIME_STATUS_OK;
	}

	if (flight_runtime_close_timeline(runtime) == false) {
		return FLIGHT_RUNTIME_STATUS_START_ROLLBACK_ERROR;
	}
	return FLIGHT_RUNTIME_STATUS_PASSENGER_THREAD_ERROR;
}

flight_runtime_status_e flight_runtime_finish(flight_runtime_t* runtime) {
	if ((runtime == NULL) || (runtime->initialized == false)
			|| (runtime->started == false) || (runtime->finished == true)
			|| (runtime->passenger_generator.started == false)
			|| (runtime->boarding_timeline.started == false)) {
		return FLIGHT_RUNTIME_STATUS_INVALID;
	}

	if (passenger_generator_join(&runtime->passenger_generator)
			!= PASSENGER_GENERATOR_STATUS_OK) {
		if (flight_runtime_close_timeline(runtime) == false) {
			return FLIGHT_RUNTIME_STATUS_BOARDING_RUN_ERROR;
		}
		return FLIGHT_RUNTIME_STATUS_PASSENGER_RUN_ERROR;
	}

	const tick_t gate_close_tick = (tick_t)(runtime->flight.departure_time -
			STAGE_GATE_CLOSES_T_MINUS_TICKS);
	if (flight_runtime_wait_until(gate_close_tick) == false) {
		if (flight_runtime_close_timeline(runtime) == false) {
			return FLIGHT_RUNTIME_STATUS_BOARDING_RUN_ERROR;
		}
		return FLIGHT_RUNTIME_STATUS_CLOCK_ERROR;
	}

	if (flight_runtime_close_timeline(runtime) == false) {
		return FLIGHT_RUNTIME_STATUS_BOARDING_RUN_ERROR;
	}

	for (;;) {
		const uint16_t check_in_resolved = (uint16_t)atomic_load_explicit(
				&runtime->flight.checked_in_count, memory_order_acquire)
			+ (uint16_t)atomic_load_explicit(&runtime->flight.missed_at_check_in_count,
					memory_order_acquire);
		const uint16_t gate_resolved = (uint16_t)atomic_load_explicit(
				&runtime->flight.boarded_count, memory_order_acquire)
			+ (uint16_t)atomic_load_explicit(&runtime->flight.missed_at_gate_count,
					memory_order_acquire);
		const uint16_t registrations = runtime->flight.registrations_count;
		const uint16_t checked_in = atomic_load_explicit(&runtime->flight.checked_in_count,
				memory_order_acquire);

		if ((check_in_resolved > registrations) || (gate_resolved > checked_in)) {
			return FLIGHT_RUNTIME_STATUS_ACCOUNTING_ERROR;
		}
		if ((check_in_resolved == registrations) && (gate_resolved == checked_in)) {
			runtime->finished = true;
			return FLIGHT_RUNTIME_STATUS_OK;
		}
		if (clock_set_alarm(1u) != CLOCK_STATUS_OK) {
			return FLIGHT_RUNTIME_STATUS_CLOCK_ERROR;
		}
	}
}

flight_runtime_status_e flight_runtime_deinit(flight_runtime_t* runtime) {
	if ((runtime == NULL) || (runtime->initialized == false)) {
		return FLIGHT_RUNTIME_STATUS_INVALID;
	}

	if ((runtime->passenger_generator.started == true)
			|| (runtime->boarding_timeline.started == true)) {
		return FLIGHT_RUNTIME_STATUS_INVALID;
	}
	if ((runtime->started == true) && (runtime->finished == false)) {
		return FLIGHT_RUNTIME_STATUS_INVALID;
	}

	flight_deinit(&runtime->flight);
	runtime->initialized = false;
	return FLIGHT_RUNTIME_STATUS_OK;
}
