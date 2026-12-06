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
} flight_generator_config_t;


/* Functions -------------------------------------------------------------------------------------*/
/**
 * @brief Populates @p config with the default iteration-1 flight schedule settings.
 *
 * @param config: configuration structure to initialise (ignored if @c NULL)
 *
 * @note Sets @c flight_count to 8, registrations range [30, 60], @c earliest_departure to
 * @c STAGE_CHECK_IN_OPENS_T_MINUS_TICKS (T-180 min so check-in fits after tick 0), and
 * @c horizon_ticks to 6 simulated hours.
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
 * (T-15 min). Departures are drawn uniformly from valid ticks in
 * [@c earliest_departure, @c earliest_departure + @c horizon_ticks), sorted ascending, and
 * assigned sequential IDs and non-overlapping @c lane_group_idx slots via @ref flight_init.
 * On non-OK return, @p flights must not be used.
 */
FlightGeneratorStatus_e flight_generator_generate(const flight_generator_config_t* config,
		flight_t* flights, uint8_t capacity);

#ifdef __cplusplus
}
#endif
