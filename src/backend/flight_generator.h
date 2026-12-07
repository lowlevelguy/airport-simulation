#pragma once

#include <stdint.h>

#include "clock.h"
#include "flight.h"

#ifdef __cplusplus
extern "C" {
#endif


/* Macros ----------------------------------------------------------------------------------------*/
#define FLIGHT_GENERATOR_DEFAULT_HORIZON_MINUTES		(360u)
#define FLIGHT_GENERATOR_DEFAULT_MIN_REGISTRATIONS		(30u)
#define FLIGHT_GENERATOR_DEFAULT_MAX_REGISTRATIONS		(60u)
#define FLIGHT_GENERATOR_DEFAULT_FLIGHT_COUNT			(8u)
// Departures fall on a 30-minute grid, and a flight may share its slot with the previous one.
#define FLIGHT_GENERATOR_DEFAULT_DEPARTURE_GRANULARITY_MINUTES	(30u)
#define FLIGHT_GENERATOR_DEFAULT_COINCIDENCE_PERCENT	(10u)


/* Types -----------------------------------------------------------------------------------------*/
typedef enum {
	FLIGHT_GENERATOR_STATUS_OK = 0,
	FLIGHT_GENERATOR_STATUS_INVALID,
	FLIGHT_GENERATOR_STATUS_CAPACITY_EXCEEDED,
} FlightGeneratorStatus_e;

typedef struct {
	uint8_t flight_count;
	uint8_t min_registrations;
	uint8_t max_registrations;
	tick_t earliest_departure;
	tick_t horizon_ticks;
	// Departures are placed on earliest_departure + k * departure_granularity.
	tick_t departure_granularity;
	// Chance (0-100) that a flight departs at the previous flight's tick.
	uint8_t coincidence_percent;
} flight_generator_config_t;


/* Functions -------------------------------------------------------------------------------------*/
/**
 * @brief Populates @p config with the default iteration-1 flight schedule settings.
 *
 * @param config: configuration structure to initialise (ignored if @c NULL)
 *
 * @note Sets @c flight_count to 8, registrations range [30, 60], @c earliest_departure to
 * @c STAGE_CHECK_IN_OPENS_T_MINUS_TICKS (T-180 min so check-in fits after tick 0),
 * @c horizon_ticks to 6 simulated hours, a 30-minute departure grid and a 10% chance that a
 * flight shares the previous flight's departure.
 */
void flight_generator_config_default(flight_generator_config_t* config);

/**
 * @brief Generates a sorted schedule of flights with random departure times and registration
 * counts while enforcing at most @ref FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT active flights.
 *
 * @param config: generation parameters
 * @param flights: caller-provided array receiving the generated flights
 * @param capacity: element capacity of @p flights
 *
 * @return @c FLIGHT_GENERATOR_STATUS_OK on success, @c FLIGHT_GENERATOR_STATUS_INVALID on bad
 * arguments or out-of-range configuration (including @c tick_t overflow), or
 * @c FLIGHT_GENERATOR_STATUS_CAPACITY_EXCEEDED if @c config->flight_count flights cannot fit
 * within the horizon without exceeding the active-flight limit
 *
 * @details Each flight is considered active from check-in opening (T-180 min) until gate closing
 * (T-15 min). Departures are drawn uniformly from the valid ticks of the grid
 * @c earliest_departure + k * @c departure_granularity inside
 * [@c earliest_departure, @c earliest_departure + @c horizon_ticks); with
 * @c coincidence_percent chance a flight instead departs at the previous flight's tick, when a
 * fifth concurrent flight still fits. The schedule is sorted ascending and assigned sequential
 * IDs and non-overlapping @c lane_group_idx slots via @ref flight_init.
 * On non-OK return, @p flights must not be used.
 */
FlightGeneratorStatus_e flight_generator_generate(const flight_generator_config_t* config,
		flight_t* flights, uint8_t capacity);

#ifdef __cplusplus
}
#endif
