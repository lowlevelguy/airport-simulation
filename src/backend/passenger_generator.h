#pragma once

#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>

#include "flight.h"
#include "passenger.h"
#include "stages/stage.h"


/* Types -----------------------------------------------------------------------------------------*/
typedef enum {
	PASSENGER_GENERATOR_STATUS_OK,
	PASSENGER_GENERATOR_STATUS_INVALID,
	PASSENGER_GENERATOR_STATUS_CLOCK_ERROR,
	PASSENGER_GENERATOR_STATUS_THREAD_ERROR,
} passenger_generator_status_e;

/**
 * @note One thread owns the start/join lifecycle. The check-in stage must be initialised before
 * the worker is started, and neither it nor @c passengers may be torn down or freed before the
 * worker is joined. The generation counts are written by the worker and are valid only after
 * passenger_generator_join(); they are partial if it returns a non-OK status.
 */
typedef struct {
	flight_t* flight;
	passenger_t* passengers;
	stage_t* check_in_stage;
	tick_t arrival_times[FLIGHT_MAX_REGISTRATIONS];
	uint8_t passenger_count;
	uint8_t routed_count;
	uint8_t unrouted_count;
	pthread_t thread;
	bool started;
	bool finished;
	passenger_generator_status_e result;
} passenger_generator_t;


/* Functions -------------------------------------------------------------------------------------*/
/**
 * @brief Creates a flight's passenger records and their sorted check-in arrival schedule.
 *
 * Each of the flight's N passengers is created and given a check-in arrival time drawn from the
 * §5.4 profile: 12.5% in T-180 to T-150, 75% in T-150 to T-90 and 12.5% in T-90 to T-60. The
 * schedule is sorted ascending, ready for the worker started by passenger_generator_start().
 *
 * @param generator: generator to initialise
 * @param flight: flight whose passengers are generated
 * @param passengers: storage for @c flight->registrations_count passenger records
 * @param check_in_target: stage whose router receives each passenger
 *
 * @return PASSENGER_GENERATOR_STATUS_OK on success, INVALID for bad arguments, more than
 * @ref FLIGHT_MAX_REGISTRATIONS registrations, or a departure earlier than the check-in window
 *
 * @note @c departure_time is a tick count from the start of the run, so it must be at least
 * T-180 for the check-in window to fit ahead of it.
 */
passenger_generator_status_e passenger_generator_init(passenger_generator_t* generator,
		flight_t* flight, passenger_t* passengers, stage_t* check_in_target);

/**
 * @brief Starts the worker that routes each passenger at its scheduled arrival time.
 *
 * @return PASSENGER_GENERATOR_STATUS_OK on success, INVALID if the generator is uninitialised,
 * already started or already finished, or THREAD_ERROR if the worker cannot be created
 */
passenger_generator_status_e passenger_generator_start(passenger_generator_t* generator);

/**
 * @brief Joins the worker and returns its result.
 *
 * @return the worker's status (OK, or CLOCK_ERROR when it cannot set an alarm), INVALID if the
 * generator was never started, or THREAD_ERROR if the join fails
 */
passenger_generator_status_e passenger_generator_join(passenger_generator_t* generator);
