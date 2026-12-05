#pragma once

#include <stdint.h>

#include "clock.h"


/* Configuration ---------------------------------------------------------------------------------*/
#define GATE_WAITING_AREA_CAPACITY	(60u)


/* Types -----------------------------------------------------------------------------------------*/
struct passenger;

typedef struct {
	struct passenger *passengers[GATE_WAITING_AREA_CAPACITY];
	uint8_t passenger_count;
} gate_waiting_area_t;

typedef struct {
	uint8_t id;
	uint8_t registrations_count;
	tick_t departure_time;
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
 *
 * @warning Aborts if @p flight is NULL or @p registrations_count exceeds the gate area capacity.
 */
void flight_init(flight_t* flight, uint8_t id, uint8_t registrations_count,
		tick_t departure_time);
