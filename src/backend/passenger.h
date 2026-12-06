#pragma once

#include "flight.h"


/* Types -----------------------------------------------------------------------------------------*/
typedef struct passenger {
	uint8_t id;
	flight_t* flight;
} passenger_t;


/* Functions -------------------------------------------------------------------------------------*/
/**
 * @brief Initialises a passenger record.
 *
 * @param passenger: passenger to initialise
 * @param id: identifier within the passenger's flight
 * @param flight: flight the passenger belongs to
 *
 * @warning Aborts on @p passenger==NULL or @p flight==NULL.
 */
void passenger_init(passenger_t* passenger, uint8_t id, flight_t* flight);

