#pragma once

#include <stdint.h>

#include "aircraft.h"
#include "arrival_flight.h"
#include "arrival_passport.h"
#include "arrival_passenger.h"

typedef struct {
	arrival_flight_generator_config_t flights;
	tick_t release_delay_ticks;
	tick_t release_window_ticks;
	arrival_passport_config_t passport;
} arrival_simulation_config_t;

typedef enum { ARRIVAL_SIMULATION_OK, ARRIVAL_SIMULATION_INVALID,
	ARRIVAL_SIMULATION_SCHEDULE_ERROR, ARRIVAL_SIMULATION_THREAD_ERROR,
	ARRIVAL_SIMULATION_CLOCK_ERROR } arrival_simulation_status_e;

void arrival_simulation_config_default(arrival_simulation_config_t* config);
arrival_simulation_status_e arrival_simulation_run(const arrival_simulation_config_t* config);
arrival_simulation_status_e arrival_simulation_run_on_blocks(
		const arrival_simulation_config_t* config, const on_block_event_t* events,
		uint8_t event_count);
