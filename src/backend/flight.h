#pragma once

#include <stdint.h>

#include "clock.h"


/* Types -----------------------------------------------------------------------------------------*/
#define FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT		(4u)
#define FLIGHT_MAX_REGISTRATIONS					(60u)

typedef struct {
	uint8_t id;
	uint8_t lane_group_idx;
	uint8_t registrations_count;
	tick_t departure_time;
} flight_t;


/* Functions -------------------------------------------------------------------------------------*/
/**
 * @brief Initialises flight data.
 *
 * @param flight: flight to initialise
 * @param id: flight identifier
 * @param group_index: assigned check-in lane group / gate slot
 * @param registrations_count: number of registered passengers
 * @param departure_time: scheduled departure time
 *
 * @warning Aborts if @p flight is NULL, @p group_index is out of range, or
 * @p registrations_count exceeds @ref FLIGHT_MAX_REGISTRATIONS.
 */
void flight_init(flight_t* flight, uint8_t id, uint8_t group_index,
		uint8_t registrations_count, tick_t departure_time);
