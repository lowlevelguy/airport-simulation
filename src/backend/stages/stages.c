#include "log.h"
#include "stages.h"


/* Public functions ------------------------------------------------------------------------------*/
void stages_init(void) {
	LOG_INFO("initialising airport stages");
	// Downstream stages first: each server forwards into the stage that follows it.
	gate_stage_init();
	security_init();
	passport_init();
	check_in_init();
}

bool stages_start_gate_feeder(flight_t* flight) {
	LOG_DEBUG("starting gate feeder for flight %u", (unsigned)flight->id);
	return gate_feeder_start(flight);
}

bool stages_join_gate_feeder(flight_t* flight) {
	LOG_DEBUG("joining gate feeder for flight %u", (unsigned)flight->id);
	return gate_feeder_join(flight);
}

#ifdef BUILD_TESTING
void stages_deinit(void) {
	LOG_INFO("stopping airport stages");
	check_in_deinit();
	passport_deinit();
	security_deinit();
	gate_stage_deinit();
}
#endif /* BUILD_TESTING */
