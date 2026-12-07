#pragma once

#include <stdint.h>

#include "clock.h"


/* Configuration ---------------------------------------------------------------------------------*/
#define ARRIVAL_SIMULATION_MAX_FLIGHTS			(8u)
#define ARRIVAL_MAX_PASSENGERS_PER_FLIGHT		(60u)
#define ARRIVAL_DEFAULT_FLIGHT_COUNT			(8u)
#define ARRIVAL_DEFAULT_MIN_PASSENGERS			(30u)
#define ARRIVAL_DEFAULT_MAX_PASSENGERS			(60u)
#define ARRIVAL_DEFAULT_INTERNATIONAL_PERCENT	(50u)
#define ARRIVAL_DEFAULT_HORIZON_MINUTES			(360u)
#define ARRIVAL_DEFAULT_BAGS_DELAY_MINUTES		(30u)
#define ARRIVAL_DEFAULT_DEPARTURE_GRANULARITY_MINUTES (30u)


/* Types -----------------------------------------------------------------------------------------*/
typedef enum {
	ARRIVAL_FLIGHT_DOMESTIC,
	ARRIVAL_FLIGHT_INTERNATIONAL,
} arrival_flight_category_e;

typedef struct {
	uint8_t id;
	uint8_t passenger_count;
	arrival_flight_category_e category;
	tick_t touchdown_tick;
	tick_t bags_ready_tick;
} arrival_flight_t;

typedef enum {
	ARRIVAL_FLIGHT_GENERATOR_STATUS_OK,
	ARRIVAL_FLIGHT_GENERATOR_STATUS_INVALID,
	ARRIVAL_FLIGHT_GENERATOR_STATUS_SCHEDULE_ERROR,
} arrival_flight_generator_status_e;

typedef struct {
	uint8_t flight_count;
	uint8_t min_passengers;
	uint8_t max_passengers;
	uint8_t international_percent;
	uint32_t seed;
	tick_t earliest_touchdown;
	tick_t horizon_ticks;
	tick_t bags_delay_ticks;
	tick_t touchdown_granularity_ticks;
} arrival_flight_generator_config_t;


/* Functions -------------------------------------------------------------------------------------*/
/**
 * @brief Populates @p config with the synthetic default arrivals schedule.
 */
void arrival_flight_generator_config_default(arrival_flight_generator_config_t* config);

/**
 * @brief Generates a sorted synthetic inbound schedule and assigns flight characteristics.
 *
 * Touchdown times are chosen uniformly from the configured grid with replacement. Equal
 * touchdown times are permitted and sorted by flight ID.
 */
arrival_flight_generator_status_e arrival_flight_generator_generate(
		const arrival_flight_generator_config_t* config, arrival_flight_t* flights,
		uint8_t capacity);
