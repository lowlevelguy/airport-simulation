#include <stddef.h>

#include "log.h"
#include "queue.h"
#include "simulation.h"

#include "aircraft.h"


/* Private variables -----------------------------------------------------------------------------*/
static queue_t on_block_queue;
static on_block_event_t on_block_buffer[AIRCRAFT_ON_BLOCK_CAPACITY];
static bool on_block_queue_initialised;

_Static_assert(AIRCRAFT_ON_BLOCK_CAPACITY == SIMULATION_MAX_FLIGHTS,
	"the on-block queue must hold one event per flight of a run");


/* Public functions ------------------------------------------------------------------------------*/
void aircraft_init(void) {
	if (on_block_queue_initialised == false) {
		queue_init(&on_block_queue, on_block_buffer,
			(uint8_t)sizeof(on_block_event_t), (uint8_t)AIRCRAFT_ON_BLOCK_CAPACITY);
		on_block_queue_initialised = true;
	}
}

bool aircraft_on_block_push(const on_block_event_t* event) {
	if (event == NULL) {
		return false;
	}
	if (queue_push(&on_block_queue, event, (uint8_t)sizeof(on_block_event_t))
			!= QUEUE_STATUS_OK) {
		LOG_ERROR("on-block queue full: dropping flight %u", (unsigned)event->flight_id);
		return false;
	}
	return true;
}

bool aircraft_on_block_next(on_block_event_t* event) {
	if (event == NULL) {
		return false;
	}
	return queue_pop(&on_block_queue, event, (uint8_t)sizeof(on_block_event_t))
		== QUEUE_STATUS_OK;
}
