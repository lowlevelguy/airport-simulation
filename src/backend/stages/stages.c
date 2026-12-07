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

void stages_deinit(void) {
	LOG_INFO("stopping airport stages");
	check_in_deinit();
	passport_deinit();
	security_deinit();
	gate_stage_deinit();
}

void aircraft_stages_init(void) {
	LOG_INFO("initialising aircraft stages");
	// Downstream lanes first: each server forwards into the lane that follows it.
	taxi_in_init();
	runway_takeoff_init();
	taxi_out_init();
	runway_landing_init();
}

void aircraft_stages_deinit(void) {
	LOG_INFO("stopping aircraft stages, draining both paths");
	// Producing lanes drain first, into lanes that are still running: landing runway into
	// taxi-in, taxi-out into the takeoff runway. Each stop drains its queue before joining.
	runway_landing_deinit();
	taxi_out_deinit();
	taxi_in_deinit();
	runway_takeoff_deinit();
}
