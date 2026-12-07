#include <assert.h>
#include <stdatomic.h>
#include <stdint.h>

#include "check_in.h"
#include "log.h"
#include "passport.h"
#include "random.h"
#include "telemetry.h"


/* Macros ----------------------------------------------------------------------------------------*/
#define STAGE_CHECK_IN_LANE_COUNT \
	(STAGE_CHECK_IN_LANE_COUNT_PER_FLIGHT * FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT)


/* Private variables -----------------------------------------------------------------------------*/
static lane_t check_in_lanes[STAGE_CHECK_IN_LANE_COUNT];

// Queues carry pointers so passenger objects are created once and never copied.
static passenger_t* check_in_lane_buffers[STAGE_CHECK_IN_LANE_COUNT][STAGE_LANE_CAPACITY];


/* Private functions -----------------------------------------------------------------------------*/
/**
 * @brief Check-in router: defaults to the flight's own three-lane group.
 */
static router_status_e router_check_in(stage_t* stage, const passenger_t* passenger,
		const router_params_t* params) {
	assert(stage != NULL);
	assert(passenger != NULL);

	if ((params == NULL) && (passenger->flight != NULL)) {
		const router_params_t group = {
			.lane_group_offset = (uint8_t)(passenger->flight->lane_group_idx *
				STAGE_CHECK_IN_LANE_COUNT_PER_FLIGHT),
			.lane_group_size = STAGE_CHECK_IN_LANE_COUNT_PER_FLIGHT,
		};
		return router_policy_least_populated_lane(stage, passenger, &group);
	}

	return router_policy_least_populated_lane(stage, passenger, params);
}

/**
 * @brief Check-in server: waits for the T-180 window, serves, then forwards to passport control.
 */
static void* check_in_server(void* params) {
	lane_t* lane = (lane_t*)params;
	assert(lane != NULL);

	passenger_t* passenger = NULL;
	while (lane_take_passenger(lane, &passenger) == true) {
		int64_t remaining = (int64_t)passenger->flight->departure_time -
			(int64_t)clock_get_tick_count();
		switch (stage_phase(remaining, STAGE_CHECK_IN_OPENS_T_MINUS_TICKS,
				STAGE_CHECK_IN_CLOSES_T_MINUS_TICKS)) {
			case STAGE_PHASE_BEFORE_WINDOW: {
				LOG_DEBUG("check-in: flight %u not open yet, holding passenger %u",
					(unsigned)passenger->flight->id, (unsigned)passenger->id);
				tick_t opens_at = (tick_t)((int64_t)passenger->flight->departure_time -
					(int64_t)STAGE_CHECK_IN_OPENS_T_MINUS_TICKS);
				clock_status_e status = clock_set_alarm_until(opens_at);
				assert(status == CLOCK_STATUS_OK);
				(void)status;
				break;
			}
			case STAGE_PHASE_AFTER_WINDOW:
				passenger_abandon(passenger, true);
				continue;
			case STAGE_PHASE_IN_WINDOW:
				break;
			default:
				assert(false);
				break;
		}

		const tick_t service = lane_serve(lane);
		LOG_DEBUG("check-in served passenger %u (flight %u) in %u ticks, forwarding to passport",
			(unsigned)passenger->id, (unsigned)passenger->flight->id, (unsigned)service);
		lane_forward_passenger(&departure_passport_stage, passenger, NULL);
	}

	return NULL;
}


/* Exported variables ----------------------------------------------------------------------------*/
stage_t check_in_stage = {
	.lanes = check_in_lanes,
	.lane_count = STAGE_CHECK_IN_LANE_COUNT,
	.telemetry_stage = GUI_STAGE_CHECK_IN,
	.router = router_check_in,
};


/* Public functions ------------------------------------------------------------------------------*/
void check_in_init(void) {
	stage_init_lanes(check_in_stage.lanes, check_in_lane_buffers,
		check_in_stage.lane_count, STAGE_CHECK_IN_MEAN_SERVICE_SECONDS * 1000.0f);
	stage_start_servers(&check_in_stage, check_in_server);
}

#ifdef BUILD_TESTING
void check_in_deinit(void) {
	stage_request_stop(&check_in_stage);
	stage_join_servers(&check_in_stage);
	stage_deinit_lanes(&check_in_stage);
}
#endif /* BUILD_TESTING */
