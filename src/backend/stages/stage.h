#pragma once

#include <stdbool.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>

#include "clock.h"
#include "passenger.h"
#include "queue.h"


/* Configuration ---------------------------------------------------------------------------------*/
#define STAGE_MAX_CONCURRENT_PASSENGERS \
	(FLIGHT_MAX_REGISTRATIONS * FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT)

/* Each stage must hold every concurrent passenger across its lanes. The tightest stage has
 * one lane per concurrent flight, so a lane is sized to hold one flight's registrations. */
#define STAGE_LANE_CAPACITY				(FLIGHT_MAX_REGISTRATIONS)
#define STAGE_MINUTES_TO_TICKS(minutes) \
	SIMULATION_MS_TO_TICKS((minutes) * 60u * 1000u)

_Static_assert(STAGE_LANE_CAPACITY <= 255u, "lane capacity must fit the queue's uint8_t counter");


/* Types -----------------------------------------------------------------------------------------*/
typedef struct {
	queue_t queue;
	pthread_mutex_t mutex;
	pthread_cond_t passenger_available;

	float mean_serving_time;	// Mean service duration in simulated milliseconds.
	_Atomic tick_t last_served_tick;
	pthread_t server_thread;
	bool stop_requested;
	bool server_started;
} lane_t;

typedef struct {
	/**
	 * @brief Specify a subset of lanes to route between.
	 *
	 * @note Used for the per-flight check-in lane group and the per-flight gate lane.
	 */
	uint8_t lane_group_offset, lane_group_size;
} router_params_t;

typedef enum {
	ROUTER_STATUS_OK,
	ROUTER_STATUS_LANES_FULL
} router_status_e;

typedef struct stage {
	lane_t* lanes;
	uint8_t lane_count;
	uint8_t telemetry_stage;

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

typedef enum {
	STAGE_PHASE_BEFORE_WINDOW,
	STAGE_PHASE_IN_WINDOW,
	STAGE_PHASE_AFTER_WINDOW,
} stage_phase_e;


/* Lane API --------------------------------------------------------------------------------------*/
/**
 * @brief Waits for a passenger, then pops its pointer under the lane mutex.
 *
 * @return true if a passenger was taken, false if shutdown was requested on an empty lane
 */
bool lane_take_passenger(lane_t* lane, passenger_t** passenger);

/**
 * @brief Routes a completed passenger to @p next, waiting out full stages.
 *
 * @param params: routing parameters for @p next; keep NULL to use the whole stage
 */
void lane_forward_passenger(stage_t* next, passenger_t* passenger,
		const router_params_t* params);

/**
 * @brief Serves one passenger on @p lane: draws a service time, waits it out and stamps the lane.
 *
 * @return the service duration in ticks, so the caller can log it with the passenger's context
 */
tick_t lane_serve(lane_t* lane);

/**
 * @brief Initialises lane synchronisation, queues and mean service durations.
 */
void stage_init_lanes(lane_t* lanes, passenger_t* (*buffers)[STAGE_LANE_CAPACITY],
		uint8_t lane_count, float mean_service_ms);

/**
 * @brief Starts one server thread per lane using @p server.
 */
void stage_start_servers(stage_t* stage, void* (*server)(void*));

/**
 * @brief Classifies a passenger's T-minus value against a stage's open/close thresholds.
 */
stage_phase_e stage_phase(int64_t remaining_ticks, tick_t opens, tick_t closes);

/**
 * @brief Abandons a queued passenger whose stage deadline has passed.
 *
 * @param passenger: passenger to abandon
 * @param at_check_in: true for the check-in deadline, false for the gate deadline
 */
void passenger_abandon(passenger_t* passenger, bool at_check_in);


/* Routing policies -------------------------------------------------------------------------------*/
/**
 * @brief Routes to the first available lane in the selected lane range.
 */
router_status_e router_policy_first_non_full_lane(stage_t* stage,
		const passenger_t* passenger, const router_params_t* params);

/**
 * @brief Routes to the least populated lane in the selected lane range.
 */
router_status_e router_policy_least_populated_lane(stage_t* stage,
		const passenger_t* passenger, const router_params_t* params);

/**
 * @brief Routes to the lane with the least expected remaining serving time.
 */
router_status_e router_policy_least_expected_serving_time_lane(stage_t* stage,
		const passenger_t* passenger, const router_params_t* params);


#ifdef BUILD_TESTING
/* Test-only teardown ----------------------------------------------------------------------------*/
/**
 * @brief Requests lane shutdown and wakes any server blocked on an empty queue.
 */
void stage_request_stop(stage_t* stage);

/**
 * @brief Joins every started server in @p stage.
 */
void stage_join_servers(stage_t* stage);

/**
 * @brief Releases queue and lane synchronisation resources for @p stage.
 */
void stage_deinit_lanes(stage_t* stage);
#endif /* BUILD_TESTING */
