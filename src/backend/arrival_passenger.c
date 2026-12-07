#include <stdbool.h>
#include <stddef.h>

#include "arrival_passenger.h"
#include "arrival_random.h"
#include "random.h"


/* Private functions -----------------------------------------------------------------------------*/
static void arrival_passenger_sort(arrival_passenger_t* passengers, uint8_t count) {
	for (uint8_t i = 1u; i < count; i++) {
		const arrival_passenger_t value = passengers[i];
		uint8_t j = i;
		while ((j > 0u) && ((passengers[j - 1u].release_tick > value.release_tick)
				|| ((passengers[j - 1u].release_tick == value.release_tick)
					&& (passengers[j - 1u].id > value.id)))) {
			passengers[j] = passengers[j - 1u];
			j--;
		}
		passengers[j] = value;
	}
}


/* Public functions ------------------------------------------------------------------------------*/
void arrival_passenger_generator_config_default(arrival_passenger_generator_config_t* config,
		uint32_t seed) {
	if (config == NULL) {
		return;
	}

	config->flight = NULL;
	config->passengers = NULL;
	config->release_start_delay_ticks = SIMULATION_MS_TO_TICKS(
		ARRIVAL_DEFAULT_DISEMBARK_START_DELAY_MINUTES * 60u * 1000u);
	config->release_window_ticks = SIMULATION_MS_TO_TICKS(
		ARRIVAL_DEFAULT_DISEMBARK_WINDOW_MINUTES * 60u * 1000u);
	config->seed = seed;
}

arrival_passenger_generator_status_e arrival_passenger_generator_init(
		const arrival_passenger_generator_config_t* config) {
	if ((config == NULL) || (config->flight == NULL) || (config->passengers == NULL)
			|| (config->flight->passenger_count == 0u)
			|| (config->flight->passenger_count > ARRIVAL_MAX_PASSENGERS_PER_FLIGHT)
			|| (config->release_window_ticks == 0u)) {
		return ARRIVAL_PASSENGER_GENERATOR_STATUS_INVALID;
	}

	const uint64_t release_start = (uint64_t)config->flight->touchdown_tick
		+ (uint64_t)config->release_start_delay_ticks;
	const uint64_t release_end = release_start + (uint64_t)config->release_window_ticks;
	if (release_end > UINT32_MAX) {
		return ARRIVAL_PASSENGER_GENERATOR_STATUS_INVALID;
	}

	for (uint8_t i = 0u; i < config->flight->passenger_count; i++) {
		const uint16_t passenger_id = (uint16_t)((uint16_t)config->flight->id
			* (uint16_t)ARRIVAL_MAX_PASSENGERS_PER_FLIGHT + (uint16_t)i);
		random_stream_t stream;
		random_stream_init(&stream, arrival_random_seed(config->seed,
			ARRIVAL_RANDOM_DOMAIN_PASSENGER_RELEASE, config->flight->id, passenger_id));
		arrival_passenger_t* passenger = &config->passengers[i];
		*passenger = (arrival_passenger_t){
			.id = passenger_id,
			.flight = config->flight,
			.state = ARRIVAL_PASSENGER_CREATED,
			.release_tick = (tick_t)(release_start
				+ (uint64_t)random_stream_uniform_uint(&stream, config->release_window_ticks)),
		};
	}

	arrival_passenger_sort(config->passengers, config->flight->passenger_count);
	return ARRIVAL_PASSENGER_GENERATOR_STATUS_OK;
}
