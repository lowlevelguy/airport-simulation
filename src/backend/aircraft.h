#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "clock.h"
#include "event_log.h"
#include "flight.h"


/* Configuration ---------------------------------------------------------------------------------*/
// One on-block event per flight of a run (SIMULATION_MAX_FLIGHTS, checked in aircraft.c).
#define AIRCRAFT_ON_BLOCK_CAPACITY	(8u)


/* Types -----------------------------------------------------------------------------------------*/
typedef struct {
	uint8_t flight_id;
	uint8_t lane_group;
	uint8_t passenger_count;
	tick_t tick;
} on_block_event_t;


/* Functions -------------------------------------------------------------------------------------*/
/**
 * @brief Initialises the on-block event queue. Safe to call more than once.
 *
 * @note Must be called before @ref aircraft_on_block_next or the test-only push.
 */
void aircraft_init(void);

/**
 * @brief Pops the oldest on-block event.
 *
 * @param event: receiving event
 *
 * @return @c false when the queue is empty or @p event is NULL
 */
bool aircraft_on_block_next(on_block_event_t* event);

/**
 * @brief Writes one aircraft transition to the CSV event log (no passenger, no queue name).
 *
 * @param type: aircraft event type
 * @param flight: flight the transition belongs to
 *
 * @note A failed write is logged and otherwise ignored (AC-SAD-08 of the aircraft plan): unlike
 * passenger observations, nothing downstream reads aircraft state back.
 */
void aircraft_write_event(event_log_type_e type, const flight_t* flight);

/**
 * @brief Publishes a flight's on-block event (queue push and EVENT_LOG_ON_BLOCK row, same tick).
 *
 * @param flight: flight that has completed taxi-in and parked at its gate group
 */
void aircraft_publish_on_block(const flight_t* flight);

#ifdef BUILD_TESTING
/**
 * @brief Pushes an on-block event; exported for tests only (later steps of this track and
 * arrival-passenger stubs).
 *
 * @param event: event to queue
 *
 * @return @c false when @p event is NULL or the queue is full (the event is dropped and logged)
 */
bool aircraft_on_block_push(const on_block_event_t* event);
#endif /* BUILD_TESTING */
