#pragma once

#include <stdbool.h>
#include <stdatomic.h>
#include <stdint.h>

#include "clock.h"
#include "gate_waiting_area.h"
#include "random.h"


/* Types -----------------------------------------------------------------------------------------*/
#define FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT		(4u)
#define FLIGHT_GATE_SLOT_UNASSIGNED					UINT8_MAX

typedef struct flight {
	uint8_t id;
	uint8_t registrations_count;
	tick_t departure_time;
	uint8_t gate_slot;
	_Atomic uint8_t checked_in_count;
	_Atomic uint8_t missed_at_check_in_count;
	_Atomic uint8_t boarded_count;
	_Atomic uint8_t missed_at_gate_count;
	random_generator_t random_generator;
	gate_waiting_area_t gate_waiting_area;
} flight_t;


/* Functions -------------------------------------------------------------------------------------*/
/**
 * @brief Initialises a flight and its empty gate waiting area.
 *
 * @param flight: flight to initialise
 * @param id: flight identifier
 * @param registrations_count: number of registered passengers
 * @param departure_time: scheduled departure time
 * @param random_seed: seed for this flight's independent random generator
 *
 * @warning Aborts if @p flight is NULL or @p registrations_count exceeds the gate area capacity.
 */
void flight_init(flight_t* flight, uint8_t id, uint8_t registrations_count,
		tick_t departure_time, uint32_t random_seed);

/**
 * @brief Reserves an available gate slot for an unassigned flight.
 *
 * @return true if the slot was reserved, false if it is out of range or already assigned
 */
bool flight_assign_gate_slot(flight_t* flight, uint8_t gate_slot);

/**
 * @brief Releases a flight's gate slot after all flight work has drained.
 *
 * @warning The caller must ensure that no thread or queued passenger still uses the slot.
 */
void flight_release_gate_slot(flight_t* flight);

/**
 * @brief Records a passenger who completed check-in by the deadline.
 */
void flight_record_checked_in(flight_t* flight);

/**
 * @brief Records a passenger who missed the check-in deadline.
 */
void flight_record_missed_at_check_in(flight_t* flight);

/**
 * @brief Records a passenger who completed boarding service.
 */
void flight_record_boarded(flight_t* flight);

/**
 * @brief Records a passenger who missed the gate deadline.
 */
void flight_record_missed_at_gate(flight_t* flight);

/**
 * @brief Deinitialises a flight's gate waiting area.
 *
 * Deinitialisation also releases an assigned gate slot.
 *
 * @param flight: flight whose gate waiting area should be deinitialised
 *
 * @warning The gate waiting area must not be in use by another thread.
 */
void flight_deinit(flight_t* flight);
