#include <assert.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdlib.h>

#include "stage.h"
#include "clock.h"
#include "gate_waiting_area.h"
#include "passenger.h"
#include "queue.h"
#include "random.h"


/* Macros ----------------------------------------------------------------------------------------*/
#define STAGE_CHECK_IN_LANE_COUNT \
	(STAGE_CHECK_IN_LANE_COUNT_PER_FLIGHT * FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT)
#define STAGE_GATE_LANE_COUNT	(STAGE_GATES_COUNT)
#define LANE_SIZE				(20u)

#ifndef BUILD_TESTING
#define STATIC static
#else
#define STATIC
#endif


/* Types -----------------------------------------------------------------------------------------*/
typedef enum {
	STAGE_PHASE_BEFORE_WINDOW,
	STAGE_PHASE_IN_WINDOW,
	STAGE_PHASE_AFTER_WINDOW,
} stage_phase_e;


/* Private variables -----------------------------------------------------------------------------*/
STATIC lane_t check_in_lanes[STAGE_CHECK_IN_LANE_COUNT],
	departure_passport_lanes[STAGE_DEPARTURE_PASSPORT_LANE_COUNT],
	departure_security_lanes[STAGE_DEPARTURE_SECURITY_LANE_COUNT],
	gate_lanes[STAGE_GATE_LANE_COUNT];

// Queues carry pointers so passenger objects are created once and never copied.
STATIC passenger_t *check_in_lane_buffers[STAGE_CHECK_IN_LANE_COUNT][LANE_SIZE],
	*departure_passport_lane_buffers[STAGE_DEPARTURE_PASSPORT_LANE_COUNT][LANE_SIZE],
	*departure_security_lane_buffers[STAGE_DEPARTURE_SECURITY_LANE_COUNT][LANE_SIZE],
	*gate_lane_buffers[STAGE_GATE_LANE_COUNT][LANE_SIZE];


/* Private functions -----------------------------------------------------------------------------*/
/**
 * @brief Pushes a passenger under the lane mutex and wakes its server on success.
 */
STATIC queue_status_e lane_push(lane_t* lane, const passenger_t* passenger) {
	queue_status_e status;

	pthread_mutex_lock(&lane->mutex);
	status = queue_push(&lane->queue, &passenger, sizeof(passenger_t*));
	if (status == QUEUE_STATUS_OK) {
		pthread_cond_signal(&lane->passenger_available);
	}
	pthread_mutex_unlock(&lane->mutex);

	return status;
}

/**
 * @brief Routes to the first lane it finds that's not full.
 */
STATIC router_status_e router_policy_first_non_full_lane(stage_t* stage,
		const passenger_t* passenger, const router_params_t* params) {
	assert(stage != NULL);
	assert(passenger != NULL);

	uint8_t lanes_start_idx, lanes_end_idx;

	if (params == NULL) {
		lanes_start_idx = 0;
		lanes_end_idx = stage->lane_count;
	} else {
		assert(params->lane_group_size != 0);
		assert(params->lane_group_offset + params->lane_group_size <= stage->lane_count);
		lanes_start_idx = params->lane_group_offset;
		lanes_end_idx = lanes_start_idx + params->lane_group_size;
	}

	for (uint8_t i = lanes_start_idx; i < lanes_end_idx; i++) {
		if (lane_push(&stage->lanes[i], passenger) == QUEUE_STATUS_OK) {
			return ROUTER_STATUS_OK;
		}
	}

	return ROUTER_STATUS_LANES_FULL;
}

/**
 * @brief Routes to the lane with the least passengers in wait.
 */
STATIC router_status_e router_policy_least_populated_lane(stage_t* stage,
		const passenger_t* passenger, const router_params_t* params) {
	assert(stage != NULL);
	assert(passenger != NULL);

	uint8_t lanes_start_idx, lanes_end_idx;

	if (params == NULL) {
		lanes_start_idx = 0;
		lanes_end_idx = stage->lane_count;
	} else {
		assert(params->lane_group_size != 0);
		assert(params->lane_group_offset + params->lane_group_size <= stage->lane_count);
		lanes_start_idx = params->lane_group_offset;
		lanes_end_idx = lanes_start_idx + params->lane_group_size;
	}

	uint8_t least_populated_idx = lanes_start_idx;
	uint8_t least_populated_size = QUEUE_SIZE(&stage->lanes[lanes_start_idx].queue);
	for (uint8_t i = lanes_start_idx + 1u; i < lanes_end_idx; i++) {
		const uint8_t size = QUEUE_SIZE(&stage->lanes[i].queue);
		if (size < least_populated_size) {
			least_populated_idx = i;
			least_populated_size = size;
		}
	}

	if (lane_push(&stage->lanes[least_populated_idx], passenger) == QUEUE_STATUS_OK) {
		return ROUTER_STATUS_OK;
	}

	/* The snapshot may be stale; try the rest of the group before giving up. */
	for (uint8_t i = lanes_start_idx; i < lanes_end_idx; i++) {
		if (lane_push(&stage->lanes[i], passenger) == QUEUE_STATUS_OK) {
			return ROUTER_STATUS_OK;
		}
	}

	return ROUTER_STATUS_LANES_FULL;
}

/**
 * @brief Routes to the lane with the least total expected remaining serving time.
 */
STATIC router_status_e router_policy_least_expected_serving_time_lane(stage_t* stage,
		const passenger_t* passenger, const router_params_t* params) {
	assert(stage != NULL);
	assert(passenger != NULL);

	uint8_t lanes_start_idx, lanes_end_idx;

	if (params == NULL) {
		lanes_start_idx = 0;
		lanes_end_idx = stage->lane_count;
	} else {
		assert(params->lane_group_size != 0);
		assert(params->lane_group_offset + params->lane_group_size <= stage->lane_count);
		lanes_start_idx = params->lane_group_offset;
		lanes_end_idx = lanes_start_idx + params->lane_group_size;
	}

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

	if (lane_push(&stage->lanes[least_time_idx], passenger) == QUEUE_STATUS_OK) {
		return ROUTER_STATUS_OK;
	}

	/* The snapshot may be stale; try the rest of the group before giving up. */
	for (uint8_t i = lanes_start_idx; i < lanes_end_idx; i++) {
		if (lane_push(&stage->lanes[i], passenger) == QUEUE_STATUS_OK) {
			return ROUTER_STATUS_OK;
		}
	}

	return ROUTER_STATUS_LANES_FULL;
}

/**
 * @brief Routes a passenger to the gate lane assigned to its flight.
 */
STATIC router_status_e router_policy_gate_slot(stage_t* stage,
		const passenger_t* passenger, const router_params_t* params) {
	assert(stage != NULL);
	assert(passenger != NULL);

	if ((params != NULL) || (passenger->flight == NULL)
			|| (passenger->flight->gate_slot >= stage->lane_count)) {
		return ROUTER_STATUS_INVALID;
	}

	if (lane_push(&stage->lanes[passenger->flight->gate_slot], passenger) == QUEUE_STATUS_OK) {
		return ROUTER_STATUS_OK;
	}
	return ROUTER_STATUS_LANES_FULL;
}

/**
 * @brief Waits for a passenger, then pops its pointer under the lane mutex.
 *
 * @return true if a passenger was taken, false if shutdown was requested on an empty lane
 */
STATIC bool lane_take_passenger(lane_t* lane, passenger_t** passenger) {
	pthread_mutex_lock(&lane->mutex);
	while ((lane->queue.size == 0u) && (lane->stop_requested == false)) {
		pthread_cond_wait(&lane->passenger_available, &lane->mutex);
	}

	if ((lane->queue.size == 0u) && (lane->stop_requested == true)) {
		pthread_mutex_unlock(&lane->mutex);
		return false;
	}

	*passenger = NULL;
	queue_status_e status = queue_pop(&lane->queue, passenger, sizeof(passenger_t*));
	pthread_mutex_unlock(&lane->mutex);
	assert(status == QUEUE_STATUS_OK);
	assert(*passenger != NULL);
	return true;
}

/**
 * @brief Routes a completed passenger to @p next, waiting out full stages.
 */
STATIC void lane_forward_passenger(stage_t* next, passenger_t* passenger) {
	router_status_e route_status;
	do {
		route_status = stage_route_passenger(next, passenger);
		if (route_status != ROUTER_STATUS_LANES_FULL) {
			break;
		}
		clock_status_e status = clock_set_alarm(1u);
		assert(status == CLOCK_STATUS_OK);
		//silences the unused variable warning
		(void)status;
	} while (true);

	if (route_status != ROUTER_STATUS_OK) {
		abort();
	}
}

/**
 * @brief Classifies a passenger's T-minus value against a stage's open/close thresholds.
 */
STATIC stage_phase_e stage_phase(int64_t remaining_ticks, tick_t opens, tick_t closes) {
	if (remaining_ticks > (int64_t)opens) {
		return STAGE_PHASE_BEFORE_WINDOW;
	}
	if (remaining_ticks < (int64_t)closes) {
		return STAGE_PHASE_AFTER_WINDOW;
	}
	return STAGE_PHASE_IN_WINDOW;
}

/**
 * @brief Samples one service duration and converts it to at least one tick.
 */
STATIC tick_t lane_sample_service_ticks(const lane_t* lane) {
	const float service_ms = random_exp(lane->mean_serving_time,
			5.0f * lane->mean_serving_time);
	tick_t duration = SIMULATION_MS_TO_TICKS(service_ms);
	if (duration == 0u) {
		duration = 1u;
	}
	return duration;
}

/**
 * @brief Check-in server: waits for the T-180 window, serves, then forwards to passport control.
 */
STATIC void* check_in_server(void* params) {
	lane_t* lane = (lane_t*)params;
	assert(lane != NULL);

	passenger_t* passenger = NULL;
	while (lane_take_passenger(lane, &passenger) == true) {
		int64_t remaining = (int64_t)passenger->flight->departure_time -
			(int64_t)clock_get_tick_count();
		switch (stage_phase(remaining, STAGE_CHECK_IN_OPENS_T_MINUS_TICKS,
				STAGE_CHECK_IN_CLOSES_T_MINUS_TICKS)) {
			case STAGE_PHASE_BEFORE_WINDOW: {
				tick_t wait = (tick_t)(remaining -
					(int64_t)STAGE_CHECK_IN_OPENS_T_MINUS_TICKS);
				clock_status_e status = clock_set_alarm(wait);
				assert(status == CLOCK_STATUS_OK);
				(void)status;
				break;
			}
			case STAGE_PHASE_AFTER_WINDOW:
				flight_record_missed_at_check_in(passenger->flight);
				continue;
			case STAGE_PHASE_IN_WINDOW:
				break;
			default:
				assert(false);
				break;
		}

		remaining = (int64_t)passenger->flight->departure_time -
			(int64_t)clock_get_tick_count();
		if (remaining <= (int64_t)STAGE_CHECK_IN_CLOSES_T_MINUS_TICKS) {
			flight_record_missed_at_check_in(passenger->flight);
			continue;
		}

		tick_t duration = lane_sample_service_ticks(lane);
		clock_status_e status = clock_set_alarm(duration);
		assert(status == CLOCK_STATUS_OK);
		(void)status;
		atomic_store_explicit(&lane->last_served_tick, clock_get_tick_count(),
			memory_order_relaxed);
		remaining = (int64_t)passenger->flight->departure_time -
			(int64_t)clock_get_tick_count();
		if (remaining < (int64_t)STAGE_CHECK_IN_CLOSES_T_MINUS_TICKS) {
			flight_record_missed_at_check_in(passenger->flight);
			continue;
		}
		flight_record_checked_in(passenger->flight);
		lane_forward_passenger(&departure_passport_stage, passenger);
	}

	return NULL;
}

/**
 * @brief Passport server: serves queued passengers and forwards them to security.
 */
STATIC void* passport_server(void* params) {
	lane_t* lane = (lane_t*)params;
	assert(lane != NULL);

	passenger_t* passenger = NULL;
	while (lane_take_passenger(lane, &passenger) == true) {
		tick_t duration = lane_sample_service_ticks(lane);
		clock_status_e status = clock_set_alarm(duration);
		assert(status == CLOCK_STATUS_OK);
		(void)status;
		atomic_store_explicit(&lane->last_served_tick, clock_get_tick_count(),
			memory_order_relaxed);
		lane_forward_passenger(&departure_security_stage, passenger);
	}

	return NULL;
}

/**
 * @brief Security server: serves queued passengers and forwards them to the gate.
 */
STATIC void* security_server(void* params) {
	lane_t* lane = (lane_t*)params;
	assert(lane != NULL);

	passenger_t* passenger = NULL;
	while (lane_take_passenger(lane, &passenger) == true) {
		tick_t duration = lane_sample_service_ticks(lane);
		clock_status_e status = clock_set_alarm(duration);
		assert(status == CLOCK_STATUS_OK);
		(void)status;
		atomic_store_explicit(&lane->last_served_tick, clock_get_tick_count(),
			memory_order_relaxed);
		if (passenger->flight == NULL) {
			abort();
		}
		gate_waiting_area_status_e gate_status = gate_waiting_area_add(
				&passenger->flight->gate_waiting_area, passenger);
		if (gate_status == GATE_WAITING_AREA_STATUS_CLOSED) {
			flight_record_missed_at_gate(passenger->flight);
			continue;
		}
		if (gate_status != GATE_WAITING_AREA_STATUS_OK) {
			abort();
		}
	}

	return NULL;
}

/**
 * @brief Gate server: waits for the T-40 boarding window, serves, then releases the passenger.
 */
STATIC void* gate_server(void* params) {
	lane_t* lane = (lane_t*)params;
	assert(lane != NULL);

	passenger_t* passenger = NULL;
	while (lane_take_passenger(lane, &passenger) == true) {
		int64_t remaining = (int64_t)passenger->flight->departure_time -
			(int64_t)clock_get_tick_count();
		switch (stage_phase(remaining, STAGE_BOARDING_OPENS_T_MINUS_TICKS,
				STAGE_GATE_CLOSES_T_MINUS_TICKS)) {
			case STAGE_PHASE_BEFORE_WINDOW: {
				tick_t wait = (tick_t)(remaining -
					(int64_t)STAGE_BOARDING_OPENS_T_MINUS_TICKS);
				clock_status_e status = clock_set_alarm(wait);
				assert(status == CLOCK_STATUS_OK);
				(void)status;
				break;
			}
			case STAGE_PHASE_AFTER_WINDOW:
				flight_record_missed_at_gate(passenger->flight);
				continue;
			case STAGE_PHASE_IN_WINDOW:
				break;
			default:
				assert(false);
				break;
		}

		remaining = (int64_t)passenger->flight->departure_time -
			(int64_t)clock_get_tick_count();
		if (remaining <= (int64_t)STAGE_GATE_CLOSES_T_MINUS_TICKS) {
			flight_record_missed_at_gate(passenger->flight);
			continue;
		}

		tick_t duration = lane_sample_service_ticks(lane);
		remaining = (int64_t)passenger->flight->departure_time -
			(int64_t)clock_get_tick_count();
		if (remaining <= (int64_t)STAGE_GATE_CLOSES_T_MINUS_TICKS) {
			flight_record_missed_at_gate(passenger->flight);
			continue;
		}

		clock_status_e status = clock_set_alarm(duration);
		assert(status == CLOCK_STATUS_OK);
		(void)status;
		atomic_store_explicit(&lane->last_served_tick, clock_get_tick_count(),
			memory_order_relaxed);
		flight_record_boarded(passenger->flight);
	}

	return NULL;
}


/**
 * @brief Initialises lane synchronisation, queues and mean service durations.
 */
STATIC void stage_init_lanes(lane_t* lanes, passenger_t* (*buffers)[LANE_SIZE],
		uint8_t lane_count, float mean_service_ms) {
	for (uint8_t i = 0u; i < lane_count; i++) {
		lane_t* lane = &lanes[i];
		queue_init(&lane->queue, buffers[i], sizeof(passenger_t*), LANE_SIZE);
		pthread_mutex_init(&lane->mutex, NULL);
		pthread_cond_init(&lane->passenger_available, NULL);
		lane->mean_serving_time = mean_service_ms;
		atomic_store_explicit(&lane->last_served_tick, 0u, memory_order_relaxed);
		lane->stop_requested = false;
		lane->server_started = false;
	}
}

/**
 * @brief Starts one server thread per lane using @p server.
 */
STATIC void stage_start_servers(stage_t* stage, void* (*server)(void*)) {
	for (uint8_t i = 0u; i < stage->lane_count; i++) {
		lane_t* lane = &stage->lanes[i];
		int status = pthread_create(&lane->server_thread, NULL, server, lane);
		assert(status == 0);
		lane->server_started = (status == 0);
	}
}

/* Exported variables ----------------------------------------------------------------------------*/
stage_t check_in_stage = {
	.lanes = check_in_lanes,
	.lane_count = STAGE_CHECK_IN_LANE_COUNT,
	.lanes_per_flight = STAGE_CHECK_IN_LANE_COUNT_PER_FLIGHT,
	.router = router_policy_least_populated_lane,
}, departure_passport_stage = {
	.lanes = departure_passport_lanes,
	.lane_count = STAGE_DEPARTURE_PASSPORT_LANE_COUNT,
	.lanes_per_flight = 0u,
	.router = router_policy_least_populated_lane,
}, departure_security_stage = {
	.lanes = departure_security_lanes,
	.lane_count = STAGE_DEPARTURE_SECURITY_LANE_COUNT,
	.lanes_per_flight = 0u,
	.router = router_policy_least_populated_lane,
}, gate_stage = {
	.lanes = gate_lanes,
	.lane_count = STAGE_GATE_LANE_COUNT,
	.lanes_per_flight = 0u,
	.router = router_policy_gate_slot,
};


/* Public functions ------------------------------------------------------------------------------*/
router_status_e stage_route_passenger(stage_t* stage, const passenger_t* passenger) {
	if ((stage == NULL) || (stage->lanes == NULL) || (stage->router == NULL)
			|| (passenger == NULL)) {
		return ROUTER_STATUS_INVALID;
	}

	router_params_t params;
	const router_params_t* params_ptr = NULL;
	if (stage->lanes_per_flight > 0u) {
		if ((passenger->flight == NULL)
				|| (passenger->flight->gate_slot >= FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT)) {
			return ROUTER_STATUS_INVALID;
		}

		const uint16_t lane_group_offset = (uint16_t)passenger->flight->gate_slot *
			(uint16_t)stage->lanes_per_flight;
		const uint16_t lane_group_end = lane_group_offset + (uint16_t)stage->lanes_per_flight;
		if (lane_group_end > (uint16_t)stage->lane_count) {
			return ROUTER_STATUS_INVALID;
		}

		params.lane_group_offset = (uint8_t)lane_group_offset;
		params.lane_group_size = stage->lanes_per_flight;
		params_ptr = &params;
	}

	return stage->router(stage, passenger, params_ptr);
}

void stages_init(void) {
	stage_init_lanes(check_in_stage.lanes, check_in_lane_buffers,
		check_in_stage.lane_count, STAGE_CHECK_IN_MEAN_SERVICE_SECONDS * 1000.0f);
	stage_init_lanes(departure_passport_stage.lanes, departure_passport_lane_buffers,
		departure_passport_stage.lane_count,
		STAGE_DEPARTURE_PASSPORT_MEAN_SERVICE_SECONDS * 1000.0f);
	stage_init_lanes(departure_security_stage.lanes, departure_security_lane_buffers,
		departure_security_stage.lane_count,
		STAGE_DEPARTURE_SECURITY_MEAN_SERVICE_SECONDS * 1000.0f);
	stage_init_lanes(gate_stage.lanes, gate_lane_buffers, gate_stage.lane_count,
		STAGE_GATE_MEAN_SERVICE_SECONDS * 1000.0f);

	// The gate server starts once its waiting-area release path is driven by flights.
	stage_start_servers(&check_in_stage, check_in_server);
	stage_start_servers(&departure_passport_stage, passport_server);
	stage_start_servers(&departure_security_stage, security_server);
	stage_start_servers(&gate_stage, gate_server);
}


#ifdef BUILD_TESTING
/* Test-only teardown ----------------------------------------------------------------------------*/
/**
 * @brief Requests lane shutdown and wakes any server blocked on an empty queue.
 */
STATIC void stage_request_stop(stage_t* stage) {
	for (uint8_t i = 0u; i < stage->lane_count; i++) {
		lane_t* lane = &stage->lanes[i];
		pthread_mutex_lock(&lane->mutex);
		lane->stop_requested = true;
		pthread_cond_broadcast(&lane->passenger_available);
		pthread_mutex_unlock(&lane->mutex);
	}
}

/**
 * @brief Joins every started server in @p stage.
 */
STATIC void stage_join_servers(stage_t* stage) {
	for (uint8_t i = 0u; i < stage->lane_count; i++) {
		lane_t* lane = &stage->lanes[i];
		if (lane->server_started == true) {
			pthread_join(lane->server_thread, NULL);
			lane->server_started = false;
		}
	}
}

/**
 * @brief Releases queue and lane synchronisation resources for @p stage.
 */
STATIC void stage_deinit_lanes(stage_t* stage) {
	for (uint8_t i = 0u; i < stage->lane_count; i++) {
		lane_t* lane = &stage->lanes[i];
		queue_deinit(&lane->queue);
		pthread_cond_destroy(&lane->passenger_available);
		pthread_mutex_destroy(&lane->mutex);
	}
}

/**
 * @brief Stops the started servers and releases stage resources.
 *
 * @note Test-only: production has no teardown path.
 */
void stages_deinit(void) {
	stage_request_stop(&check_in_stage);
	stage_join_servers(&check_in_stage);
	stage_request_stop(&departure_passport_stage);
	stage_join_servers(&departure_passport_stage);
	stage_request_stop(&departure_security_stage);
	stage_join_servers(&departure_security_stage);
	stage_request_stop(&gate_stage);
	stage_join_servers(&gate_stage);

	stage_deinit_lanes(&check_in_stage);
	stage_deinit_lanes(&departure_passport_stage);
	stage_deinit_lanes(&departure_security_stage);
	stage_deinit_lanes(&gate_stage);
}
#endif /* BUILD_TESTING */
