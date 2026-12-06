#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "gui_protocol.h"


/**
 * The synthetic feed's script (docs/gui/frontend-plan.md, section 6.3): the SENDER side of the
 * wire, encoded with the shared codec, playing a fixed scenario in scenario time (milliseconds
 * from its start). It is deterministic, so the same script drives the sim_feed program over the
 * socket and the front end's in-process --scene mode used by the golden images. It never
 * pretends to be the back end: the front end labels its packets SIM FEED.
 *
 * The scenario covers: flights created and assigned; passengers created and walking in;
 * queueing and service at every stage; boarding; passengers missing the flight; a snapshot
 * mid-run; a deliberately skipped seq (one dropped packet); a heartbeat-only stretch; and a quiet
 * end with no deadline crossings in its last seconds, after which nothing more is sent.
 */

/* Constants -------------------------------------------------------------------------------------*/
#define SIM_PACKET_MAX			2048	// bytes: a snapshot of 240 passengers and 4 flights fits


/* Types -----------------------------------------------------------------------------------------*/
typedef struct {
	uint32_t next_ms;			// scenario time of the next datagram
	uint32_t step;				// position in the script
	uint16_t seq;				// seq of the next update or snapshot
	tick_t tick;				// the scenario's simulation tick
	// Internal model of the scripted airport (owned by sim_scenario.c)
	uint8_t pax_loc[256];		// per scripted passenger: wire location, or 0xFF when gone
	uint8_t pax_flight[256];
	uint8_t flight_gate[4];
	tick_t flight_departure[4];
	bool done;
} sim_scenario_t;


/* Function prototypes----------------------------------------------------------------------------*/
/**
 * @brief Starts the scenario at time 0.
 *
 * @param scenario: the scenario
 */
void sim_scenario_init(sim_scenario_t* scenario);

/**
 * @brief Produces the next datagram due at or before a scenario time.
 *
 * @param scenario: the scenario
 * @param t_ms: scenario time in milliseconds
 * @param out: the datagram
 * @param cap: room in @p out (SIM_PACKET_MAX is enough)
 *
 * @return its length, or 0 when nothing more is due by @p t_ms
 */
size_t sim_scenario_next(sim_scenario_t* scenario, uint32_t t_ms, uint8_t* out, size_t cap);

/**
 * @brief Whether the script has sent everything.
 *
 * @param scenario: the scenario
 *
 * @return true after the last datagram
 */
bool sim_scenario_done(const sim_scenario_t* scenario);

/**
 * @brief Length of the scenario.
 *
 * @return scenario time of its last datagram, in milliseconds
 */
uint32_t sim_scenario_duration_ms(void);
