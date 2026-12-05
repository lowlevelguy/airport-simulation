#include <assert.h>
#include "flight.h"


/* Public functions ------------------------------------------------------------------------------*/
void flight_init(flight_t* flight, uint8_t id, uint8_t registrations_count,
		tick_t departure_time) {
	assert(flight != NULL);
	assert(registrations_count <= GATE_WAITING_AREA_CAPACITY);

	flight->id = id;
	flight->registrations_count = registrations_count;
	flight->departure_time = departure_time;
	gate_waiting_area_init(&flight->gate_waiting_area);
}

void flight_deinit(flight_t* flight) {
	assert(flight != NULL);

	gate_waiting_area_deinit(&flight->gate_waiting_area);
}
