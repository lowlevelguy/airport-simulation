#pragma once

#include <stdint.h>
#include <stdatomic.h>

#include "arrival_flight.h"


/* Configuration ---------------------------------------------------------------------------------*/
#define ARRIVAL_DEFAULT_DISEMBARK_START_DELAY_MINUTES	(5u)
#define ARRIVAL_DEFAULT_DISEMBARK_WINDOW_MINUTES		(10u)


/* Types -----------------------------------------------------------------------------------------*/
typedef enum {
	ARRIVAL_PASSENGER_CREATED,
	ARRIVAL_PASSENGER_RELEASED,
	ARRIVAL_PASSENGER_QUEUED,
	ARRIVAL_PASSENGER_SERVING,
	ARRIVAL_PASSENGER_PASSPORT_DONE,
	ARRIVAL_PASSENGER_EXITED,
	ARRIVAL_PASSENGER_UNFINISHED,
} arrival_passenger_state_e;

typedef struct arrival_passenger {
	uint16_t id;
	arrival_flight_t* flight;
	_Atomic arrival_passenger_state_e state;
	bool created_event_logged;
	bool unfinished_event_logged;
	tick_t release_tick;
	tick_t passport_entry_tick;
	tick_t passport_service_start_tick;
	tick_t passport_exit_tick;
	tick_t terminal_exit_tick;
	uint8_t passport_lane;
} arrival_passenger_t;

typedef enum {
	ARRIVAL_PASSENGER_GENERATOR_STATUS_OK,
	ARRIVAL_PASSENGER_GENERATOR_STATUS_INVALID,
} arrival_passenger_generator_status_e;

typedef struct {
	arrival_flight_t* flight;
	arrival_passenger_t* passengers;
	tick_t release_start_delay_ticks;
	tick_t release_window_ticks;
	uint32_t seed;
} arrival_passenger_generator_config_t;


/* Functions -------------------------------------------------------------------------------------*/
/**
 * @brief Populates the default synthetic passenger-release settings.
 */
void arrival_passenger_generator_config_default(arrival_passenger_generator_config_t* config,
		uint32_t seed);

/**
 * @brief Creates a flight's passengers and deterministic, sorted disembarkation release ticks.
 */
arrival_passenger_generator_status_e arrival_passenger_generator_init(
		const arrival_passenger_generator_config_t* config);
