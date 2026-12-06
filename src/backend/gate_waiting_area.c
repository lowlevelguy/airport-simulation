#include <assert.h>
#include <stddef.h>
#include <stdlib.h>

#include "gate_waiting_area.h"


/* Public functions ------------------------------------------------------------------------------*/
void gate_waiting_area_init(gate_waiting_area_t* area) {
	assert(area != NULL);

	area->passenger_count = 0u;
	area->closed = false;
	for (uint8_t i = 0u; i < GATE_WAITING_AREA_CAPACITY; i++) {
		area->passengers[i] = NULL;
	}
	(void)pthread_mutex_init(&area->mutex, NULL);
	(void)pthread_cond_init(&area->passenger_available, NULL);
}

gate_waiting_area_status_e gate_waiting_area_add(gate_waiting_area_t* area,
		const struct passenger* passenger) {
	assert(area != NULL);
	assert(passenger != NULL);

	(void)pthread_mutex_lock(&area->mutex);
	if (area->closed == true) {
		(void)pthread_mutex_unlock(&area->mutex);
		return GATE_WAITING_AREA_STATUS_CLOSED;
	}
	if (area->passenger_count >= GATE_WAITING_AREA_CAPACITY) {
		(void)pthread_mutex_unlock(&area->mutex);
		return GATE_WAITING_AREA_STATUS_FULL;
	}

	area->passengers[area->passenger_count] = passenger;
	area->passenger_count++;
	(void)pthread_cond_signal(&area->passenger_available);
	(void)pthread_mutex_unlock(&area->mutex);

	return GATE_WAITING_AREA_STATUS_OK;
}

gate_waiting_area_status_e gate_waiting_area_take_random(gate_waiting_area_t* area,
		random_generator_t* random_generator, const struct passenger** passenger,
		bool* area_closed) {
	assert(area != NULL);
	assert(random_generator != NULL);
	assert(passenger != NULL);
	assert(area_closed != NULL);

	(void)pthread_mutex_lock(&area->mutex);
	while ((area->passenger_count == 0u) && (area->closed == false)) {
		if (pthread_cond_wait(&area->passenger_available, &area->mutex) != 0) {
			abort();
		}
	}

	*area_closed = area->closed;
	if (area->passenger_count == 0u) {
		*passenger = NULL;
		(void)pthread_mutex_unlock(&area->mutex);
		return GATE_WAITING_AREA_STATUS_CLOSED;
	}

	const uint8_t selected_index = (uint8_t)random_generator_bounded(random_generator,
			area->passenger_count);
	*passenger = area->passengers[selected_index];
	area->passenger_count--;
	area->passengers[selected_index] = area->passengers[area->passenger_count];
	area->passengers[area->passenger_count] = NULL;
	(void)pthread_mutex_unlock(&area->mutex);

	return GATE_WAITING_AREA_STATUS_OK;
}

void gate_waiting_area_close(gate_waiting_area_t* area) {
	assert(area != NULL);

	(void)pthread_mutex_lock(&area->mutex);
	area->closed = true;
	(void)pthread_cond_broadcast(&area->passenger_available);
	(void)pthread_mutex_unlock(&area->mutex);
}

void gate_waiting_area_deinit(gate_waiting_area_t* area) {
	assert(area != NULL);

	(void)pthread_cond_destroy(&area->passenger_available);
	(void)pthread_mutex_destroy(&area->mutex);
}
