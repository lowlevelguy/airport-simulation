#include "flight_runtime.h"

#include "stage.h"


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
		return FLIGHT_RUNTIME_STATUS_OK;
	}

	boarding_timeline_close(&runtime->boarding_timeline);
	const boarding_timeline_status_e join_status =
			boarding_timeline_join(&runtime->boarding_timeline);
	if ((join_status != BOARDING_TIMELINE_STATUS_OK)
			&& (join_status != BOARDING_TIMELINE_STATUS_CLOSED)) {
		return FLIGHT_RUNTIME_STATUS_START_ROLLBACK_ERROR;
	}
	return FLIGHT_RUNTIME_STATUS_PASSENGER_THREAD_ERROR;
}

flight_runtime_status_e flight_runtime_deinit(flight_runtime_t* runtime) {
	if ((runtime == NULL) || (runtime->initialized == false)) {
		return FLIGHT_RUNTIME_STATUS_INVALID;
	}

	if ((runtime->passenger_generator.started == true)
			|| (runtime->boarding_timeline.started == true)) {
		return FLIGHT_RUNTIME_STATUS_INVALID;
	}

	flight_deinit(&runtime->flight);
	runtime->initialized = false;
	return FLIGHT_RUNTIME_STATUS_OK;
}
