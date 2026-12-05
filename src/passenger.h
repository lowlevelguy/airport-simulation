#pragma once

#include "flight.h"


/* Types -----------------------------------------------------------------------------------------*/
typedef struct passenger {
	uint8_t id;
	flight_t* flight;
} passenger_t;

