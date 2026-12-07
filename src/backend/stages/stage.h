#pragma once

#include <stdbool.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>

#include "clock.h"
#include "flight.h"
#include "passenger.h"
#include "queue.h"


/* Configuration ---------------------------------------------------------------------------------*/
#define STAGE_MAX_CONCURRENT_PASSENGERS \
	(FLIGHT_MAX_REGISTRATIONS * FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT)

/* Each stage must hold every concurrent passenger across its lanes. The tightest stage has
 * one lane per concurrent flight, so a lane is sized to hold one flight's registrations. */
#define STAGE_LANE_CAPACITY				(FLIGHT_MAX_REGISTRATIONS)
/* Aircraft stages (taxi, runway) carry one flight token per flight of a run, never a queue of
 * passengers, so their lanes are sized to the run's flight count (SIMULATION_MAX_FLIGHTS). */
#define STAGE_FLIGHT_LANE_CAPACITY		(8u)
#define STAGE_MINUTES_TO_TICKS(minutes) \
	SIMULATION_MS_TO_TICKS((minutes) * 60u * 1000u)

_Static_assert(STAGE_LANE_CAPACITY <= 255u, "lane capacity must fit the queue's uint8_t counter");
_Static_assert(STAGE_FLIGHT_LANE_CAPACITY <= 255u,
	"flight lane capacity must fit the queue's uint8_t counter");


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
 * @brief Pushes a flight token onto @p lane and wakes its server on success (aircraft stages:
 * no routing, no telemetry — the aircraft stages have a single lane each).
 *
 * @return the queue status, QUEUE_STATUS_FULL when the lane already holds its capacity
 */
queue_status_e lane_push_flight(lane_t* lane, flight_t* flight);

/**
 * @brief Forwards a flight token to @p lane, waiting out a full lane as lane_forward_passenger
 * does for passengers.
 */
void lane_forward_flight(lane_t* lane, flight_t* flight);

/**
 * @brief Waits for a flight token, then pops its pointer under the lane mutex (the flight
 * counterpart of lane_take_passenger, for aircraft stages).
 *
 * @return true if a flight was taken, false if shutdown was requested on an empty lane
 */
bool lane_take_flight(lane_t* lane, flight_t** flight);

/**
 * @brief Serves one passenger on @p lane: draws a service time, waits it out and stamps the lane.
 *
 * @return the service duration in ticks, so the caller can log it with the passenger's context
 */
tick_t lane_serve(lane_t* lane);

/**
 * @brief As lane_serve, but with an explicit @p mean_ms and cap instead of the lane's mean and
 * five times it. The aircraft stages use it because their segments (pushback, taxi, runway
 * occupancy) each have their own mean and cap, not a multiple of the lane's mean.
 *
 * @return the service duration in ticks
 */
tick_t lane_serve_capped(lane_t* lane, float mean_ms, float cap_ms);

/**
 * @brief Draws a service duration in ticks from the exponential distribution, without waiting
 * it out. Split from the wait so an aircraft stage can report the planned duration with the
 * phase change that starts the service (the frontend interpolates motion from it).
 *
 * @return the drawn duration in ticks, at least 1
 */
tick_t lane_draw_duration(float mean_ms, float cap_ms);

/**
 * @brief Waits out a previously drawn service @p duration on @p lane and stamps the lane.
 */
void lane_wait_service(lane_t* lane, tick_t duration);

/**
 * @brief Reports an aircraft phase change to telemetry (wire only; the CSV row is written
 * separately by the aircraft stage that changes phase).
 *
 * @param flight: flight whose aircraft changed phase
 * @param aircraft_phase: a gui_aircraft_phase_e value
 * @param planned_ticks: planned duration of the phase in ticks, or 0 when unknown (queueing
 * phases and dwells, which the front end draws stepped)
 *
 * @note Display-only: a telemetry failure is logged and otherwise ignored, never fatal to the
 * simulation (contrast telemetry_require_ok for passenger observations).
 */
void aircraft_stage_report(const flight_t* flight, uint8_t aircraft_phase,
		tick_t planned_ticks);

/**
 * @brief Initialises lane synchronisation, queues and mean service durations.
 *
 * @param buffers: @p lane_count lane buffers, each @p lane_capacity pointers long and
 * contiguous (passenger stages pass their passenger_t* arrays, aircraft stages their flight_t*
 * arrays; the queue only ever stores the pointers)
 */
void stage_init_lanes(lane_t* lanes, void* buffers, uint8_t lane_count, float mean_service_ms,
		uint8_t lane_capacity);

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


/* Teardown --------------------------------------------------------------------------------------*/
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
