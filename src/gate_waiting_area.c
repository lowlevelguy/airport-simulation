#include <assert.h>
#include <stddef.h>

#include "gate_waiting_area.h"


/* Public functions ------------------------------------------------------------------------------*/
void gate_waiting_area_init(gate_waiting_area_t* area) {
	assert(area != NULL);

	area->passenger_count = 0u;
	for (uint8_t i = 0u; i < GATE_WAITING_AREA_CAPACITY; i++) {
		area->passengers[i] = NULL;
	}
	(void)pthread_mutex_init(&area->mutex, NULL);
}

gate_waiting_area_status_e gate_waiting_area_add(gate_waiting_area_t* area,
		const struct passenger* passenger) {
	assert(area != NULL);
	assert(passenger != NULL);

	(void)pthread_mutex_lock(&area->mutex);
	if (area->passenger_count >= GATE_WAITING_AREA_CAPACITY) {
		(void)pthread_mutex_unlock(&area->mutex);
		return GATE_WAITING_AREA_STATUS_FULL;
	}

	area->passengers[area->passenger_count] = passenger;
	area->passenger_count++;
	(void)pthread_mutex_unlock(&area->mutex);

	return GATE_WAITING_AREA_STATUS_OK;
}

void gate_waiting_area_deinit(gate_waiting_area_t* area) {
	assert(area != NULL);

	(void)pthread_mutex_destroy(&area->mutex);
}
