#pragma once

#include <stdint.h>
#include <pthread.h>
#include <stdbool.h>

#include "queue.h"
#include "clock.h"
#include "passenger.h"


/* Configuration ---------------------------------------------------------------------------------*/
#define STAGE_CHECK_IN_LANE_COUNT_PER_FLIGHT			(3u)
#define STAGE_DEPARTURE_PASSPORT_LANE_COUNT				(6u)
#define STAGE_DEPARTURE_SECURITY_LANE_COUNT				(4u)
#define STAGE_GATES_COUNT								(FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT)

#define STAGE_CHECK_IN_MEAN_SERVICE_SECONDS				(300.0f)
#define STAGE_DEPARTURE_PASSPORT_MEAN_SERVICE_SECONDS	(180.0f)
#define STAGE_DEPARTURE_SECURITY_MEAN_SERVICE_SECONDS	(20.0f)
#define STAGE_GATE_MEAN_SERVICE_SECONDS					(10.0f)

#define STAGE_MINUTES_TO_TICKS(minutes) \
	SIMULATION_MS_TO_TICKS((minutes) * 60u * 1000u)
#define STAGE_CHECK_IN_OPENS_T_MINUS_TICKS				STAGE_MINUTES_TO_TICKS(180u)
#define STAGE_CHECK_IN_CLOSES_T_MINUS_TICKS				STAGE_MINUTES_TO_TICKS(60u)
#define STAGE_BOARDING_ARRIVALS_OPEN_T_MINUS_TICKS		STAGE_MINUTES_TO_TICKS(50u)
#define STAGE_BOARDING_OPENS_T_MINUS_TICKS				STAGE_MINUTES_TO_TICKS(40u)
#define STAGE_GATE_CLOSES_T_MINUS_TICKS					STAGE_MINUTES_TO_TICKS(15u)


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
	 * @note For use in check-in only, as subsets of check-in lanes are allocated per-flight.
	 */
	uint8_t lane_group_offset, lane_group_size;
} router_params_t;

typedef enum {
	ROUTER_STATUS_OK,
	ROUTER_STATUS_LANES_FULL,
	ROUTER_STATUS_INVALID
} router_status_e;

typedef struct stage {
	lane_t* lanes;
	const uint8_t lane_count;
	uint8_t lanes_per_flight;

	/**
	 * @brief Selects a lane according to the routing policy and eligible lane group.
	 *
	 * @param stage: pointer to the stage wherein routing occurs
	 * @param passenger: pointer to the passenger to route
	 * @param params: optional lane-group restriction; NULL selects all lanes
	 *
	 * @return ROUTER_STATUS_OK on success, ROUTER_STATUS_LANES_FULL if all lanes are full,
	 *         ROUTER_STATUS_INVALID if the passenger cannot be routed to this stage.
	 */
	router_status_e (*router)(struct stage* stage, const passenger_t* passenger,
			const router_params_t* params);
} stage_t;


/* Exported variables ----------------------------------------------------------------------------*/
extern stage_t check_in_stage;
extern stage_t departure_passport_stage;
extern stage_t departure_security_stage;
extern stage_t gate_stage;

/* Functions -------------------------------------------------------------------------------------*/
/**
 * @brief Routes a passenger using the stage's policy and flight-eligible lane group.
 *
 * Check-in stages with @c lanes_per_flight set derive the passenger's lane group from its
 * assigned flight slot. Other stages route across all lanes.
 *
 * @return ROUTER_STATUS_OK on success, ROUTER_STATUS_LANES_FULL if eligible lanes are full,
 *         ROUTER_STATUS_INVALID if the passenger or stage configuration is invalid
 */
router_status_e stage_route_passenger(stage_t* stage, const passenger_t* passenger);

/**
 * @brief Initialises all airport stages.
 */
void stages_init(void);

#ifdef BUILD_TESTING
/**
 * @brief Stops the started servers, drains their queues downstream and releases stage resources.
 * Security completions are handed to each passenger's flight gate waiting area.
 *
 * @note Test-only: production has no teardown path. Flight timelines must be closed and joined
 * before this function is called.
 */
void stages_deinit(void);
#endif /* BUILD_TESTING */
