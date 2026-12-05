#include <assert.h>
#include <stddef.h>

#include "flight.h"


/* Public functions ------------------------------------------------------------------------------*/
void flight_init(flight_t* flight, uint8_t id, uint8_t registrations_count,
		tick_t departure_time) {
	assert(flight != NULL);
	assert(registrations_count <= GATE_WAITING_AREA_CAPACITY);

	flight->id = id;
	flight->registrations_count = registrations_count;
	flight->departure_time = departure_time;
	flight->gate_waiting_area.passenger_count = 0u;

	for (uint8_t i = 0u; i < GATE_WAITING_AREA_CAPACITY; i++) {
		flight->gate_waiting_area.passengers[i] = NULL;
	}
}
