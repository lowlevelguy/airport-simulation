#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#include "arrival_flight.h"
#include "arrival_random.h"
#include "random.h"


/* Private functions -----------------------------------------------------------------------------*/
static bool arrival_flight_config_valid(const arrival_flight_generator_config_t* config,
		uint8_t capacity) {
	if ((config == NULL) || (config->flight_count == 0u)
			|| (config->flight_count > ARRIVAL_SIMULATION_MAX_FLIGHTS)
			|| (config->flight_count > capacity) || (config->min_passengers == 0u)
			|| (config->min_passengers > config->max_passengers)
			|| (config->max_passengers > ARRIVAL_MAX_PASSENGERS_PER_FLIGHT)
			|| (config->international_percent > 100u) || (config->horizon_ticks == 0u)
			|| (config->touchdown_granularity_ticks == 0u)) {
		return false;
	}

	const uint64_t horizon_end = (uint64_t)config->earliest_touchdown
		+ (uint64_t)config->horizon_ticks;
	const uint64_t latest_bags_ready = horizon_end - 1u + (uint64_t)config->bags_delay_ticks;
	return (horizon_end <= UINT32_MAX) && (latest_bags_ready <= UINT32_MAX);
}

static uint32_t arrival_flight_random(uint32_t seed, arrival_random_domain_e domain,
		uint32_t item, uint32_t bound) {
	random_stream_t stream;
	random_stream_init(&stream, arrival_random_seed(seed,
		domain, item, 0u));
	return random_stream_uniform_uint(&stream, bound);
}

static void arrival_flight_sort(arrival_flight_t* flights, uint8_t count) {
	for (uint8_t i = 1u; i < count; i++) {
		const arrival_flight_t value = flights[i];
		uint8_t j = i;
		while ((j > 0u) && ((flights[j - 1u].touchdown_tick > value.touchdown_tick)
				|| ((flights[j - 1u].touchdown_tick == value.touchdown_tick)
					&& (flights[j - 1u].id > value.id)))) {
			flights[j] = flights[j - 1u];
			j--;
		}
		flights[j] = value;
	}
}


/* Public functions ------------------------------------------------------------------------------*/
void arrival_flight_generator_config_default(arrival_flight_generator_config_t* config) {
	if (config == NULL) {
		return;
	}

	config->flight_count = ARRIVAL_DEFAULT_FLIGHT_COUNT;
	config->min_passengers = ARRIVAL_DEFAULT_MIN_PASSENGERS;
	config->max_passengers = ARRIVAL_DEFAULT_MAX_PASSENGERS;
	config->international_percent = ARRIVAL_DEFAULT_INTERNATIONAL_PERCENT;
	config->seed = 1u;
	config->earliest_touchdown = 0u;
	config->horizon_ticks = SIMULATION_MS_TO_TICKS(
		ARRIVAL_DEFAULT_HORIZON_MINUTES * 60u * 1000u);
	config->bags_delay_ticks = SIMULATION_MS_TO_TICKS(
		ARRIVAL_DEFAULT_BAGS_DELAY_MINUTES * 60u * 1000u);
	config->touchdown_granularity_ticks = SIMULATION_MS_TO_TICKS(
		ARRIVAL_DEFAULT_DEPARTURE_GRANULARITY_MINUTES * 60u * 1000u);
}

arrival_flight_generator_status_e arrival_flight_generator_generate(
		const arrival_flight_generator_config_t* config, arrival_flight_t* flights,
		uint8_t capacity) {
	if ((flights == NULL) || (arrival_flight_config_valid(config, capacity) == false)) {
		return ARRIVAL_FLIGHT_GENERATOR_STATUS_INVALID;
	}

	memset(flights, 0, sizeof(arrival_flight_t) * (size_t)config->flight_count);
	const uint64_t grid_count_wide = ((uint64_t)config->horizon_ticks
		+ (uint64_t)config->touchdown_granularity_ticks - 1u)
		/ (uint64_t)config->touchdown_granularity_ticks;
	if (grid_count_wide > UINT32_MAX) return ARRIVAL_FLIGHT_GENERATOR_STATUS_INVALID;
	const uint32_t grid_count = (uint32_t)grid_count_wide;
	const uint32_t passenger_span = (uint32_t)config->max_passengers
		- (uint32_t)config->min_passengers + 1u;

	for (uint8_t i = 0u; i < config->flight_count; i++) {
		const uint32_t grid_index = arrival_flight_random(config->seed,
			ARRIVAL_RANDOM_DOMAIN_TOUCHDOWN, i, grid_count);
		const uint64_t touchdown = (uint64_t)config->earliest_touchdown
			+ ((uint64_t)grid_index * (uint64_t)config->touchdown_granularity_ticks);
		const uint64_t horizon_end = (uint64_t)config->earliest_touchdown
			+ (uint64_t)config->horizon_ticks;
		const uint32_t passenger_draw = arrival_flight_random(config->seed,
			ARRIVAL_RANDOM_DOMAIN_PASSENGER_COUNT, i, passenger_span);
		const uint32_t category_draw = arrival_flight_random(config->seed,
			ARRIVAL_RANDOM_DOMAIN_CATEGORY, i, 100u);
		if ((touchdown >= horizon_end) || (touchdown > UINT32_MAX)
				|| (touchdown + (uint64_t)config->bags_delay_ticks > UINT32_MAX)) {
			memset(flights, 0, sizeof(arrival_flight_t) * (size_t)config->flight_count);
			return ARRIVAL_FLIGHT_GENERATOR_STATUS_INVALID;
		}

		flights[i] = (arrival_flight_t){
			.id = i,
			.passenger_count = (uint8_t)((uint32_t)config->min_passengers + passenger_draw),
			.category = (category_draw < config->international_percent)
				? ARRIVAL_FLIGHT_INTERNATIONAL : ARRIVAL_FLIGHT_DOMESTIC,
			.touchdown_tick = (tick_t)touchdown,
			.bags_ready_tick = (tick_t)(touchdown + (uint64_t)config->bags_delay_ticks),
		};
	}

	arrival_flight_sort(flights, config->flight_count);
	return ARRIVAL_FLIGHT_GENERATOR_STATUS_OK;
}
