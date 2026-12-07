#include <assert.h>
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


/* Private functions -----------------------------------------------------------------------------*/
/**
 * @brief Writes one aircraft event row stamped at @p tick.
 */
static void aircraft_write_event_at(event_log_type_e type, const flight_t* flight, tick_t tick) {
	event_log_record_t record = {0};

	record.tick = tick;
	record.type = type;
	record.flight_id = flight->id;
	record.stage = GUI_STAGE_NONE;
	record.has_passenger = false;

	if (event_log_write(&record) != EVENT_LOG_STATUS_OK) {
		LOG_ERROR("aircraft event %d for flight %u not recorded",
			(int)type, (unsigned)flight->id);
	}
}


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

void aircraft_write_event(event_log_type_e type, const flight_t* flight) {
	assert(flight != NULL);

	aircraft_write_event_at(type, flight, clock_get_tick_count());
}

void aircraft_publish_on_block(const flight_t* flight) {
	assert(flight != NULL);

	const on_block_event_t event = {
		.flight_id = flight->id,
		.lane_group = flight->lane_group_idx,
		.passenger_count = flight->registrations_count,
		.tick = clock_get_tick_count(),
	};

	(void)aircraft_on_block_push(&event);
	aircraft_write_event_at(EVENT_LOG_ON_BLOCK, flight, event.tick);
}
