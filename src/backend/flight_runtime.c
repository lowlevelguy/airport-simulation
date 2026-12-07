#include <assert.h>
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>

#include "flight_runtime.h"
#include "log.h"
#include "stages/check_in.h"
#include "stages/stages.h"
#include "telemetry.h"


/* Private variables -----------------------------------------------------------------------------*/
// The passenger arena: a chunk is handed to a flight at init and returned at join. The stage
// servers may still reference a returned chunk, so the arena has two chunks per lane group.
static passenger_t passenger_pool[FLIGHT_RUNTIME_PASSENGER_CHUNKS][FLIGHT_MAX_REGISTRATIONS];
static bool passenger_chunk_used[FLIGHT_RUNTIME_PASSENGER_CHUNKS];
static pthread_mutex_t passenger_pool_mutex = PTHREAD_MUTEX_INITIALIZER;


/* Private functions -----------------------------------------------------------------------------*/
/**
 * @brief Takes a free passenger chunk from the arena.
 *
 * @return the chunk, or @c NULL when every chunk is in use
 */
static passenger_t* passenger_chunk_acquire(void) {
	passenger_t* chunk = NULL;

	(void)pthread_mutex_lock(&passenger_pool_mutex);
	for (uint8_t i = 0u; i < FLIGHT_RUNTIME_PASSENGER_CHUNKS; i++) {
		if (passenger_chunk_used[i] == false) {
			passenger_chunk_used[i] = true;
			chunk = passenger_pool[i];
			break;
		}
	}
	(void)pthread_mutex_unlock(&passenger_pool_mutex);
	return chunk;
}

/**
 * @brief Returns @p chunk to the arena.
 *
 * @param chunk: chunk previously taken from the arena
 */
static void passenger_chunk_release(passenger_t* chunk) {
	(void)pthread_mutex_lock(&passenger_pool_mutex);
	for (uint8_t i = 0u; i < FLIGHT_RUNTIME_PASSENGER_CHUNKS; i++) {
		if (passenger_pool[i] == chunk) {
			passenger_chunk_used[i] = false;
			break;
		}
	}
	(void)pthread_mutex_unlock(&passenger_pool_mutex);
}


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
	runtime->passengers = NULL;
	runtime->initialized = false;
	runtime->started = false;
	runtime->finished = false;

	passenger_t* chunk = passenger_chunk_acquire();
	if (chunk == NULL) {
		return FLIGHT_RUNTIME_STATUS_INVALID;
	}
	if (passenger_generator_init(&runtime->generator, flight, chunk,
			&check_in_stage) != PASSENGER_GENERATOR_STATUS_OK) {
		passenger_chunk_release(chunk);
		return FLIGHT_RUNTIME_STATUS_INVALID;
	}

	runtime->flight = flight;
	runtime->passengers = chunk;
	runtime->initialized = true;
	return FLIGHT_RUNTIME_STATUS_OK;
}

flight_runtime_status_e flight_runtime_start(flight_runtime_t* runtime) {
	if ((runtime == NULL) || (runtime->initialized == false) || (runtime->started == true)
			|| (runtime->finished == true)) {
		return FLIGHT_RUNTIME_STATUS_INVALID;
	}

	if (pthread_create(&runtime->timeline, NULL, flight_runtime_timeline, runtime) != 0) {
		// The timeline never ran, so no stage saw these passengers: the chunk is safe to reuse.
		passenger_chunk_release(runtime->passengers);
		runtime->passengers = NULL;
		runtime->finished = true;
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
	// The chunk is not returned: stage servers may still reference its passengers after the
	// join, and a reused chunk would race with them (helgrind-confirmed).
	return runtime->result;
}

#ifdef BUILD_TESTING
void flight_runtime_reset_arena(void) {
	(void)pthread_mutex_lock(&passenger_pool_mutex);
	for (uint8_t i = 0u; i < FLIGHT_RUNTIME_PASSENGER_CHUNKS; i++) {
		passenger_chunk_used[i] = false;
	}
	(void)pthread_mutex_unlock(&passenger_pool_mutex);
}
#endif /* BUILD_TESTING */
