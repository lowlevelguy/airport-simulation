#pragma once

#include "check_in.h"
#include "gate.h"
#include "passport.h"
#include "runway.h"
#include "security.h"
#include "taxi.h"


/* Every stage must hold all concurrent passengers across its lanes (SDD-17). */
_Static_assert((STAGE_CHECK_IN_LANE_COUNT_PER_FLIGHT * FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT)
	* STAGE_LANE_CAPACITY >= STAGE_MAX_CONCURRENT_PASSENGERS, "check-in lane capacity too small");
_Static_assert(STAGE_DEPARTURE_PASSPORT_LANE_COUNT * STAGE_LANE_CAPACITY
	>= STAGE_MAX_CONCURRENT_PASSENGERS, "passport lane capacity too small");
_Static_assert(STAGE_DEPARTURE_SECURITY_LANE_COUNT * STAGE_LANE_CAPACITY
	>= STAGE_MAX_CONCURRENT_PASSENGERS, "security lane capacity too small");
_Static_assert(STAGE_GATES_COUNT * STAGE_LANE_CAPACITY
	>= STAGE_MAX_CONCURRENT_PASSENGERS, "gate lane capacity too small");


/* Functions -------------------------------------------------------------------------------------*/
/**
 * @brief Initialises all airport stages.
 */
void stages_init(void);

/**
 * @brief Starts a flight's gate feeder: shuffle the waiting area at T-50, then move passengers
 * into the gate lane at the boarding profile rates until T-15.
 *
 * @param flight: flight whose gate waiting area to feed
 *
 * @return @c true if the feeder thread was created, @c false otherwise
 */
bool stages_start_gate_feeder(flight_t* flight);

/**
 * @brief Joins @p flight's gate feeder and releases its gate slot for reuse.
 *
 * @param flight: flight whose gate feeder to join
 *
 * @return @c true if the slot is free, @c false if the join failed and the feeder may still run
 */
bool stages_join_gate_feeder(flight_t* flight);

/**
 * @brief Stops the started servers, drains their queues downstream and releases stage resources.
 * Security completions are handed to each passenger's flight gate waiting area.
 *
 * @note Call it after the simulation has returned and before telemetry is stopped.
 */
void stages_deinit(void);

/**
 * @brief Initialises the aircraft stages (both taxi lanes and both runways) and starts their
 * servers.
 *
 * @note Call it after stages_init() and before any flight is pushed onto an aircraft lane.
 */
void aircraft_stages_init(void);

/**
 * @brief Drains both aircraft paths, stops their servers and releases their lane resources.
 *
 * @note Call it after every flight that will fly has been pushed, and before stages_deinit().
 */
void aircraft_stages_deinit(void);
