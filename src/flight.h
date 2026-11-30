#pragma once

#include <stdint.h>

#include "clock.h"


/* Types -----------------------------------------------------------------------------------------*/
typedef struct {
	uint8_t id;
	uint8_t registrations_count;
	tick_t departure_time;
} flight_t;
