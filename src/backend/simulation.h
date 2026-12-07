#pragma once

#include <stdint.h>

#include "flight_generator.h"


/* Macros ----------------------------------------------------------------------------------------*/
// The number of flights one run can schedule: one runtime and one passenger chunk per flight,
// and chunks are never reused within a run because stage servers may outlive a flight.
#define SIMULATION_MAX_FLIGHTS				(8u)


/* Types -----------------------------------------------------------------------------------------*/
typedef enum {
	SIMULATION_STATUS_OK,
	SIMULATION_STATUS_INVALID,
	SIMULATION_STATUS_SCHEDULE_ERROR,
	SIMULATION_STATUS_CLOCK_ERROR,
	SIMULATION_STATUS_THREAD_ERROR,
} simulation_status_e;


/* Functions -------------------------------------------------------------------------------------*/
/**
 * @brief Runs a whole simulation: generates the flight schedule and runs every flight to its gate close.
 *
 * The driver waits for each flight's check-in opening (T-180), joins the previous flight of the
 * same lane group before the group is reused, and then starts the flight's runtime. The stages
 * must be initialised before the call, and the flights and their runtimes must stay alive for the
 * whole run, because the stage servers keep pointers into them.
 *
 * The driver also generates the independent arrival schedule (with the arrival defaults) and
 * paces both aircraft paths with one feeder thread each — arrivals onto the landing runway at
 * their landing ticks, departures onto taxi-out at their departure ticks — joining both feeders
 * before returning on every path. The aircraft stages must therefore be initialised before the
 * call too (aircraft_stages_init()), and drained by the caller afterwards.
 *
 * @param config: schedule settings, as @ref flight_generator_config_t
 *
 * @return @c SIMULATION_STATUS_OK when every flight ran to its gate close, @c INVALID for a null
 * config or a flight count outside [1, @ref SIMULATION_MAX_FLIGHTS], @c SCHEDULE_ERROR when the
 * generator cannot fit the flights into the horizon, @c CLOCK_ERROR when the clock refuses an
 * alarm (the driver's, a flight worker's or a feeder's), or @c THREAD_ERROR when a flight worker
 * or a feeder cannot be created or joined
 *
 * @note The driver owns the schedule and the runtimes, so a process runs one simulation: a second
 * call returns @c INVALID instead of reusing storage that the stage servers may still reference.
 */
simulation_status_e simulation_run(const flight_generator_config_t* config);
