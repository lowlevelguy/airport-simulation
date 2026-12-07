#pragma once

#include <stdint.h>

#include "arrival_flight.h"
#include "arrival_passport.h"
#include "arrival_passenger.h"
#include "flight.h"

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

/**
 * @brief Starts the integrated arriving-passenger consumer: a dispatcher thread that pops
 * aircraft on-block events and runs each arriving flight's passengers through release,
 * (international) passport control and bags-ready exit, using default profiles.
 *
 * @param arrivals: the generated arrival schedule (registrations per flight are read from it)
 * @param expected_flights: number of arrivals to consume before finishing
 *
 * @note Start it only after aircraft_init(); join it with arrival_simulation_consumer_join()
 * before deinitialising stages. The standalone arrival_simulation_run() mode and the consumer
 * are exclusive within a process.
 */
arrival_simulation_status_e arrival_simulation_consumer_start(const flight_t* arrivals,
		uint8_t expected_flights);

/**
 * @brief Joins the consumer thread, stops its passport lanes and reports its outcome.
 */
arrival_simulation_status_e arrival_simulation_consumer_join(void);

/**
 * @brief Asks the consumer thread to stop at its next poll (for run-failure paths where its
 * remaining on-block events may never arrive).
 */
void arrival_simulation_consumer_abort(void);
