#include <assert.h>
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>

#include "flight_runtime.h"
#include "log.h"
#include "stages/check_in.h"
#include "stages/stages.h"
#include "telemetry.h"


/* Private functions -----------------------------------------------------------------------------*/
/**
 * @brief Flight timeline: generates the flight's passengers, then feeds its gate until close.
 *
 * The flight is live from the start of the timeline until its gate closes, so telemetry learns
 * about it here and releases it when the timeline ends.
 *
 * @param params: the flight_runtime_t to run
 *
 * @return @c NULL, always; the outcome is stored in the runtime's @c result
 */
static void* flight_runtime_timeline(void* params) {
	flight_runtime_t* runtime = params;
	assert(runtime != NULL);

	telemetry_require_ok(telemetry_flight_created(runtime->flight), "flight creation");

	flight_runtime_status_e result = FLIGHT_RUNTIME_STATUS_OK;

	if (passenger_generator_start(&runtime->generator) != PASSENGER_GENERATOR_STATUS_OK) {
		result = FLIGHT_RUNTIME_STATUS_THREAD_ERROR;
	} else {
		const bool feeder_started = stages_start_gate_feeder(runtime->flight);
		const passenger_generator_status_e generator =
			passenger_generator_join(&runtime->generator);

		if (feeder_started == false) {
			result = FLIGHT_RUNTIME_STATUS_THREAD_ERROR;
		} else if (stages_join_gate_feeder(runtime->flight) == false) {
			result = FLIGHT_RUNTIME_STATUS_THREAD_ERROR;
		}

		if (generator == PASSENGER_GENERATOR_STATUS_CLOCK_ERROR) {
			result = FLIGHT_RUNTIME_STATUS_CLOCK_ERROR;
		} else if (generator != PASSENGER_GENERATOR_STATUS_OK) {
			result = FLIGHT_RUNTIME_STATUS_THREAD_ERROR;
		}
	}

	telemetry_require_ok(telemetry_flight_finished(runtime->flight), "flight completion");

	runtime->result = result;
	LOG_DEBUG("flight %u timeline finished (status %d)",
		(unsigned)runtime->flight->id, (int)result);
	return NULL;
}


/* Public functions ------------------------------------------------------------------------------*/
flight_runtime_status_e flight_runtime_init(flight_runtime_t* runtime, flight_t* flight) {
	if ((runtime == NULL) || (flight == NULL) || (runtime->initialized == true)) {
		return FLIGHT_RUNTIME_STATUS_INVALID;
	}

	// Leave a defined state even when the generator rejects the flight.
	runtime->flight = NULL;
	runtime->initialized = false;
	runtime->started = false;
	runtime->finished = false;

	if (passenger_generator_init(&runtime->generator, flight, runtime->passengers,
			&check_in_stage) != PASSENGER_GENERATOR_STATUS_OK) {
		return FLIGHT_RUNTIME_STATUS_INVALID;
	}

	runtime->flight = flight;
	runtime->initialized = true;
	return FLIGHT_RUNTIME_STATUS_OK;
}

flight_runtime_status_e flight_runtime_start(flight_runtime_t* runtime) {
	if ((runtime == NULL) || (runtime->initialized == false) || (runtime->started == true)
			|| (runtime->finished == true)) {
		return FLIGHT_RUNTIME_STATUS_INVALID;
	}

	if (pthread_create(&runtime->timeline, NULL, flight_runtime_timeline, runtime) != 0) {
		return FLIGHT_RUNTIME_STATUS_THREAD_ERROR;
	}
	runtime->started = true;
	return FLIGHT_RUNTIME_STATUS_OK;
}

flight_runtime_status_e flight_runtime_join(flight_runtime_t* runtime) {
	if ((runtime == NULL) || (runtime->started == false) || (runtime->finished == true)) {
		return FLIGHT_RUNTIME_STATUS_INVALID;
	}

	if (pthread_join(runtime->timeline, NULL) != 0) {
		// The handle cannot be joined again, so finish the lifecycle to prevent a retry.
		runtime->started = false;
		runtime->finished = true;
		return FLIGHT_RUNTIME_STATUS_THREAD_ERROR;
	}
	runtime->started = false;
	runtime->finished = true;
	return runtime->result;
}
