#pragma once

#include <stdint.h>
#include <pthread.h>
#include <stdbool.h>

#include "queue.h"
#include "clock.h"
#include "passenger.h"


/* Configuration ---------------------------------------------------------------------------------*/
#define STAGE_CHECK_IN_LANE_COUNT			(12u)
#define STAGE_DEPARTURE_PASSPORT_LANE_COUNT	(6u)
#define STAGE_DEPARTURE_SECURITY_LANE_COUNT (4u)


/* Types -----------------------------------------------------------------------------------------*/
typedef enum {
	STAGE_KIND_CHECK_IN,
	STAGE_KIND_PASSPORT_CONTROL,
	STAGE_KIND_SECURITY,
} stage_kind_e;

typedef struct {
	queue_t queue;
	pthread_mutex_t mutex;
	pthread_cond_t passenger_available;

	float mean_serving_time;	// Mean service duration in simulated clock ticks.
	_Atomic tick_t last_served_tick;
	pthread_t server_thread;
	stage_kind_e kind;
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
	ROUTER_STATUS_LANES_FULL
} router_status_e;

typedef struct stage {
	lane_t* lanes;
	const uint8_t lane_count;
	pthread_mutex_t router_mutex;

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

/**
 * @brief Stops and drains check-in, passport-control and security servers before releasing stage
 * resources. Security completions are handed to each passenger's flight gate waiting area.
 *
 * @note No new passengers may be routed after this function starts.
 */
void stages_deinit(void);
