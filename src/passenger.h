#pragma once

#include "flight.h"


/* Types -----------------------------------------------------------------------------------------*/
typedef struct passenger {
	uint8_t id;
	const flight_t* flight;
} passenger_t;

