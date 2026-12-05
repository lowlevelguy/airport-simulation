#pragma once

#include <stdint.h>

#include "clock.h"


/* Types -----------------------------------------------------------------------------------------*/
#define FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT		(4u)

typedef struct {
	uint8_t id;
	uint8_t registrations_count;
	tick_t departure_time;
} flight_t;
