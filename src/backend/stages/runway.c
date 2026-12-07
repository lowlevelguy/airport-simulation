#include <assert.h>
#include <stdatomic.h>
#include <stdint.h>

#include "aircraft.h"
#include "log.h"
#include "runway.h"
#include "taxi.h"


/* Private variables -----------------------------------------------------------------------------*/
static lane_t runway_landing_lanes[STAGE_RUNWAY_LANE_COUNT];
static lane_t runway_takeoff_lanes[STAGE_RUNWAY_LANE_COUNT];

// Queues carry pointers so flight records are created once and never copied.
static flight_t*
	runway_landing_lane_buffers[STAGE_RUNWAY_LANE_COUNT][STAGE_FLIGHT_LANE_CAPACITY];
static flight_t*
	runway_takeoff_lane_buffers[STAGE_RUNWAY_LANE_COUNT][STAGE_FLIGHT_LANE_CAPACITY];

// Grant spacing state, one server thread per runway direction so no locking is needed.
static tick_t runway_landing_last_grant;
static bool runway_landing_grant_recorded;
static tick_t runway_takeoff_last_grant;
static bool runway_takeoff_grant_recorded;


/* Private functions -----------------------------------------------------------------------------*/
/**
 * @brief Runway server body: grant spacing, occupancy service, event, forward.
 *
 * @param lane: the runway lane this body serves
 * @param last_grant: tick of the previous grant on this runway
 * @param grant_recorded: whether any grant has been recorded yet
 * @param separation: minimum grant-to-grant spacing in ticks
 * @param mean_ms: occupancy draw mean in simulated milliseconds
 * @param cap_ms: occupancy draw cap in simulated milliseconds
 * @param event_type: grant event to record at grant time
 * @param next_lane: lane completions are forwarded to, or NULL at the end of the path
 */
static void runway_serve(lane_t* lane, tick_t* last_grant, bool* grant_recorded,
		tick_t separation, float mean_ms, float cap_ms, event_log_type_e event_type,
		lane_t* next_lane) {
	flight_t* flight = NULL;

	while (lane_take_flight(lane, &flight) == true) {
		if (*grant_recorded == true) {
			const tick_t earliest = (tick_t)(*last_grant + separation);
			while (clock_get_tick_count() < earliest) {
				const clock_status_e status = clock_set_alarm_until(earliest);
				assert(status == CLOCK_STATUS_OK);
			}
		}
		*last_grant = clock_get_tick_count();
		*grant_recorded = true;

		aircraft_write_event(event_type, flight);
		aircraft_stage_report(flight,
			(event_type == EVENT_LOG_LANDING) ? GUI_AIRCRAFT_LANDING : GUI_AIRCRAFT_TAKEOFF);
		const tick_t service = lane_serve_capped(lane, mean_ms, cap_ms);
		LOG_DEBUG("runway granted flight %u occupancy %u ticks (%d)",
			(unsigned)flight->id, (unsigned)service, (int)event_type);
		if (next_lane != NULL) {
			aircraft_stage_report(flight, GUI_AIRCRAFT_TAXI_IN);
			lane_forward_flight(next_lane, flight);
		} else {
			aircraft_stage_report(flight, GUI_AIRCRAFT_REMOVED);
		}
	}
}

/**
 * @brief Landing runway server: grants landings and forwards completions to taxi-in.
 */
static void* runway_landing_server(void* params) {
	lane_t* lane = (lane_t*)params;
	assert(lane != NULL);

	runway_serve(lane, &runway_landing_last_grant, &runway_landing_grant_recorded,
		STAGE_RUNWAY_LANDING_SEPARATION_TICKS,
		STAGE_RUNWAY_LANDING_MEAN_SERVICE_SECONDS * 1000.0f,
		STAGE_RUNWAY_LANDING_SERVICE_CAP_SECONDS * 1000.0f, EVENT_LOG_LANDING,
		&taxi_in_stage.lanes[0]);
	return NULL;
}

/**
 * @brief Takeoff runway server: grants takeoffs, which leave the system.
 */
static void* runway_takeoff_server(void* params) {
	lane_t* lane = (lane_t*)params;
	assert(lane != NULL);

	runway_serve(lane, &runway_takeoff_last_grant, &runway_takeoff_grant_recorded,
		STAGE_RUNWAY_TAKEOFF_SEPARATION_TICKS,
		STAGE_RUNWAY_TAKEOFF_MEAN_SERVICE_SECONDS * 1000.0f,
		STAGE_RUNWAY_TAKEOFF_SERVICE_CAP_SECONDS * 1000.0f, EVENT_LOG_TAKEOFF, NULL);
	return NULL;
}


/* Exported variables ----------------------------------------------------------------------------*/
// No router and no telemetry stage: aircraft tokens are pushed directly, never routed.
stage_t runway_landing_stage = {
	.lanes = runway_landing_lanes,
	.lane_count = STAGE_RUNWAY_LANE_COUNT,
	.telemetry_stage = GUI_STAGE_NONE,
	.router = NULL,
};

stage_t runway_takeoff_stage = {
	.lanes = runway_takeoff_lanes,
	.lane_count = STAGE_RUNWAY_LANE_COUNT,
	.telemetry_stage = GUI_STAGE_NONE,
	.router = NULL,
};


/* Public functions ------------------------------------------------------------------------------*/
void runway_landing_init(void) {
	stage_init_lanes(runway_landing_stage.lanes, runway_landing_lane_buffers,
		runway_landing_stage.lane_count,
		STAGE_RUNWAY_LANDING_MEAN_SERVICE_SECONDS * 1000.0f, STAGE_FLIGHT_LANE_CAPACITY);
	runway_landing_grant_recorded = false;
	stage_start_servers(&runway_landing_stage, runway_landing_server);
}

void runway_landing_deinit(void) {
	stage_request_stop(&runway_landing_stage);
	stage_join_servers(&runway_landing_stage);
	stage_deinit_lanes(&runway_landing_stage);
}

void runway_takeoff_init(void) {
	stage_init_lanes(runway_takeoff_stage.lanes, runway_takeoff_lane_buffers,
		runway_takeoff_stage.lane_count,
		STAGE_RUNWAY_TAKEOFF_MEAN_SERVICE_SECONDS * 1000.0f, STAGE_FLIGHT_LANE_CAPACITY);
	runway_takeoff_grant_recorded = false;
	stage_start_servers(&runway_takeoff_stage, runway_takeoff_server);
}

void runway_takeoff_deinit(void) {
	stage_request_stop(&runway_takeoff_stage);
	stage_join_servers(&runway_takeoff_stage);
	stage_deinit_lanes(&runway_takeoff_stage);
}
