#include <stdbool.h>
#include <stdlib.h>

#include "aircraft.h"
#include "clock.h"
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
	stages_deinit();
	(void)telemetry_stop();
	(void)telemetry_deinit();
	return ok;
}


/* Public functions ------------------------------------------------------------------------------*/
int main(void) {
	log_config_t log_config;
	log_config_default(&log_config);
	if (log_init(&log_config) != LOG_STATUS_OK) {
		return EXIT_FAILURE;
	}

	const bool ok = run_simulation();
	if (ok == false) {
		LOG_ERROR("simulation did not complete");
	}
	(void)log_deinit();
	return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
