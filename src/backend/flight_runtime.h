#pragma once

#include <pthread.h>
#include <stdbool.h>

#include "flight.h"
#include "passenger.h"
#include "passenger_generator.h"


/* Macros ----------------------------------------------------------------------------------------*/
// Two passenger chunks per concurrent lane group, so a chunk is not reused by the next wave.
#define FLIGHT_RUNTIME_PASSENGER_CHUNKS	(8u)


/* Types -----------------------------------------------------------------------------------------*/
typedef enum {
	FLIGHT_RUNTIME_STATUS_OK,
	FLIGHT_RUNTIME_STATUS_INVALID,
	FLIGHT_RUNTIME_STATUS_CLOCK_ERROR,
	FLIGHT_RUNTIME_STATUS_THREAD_ERROR,
} flight_runtime_status_e;

/**
 * @brief Owns one flight's lifecycle: its passenger records, generator and gate feeder.
 *
 * @note One thread owns the init/start/join lifecycle, and the struct must be zero-initialised
 * before its first use. The caller-provided @c flight must outlive the runtime, and the check-in
 * and gate stages must be initialised before flight_runtime_start().
 *
 * @note The passenger records come from a fixed arena of @ref FLIGHT_RUNTIME_PASSENGER_CHUNKS
 * chunks, each holding @ref FLIGHT_MAX_REGISTRATIONS records. A chunk is taken at init and is not
 * returned during the run, so initialising more runtimes than there are chunks fails with
 * INVALID.
 *
 * @note flight_runtime_join() is not a storage-quiescence barrier: the shared stage servers may
 * still hold pointers into @c passengers or the flight after it returns, so a runtime is one-shot
 * and neither it, its passenger storage nor the flight may be freed or reused while the run
 * continues. A lane group may be reused only after this runtime has been joined, so join each
 * flight before starting the next one that shares its @c lane_group_idx.
 *
 * @note The timeline reports the flight to telemetry when it starts and releases it when the
 * timeline ends, so the flight is live from its check-in opening until its gate closes (SDD-21).
 */
typedef struct {
	flight_t* flight;
	passenger_t* passengers;
	passenger_generator_t generator;
	pthread_t timeline;
	bool initialized;
	bool started;
	bool finished;
	flight_runtime_status_e result;
} flight_runtime_t;


/* Functions -------------------------------------------------------------------------------------*/
/**
 * @brief Prepares @p flight's passenger records and check-in arrival schedule.
 *
 * @param runtime: runtime to initialise
 * @param flight: flight whose lifecycle the runtime owns
 *
 * @return FLIGHT_RUNTIME_STATUS_OK on success, or INVALID on bad arguments, an already-initialised
 * runtime, or a flight the passenger generator rejects
 */
flight_runtime_status_e flight_runtime_init(flight_runtime_t* runtime, flight_t* flight);

/**
 * @brief Starts the flight-timeline thread that runs the flight to its gate close.
 *
 * The timeline starts the passenger generator, starts the gate feeder, joins the generator, then
 * joins the feeder. The check-in and gate stages must already be initialised.
 *
 * @param runtime: runtime to start
 *
 * @return FLIGHT_RUNTIME_STATUS_OK on success, INVALID if the runtime is uninitialised, already
 * started or already finished, or THREAD_ERROR if the timeline thread cannot be created; a
 * runtime whose timeline cannot be created is finished and returns its chunk to the arena
 */
flight_runtime_status_e flight_runtime_start(flight_runtime_t* runtime);

/**
 * @brief Joins the flight-timeline thread and returns its result.
 *
 * @param runtime: runtime to join
 *
 * @return FLIGHT_RUNTIME_STATUS_OK when the whole lifecycle completed, CLOCK_ERROR when the
 * generator could not set an alarm, INVALID if the runtime was never started or was already
 * joined, or THREAD_ERROR if the join fails or a worker could not be created
 */
flight_runtime_status_e flight_runtime_join(flight_runtime_t* runtime);

#ifdef BUILD_TESTING
/**
 * @brief Marks every passenger chunk free again; for tests only.
 *
 * @warning Only call it once no worker can reference the arena, e.g. between test cases.
 */
void flight_runtime_reset_arena(void);
#endif /* BUILD_TESTING */
