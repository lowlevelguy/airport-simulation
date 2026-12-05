#pragma once

#include <pthread.h>
#include <stdint.h>


/* Configuration ---------------------------------------------------------------------------------*/
#define GATE_WAITING_AREA_CAPACITY	(60u)


/* Types -----------------------------------------------------------------------------------------*/
struct passenger;

typedef struct {
	const struct passenger *passengers[GATE_WAITING_AREA_CAPACITY];
	uint8_t passenger_count;
	pthread_mutex_t mutex;
} gate_waiting_area_t;

typedef enum {
	GATE_WAITING_AREA_STATUS_OK,
	GATE_WAITING_AREA_STATUS_FULL,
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
 *
 * @warning Aborts on @p area==NULL or @p passenger==NULL.
 */
gate_waiting_area_status_e gate_waiting_area_add(gate_waiting_area_t* area,
		const struct passenger* passenger);

/**
 * @brief Deinitialises a gate waiting area.
 *
 * @param area: gate waiting area to deinitialise
 *
 * @warning The area must not be in use by another thread.
 */
void gate_waiting_area_deinit(gate_waiting_area_t* area);
