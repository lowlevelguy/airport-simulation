#include <assert.h>
#include <pthread.h>
#include <stdlib.h>

#include "flight.h"

/* Private variables -----------------------------------------------------------------------------*/
static flight_t* gate_slot_owners[FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT];
static pthread_mutex_t gate_slot_mutex = PTHREAD_MUTEX_INITIALIZER;


/* Public functions ------------------------------------------------------------------------------*/
void flight_init(flight_t* flight, uint8_t id, uint8_t registrations_count,
		tick_t departure_time, uint32_t random_seed) {
	assert(flight != NULL);
	assert(registrations_count <= GATE_WAITING_AREA_CAPACITY);

	flight->id = id;
	flight->registrations_count = registrations_count;
	flight->departure_time = departure_time;
	flight->gate_slot = FLIGHT_GATE_SLOT_UNASSIGNED;
	random_generator_init(&flight->random_generator, random_seed);
	gate_waiting_area_init(&flight->gate_waiting_area);
}

bool flight_assign_gate_slot(flight_t* flight, uint8_t gate_slot) {
	assert(flight != NULL);

	if (gate_slot >= FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT) {
		return false;
	}

	(void)pthread_mutex_lock(&gate_slot_mutex);
	if ((flight->gate_slot != FLIGHT_GATE_SLOT_UNASSIGNED)
			|| (gate_slot_owners[gate_slot] != NULL)) {
		(void)pthread_mutex_unlock(&gate_slot_mutex);
		return false;
	}

	gate_slot_owners[gate_slot] = flight;
	flight->gate_slot = gate_slot;
	(void)pthread_mutex_unlock(&gate_slot_mutex);
	return true;
}

void flight_release_gate_slot(flight_t* flight) {
	assert(flight != NULL);

	(void)pthread_mutex_lock(&gate_slot_mutex);
	if (flight->gate_slot == FLIGHT_GATE_SLOT_UNASSIGNED) {
		(void)pthread_mutex_unlock(&gate_slot_mutex);
		return;
	}
	if ((flight->gate_slot >= FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT)
			|| (gate_slot_owners[flight->gate_slot] != flight)) {
		(void)pthread_mutex_unlock(&gate_slot_mutex);
		abort();
	}

	gate_slot_owners[flight->gate_slot] = NULL;
	flight->gate_slot = FLIGHT_GATE_SLOT_UNASSIGNED;
	(void)pthread_mutex_unlock(&gate_slot_mutex);
}

void flight_deinit(flight_t* flight) {
	assert(flight != NULL);

	flight_release_gate_slot(flight);
	gate_waiting_area_deinit(&flight->gate_waiting_area);
}
