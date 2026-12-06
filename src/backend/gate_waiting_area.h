#pragma once

#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>

#include "random.h"


/* Configuration ---------------------------------------------------------------------------------*/
#define GATE_WAITING_AREA_CAPACITY	(60u)


/* Types -----------------------------------------------------------------------------------------*/
struct passenger;

typedef struct {
	const struct passenger *passengers[GATE_WAITING_AREA_CAPACITY];
	uint8_t passenger_count;
	bool closed;
	pthread_mutex_t mutex;
	pthread_cond_t passenger_available;
} gate_waiting_area_t;

typedef enum {
	GATE_WAITING_AREA_STATUS_OK,
	GATE_WAITING_AREA_STATUS_FULL,
	GATE_WAITING_AREA_STATUS_CLOSED,
} gate_waiting_area_status_e;


/* Functions -------------------------------------------------------------------------------------*/
/**
 * @brief Initialises an empty gate waiting area.
 *
 * @param area: gate waiting area to initialise
 *
 * @warning Aborts on @p area==NULL.
 */
void gate_waiting_area_init(gate_waiting_area_t* area);

/**
 * @brief Adds a passenger to the gate waiting area.
 *
 * @param area: gate waiting area to add the passenger to
 * @param passenger: passenger to add
 *
 * @return GATE_WAITING_AREA_STATUS_OK on success, GATE_WAITING_AREA_STATUS_FULL if full
 *         or GATE_WAITING_AREA_STATUS_CLOSED if the area has been closed
 *
 * @warning Aborts on @p area==NULL or @p passenger==NULL.
 */
gate_waiting_area_status_e gate_waiting_area_add(gate_waiting_area_t* area,
		const struct passenger* passenger);

/**
 * @brief Waits for and removes one uniformly random passenger.
 *
 * If the area is closed but still contains passengers, removes one and sets @p area_closed to
 * true so the caller can account for it as missed rather than enqueueing it for boarding.
 * Returns GATE_WAITING_AREA_STATUS_CLOSED with a NULL passenger when closed and empty.
 *
 * @param area waiting area to take from
 * @param random_generator flight-owned random generator
 * @param passenger receives the selected passenger, or NULL when closed and empty
 * @param area_closed receives whether the area was closed when the passenger was removed
 *
 * @return GATE_WAITING_AREA_STATUS_OK when a passenger was removed,
 *         GATE_WAITING_AREA_STATUS_CLOSED when closed and empty
 * @warning Aborts on NULL arguments or a condition-variable wait failure.
 */
gate_waiting_area_status_e gate_waiting_area_take_random(gate_waiting_area_t* area,
		random_generator_t* random_generator, const struct passenger** passenger,
		bool* area_closed);

/**
 * @brief Closes the area, rejects future additions, and wakes all waiting consumers.
 */
void gate_waiting_area_close(gate_waiting_area_t* area);

/**
 * @brief Deinitialises a gate waiting area.
 *
 * @param area: gate waiting area to deinitialise
 *
 * @warning The area must not be in use by another thread.
 */
void gate_waiting_area_deinit(gate_waiting_area_t* area);
