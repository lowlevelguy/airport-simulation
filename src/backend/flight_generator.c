#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "clock.h"
#include "log.h"
#include "random.h"
#include "stages/check_in.h"
#include "stages/gate.h"
#include "stages/runway.h"

#include "flight_generator.h"


/* Macros ----------------------------------------------------------------------------------------*/
#ifndef BUILD_TESTING
#define STATIC					static
#else /* defined(BUILD_TESTING) */
#define STATIC
#endif /* BUILD_TESTING */

// Bounded resampling when drawing a landing tick: at the default horizon and separation a
// rejection is rare, and the bound turns a (near-)saturated horizon into CAPACITY_EXCEEDED.
#define FLIGHT_GENERATOR_ARRIVAL_MAX_ATTEMPTS	(100u)

_Static_assert(FLIGHT_GENERATOR_DEFAULT_MIN_REGISTRATIONS
	<= FLIGHT_GENERATOR_DEFAULT_MAX_REGISTRATIONS,
	"default min registrations exceeds max");
_Static_assert(FLIGHT_GENERATOR_DEFAULT_MAX_REGISTRATIONS <= FLIGHT_MAX_REGISTRATIONS,
	"default max registrations exceeds flight maximum");


/* Private functions -----------------------------------------------------------------------------*/
/**
 * @brief Validates generation configuration and destination capacity.
 *
 * @param config: candidate generation parameters
 * @param capacity: caller-provided flight array capacity
 *
 * @return @c true if all fields and tick bounds are valid, @c false otherwise
 */
STATIC bool flight_generator_is_valid_config(const flight_generator_config_t* config,
		uint8_t capacity) {
	if (config == NULL) {
		return false;
	}

	if ((config->flight_count == 0u) || (config->flight_count > capacity)) {
		return false;
	}

	if ((config->min_registrations > config->max_registrations)
			|| (config->max_registrations > FLIGHT_MAX_REGISTRATIONS)) {
		return false;
	}

	if ((config->earliest_departure < STAGE_CHECK_IN_OPENS_T_MINUS_TICKS)
			|| (config->horizon_ticks == 0u) || (config->departure_granularity == 0u)
			|| (config->coincidence_percent > 100u)) {
		return false;
	}

	const uint32_t last_departure = (uint32_t)config->earliest_departure
		+ (uint32_t)config->horizon_ticks - 1u;
	if (last_departure > (uint32_t)UINT16_MAX) {
		return false;
	}

	return true;
}

/**
 * @brief Inserts @p departure into @p flights[0..count] keeping departure times sorted ascending.
 *
 * @param flights: flight array whose first @p count entries hold sorted departure times
 * @param count: current number of scheduled departure times
 * @param departure: new departure tick to insert
 */
STATIC void flight_generator_insert_departure(flight_t* flights, uint8_t count,
		tick_t departure) {
	uint8_t idx = count;

	while ((idx > 0u) && (flights[idx - 1u].departure_time > departure)) {
		flights[idx].departure_time = flights[idx - 1u].departure_time;
		idx--;
	}
	flights[idx].departure_time = departure;
}

/**
 * @brief Counts the departure grid points in [@p start, @p end).
 *
 * @param start: inclusive lower bound
 * @param end: exclusive upper bound
 * @param origin: first grid point
 * @param step: grid spacing in ticks
 * @param first: destination for the first grid point in range, or @c NULL
 *
 * @return the number of points of @c origin + k * step inside [@p start, @p end)
 */
STATIC uint32_t flight_generator_grid_points(uint32_t start, uint32_t end, uint32_t origin,
		uint32_t step, uint32_t* first) {
	if ((end <= start) || (end <= origin)) {
		return 0u;
	}

	const uint32_t offset = start - origin;
	const uint32_t k = (offset + step - 1u) / step;
	const uint32_t point = origin + (k * step);

	if (first != NULL) {
		*first = point;
	}
	return (end > point) ? ((end - point + step - 1u) / step) : 0u;
}

/**
 * @brief Sweeps sorted departures to count valid ticks or pick the @p target_idx-th valid tick.
 *
 * @param flights: sorted prefix of @p count departure times
 * @param count: number of already-scheduled flights
 * @param earliest: inclusive lower bound of the departure horizon
 * @param latest_end: exclusive upper bound of the departure horizon
 * @param active_width: flight active interval duration in ticks (T-180 to T-15)
 * @param granularity: spacing of the allowed departure grid, anchored at @p earliest
 * @param pick: @c false to count valid ticks, @c true to resolve @p target_idx into @p out_tick
 * @param target_idx: zero-based index into valid ticks when @p pick is @c true
 * @param out_tick: destination for the selected tick when @p pick is @c true
 *
 * @return total number of valid ticks when @p pick is @c false, or @c 1 when @p pick succeeds
 *
 * @details Four existing flights @c j..j+3 whose departures span less than @p active_width occupy
 * all concurrent slots over [T_{j+3} - active_width + 1, T_j + active_width), where a new flight
 * would cause a fifth concurrent active flight. Because @p flights is sorted, these forbidden
 * intervals appear in non-decreasing start order and are merged in a single linear pass.
 */
STATIC uint32_t flight_generator_scan_free_ticks(const flight_t* flights, uint8_t count,
		uint32_t earliest, uint32_t latest_end, uint32_t active_width, uint32_t granularity,
		bool pick, uint32_t target_idx, tick_t* out_tick) {
	uint32_t cursor = earliest;
	uint32_t total_free = 0u;
	uint32_t remaining = target_idx;

	for (uint8_t j = 0u; (j + FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT - 1u) < count; j++) {
		const uint8_t end_idx = (uint8_t)(j + FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT - 1u);
		const tick_t left_dep = flights[j].departure_time;
		const tick_t right_dep = flights[end_idx].departure_time;

		if ((uint32_t)(right_dep - left_dep) >= active_width) {
			continue;
		}

		const int32_t raw_start = (int32_t)right_dep - (int32_t)active_width + 1;
		const int32_t raw_end = (int32_t)left_dep + (int32_t)active_width;
		const uint32_t f_start = (raw_start > (int32_t)earliest)
			? (uint32_t)raw_start : earliest;
		const uint32_t f_end = (raw_end < (int32_t)latest_end)
			? (uint32_t)raw_end : latest_end;

		if (f_end <= cursor) {
			continue;
		}

		if (f_start > cursor) {
			uint32_t first = 0u;
			const uint32_t points = flight_generator_grid_points(cursor, f_start, earliest,
				granularity, &first);

			if (pick == true) {
				if (remaining < points) {
					*out_tick = (tick_t)(first + (remaining * granularity));
					return 1u;
				}
				remaining -= points;
			}
			total_free += points;
		}

		if (f_end > cursor) {
			cursor = f_end;
		}
	}

	if (cursor < latest_end) {
		uint32_t first = 0u;
		const uint32_t points = flight_generator_grid_points(cursor, latest_end, earliest,
			granularity, &first);

		if (pick == true) {
			if (remaining < points) {
				*out_tick = (tick_t)(first + (remaining * granularity));
				return 1u;
			}
		}
		total_free += points;
	}

	return total_free;
}

/**
 * @brief Draws one valid departure time uniformly from the remaining open slots in the horizon.
 *
 * @param flights: sorted prefix of @p count departure times
 * @param count: number of already-scheduled flights
 * @param earliest: inclusive lower bound of the departure horizon
 * @param latest_end: exclusive upper bound of the departure horizon
 * @param active_width: flight active interval duration in ticks
 * @param granularity: spacing of the allowed departure grid, anchored at @p earliest
 * @param out_tick: destination for the drawn departure tick
 *
 * @return @c true if a valid tick exists and was drawn, @c false if all horizon ticks are saturated
 */
STATIC bool flight_generator_draw_departure(const flight_t* flights, uint8_t count,
		uint32_t earliest, uint32_t latest_end, uint32_t active_width, uint32_t granularity,
		tick_t* out_tick) {
	const uint32_t free_count = flight_generator_scan_free_ticks(flights, count,
		earliest, latest_end, active_width, granularity, false, 0u, NULL);

	if (free_count == 0u) {
		return false;
	}

	const uint32_t pick = random_uniform_uint(free_count);
	const uint32_t found = flight_generator_scan_free_ticks(flights, count,
		earliest, latest_end, active_width, granularity, true, pick, out_tick);
	assert(found == 1u);
	(void)found;

	return true;
}

/**
 * @brief Selects a free check-in/gate lane group for a flight opening at @p active_start.
 *
 * @param slot_free_at: tick at which each group index becomes idle
 * @param flight_idx: sequential flight index used to rotate starting preference across groups
 * @param active_start: check-in opening tick of the flight being placed
 *
 * @return assigned lane group index in [0, @ref FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT)
 */
STATIC uint8_t flight_generator_assign_group(const tick_t* slot_free_at, uint8_t flight_idx,
		uint32_t active_start) {
	for (uint8_t offset = 0u; offset < FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT; offset++) {
		const uint8_t group = (uint8_t)((flight_idx + offset)
			% FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT);
		if ((uint32_t)slot_free_at[group] <= active_start) {
			return group;
		}
	}

	assert(false);
	return 0u;
}

/**
 * @brief Validates an arrival generation configuration and destination capacity.
 *
 * @param config: candidate generation parameters
 * @param capacity: caller-provided flight array capacity
 *
 * @return @c true if all fields are in range, @c false otherwise
 */
STATIC bool flight_generator_is_valid_arrival_config(const arrival_generator_config_t* config,
		uint8_t capacity) {
	if (config == NULL) {
		return false;
	}

	if ((config->arrival_count == 0u) || (config->arrival_count > capacity)) {
		return false;
	}

	if ((config->min_registrations > config->max_registrations)
			|| (config->max_registrations > FLIGHT_MAX_REGISTRATIONS)) {
		return false;
	}

	if ((config->horizon_ticks == 0u) || (config->min_separation == 0u)) {
		return false;
	}

	if (((uint32_t)FLIGHT_GENERATOR_ARRIVAL_ID_OFFSET + (uint32_t)config->arrival_count - 1u)
			> (uint32_t)UINT8_MAX) {
		return false;
	}

	return true;
}

/**
 * @brief Draws one landing tick at least @p separation from every tick already placed.
 *
 * @param flights: sorted prefix of @p count landing ticks in @c departure_time
 * @param count: number of already-scheduled arrivals
 * @param horizon: exclusive upper bound of the draw range [0, horizon)
 * @param separation: minimum distance from every placed tick
 * @param out_tick: destination for the drawn tick
 *
 * @return @c true if a tick was drawn within the attempt bound, @c false otherwise
 */
STATIC bool flight_generator_draw_arrival(const flight_t* flights, uint8_t count,
		uint32_t horizon, uint32_t separation, tick_t* out_tick) {
	for (uint32_t attempt = 0u; attempt < FLIGHT_GENERATOR_ARRIVAL_MAX_ATTEMPTS; attempt++) {
		const tick_t candidate = (tick_t)random_uniform_uint(horizon);
		bool clear = true;

		for (uint8_t j = 0u; j < count; j++) {
			int32_t distance = (int32_t)candidate - (int32_t)flights[j].departure_time;
			if (distance < 0) {
				distance = -distance;
			}
			if ((uint32_t)distance < separation) {
				clear = false;
				break;
			}
		}
		if (clear == true) {
			*out_tick = candidate;
			return true;
		}
	}

	return false;
}


/* Public functions ------------------------------------------------------------------------------*/
void flight_generator_config_default(flight_generator_config_t* config) {
	if (config == NULL) {
		return;
	}

	config->flight_count = FLIGHT_GENERATOR_DEFAULT_FLIGHT_COUNT;
	config->min_registrations = FLIGHT_GENERATOR_DEFAULT_MIN_REGISTRATIONS;
	config->max_registrations = FLIGHT_GENERATOR_DEFAULT_MAX_REGISTRATIONS;
	config->earliest_departure = STAGE_CHECK_IN_OPENS_T_MINUS_TICKS;
	config->horizon_ticks = STAGE_MINUTES_TO_TICKS(FLIGHT_GENERATOR_DEFAULT_HORIZON_MINUTES);
	config->departure_granularity = STAGE_MINUTES_TO_TICKS(
		FLIGHT_GENERATOR_DEFAULT_DEPARTURE_GRANULARITY_MINUTES);
	config->coincidence_percent = FLIGHT_GENERATOR_DEFAULT_COINCIDENCE_PERCENT;
}

void flight_generator_arrival_config_default(arrival_generator_config_t* config) {
	if (config == NULL) {
		return;
	}

	config->arrival_count = FLIGHT_GENERATOR_DEFAULT_ARRIVAL_COUNT;
	config->min_registrations = FLIGHT_GENERATOR_DEFAULT_MIN_REGISTRATIONS;
	config->max_registrations = FLIGHT_GENERATOR_DEFAULT_MAX_REGISTRATIONS;
	config->horizon_ticks = STAGE_MINUTES_TO_TICKS(
		FLIGHT_GENERATOR_DEFAULT_ARRIVAL_HORIZON_MINUTES);
	config->min_separation = STAGE_RUNWAY_LANDING_SEPARATION_TICKS;
}

FlightGeneratorStatus_e flight_generator_generate(const flight_generator_config_t* config,
		flight_t* flights, uint8_t capacity) {
	if ((flights == NULL) || (flight_generator_is_valid_config(config, capacity) == false)) {
		return FLIGHT_GENERATOR_STATUS_INVALID;
	}

	assert(STAGE_CHECK_IN_OPENS_T_MINUS_TICKS > STAGE_GATE_CLOSES_T_MINUS_TICKS);
	const uint32_t active_width = (uint32_t)STAGE_CHECK_IN_OPENS_T_MINUS_TICKS
		- (uint32_t)STAGE_GATE_CLOSES_T_MINUS_TICKS;
	const uint32_t earliest = (uint32_t)config->earliest_departure;
	const uint32_t latest_end = earliest + (uint32_t)config->horizon_ticks;

	memset(flights, 0, sizeof(flight_t) * (size_t)config->flight_count);

	// The last drawn departure, so the next flight can share its slot.
	tick_t previous_departure = 0u;
	bool have_previous = false;

	for (uint8_t i = 0u; i < config->flight_count; i++) {
		tick_t departure = 0u;
		bool placed = false;

		// Coincide with the previous flight when a fifth concurrent flight still fits.
		if ((have_previous == true) && (config->coincidence_percent > 0u)
				&& (random_uniform_uint(100u) < config->coincidence_percent)
				&& (flight_generator_scan_free_ticks(flights, i, previous_departure,
						(uint32_t)previous_departure + 1u, active_width, 1u,
						false, 0u, NULL) == 1u)) {
			departure = previous_departure;
			placed = true;
		}

		if ((placed == false) && (flight_generator_draw_departure(flights, i, earliest,
				latest_end, active_width, config->departure_granularity,
				&departure) == false)) {
			LOG_ERROR("cannot schedule %u flights within horizon [%u, %u) at most %u active",
				(unsigned)config->flight_count, (unsigned)earliest,
				(unsigned)latest_end, (unsigned)FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT);
			memset(flights, 0, sizeof(flight_t) * (size_t)config->flight_count);
			return FLIGHT_GENERATOR_STATUS_CAPACITY_EXCEEDED;
		}
		flight_generator_insert_departure(flights, i, departure);
		previous_departure = departure;
		have_previous = true;
	}

	tick_t slot_free_at[FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT] = {0};
	const uint32_t reg_span = (uint32_t)config->max_registrations
		- (uint32_t)config->min_registrations + 1u;

	for (uint8_t i = 0u; i < config->flight_count; i++) {
		const tick_t departure = flights[i].departure_time;
		const uint32_t active_start = (uint32_t)departure
			- (uint32_t)STAGE_CHECK_IN_OPENS_T_MINUS_TICKS;
		const uint32_t active_end = (uint32_t)departure
			- (uint32_t)STAGE_GATE_CLOSES_T_MINUS_TICKS;
		const uint8_t group = flight_generator_assign_group(slot_free_at, i, active_start);
		const uint8_t registrations = (uint8_t)(config->min_registrations
			+ random_uniform_uint(reg_span));

		slot_free_at[group] = (tick_t)active_end;
		flight_init(&flights[i], i, group, registrations, departure);
		LOG_DEBUG("flight %u scheduled: departure=%u registrations=%u group=%u",
			(unsigned)i, (unsigned)departure, (unsigned)registrations, (unsigned)group);
	}

	LOG_INFO("generated %u flights over horizon [%u, %u)",
		(unsigned)config->flight_count, (unsigned)earliest, (unsigned)latest_end);
	return FLIGHT_GENERATOR_STATUS_OK;
}

FlightGeneratorStatus_e flight_generator_generate_arrivals(
		const arrival_generator_config_t* config, flight_t* flights, uint8_t capacity) {
	if ((flights == NULL) || (flight_generator_is_valid_arrival_config(config, capacity)
			== false)) {
		return FLIGHT_GENERATOR_STATUS_INVALID;
	}

	const uint32_t horizon = (uint32_t)config->horizon_ticks;
	const uint32_t separation = (uint32_t)config->min_separation;

	memset(flights, 0, sizeof(flight_t) * (size_t)config->arrival_count);

	// Even packed back-to-back at the minimum separation the flights must fit the horizon.
	const uint32_t packed_span = (uint32_t)(config->arrival_count - 1u) * separation;
	if (packed_span >= horizon) {
		LOG_ERROR("cannot schedule %u arrivals within horizon [0, %u) at least %u ticks apart",
			(unsigned)config->arrival_count, (unsigned)horizon, (unsigned)separation);
		return FLIGHT_GENERATOR_STATUS_CAPACITY_EXCEEDED;
	}

	for (uint8_t i = 0u; i < config->arrival_count; i++) {
		tick_t landing = 0u;

		if (flight_generator_draw_arrival(flights, i, horizon, separation, &landing)
				== false) {
			LOG_ERROR("cannot schedule %u arrivals within horizon [0, %u) at least %u ticks"
				" apart", (unsigned)config->arrival_count, (unsigned)horizon,
				(unsigned)separation);
			memset(flights, 0, sizeof(flight_t) * (size_t)config->arrival_count);
			return FLIGHT_GENERATOR_STATUS_CAPACITY_EXCEEDED;
		}
		flight_generator_insert_departure(flights, i, landing);
	}

	const uint32_t reg_span = (uint32_t)config->max_registrations
		- (uint32_t)config->min_registrations + 1u;

	for (uint8_t i = 0u; i < config->arrival_count; i++) {
		const tick_t landing = flights[i].departure_time;
		const uint8_t group = (uint8_t)(i % FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT);
		const uint8_t registrations = (uint8_t)(config->min_registrations
			+ random_uniform_uint(reg_span));
		const uint8_t id = (uint8_t)(FLIGHT_GENERATOR_ARRIVAL_ID_OFFSET + i);

		flight_init(&flights[i], id, group, registrations, landing);
		LOG_DEBUG("arrival flight %u scheduled: landing=%u registrations=%u group=%u",
			(unsigned)id, (unsigned)landing, (unsigned)registrations, (unsigned)group);
	}

	LOG_INFO("generated %u arrivals over horizon [0, %u) at least %u ticks apart",
		(unsigned)config->arrival_count, (unsigned)horizon, (unsigned)separation);
	return FLIGHT_GENERATOR_STATUS_OK;
}
