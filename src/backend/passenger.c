#include <assert.h>
#include <stddef.h>

#include "passenger.h"


/* Public functions ------------------------------------------------------------------------------*/
void passenger_init(passenger_t* passenger, uint16_t id, flight_t* flight) {
	assert(passenger != NULL);
	assert(flight != NULL);

	passenger->id = id;
	passenger->flight = flight;
}
