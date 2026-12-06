#include <assert.h>
#include <stddef.h>

#include "flight.h"
#include "telemetry.h"


/* Public functions ------------------------------------------------------------------------------*/
void flight_init(flight_t* flight, uint8_t id, uint8_t group_index,
		uint8_t registrations_count, tick_t departure_time) {
	assert(flight != NULL);
	assert(group_index < FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT);
	assert(registrations_count <= FLIGHT_MAX_REGISTRATIONS);

	flight->id = id;
	flight->lane_group_idx = group_index;
	flight->registrations_count = registrations_count;
	flight->departure_time = departure_time;
	telemetry_require_ok(telemetry_flight_created(flight), "flight creation");
}
