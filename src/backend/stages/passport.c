#include <assert.h>
#include <stdatomic.h>
#include <stdint.h>

#include "log.h"
#include "passport.h"
#include "random.h"
#include "security.h"
#include "telemetry.h"


/* Private variables -----------------------------------------------------------------------------*/
static lane_t departure_passport_lanes[STAGE_DEPARTURE_PASSPORT_LANE_COUNT];

// Queues carry pointers so passenger objects are created once and never copied.
static passenger_t*
	departure_passport_lane_buffers[STAGE_DEPARTURE_PASSPORT_LANE_COUNT][STAGE_LANE_CAPACITY];


/* Private functions -----------------------------------------------------------------------------*/
/**
 * @brief Passport server: serves queued passengers and forwards them to security.
 */
static void* passport_server(void* params) {
	lane_t* lane = (lane_t*)params;
	assert(lane != NULL);

	passenger_t* passenger = NULL;
	while (lane_take_passenger(lane, &passenger) == true) {
		const tick_t service = lane_serve(lane);
		LOG_DEBUG("passport served passenger %u (flight %u) in %u ticks, forwarding to security",
			(unsigned)passenger->id, (unsigned)passenger->flight->id, (unsigned)service);
		lane_forward_passenger(&departure_security_stage, passenger, NULL);
	}

	return NULL;
}


/* Exported variables ----------------------------------------------------------------------------*/
stage_t departure_passport_stage = {
	.lanes = departure_passport_lanes,
	.lane_count = STAGE_DEPARTURE_PASSPORT_LANE_COUNT,
	.telemetry_stage = GUI_STAGE_PASSPORT,
	.router = router_policy_least_populated_lane,
};


/* Public functions ------------------------------------------------------------------------------*/
void passport_init(void) {
	stage_init_lanes(departure_passport_stage.lanes, departure_passport_lane_buffers,
		departure_passport_stage.lane_count,
		STAGE_DEPARTURE_PASSPORT_MEAN_SERVICE_SECONDS * 1000.0f);
	stage_start_servers(&departure_passport_stage, passport_server);
}

#ifdef BUILD_TESTING
void passport_deinit(void) {
	stage_request_stop(&departure_passport_stage);
	stage_join_servers(&departure_passport_stage);
	stage_deinit_lanes(&departure_passport_stage);
}
#endif /* BUILD_TESTING */
