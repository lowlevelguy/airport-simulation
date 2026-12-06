#pragma once

#include "check_in.h"
#include "gate.h"
#include "passport.h"
#include "security.h"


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
 */
void stages_start_gate_feeder(flight_t* flight);

#ifdef BUILD_TESTING
/**
 * @brief Stops the started servers, drains their queues downstream and releases stage resources.
 * Security completions are handed to each passenger's flight gate waiting area.
 *
 * @note Test-only: production has no teardown path.
 */
void stages_deinit(void);
#endif /* BUILD_TESTING */
