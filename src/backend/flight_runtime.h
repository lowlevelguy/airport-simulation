#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "boarding_timeline.h"
#include "passenger_generator.h"


/* Types -----------------------------------------------------------------------------------------*/
typedef enum {
	FLIGHT_RUNTIME_STATUS_OK,
	FLIGHT_RUNTIME_STATUS_INVALID,
	FLIGHT_RUNTIME_STATUS_SLOT_UNAVAILABLE,
	FLIGHT_RUNTIME_STATUS_PASSENGER_GENERATOR_ERROR,
	FLIGHT_RUNTIME_STATUS_BOARDING_TIMELINE_ERROR,
	FLIGHT_RUNTIME_STATUS_PASSENGER_THREAD_ERROR,
	FLIGHT_RUNTIME_STATUS_BOARDING_THREAD_ERROR,
	FLIGHT_RUNTIME_STATUS_START_ROLLBACK_ERROR,
	FLIGHT_RUNTIME_STATUS_PASSENGER_RUN_ERROR,
	FLIGHT_RUNTIME_STATUS_BOARDING_RUN_ERROR,
	FLIGHT_RUNTIME_STATUS_CLOCK_ERROR,
	FLIGHT_RUNTIME_STATUS_ACCOUNTING_ERROR,
} flight_runtime_status_e;

typedef struct {
	flight_t flight;
	passenger_t passengers[GATE_WAITING_AREA_CAPACITY];
	passenger_generator_t passenger_generator;
	boarding_timeline_t boarding_timeline;
	bool initialized;
	bool start_attempted;
	bool started;
	bool finished;
} flight_runtime_t;


/* Functions -------------------------------------------------------------------------------------*/
/**
 * @brief Reserves a flight slot and prepares its passenger and boarding schedules.
 *
 * The runtime contains the passenger storage, should have static storage duration in production,
 * and must be zero-initialized before its first use. The check-in generator is initialized before
 * the boarding timeline so both consume the flight's random stream in a stable order.
 *
 * @return FLIGHT_RUNTIME_STATUS_OK on success, otherwise a specific initialization error
 */
flight_runtime_status_e flight_runtime_init(flight_runtime_t* runtime, uint8_t flight_id,
		uint8_t registrations_count, tick_t departure_time, uint32_t random_seed,
		uint8_t gate_slot);

/**
 * @brief Starts the boarding timeline, then the passenger generator.
 *
 * The clock and stage servers must already be running.
 *
 * If passenger-generator startup fails, closes and joins the timeline before returning.
 */
flight_runtime_status_e flight_runtime_start(flight_runtime_t* runtime);

/**
 * @brief Joins passenger generation, closes boarding at T-15, and waits for flight accounting.
 *
 * Requires the global clock and stage servers to remain active until it returns.
 */
flight_runtime_status_e flight_runtime_finish(flight_runtime_t* runtime);

/**
 * @brief Releases the flight slot and gate waiting area after all workers have joined.
 */
flight_runtime_status_e flight_runtime_deinit(flight_runtime_t* runtime);
