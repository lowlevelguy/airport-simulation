#pragma once

#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>

#include "flight.h"
#include "passenger.h"
#include "stage.h"


/* Types -----------------------------------------------------------------------------------------*/
typedef enum {
	PASSENGER_GENERATOR_STATUS_OK,
	PASSENGER_GENERATOR_STATUS_INVALID,
	PASSENGER_GENERATOR_STATUS_CLOCK_ERROR,
	PASSENGER_GENERATOR_STATUS_ROUTER_ERROR,
	PASSENGER_GENERATOR_STATUS_THREAD_ERROR,
} passenger_generator_status_e;

typedef struct {
	flight_t* flight;
	passenger_t* passengers;
	stage_t* check_in_stage;
	tick_t arrival_times[GATE_WAITING_AREA_CAPACITY];
	uint8_t passenger_count;
	uint8_t routed_count;
	uint8_t missed_count;
	pthread_t thread;
	bool started;
	passenger_generator_status_e result;
} passenger_generator_t;


/* Functions -------------------------------------------------------------------------------------*/
/**
 * @brief Creates a flight's passenger records and sorted check-in arrival schedule.
 *
 * Passenger IDs are registration indices within a flight; the flight ID distinguishes records
 * belonging to different flights.
 *
 * @return PASSENGER_GENERATOR_STATUS_OK on success, otherwise INVALID
 */
passenger_generator_status_e passenger_generator_init(passenger_generator_t* generator,
		flight_t* flight, passenger_t* passengers, stage_t* check_in_target);

/**
 * @brief Starts the worker that routes passengers at their scheduled arrival times.
 */
passenger_generator_status_e passenger_generator_start(passenger_generator_t* generator);

/**
 * @brief Joins the worker and returns its completion status.
 */
passenger_generator_status_e passenger_generator_join(passenger_generator_t* generator);
