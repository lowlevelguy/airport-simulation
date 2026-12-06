#pragma once

#include "stage.h"


/* Configuration ---------------------------------------------------------------------------------*/
#define STAGE_GATES_COUNT								(FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT)
#define GATE_CAPACITY									(60u)
#define STAGE_GATE_MEAN_SERVICE_SECONDS					(600.0f)

_Static_assert(FLIGHT_MAX_REGISTRATIONS <= GATE_CAPACITY,
	"the gate waiting area must hold a full flight");

#define STAGE_BOARDING_LINEUP_STARTS_T_MINUS_TICKS		STAGE_MINUTES_TO_TICKS(50u)
#define STAGE_BOARDING_OPENS_T_MINUS_TICKS				STAGE_MINUTES_TO_TICKS(40u)
#define STAGE_GATE_CLOSES_T_MINUS_TICKS					STAGE_MINUTES_TO_TICKS(15u)

// Boarding arrival rate per registered passenger, in passengers per hour (§5.4).
#define STAGE_BOARDING_EARLY_RATE						(4.0f)
#define STAGE_BOARDING_TRICKLE_RATE						(0.8f)


/* Types -----------------------------------------------------------------------------------------*/
typedef struct {
	queue_t queue;
	passenger_t* slots[GATE_CAPACITY];
	pthread_mutex_t mutex;
} gate_t;


/* Exported variables ----------------------------------------------------------------------------*/
extern stage_t gate_stage;


/* Functions -------------------------------------------------------------------------------------*/
/**
 * @brief Adds @p passenger to @p flight's gate waiting area.
 *
 * @return @c QUEUE_STATUS_OK, or @c QUEUE_STATUS_FULL
 */
queue_status_e gate_add(flight_t* flight, passenger_t* passenger);

/**
 * @brief Initialises the gate lanes and waiting areas, then starts the gate servers.
 */
void gate_stage_init(void);

/**
 * @brief Starts @p flight's gate feeder thread.
 *
 * @param flight: flight whose gate feeder to start
 *
 * @return @c true if the feeder thread was created, @c false otherwise
 */
bool gate_feeder_start(flight_t* flight);

/**
 * @brief Joins @p flight's gate feeder, if one was started, releasing its gate slot for reuse.
 *
 * @param flight: flight whose gate feeder to join
 *
 * @return @c true if the slot is free, @c false if the join failed and the feeder may still run
 */
bool gate_feeder_join(flight_t* flight);

#ifdef BUILD_TESTING
/**
 * @brief Joins any started feeders, stops the gate servers and releases gate resources.
 */
void gate_stage_deinit(void);

/* Internals exposed to tests: gate.c defines these with STATIC, which is empty under
 * BUILD_TESTING, so the declarations here match the test-build linkage. */
queue_status_e gate_take(flight_t* flight, passenger_t** passenger);
void gate_shuffle(flight_t* flight);
uint8_t gate_size(const flight_t* flight);
void gate_abandon(flight_t* flight);
#endif /* BUILD_TESTING */
