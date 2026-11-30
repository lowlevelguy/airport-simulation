#include <assert.h>

#include "stage.h"
#include "clock.h"
#include "passenger.h"
#include "queue.h"

/* Macros ----------------------------------------------------------------------------------------*/
#define LANE_SIZE		(20u)

#define UNUSED(x)		((void)(x))

#ifndef BUILD_TESTING
#define STATIC static
#else
#define STATIC
#endif


/* Private variables -----------------------------------------------------------------------------*/
STATIC lane_t check_in_lanes[STAGE_CHECK_IN_LANE_COUNT],
	departure_passport_lanes[STAGE_DEPARTURE_PASSPORT_LANE_COUNT],
	departure_security_lanes[STAGE_DEPARTURE_SECURITY_LANE_COUNT];

STATIC passenger_t check_in_lane_buffers[STAGE_CHECK_IN_LANE_COUNT][LANE_SIZE],
	departure_passport_lane_buffers[STAGE_DEPARTURE_PASSPORT_LANE_COUNT][LANE_SIZE],
	departure_security_lane_buffers[STAGE_DEPARTURE_PASSPORT_LANE_COUNT][LANE_SIZE];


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
		
		lanes_start_idx = params->lane_group_offset;
		lanes_end_idx = lanes_start_idx + params->lane_group_size;
	}

	for (int i = lanes_start_idx; i < lanes_end_idx; i++) {
		if (queue_push(&stage->lanes[i].queue, passenger, sizeof(passenger_t)) == QUEUE_STATUS_OK) {
			return ROUTER_STATUS_OK;
		}
	}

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
		
		lanes_start_idx = params->lane_group_offset;
		lanes_end_idx = lanes_start_idx + params->lane_group_size;
	}

	// Find least populated lane
	uint8_t least_populated_idx = lanes_start_idx,
			least_populated_size = stage->lanes[lanes_start_idx].queue.size;
	for (int i = lanes_start_idx + 1; i < lanes_end_idx; i++) {
		if (stage->lanes[i].queue.size < least_populated_size) {
			least_populated_idx = i;
			least_populated_size = stage->lanes[i].queue.size;
		}
	}

	return (queue_push(&stage->lanes[least_populated_idx].queue, passenger,
				sizeof(passenger_t)) == QUEUE_STATUS_FULL)
					? ROUTER_STATUS_OK : ROUTER_STATUS_LANES_FULL;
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
		
		lanes_start_idx = params->lane_group_offset;
		lanes_end_idx = lanes_start_idx + params->lane_group_size;
	}

	// Find lane with least expected serving time
	tick_t now = clock_get_tick_count();

	uint8_t least_time_idx = lanes_start_idx;
	float least_time_val = stage->lanes[lanes_start_idx].expected_serving_time *
		stage->lanes[lanes_start_idx].queue.size -
		(now - stage->lanes[lanes_start_idx].last_served_tick);

	for (int i = lanes_start_idx + 1; i < lanes_end_idx; i++) {
		if (stage->lanes[i].expected_serving_time * stage->lanes[i].queue.size -
				(now - stage->lanes[i].last_served_tick)) {
			least_time_idx = i;
			least_time_val = stage->lanes[i].expected_serving_time * stage->lanes[i].queue.size -
				(now - stage->lanes[i].last_served_tick);
		}

	}

	return (queue_push(&stage->lanes[least_time_idx].queue, passenger,
				sizeof(passenger_t)) == QUEUE_STATUS_FULL)
					? ROUTER_STATUS_OK : ROUTER_STATUS_LANES_FULL;
}


/* Exported variables ----------------------------------------------------------------------------*/
stage_t check_in_stage = {
	.lanes = check_in_lanes,
	.lane_count = STAGE_CHECK_IN_LANE_COUNT,
	.router = router_policy_least_populated_lane,
}, departure_passport_stage = {
	.lanes = departure_passport_lanes,
	.lane_count = STAGE_DEPARTURE_PASSPORT_LANE_COUNT,
	.router = router_policy_least_populated_lane,
}, departure_security_stage = {
	.lanes = departure_security_lanes,
	.lane_count = STAGE_DEPARTURE_SECURITY_LANE_COUNT,
	.router = router_policy_least_populated_lane,
};


/* Public functions ------------------------------------------------------------------------------*/
void stages_init(void) {
	// Initialise check-in
	for (int i = 0; i < STAGE_CHECK_IN_LANE_COUNT; i++) {
		queue_init(&check_in_stage.lanes[i].queue, &check_in_lane_buffers[i][0],
				sizeof(passenger_t), LANE_SIZE);
	}
	
	// Initialise departure passport stage
	for (int i = 0; i < STAGE_DEPARTURE_PASSPORT_LANE_COUNT; i++) {
		queue_init(&departure_passport_stage.lanes[i].queue, &departure_passport_lane_buffers[i][0],
				sizeof(passenger_t), LANE_SIZE);
	}
	
	// Initialise departure security stage
	for (int i = 0; i < STAGE_DEPARTURE_SECURITY_LANE_COUNT; i++) {
		queue_init(&departure_security_stage.lanes[i].queue, &departure_security_lane_buffers[i][0],
				sizeof(passenger_t), LANE_SIZE);
	}
}


#ifdef BUILD_TESTING
/* Test-only accessors ---------------------------------------------------------------------------*/
/**
 * @brief Returns the first-non-full routing policy for unit tests.
 */
router_status_e (*stage_router_policy_first_non_full_lane(void))(stage_t* stage,
		const passenger_t* passenger, const router_params_t* params) {
	return router_policy_first_non_full_lane;
}

/**
 * @brief Returns the least-populated routing policy for unit tests.
 */
router_status_e (*stage_router_policy_least_populated_lane(void))(stage_t* stage,
		const passenger_t* passenger, const router_params_t* params) {
	return router_policy_least_populated_lane;
}

/**
 * @brief Returns the least-expected-serving-time routing policy for unit tests.
 */
router_status_e (*stage_router_policy_least_expected_serving_time_lane(void))(stage_t* stage,
		const passenger_t* passenger, const router_params_t* params) {
	return router_policy_least_expected_serving_time_lane;
}
#endif /* BUILD_TESTING */
