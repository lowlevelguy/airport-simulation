#include <assert.h>
#include <stdatomic.h>
#include <stdint.h>

#include "aircraft.h"
#include "log.h"
#include "runway.h"
#include "taxi.h"


/* Private variables -----------------------------------------------------------------------------*/
static lane_t taxi_in_lanes[STAGE_TAXI_LANE_COUNT];
static lane_t taxi_out_lanes[STAGE_TAXI_LANE_COUNT];

// Queues carry pointers so flight records are created once and never copied.
static flight_t*
	taxi_in_lane_buffers[STAGE_TAXI_LANE_COUNT][STAGE_FLIGHT_LANE_CAPACITY];
static flight_t*
	taxi_out_lane_buffers[STAGE_TAXI_LANE_COUNT][STAGE_FLIGHT_LANE_CAPACITY];


/* Private functions -----------------------------------------------------------------------------*/
/**
 * @brief Taxi-in server: serves queued flights and publishes each on-block completion.
 */
static void* taxi_in_server(void* params) {
	lane_t* lane = (lane_t*)params;
	assert(lane != NULL);

	flight_t* flight = NULL;
	while (lane_take_flight(lane, &flight) == true) {
		aircraft_write_event(EVENT_LOG_TAXI_IN, flight);
		const tick_t service = lane_draw_duration(
			STAGE_TAXI_IN_MEAN_SERVICE_SECONDS * 1000.0f,
			STAGE_TAXI_IN_SERVICE_CAP_SECONDS * 1000.0f);
		aircraft_stage_report(flight, GUI_AIRCRAFT_TAXI_IN, service);
		lane_wait_service(lane, service);
		LOG_DEBUG("taxi-in served flight %u in %u ticks, publishing on-block",
			(unsigned)flight->id, (unsigned)service);
		aircraft_publish_on_block(flight);
		// An arrival aircraft leaves the system as it enters the gate, like a boarded
		// passenger leaves the terminal: there is no departure leg for it to wait for.
		aircraft_stage_report(flight, GUI_AIRCRAFT_REMOVED, 0u);
	}

	return NULL;
}

/**
 * @brief Taxi-out server: serves queued flights and forwards them to the takeoff runway.
 */
static void* taxi_out_server(void* params) {
	lane_t* lane = (lane_t*)params;
	assert(lane != NULL);

	flight_t* flight = NULL;
	while (lane_take_flight(lane, &flight) == true) {
		const tick_t pushback = lane_draw_duration(
			STAGE_TAXI_PUSHBACK_MEAN_SERVICE_SECONDS * 1000.0f,
			STAGE_TAXI_PUSHBACK_SERVICE_CAP_SECONDS * 1000.0f);
		aircraft_stage_report(flight, GUI_AIRCRAFT_PUSHBACK, pushback);
		lane_wait_service(lane, pushback);
		aircraft_write_event(EVENT_LOG_TAXI_OUT, flight);
		const tick_t service = lane_draw_duration(
			STAGE_TAXI_OUT_MEAN_SERVICE_SECONDS * 1000.0f,
			STAGE_TAXI_OUT_SERVICE_CAP_SECONDS * 1000.0f);
		aircraft_stage_report(flight, GUI_AIRCRAFT_TAXI_OUT, service);
		lane_wait_service(lane, service);
		LOG_DEBUG("taxi-out served flight %u in %u ticks, forwarding to takeoff runway",
			(unsigned)flight->id, (unsigned)service);
		aircraft_stage_report(flight, GUI_AIRCRAFT_HOLD, 0u);
		lane_forward_flight(&runway_takeoff_stage.lanes[0], flight);
	}

	return NULL;
}


/* Exported variables ----------------------------------------------------------------------------*/
// No router and no telemetry stage: aircraft tokens are pushed directly, never routed.
stage_t taxi_in_stage = {
	.lanes = taxi_in_lanes,
	.lane_count = STAGE_TAXI_LANE_COUNT,
	.telemetry_stage = GUI_STAGE_NONE,
	.router = NULL,
};

stage_t taxi_out_stage = {
	.lanes = taxi_out_lanes,
	.lane_count = STAGE_TAXI_LANE_COUNT,
	.telemetry_stage = GUI_STAGE_NONE,
	.router = NULL,
};


/* Public functions ------------------------------------------------------------------------------*/
void taxi_in_init(void) {
	stage_init_lanes(taxi_in_stage.lanes, taxi_in_lane_buffers, taxi_in_stage.lane_count,
		STAGE_TAXI_IN_MEAN_SERVICE_SECONDS * 1000.0f, STAGE_FLIGHT_LANE_CAPACITY);
	stage_start_servers(&taxi_in_stage, taxi_in_server);
}

void taxi_in_deinit(void) {
	stage_request_stop(&taxi_in_stage);
	stage_join_servers(&taxi_in_stage);
	stage_deinit_lanes(&taxi_in_stage);
}

void taxi_out_init(void) {
	stage_init_lanes(taxi_out_stage.lanes, taxi_out_lane_buffers, taxi_out_stage.lane_count,
		STAGE_TAXI_OUT_MEAN_SERVICE_SECONDS * 1000.0f, STAGE_FLIGHT_LANE_CAPACITY);
	stage_start_servers(&taxi_out_stage, taxi_out_server);
}

void taxi_out_deinit(void) {
	stage_request_stop(&taxi_out_stage);
	stage_join_servers(&taxi_out_stage);
	stage_deinit_lanes(&taxi_out_stage);
}
