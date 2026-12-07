#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "clock.h"


/* Configuration ---------------------------------------------------------------------------------*/
// One on-block event per flight of a run (SIMULATION_MAX_FLIGHTS, checked in aircraft.c).
#define AIRCRAFT_ON_BLOCK_CAPACITY	(8u)


/* Types -----------------------------------------------------------------------------------------*/
typedef struct {
	uint8_t flight_id;
	uint8_t lane_group;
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
