#include <assert.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>

#include "gate.h"
#include "log.h"
#include "random.h"
#include "security.h"
#include "telemetry.h"


/* Private variables -----------------------------------------------------------------------------*/
static lane_t departure_security_lanes[STAGE_DEPARTURE_SECURITY_LANE_COUNT];

// Queues carry pointers so passenger objects are created once and never copied.
static passenger_t*
	departure_security_lane_buffers[STAGE_DEPARTURE_SECURITY_LANE_COUNT][STAGE_LANE_CAPACITY];


/* Private functions -----------------------------------------------------------------------------*/
/**
 * @brief Security server: serves queued passengers and forwards them to the gate.
 */
static void* security_server(void* params) {
	lane_t* lane = (lane_t*)params;
	assert(lane != NULL);

	passenger_t* passenger = NULL;
	while (lane_take_passenger(lane, &passenger) == true) {
		const tick_t service = lane_serve(lane);
		LOG_DEBUG("security served passenger %u in %u ticks",
			(unsigned)passenger->id, (unsigned)service);
		if (passenger->flight == NULL) {
			LOG_ERROR("security: passenger %u has no flight", (unsigned)passenger->id);
			abort();
		}

		int64_t remaining = (int64_t)passenger->flight->departure_time -
			(int64_t)clock_get_tick_count();
		if (remaining <= (int64_t)STAGE_GATE_CLOSES_T_MINUS_TICKS) {
			// The feeder stops at T-15, so no one is left to drain the waiting area.
			LOG_INFO("security: passenger %u for flight %u arrived at or after the gate close",
				(unsigned)passenger->id, (unsigned)passenger->flight->id);
			passenger_abandon(passenger, false);
			continue;
		}

		if (gate_add(passenger->flight, passenger) != QUEUE_STATUS_OK) {
			LOG_ERROR("security: gate waiting area full for flight %u",
				(unsigned)passenger->flight->id);
			abort();
		}
		LOG_DEBUG("security cleared passenger %u (flight %u) into the gate area",
			(unsigned)passenger->id, (unsigned)passenger->flight->id);
	}

	return NULL;
}


/* Exported variables ----------------------------------------------------------------------------*/
stage_t departure_security_stage = {
	.lanes = departure_security_lanes,
	.lane_count = STAGE_DEPARTURE_SECURITY_LANE_COUNT,
	.telemetry_stage = GUI_STAGE_SECURITY,
	.router = router_policy_least_populated_lane,
};


/* Public functions ------------------------------------------------------------------------------*/
void security_init(void) {
	stage_init_lanes(departure_security_stage.lanes, departure_security_lane_buffers,
		departure_security_stage.lane_count,
		STAGE_DEPARTURE_SECURITY_MEAN_SERVICE_SECONDS * 1000.0f);
	stage_start_servers(&departure_security_stage, security_server);
}

#ifdef BUILD_TESTING
void security_deinit(void) {
	stage_request_stop(&departure_security_stage);
	stage_join_servers(&departure_security_stage);
	stage_deinit_lanes(&departure_security_stage);
}
#endif /* BUILD_TESTING */
