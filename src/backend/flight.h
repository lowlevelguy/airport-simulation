#pragma once

#include <stdint.h>

#include "clock.h"
#include "gate_waiting_area.h"
#include "random.h"


/* Types -----------------------------------------------------------------------------------------*/
#define FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT		(4u)

typedef struct {
	uint8_t id;
	uint8_t registrations_count;
	tick_t departure_time;
	random_generator_t random_generator;
	gate_waiting_area_t gate_waiting_area;
} flight_t;


/* Functions -------------------------------------------------------------------------------------*/
/**
 * @brief Initialises a flight and its empty gate waiting area.
 *
 * @param flight: flight to initialise
 * @param id: flight identifier
 * @param registrations_count: number of registered passengers
 * @param departure_time: scheduled departure time
 * @param random_seed: seed for this flight's independent random generator
 *
 * @warning Aborts if @p flight is NULL or @p registrations_count exceeds the gate area capacity.
 */
void flight_init(flight_t* flight, uint8_t id, uint8_t registrations_count,
		tick_t departure_time, uint32_t random_seed);

/**
 * @brief Deinitialises a flight's gate waiting area.
 *
 * @param flight: flight whose gate waiting area should be deinitialised
 *
 * @warning The gate waiting area must not be in use by another thread.
 */
void flight_deinit(flight_t* flight);
