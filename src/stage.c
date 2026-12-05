#include <assert.h>
#include <math.h>
#include <sched.h>
#include <stdbool.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdlib.h>

#include "stage.h"
#include "clock.h"
#include "passenger.h"
#include "queue.h"
#include "random.h"

/* Macros ----------------------------------------------------------------------------------------*/
#define LANE_SIZE		(20u)
#define CHECK_IN_MEAN_SERVICE_SECONDS	(300.0f)
#define PASSPORT_MEAN_SERVICE_SECONDS	(180.0f)

#ifndef BUILD_TESTING
#define STATIC static
#else
#define STATIC
#endif


/* Private variables -----------------------------------------------------------------------------*/
STATIC lane_t check_in_lanes[STAGE_CHECK_IN_LANE_COUNT],
	departure_passport_lanes[STAGE_DEPARTURE_PASSPORT_LANE_COUNT],
	departure_security_lanes[STAGE_DEPARTURE_SECURITY_LANE_COUNT];

// The queue buffers hold pointers instead of passenger objects, so as to avoid copying around all
// the time.
STATIC passenger_t *check_in_lane_buffers[STAGE_CHECK_IN_LANE_COUNT][LANE_SIZE],
	*departure_passport_lane_buffers[STAGE_DEPARTURE_PASSPORT_LANE_COUNT][LANE_SIZE],
	*departure_security_lane_buffers[STAGE_DEPARTURE_SECURITY_LANE_COUNT][LANE_SIZE];

STATIC const float service_mean_seconds[] = {
	[STAGE_KIND_CHECK_IN] = CHECK_IN_MEAN_SERVICE_SECONDS,
	[STAGE_KIND_PASSPORT_CONTROL] = PASSPORT_MEAN_SERVICE_SECONDS,
	[STAGE_KIND_SECURITY] = 20.0f,
};


/* Private functions -----------------------------------------------------------------------------*/
/**
 * @brief Routes to the first lane it finds that's not full.
 */
STATIC router_status_e router_policy_first_non_full_lane(stage_t* stage,
		const passenger_t* passenger, const router_params_t* params) {
	assert(stage != NULL);
	assert(passenger != NULL);

	uint8_t lanes_start_idx, lanes_end_idx;

	if (params == NULL) {
		// Default policy; route between all lanes
		lanes_start_idx = 0;
		lanes_end_idx = stage->lane_count;
	} else {
		assert(params->lane_group_size != 0);
		assert(params->lane_group_offset + params->lane_group_size <= stage->lane_count);
		
		lanes_start_idx = params->lane_group_offset;
		lanes_end_idx = lanes_start_idx + params->lane_group_size;
	}

	(void)pthread_mutex_lock(&stage->router_mutex);
	for (uint8_t i = lanes_start_idx; i < lanes_end_idx; i++) {
		lane_t* lane = &stage->lanes[i];
		(void)pthread_mutex_lock(&lane->mutex);
		queue_status_e status = queue_push(&lane->queue, &passenger, sizeof(passenger_t*));
		if (status == QUEUE_STATUS_OK) {
			(void)pthread_cond_signal(&lane->passenger_available);
		}
		(void)pthread_mutex_unlock(&lane->mutex);

		if (status == QUEUE_STATUS_OK) {
			(void)pthread_mutex_unlock(&stage->router_mutex);
			return ROUTER_STATUS_OK;
		}
	}
	(void)pthread_mutex_unlock(&stage->router_mutex);

	// If all lanes are full
	return ROUTER_STATUS_LANES_FULL;
}

/**
 * @brief Routes to the lane with the least passengers in wait.
 *
 * @todo thread-safe routing OR fallback when pushing to least populated fails
 */
STATIC router_status_e router_policy_least_populated_lane(stage_t* stage,
		const passenger_t* passenger, const router_params_t* params) {
	assert(stage != NULL);
	assert(passenger != NULL);

	uint8_t lanes_start_idx, lanes_end_idx;

	if (params == NULL) {
		// Default policy; route between all lanes
		lanes_start_idx = 0;
		lanes_end_idx = stage->lane_count;
	} else {
		assert(params->lane_group_size != 0);
		assert(params->lane_group_offset + params->lane_group_size <= stage->lane_count);
		
		lanes_start_idx = params->lane_group_offset;
		lanes_end_idx = lanes_start_idx + params->lane_group_size;
	}

	(void)pthread_mutex_lock(&stage->router_mutex);
	// Find least populated lane
	uint8_t least_populated_idx = lanes_start_idx,
			least_populated_size = stage->lanes[lanes_start_idx].queue.size;
	for (uint8_t i = lanes_start_idx + 1u; i < lanes_end_idx; i++) {
		if (stage->lanes[i].queue.size < least_populated_size) {
			least_populated_idx = i;
			least_populated_size = stage->lanes[i].queue.size;
		}
	}

	lane_t* lane = &stage->lanes[least_populated_idx];
	(void)pthread_mutex_lock(&lane->mutex);
	queue_status_e status = queue_push(&lane->queue, &passenger, sizeof(passenger_t*));
	if (status == QUEUE_STATUS_OK) {
		(void)pthread_cond_signal(&lane->passenger_available);
	}
	(void)pthread_mutex_unlock(&lane->mutex);
	(void)pthread_mutex_unlock(&stage->router_mutex);
	return (status == QUEUE_STATUS_OK) ? ROUTER_STATUS_OK : ROUTER_STATUS_LANES_FULL;
}

/**
 * @brief Routes to the lane with the least total expected remaining serving time.
 *
 * @todo thread-safe routing OR fallback when pushing to least time fails
 */
STATIC router_status_e router_policy_least_expected_serving_time_lane(stage_t* stage,
		const passenger_t* passenger, const router_params_t* params) {
	assert(stage != NULL);
	assert(passenger != NULL);

	uint8_t lanes_start_idx, lanes_end_idx;

	if (params == NULL) {
		// Default policy; route between all lanes
		lanes_start_idx = 0;
		lanes_end_idx = stage->lane_count;
	} else {
		assert(params->lane_group_size != 0);
		assert(params->lane_group_offset + params->lane_group_size <= stage->lane_count);
		
		lanes_start_idx = params->lane_group_offset;
		lanes_end_idx = lanes_start_idx + params->lane_group_size;
	}

	(void)pthread_mutex_lock(&stage->router_mutex);
	// Find lane with least expected serving time
	tick_t now = clock_get_tick_count();

	uint8_t least_time_idx = lanes_start_idx;
	float least_time_val = stage->lanes[lanes_start_idx].mean_serving_time *
		stage->lanes[lanes_start_idx].queue.size - (float)(now - atomic_load_explicit(
			&stage->lanes[lanes_start_idx].last_served_tick, memory_order_relaxed));

	for (uint8_t i = lanes_start_idx + 1u; i < lanes_end_idx; i++) {
		// Snapshot the queue size: routing is not thread-safe yet, but a torn read of
		// the depth must not be possible mid-comparison
		const uint8_t lane_size = stage->lanes[i].queue.size;
		const float lane_time_val = stage->lanes[i].mean_serving_time * lane_size -
			(float)(now - atomic_load_explicit(&stage->lanes[i].last_served_tick,
					memory_order_relaxed));

		if (lane_time_val < least_time_val) {
			least_time_idx = i;
			least_time_val = lane_time_val;
		}
	}

	lane_t* lane = &stage->lanes[least_time_idx];
	(void)pthread_mutex_lock(&lane->mutex);
	queue_status_e status = queue_push(&lane->queue, &passenger, sizeof(passenger_t*));
	if (status == QUEUE_STATUS_OK) {
		(void)pthread_cond_signal(&lane->passenger_available);
	}
	(void)pthread_mutex_unlock(&lane->mutex);
	(void)pthread_mutex_unlock(&stage->router_mutex);
	return (status == QUEUE_STATUS_OK) ? ROUTER_STATUS_OK : ROUTER_STATUS_LANES_FULL;
}

/**
 * @brief Blocks until the requested simulated duration has elapsed, retrying if all alarm slots
 * are occupied.
 *
 * @param duration: service duration in clock ticks
 */
STATIC void lane_wait_ticks(tick_t duration) {
	clock_status_e status = CLOCK_STATUS_ALARMS_FULL;
	while (status == CLOCK_STATUS_ALARMS_FULL) {
		status = clock_set_alarm(duration);
		if (status == CLOCK_STATUS_ALARMS_FULL) {
			(void)sched_yield();
		}
	}
	assert(status == CLOCK_STATUS_OK);
}

/**
 * @brief Converts a sampled service duration in seconds to at least one simulated clock tick.
 *
 * @param lane: lane whose service duration is being sampled
 * @return sampled duration in simulated clock ticks
 */
STATIC tick_t lane_sample_service_ticks(const lane_t* lane) {
	const float mean_seconds = service_mean_seconds[lane->kind];
	const float service_seconds = exponential_rand(mean_seconds, 5.0f * mean_seconds);
	const float tick_count = ceilf(service_seconds * 1000.0f / (float)SIMULATION_MS_PER_TICK);
	return (tick_t)((tick_count < 1.0f) ? 1.0f : tick_count);
}

/**
 * @brief Routes a completed passenger to the next implemented service stage.
 *
 * @param lane: lane that completed service
 * @param passenger: passenger whose service completed
 */
STATIC void lane_forward_passenger(const lane_t* lane, const passenger_t* passenger) {
	stage_t* next_stage = NULL;
	switch (lane->kind) {
		case STAGE_KIND_CHECK_IN:
			next_stage = &departure_passport_stage;
			break;
		case STAGE_KIND_PASSPORT_CONTROL:
			next_stage = &departure_security_stage;
			break;
		case STAGE_KIND_SECURITY:
			if (passenger->flight == NULL) {
				abort();
			}
			if (gate_waiting_area_add(&passenger->flight->gate_waiting_area, passenger) !=
					GATE_WAITING_AREA_STATUS_OK) {
				abort();
			}
			return;
		default:
			assert(false);
			break;
	}

	assert(next_stage != NULL);
	while (next_stage->router(next_stage, passenger, NULL) == ROUTER_STATUS_LANES_FULL) {
		lane_wait_ticks(1u);
	}
}

/**
 * @brief Serves queued passengers until shutdown is requested and the lane is empty.
 *
 * @param params: pointer to the lane served by this thread
 * @return NULL when the lane has drained and shutdown was requested
 */
STATIC void* lane_server(void* params) {
	lane_t* lane = (lane_t*)params;
	assert(lane != NULL);
	assert(lane->mean_serving_time > 0.0f);

	while (true) {
		(void)pthread_mutex_lock(&lane->mutex);
		while ((lane->queue.size == 0u) && (lane->stop_requested == false)) {
			(void)pthread_cond_wait(&lane->passenger_available, &lane->mutex);
		}

		if ((lane->queue.size == 0u) && (lane->stop_requested == true)) {
			(void)pthread_mutex_unlock(&lane->mutex);
			break;
		}

		passenger_t* passenger = NULL;
		queue_status_e status = queue_pop(&lane->queue, &passenger, sizeof(passenger));
		(void)pthread_mutex_unlock(&lane->mutex);
		assert(status == QUEUE_STATUS_OK);
		assert(passenger != NULL);

		lane_wait_ticks(lane_sample_service_ticks(lane));
		atomic_store_explicit(&lane->last_served_tick, clock_get_tick_count(),
				memory_order_relaxed);
		lane_forward_passenger(lane, passenger);
	}

	return NULL;
}


/* Exported variables ----------------------------------------------------------------------------*/
stage_t check_in_stage = {
	.lanes = check_in_lanes,
	.lane_count = STAGE_CHECK_IN_LANE_COUNT,
	.router_mutex = PTHREAD_MUTEX_INITIALIZER,
	.router = router_policy_least_populated_lane,
}, departure_passport_stage = {
	.lanes = departure_passport_lanes,
	.lane_count = STAGE_DEPARTURE_PASSPORT_LANE_COUNT,
	.router_mutex = PTHREAD_MUTEX_INITIALIZER,
	.router = router_policy_least_populated_lane,
}, departure_security_stage = {
	.lanes = departure_security_lanes,
	.lane_count = STAGE_DEPARTURE_SECURITY_LANE_COUNT,
	.router_mutex = PTHREAD_MUTEX_INITIALIZER,
	.router = router_policy_least_populated_lane,
};


/* Public functions ------------------------------------------------------------------------------*/
/**
 * @brief Initialises lane synchronization, queue storage and service parameters.
 *
 * @param lanes: lane array to initialise
 * @param buffers: first element of each lane's pointer buffer
 * @param lane_count: number of lanes in the stage
 * @param kind: stage served by these lanes
 */
STATIC void stage_init_lanes(lane_t* lanes, passenger_t* (*buffers)[LANE_SIZE],
		uint8_t lane_count, stage_kind_e kind) {
	for (uint8_t i = 0u; i < lane_count; i++) {
		lane_t* lane = &lanes[i];
		queue_init(&lane->queue, buffers[i], sizeof(passenger_t*), LANE_SIZE);
		(void)pthread_mutex_init(&lane->mutex, NULL);
		(void)pthread_cond_init(&lane->passenger_available, NULL);
		lane->mean_serving_time = service_mean_seconds[kind] * 1000.0f /
				(float)SIMULATION_MS_PER_TICK;
		atomic_store_explicit(&lane->last_served_tick, 0u, memory_order_relaxed);
		lane->kind = kind;
		lane->stop_requested = false;
		lane->server_started = false;
	}
}

/**
 * @brief Starts one server thread for every lane in a stage.
 *
 * @param stage: stage whose lane servers should start
 */
STATIC void stage_start_servers(stage_t* stage) {
	for (uint8_t i = 0u; i < stage->lane_count; i++) {
		lane_t* lane = &stage->lanes[i];
		int status = pthread_create(&lane->server_thread, NULL, lane_server, lane);
		assert(status == 0);
		lane->server_started = (status == 0);
		(void)status;
	}
}

/**
 * @brief Requests lane shutdown and wakes a server blocked on an empty queue.
 *
 * @param stage: stage whose servers should be stopped
 */
STATIC void stage_request_stop(stage_t* stage) {
	for (uint8_t i = 0u; i < stage->lane_count; i++) {
		lane_t* lane = &stage->lanes[i];
		(void)pthread_mutex_lock(&lane->mutex);
		lane->stop_requested = true;
		(void)pthread_cond_broadcast(&lane->passenger_available);
		(void)pthread_mutex_unlock(&lane->mutex);
	}
}

/**
 * @brief Joins every started server thread in a stage.
 *
 * @param stage: stage whose servers should be joined
 */
STATIC void stage_join_servers(stage_t* stage) {
	for (uint8_t i = 0u; i < stage->lane_count; i++) {
		lane_t* lane = &stage->lanes[i];
		if (lane->server_started == true) {
			(void)pthread_join(lane->server_thread, NULL);
			lane->server_started = false;
		}
	}
}

/**
 * @brief Releases queue and lane synchronization resources for a stage.
 *
 * @param stage: stage whose resources should be released
 */
STATIC void stage_deinit_lanes(stage_t* stage) {
	for (uint8_t i = 0u; i < stage->lane_count; i++) {
		lane_t* lane = &stage->lanes[i];
		queue_deinit(&lane->queue);
		(void)pthread_cond_destroy(&lane->passenger_available);
		(void)pthread_mutex_destroy(&lane->mutex);
	}
}

void stages_init(void) {
	stage_init_lanes(check_in_stage.lanes, check_in_lane_buffers,
			check_in_stage.lane_count, STAGE_KIND_CHECK_IN);
	stage_init_lanes(departure_passport_stage.lanes, departure_passport_lane_buffers,
			departure_passport_stage.lane_count, STAGE_KIND_PASSPORT_CONTROL);
	stage_init_lanes(departure_security_stage.lanes, departure_security_lane_buffers,
			departure_security_stage.lane_count, STAGE_KIND_SECURITY);

	stage_start_servers(&check_in_stage);
	stage_start_servers(&departure_passport_stage);
	stage_start_servers(&departure_security_stage);
}

void stages_deinit(void) {
	// Drain upstream first so no check-in server can enqueue after passport stops.
	stage_request_stop(&check_in_stage);
	stage_join_servers(&check_in_stage);
	stage_request_stop(&departure_passport_stage);
	stage_join_servers(&departure_passport_stage);
	stage_request_stop(&departure_security_stage);
	stage_join_servers(&departure_security_stage);

	stage_deinit_lanes(&check_in_stage);
	stage_deinit_lanes(&departure_passport_stage);
	stage_deinit_lanes(&departure_security_stage);
}

