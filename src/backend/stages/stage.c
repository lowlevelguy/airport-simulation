#include <assert.h>
#include <stdatomic.h>
#include <stddef.h>

#include "log.h"
#include "random.h"
#include "stage.h"
#include "telemetry.h"


/* Private functions -----------------------------------------------------------------------------*/
/**
 * @brief Resolves the [start, end) lane range a routing call may use.
 */
static void lanes_scope(const stage_t* stage, const router_params_t* params,
		uint8_t* start, uint8_t* end) {
	assert(stage != NULL);
	assert(start != NULL);
	assert(end != NULL);

	if (params == NULL) {
		*start = 0u;
		*end = stage->lane_count;
	} else {
		assert(params->lane_group_size != 0);
		assert(params->lane_group_offset + params->lane_group_size <= stage->lane_count);
		*start = params->lane_group_offset;
		*end = (uint8_t)(*start + params->lane_group_size);
	}
}


/* Lane API --------------------------------------------------------------------------------------*/
/**
 * @brief Pushes a passenger under the lane mutex and wakes its server on success.
 */
static queue_status_e lane_push(stage_t* stage, uint8_t lane_index, lane_t* lane,
		const passenger_t* passenger) {
	queue_status_e status;

	pthread_mutex_lock(&lane->mutex);
	status = queue_push(&lane->queue, &passenger, sizeof(passenger_t*));
	if (status == QUEUE_STATUS_OK) {
		telemetry_require_ok(telemetry_passenger_moved(passenger,
			stage->telemetry_stage, lane_index), "passenger lane entry");
		pthread_cond_signal(&lane->passenger_available);
	}
	pthread_mutex_unlock(&lane->mutex);

	return status;
}

/**
 * @brief Waits for a queued pointer, then pops it under the lane mutex. Shared by the passenger
 * and flight takes: lanes only ever store pointers, passenger_t* or flight_t*.
 */
static bool lane_take_item(lane_t* lane, void** item) {
	pthread_mutex_lock(&lane->mutex);
	while ((lane->queue.size == 0u) && (lane->stop_requested == false)) {
		pthread_cond_wait(&lane->passenger_available, &lane->mutex);
	}

	if ((lane->queue.size == 0u) && (lane->stop_requested == true)) {
		pthread_mutex_unlock(&lane->mutex);
		return false;
	}

	*item = NULL;
	queue_status_e status = queue_pop(&lane->queue, item, sizeof(void*));
	pthread_mutex_unlock(&lane->mutex);
	assert(status == QUEUE_STATUS_OK);
	assert(*item != NULL);
	return true;
}

bool lane_take_passenger(lane_t* lane, passenger_t** passenger) {
	void* item = NULL;

	if (lane_take_item(lane, &item) == false) {
		return false;
	}
	*passenger = (passenger_t*)item;
	return true;
}

bool lane_take_flight(lane_t* lane, flight_t** flight) {
	void* item = NULL;

	if (lane_take_item(lane, &item) == false) {
		return false;
	}
	*flight = (flight_t*)item;
	return true;
}

void lane_forward_passenger(stage_t* next, passenger_t* passenger,
		const router_params_t* params) {
	while (next->router(next, passenger, params) == ROUTER_STATUS_LANES_FULL) {
		clock_status_e status = clock_set_alarm(1u);
		assert(status == CLOCK_STATUS_OK);
		(void)status;
	}
}

queue_status_e lane_push_flight(lane_t* lane, flight_t* flight) {
	assert(lane != NULL);
	assert(flight != NULL);

	queue_status_e status;

	pthread_mutex_lock(&lane->mutex);
	status = queue_push(&lane->queue, &flight, sizeof(void*));
	if (status == QUEUE_STATUS_OK) {
		pthread_cond_signal(&lane->passenger_available);
	}
	pthread_mutex_unlock(&lane->mutex);

	return status;
}

void lane_forward_flight(lane_t* lane, flight_t* flight) {
	while (lane_push_flight(lane, flight) != QUEUE_STATUS_OK) {
		clock_status_e status = clock_set_alarm(1u);
		assert(status == CLOCK_STATUS_OK);
		(void)status;
	}
}

void aircraft_stage_report(const flight_t* flight, uint8_t aircraft_phase,
		tick_t planned_ticks) {
	assert(flight != NULL);

	if (telemetry_aircraft_moved(flight, aircraft_phase, planned_ticks)
			!= TELEMETRY_STATUS_OK) {
		LOG_ERROR("aircraft phase %u for flight %u not reported",
			(unsigned)aircraft_phase, (unsigned)flight->id);
	}
}

tick_t lane_serve(lane_t* lane) {
	return lane_serve_capped(lane, lane->mean_serving_time,
		5.0f * lane->mean_serving_time);
}

tick_t lane_serve_capped(lane_t* lane, float mean_ms, float cap_ms) {
	const tick_t duration = lane_draw_duration(mean_ms, cap_ms);

	lane_wait_service(lane, duration);
	return duration;
}

tick_t lane_draw_duration(float mean_ms, float cap_ms) {
	float service_ms = random_exp(mean_ms, cap_ms);
	tick_t duration = SIMULATION_MS_TO_TICKS(service_ms);

	if (duration == 0u) {
		duration = 1u;
	}
	return duration;
}

void lane_wait_service(lane_t* lane, tick_t duration) {
	clock_status_e status = clock_set_alarm(duration);
	assert(status == CLOCK_STATUS_OK);
	(void)status;
	atomic_store_explicit(&lane->last_served_tick, clock_get_tick_count(),
		memory_order_relaxed);
}

void stage_init_lanes(lane_t* lanes, void* buffers, uint8_t lane_count, float mean_service_ms,
		uint8_t lane_capacity) {
	for (uint8_t i = 0u; i < lane_count; i++) {
		lane_t* lane = &lanes[i];
		void* lane_buffer = (uint8_t*)buffers
			+ ((size_t)i * (size_t)lane_capacity * sizeof(void*));
		queue_init(&lane->queue, lane_buffer, sizeof(void*), lane_capacity);
		pthread_mutex_init(&lane->mutex, NULL);
		pthread_cond_init(&lane->passenger_available, NULL);
		lane->mean_serving_time = mean_service_ms;
		atomic_store_explicit(&lane->last_served_tick, 0u, memory_order_relaxed);
		lane->stop_requested = false;
		lane->server_started = false;
	}
}

void stage_start_servers(stage_t* stage, void* (*server)(void*)) {
	for (uint8_t i = 0u; i < stage->lane_count; i++) {
		lane_t* lane = &stage->lanes[i];
		int status = pthread_create(&lane->server_thread, NULL, server, lane);
		assert(status == 0);
		lane->server_started = (status == 0);
	}
}

stage_phase_e stage_phase(int64_t remaining_ticks, tick_t opens, tick_t closes) {
	if (remaining_ticks > (int64_t)opens) {
		return STAGE_PHASE_BEFORE_WINDOW;
	}
	if (remaining_ticks < (int64_t)closes) {
		return STAGE_PHASE_AFTER_WINDOW;
	}
	return STAGE_PHASE_IN_WINDOW;
}

void passenger_abandon(passenger_t* passenger, bool at_check_in) {
	assert(passenger != NULL);
	assert(passenger->flight != NULL);

	if (at_check_in == true) {
		telemetry_require_ok(telemetry_passenger_removed(passenger,
			EVENT_LOG_MISSED_AT_CHECK_IN), "check-in deadline");
		LOG_INFO("passenger %u missed check-in (flight %u)",
			(unsigned)passenger->id, (unsigned)passenger->flight->id);
	} else {
		telemetry_require_ok(telemetry_passenger_removed(passenger,
			EVENT_LOG_MISSED_AT_GATE), "gate deadline");
		LOG_INFO("passenger %u missed the gate (flight %u)",
			(unsigned)passenger->id, (unsigned)passenger->flight->id);
	}
}


/* Routing policies ------------------------------------------------------------------------------*/
router_status_e router_policy_first_non_full_lane(stage_t* stage,
		const passenger_t* passenger, const router_params_t* params) {
	assert(stage != NULL);
	assert(passenger != NULL);

	uint8_t lanes_start_idx, lanes_end_idx;
	lanes_scope(stage, params, &lanes_start_idx, &lanes_end_idx);

	for (uint8_t i = lanes_start_idx; i < lanes_end_idx; i++) {
		if (lane_push(stage, i, &stage->lanes[i], passenger) == QUEUE_STATUS_OK) {
			return ROUTER_STATUS_OK;
		}
	}

	return ROUTER_STATUS_LANES_FULL;
}

router_status_e router_policy_least_populated_lane(stage_t* stage,
		const passenger_t* passenger, const router_params_t* params) {
	assert(stage != NULL);
	assert(passenger != NULL);

	uint8_t lanes_start_idx, lanes_end_idx;
	lanes_scope(stage, params, &lanes_start_idx, &lanes_end_idx);

	uint8_t least_populated_idx = lanes_start_idx;
	uint8_t least_populated_size = QUEUE_SIZE(&stage->lanes[lanes_start_idx].queue);
	for (uint8_t i = lanes_start_idx + 1u; i < lanes_end_idx; i++) {
		const uint8_t size = QUEUE_SIZE(&stage->lanes[i].queue);
		if (size < least_populated_size) {
			least_populated_idx = i;
			least_populated_size = size;
		}
	}

	if (lane_push(stage, least_populated_idx, &stage->lanes[least_populated_idx],
			passenger) == QUEUE_STATUS_OK) {
		return ROUTER_STATUS_OK;
	}

	// The snapshot may be stale; try the rest of the group before giving up.
	for (uint8_t i = lanes_start_idx; i < lanes_end_idx; i++) {
		if (lane_push(stage, i, &stage->lanes[i], passenger) == QUEUE_STATUS_OK) {
			return ROUTER_STATUS_OK;
		}
	}

	return ROUTER_STATUS_LANES_FULL;
}

router_status_e router_policy_least_expected_serving_time_lane(stage_t* stage,
		const passenger_t* passenger, const router_params_t* params) {
	assert(stage != NULL);
	assert(passenger != NULL);

	uint8_t lanes_start_idx, lanes_end_idx;
	lanes_scope(stage, params, &lanes_start_idx, &lanes_end_idx);

	tick_t now = clock_get_tick_count();
	const float ms_per_tick = (float)SIMULATION_MS_PER_TICK;

	uint8_t least_time_idx = lanes_start_idx;
	float least_time_val = stage->lanes[lanes_start_idx].mean_serving_time / ms_per_tick *
		QUEUE_SIZE(&stage->lanes[lanes_start_idx].queue) - (float)(now - atomic_load_explicit(
			&stage->lanes[lanes_start_idx].last_served_tick, memory_order_relaxed));
	for (uint8_t i = lanes_start_idx + 1u; i < lanes_end_idx; i++) {
		const uint8_t lane_size = QUEUE_SIZE(&stage->lanes[i].queue);
		const float lane_time_val = stage->lanes[i].mean_serving_time / ms_per_tick * lane_size -
			(float)(now - atomic_load_explicit(&stage->lanes[i].last_served_tick,
					memory_order_relaxed));

		if (lane_time_val < least_time_val) {
			least_time_idx = i;
			least_time_val = lane_time_val;
		}
	}

	if (lane_push(stage, least_time_idx, &stage->lanes[least_time_idx], passenger)
			== QUEUE_STATUS_OK) {
		return ROUTER_STATUS_OK;
	}

	// The snapshot may be stale; try the rest of the group before giving up.
	for (uint8_t i = lanes_start_idx; i < lanes_end_idx; i++) {
		if (lane_push(stage, i, &stage->lanes[i], passenger) == QUEUE_STATUS_OK) {
			return ROUTER_STATUS_OK;
		}
	}

	return ROUTER_STATUS_LANES_FULL;
}


/* Teardown --------------------------------------------------------------------------------------*/
void stage_request_stop(stage_t* stage) {
	for (uint8_t i = 0u; i < stage->lane_count; i++) {
		lane_t* lane = &stage->lanes[i];
		pthread_mutex_lock(&lane->mutex);
		lane->stop_requested = true;
		pthread_cond_broadcast(&lane->passenger_available);
		pthread_mutex_unlock(&lane->mutex);
	}
}

void stage_join_servers(stage_t* stage) {
	for (uint8_t i = 0u; i < stage->lane_count; i++) {
		lane_t* lane = &stage->lanes[i];
		if (lane->server_started == true) {
			pthread_join(lane->server_thread, NULL);
			lane->server_started = false;
		}
	}
}

void stage_deinit_lanes(stage_t* stage) {
	for (uint8_t i = 0u; i < stage->lane_count; i++) {
		lane_t* lane = &stage->lanes[i];
		queue_deinit(&lane->queue);
		pthread_cond_destroy(&lane->passenger_available);
		pthread_mutex_destroy(&lane->mutex);
	}
}
