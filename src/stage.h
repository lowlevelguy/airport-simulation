#pragma once

#include <stdint.h>
#include <pthread.h>

#include "queue.h"
#include "clock.h"
#include "passenger.h"


/* Configuration ---------------------------------------------------------------------------------*/
#define STAGE_CHECK_IN_LANE_COUNT			(12u)
#define STAGE_DEPARTURE_PASSPORT_LANE_COUNT	(6u)
#define STAGE_DEPARTURE_SECURITY_LANE_COUNT (4u)


/* Types -----------------------------------------------------------------------------------------*/
typedef struct {
	queue_t queue;

	float expected_serving_time;	// 1/lambda, inverse of the serving rate
	tick_t last_served_tick;
	pthread_t server_thread;
} lane_t;

typedef struct {
	/**
	 * @brief Specify a subset of lanes to route between.
	 *
	 * @note For use in check-in only, as subsets of check-in lanes are allocated per-flight.
	 */
	uint8_t lane_group_offset, lane_group_size;
} router_params_t;

typedef enum {
	ROUTER_STATUS_OK,
	ROUTER_STATUS_LANES_FULL
} router_status_e;

typedef struct stage {
	lane_t* lanes;
	const uint8_t lane_count;

	/**
	 * @brief Routes @p passenger to one of the lanes in @p stage, in accordance with the routing
	 * parameters @p params.
	 *
	 * @param stage: pointer to the stage wherein routing occurs
	 * @param passenger: pointer to the passenger to route
	 * @param params: pointer to routing parameters; keep NULL for default
	 *
	 * @return ROUTER_STATUS_OK on success, ROUTER_STATUS_LANES_FULL if all lanes are full.
	 */
	router_status_e (*router)(struct stage* stage, const passenger_t* passenger,
			const router_params_t* params);
} stage_t;


/* Exported variables ----------------------------------------------------------------------------*/
extern stage_t check_in_stage;
extern stage_t departure_passport_stage;
extern stage_t departure_security_stage;

/* Functions -------------------------------------------------------------------------------------*/
/**
 * @brief Initialises all airport stages.
 */
void stages_init(void);

#ifdef BUILD_TESTING
/* Test-only accessors ---------------------------------------------------------------------------*/
/**
 * @brief Exposes the private router policies (declared STATIC) to unit tests.
 */
router_status_e (*stage_router_policy_first_non_full_lane(void))(stage_t* stage,
		const passenger_t* passenger, const router_params_t* params);
router_status_e (*stage_router_policy_least_populated_lane(void))(stage_t* stage,
		const passenger_t* passenger, const router_params_t* params);
router_status_e (*stage_router_policy_least_expected_serving_time_lane(void))(stage_t* stage,
		const passenger_t* passenger, const router_params_t* params);
#endif /* BUILD_TESTING */
