#include <stdbool.h>
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "aircraft.h"
#include "arrival_simulation.h"
#include "clock.h"
#include "event_log.h"
#include "flight_generator.h"
#include "log.h"
#include "simulation.h"
#include "stages/stages.h"
#include "telemetry.h"


/* Private functions -----------------------------------------------------------------------------*/
/**
 * @brief Runs one simulation with telemetry, clock and stages, then tears them down.
 *
 * The clock thread runs free for the life of the process (there is no clock teardown), so it is
 * started once and left running.
 *
 * @return @c true when every scheduled flight ran to its gate close, @c false otherwise
 */
static bool run_simulation(void) {
	clock_init();

	telemetry_config_t telemetry;
	telemetry_config_default(&telemetry);
	if (telemetry_init(&telemetry) != TELEMETRY_STATUS_OK) {
		LOG_ERROR("cannot initialise telemetry");
		return false;
	}

	stages_init();
	aircraft_init();
	aircraft_stages_init();

	bool ok = false;
	if (telemetry_start() != TELEMETRY_STATUS_OK) {
		LOG_ERROR("cannot start the telemetry sender");
	} else {
		flight_generator_config_t schedule;
		flight_generator_config_default(&schedule);
		ok = (simulation_run(&schedule) == SIMULATION_STATUS_OK);
	}

	aircraft_stages_deinit();
	if (ok) {
		on_block_event_t on_blocks[AIRCRAFT_ON_BLOCK_CAPACITY];
		uint8_t on_block_count = 0u;
		while ((on_block_count < AIRCRAFT_ON_BLOCK_CAPACITY)
				&& aircraft_on_block_next(&on_blocks[on_block_count])) on_block_count++;
		arrival_simulation_config_t arrivals;
		arrival_simulation_config_default(&arrivals);
		ok = (arrival_simulation_run_on_blocks(&arrivals, on_blocks, on_block_count)
			== ARRIVAL_SIMULATION_OK);
	}
	stages_deinit();
	(void)telemetry_stop();
	(void)telemetry_deinit();
	return ok;
}


/* Public functions ------------------------------------------------------------------------------*/
static bool parse_u32(const char* value, uint32_t maximum, uint32_t* parsed) {
	char* end = NULL;
	errno = 0;
	const unsigned long result = strtoul(value, &end, 10);
	if ((errno != 0) || (end == value) || (*end != '\0') || (result > maximum)) return false;
	*parsed = (uint32_t)result;
	return true;
}

static void print_arrival_usage(void) {
	(void)puts("Synthetic arrivals mode: --arrivals [--events PATH] [--seed N] [--flights N] "
		"[--horizon-minutes N] [--min-passengers N] [--max-passengers N] "
		"[--international-percent N] [--disembark-delay-minutes N] "
		"[--disembark-window-minutes N] [--bags-delay-minutes N] "
		"[--passport-lanes N] [--passport-capacity N] [--passport-mean-seconds N]\n"
		"Defaults: seed=1, flights=8, horizon=360 minutes, passengers=30..60, international=50%, "
		"disembark delay/window=5/10 minutes, bags delay=30 minutes, passport=6 lanes x 60, "
		"mean service=180 seconds. All profiles are synthetic.");
}

static bool parse_arrival_options(int argc, char** argv, arrival_simulation_config_t* config,
		const char** output_path) {
	for (int i = 2; i < argc; i++) {
		if ((strcmp(argv[i], "--events") == 0) && (i + 1 < argc)) {
			*output_path = argv[++i]; continue;
		}
		if (strcmp(argv[i], "--help") == 0) return false;
		if (i + 1 >= argc) return false;
		const char* option = argv[i++];
		uint32_t value = 0u;
		if (!parse_u32(argv[i], UINT32_MAX, &value)) return false;
		if (strcmp(option, "--seed") == 0) {
			config->flights.seed = value; config->passport.seed = value;
		} else if (strcmp(option, "--flights") == 0 && value > 0u && value <= UINT8_MAX) {
			config->flights.flight_count = (uint8_t)value;
		} else if (strcmp(option, "--horizon-minutes") == 0 && value > 0u) {
			const uint64_t ticks = (uint64_t)value * 60u * 1000u / SIMULATION_MS_PER_TICK;
			if (ticks > UINT32_MAX) return false;
			config->flights.horizon_ticks = (tick_t)ticks;
		} else if (strcmp(option, "--min-passengers") == 0 && value > 0u
				&& value <= UINT8_MAX) {
			config->flights.min_passengers = (uint8_t)value;
		} else if (strcmp(option, "--max-passengers") == 0 && value > 0u
				&& value <= UINT8_MAX) {
			config->flights.max_passengers = (uint8_t)value;
		} else if (strcmp(option, "--international-percent") == 0 && value <= 100u) {
			config->flights.international_percent = (uint8_t)value;
		} else if (strcmp(option, "--disembark-delay-minutes") == 0 && value > 0u
				&& value <= UINT32_MAX / 120u) {
			config->release_delay_ticks = (tick_t)((uint64_t)value * 120u);
		} else if (strcmp(option, "--disembark-window-minutes") == 0 && value > 0u
				&& value <= UINT32_MAX / 120u) {
			config->release_window_ticks = (tick_t)((uint64_t)value * 120u);
		} else if (strcmp(option, "--bags-delay-minutes") == 0 && value > 0u
				&& value <= UINT32_MAX / 120u) {
			config->flights.bags_delay_ticks = (tick_t)((uint64_t)value * 120u);
		} else if (strcmp(option, "--passport-lanes") == 0 && value > 0u
				&& value <= ARRIVAL_PASSPORT_MAX_LANES) {
			config->passport.lane_count = (uint8_t)value;
		} else if (strcmp(option, "--passport-capacity") == 0 && value > 0u
				&& value <= ARRIVAL_PASSPORT_MAX_CAPACITY) {
			config->passport.capacity = (uint8_t)value;
		} else if (strcmp(option, "--passport-mean-seconds") == 0 && value > 0u
				&& value <= UINT32_MAX / 10u) {
			config->passport.mean_service_seconds = value;
		} else return false;
	}
	return true;
}

int main(int argc, char** argv) {
	if ((argc >= 3) && (strcmp(argv[1], "--arrivals") == 0)
			&& (strcmp(argv[2], "--help") == 0)) {
		print_arrival_usage(); return EXIT_SUCCESS;
	}
	log_config_t log_config;
	log_config_default(&log_config);
	if (log_init(&log_config) != LOG_STATUS_OK) {
		return EXIT_FAILURE;
	}

	bool ok = false;
	if ((argc >= 2) && (strcmp(argv[1], "--arrivals") == 0)) {
		const char* path = "arrival-events.csv";
		arrival_simulation_config_t config;
		arrival_simulation_config_default(&config);
		if (!parse_arrival_options(argc, argv, &config, &path)) {
			print_arrival_usage();
			(void)log_deinit(); return EXIT_FAILURE;
		}
		clock_init();
		if (event_log_init(path) == EVENT_LOG_STATUS_OK) {
			ok = (arrival_simulation_run(&config) == ARRIVAL_SIMULATION_OK);
			if (event_log_deinit() != EVENT_LOG_STATUS_OK) ok = false;
		}
	} else {
		ok = run_simulation();
	}
	if (ok == false) {
		LOG_ERROR("simulation did not complete");
	}
	(void)log_deinit();
	return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
