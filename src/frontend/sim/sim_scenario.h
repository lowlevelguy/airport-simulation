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
 *
 * Model. A small queueing model in simulation ticks, stepped every SIM_STEP_MS of scenario time.
 * Four flights (tag slot = gate = check-in group):
 *
 *   slot  flight  N   departs   at SIM_SCENE_BUSY_MS (tick 18000, 150 min)
 *   0     FL104   60  265 min   CHECKIN (T-115): queues in its three check-in lanes
 *   1     FL207   48  187 min   BOARD (T-37): a gate waiting area and a boarding queue
 *   2     FL231   40  365 min   SCHED (T-215)
 *   3     FL218   54  202 min   GATE (T-52): late passengers in passport and security, and
 *                               check-in leftovers behind their lane's head (missed, T-60 passed)
 *
 * Passengers arrive by the iteration 1 profiles (12.5 % / 75 % / 12.5 % over T-180..T-150..T-90
 * ..T-60), walk in for one step (PASSENGER_CREATED, unrouted), join the shortest check-in lane of
 * their flight, then the shortest passport and security lanes, the gate waiting area (lane =
 * gate), and are drawn from it at random into the boarding lane at the profile's join times
 * (66.7 % over T-50..T-40, 33.3 % until T-15). Only the head of a lane is served (uniform service
 * times around a mean, from a fixed-seed xorshift32). Check-in serves until T-60 and boarding from
 * T-40 to T-15; a passenger in service at a deadline finishes. Check-in leftovers are sent away at
 * T-45, and the gate waiting area and boarding lane are cleared at T-10; a passenger who leaves
 * security after its gate closed is sent back. Nine FL218 latecomers arrive just before its T-60.
 * Flights are listed in snapshots until they depart.
 *
 * Timeline (scenario time):
 *   0 ms         flights created and assigned (first update), except FL231, announced 240 min
 *                before its departure (10000 ms); heartbeats until arrivals start
 *   560 ms       FL207 check-in opens (tick 840, T-180)
 *   3200 ms      the update of that step, which creates FL218's first passenger (and one FL207
 *                passenger), is DROPPED: its seq is consumed, so the front end counts one lost
 *                packet. Their later moves are ignored by the front end until the snapshot at
 *                4000 ms teaches them: the FL207 one in a check-in lane of its flight, the FL218
 *                one in a passport lane, where it wears the unknown-flight tag
 *   every 2000 ms a snapshot (first at 2000 ms); none at 0 ms
 *   12000 ms     SIM_SCENE_BUSY_MS (just after the snapshot of that step)
 *   15300 ms     the model freezes: from here on only heartbeats (every 100 ms) and snapshots,
 *                and the tick slows to 80x (no deadline of any flight is crossed until the end)
 *   22000 ms     the last datagram (a snapshot); then the scenario is done
 *
 * The tick advances at 1.5 ticks per ms (750x) until 15300 ms, then at 0.16 tick per ms (80x).
 * No passenger is walking (created but unrouted) at a snapshot, so a snapshot never drops a
 * passenger the front end was told about; only the dropped packet leaves one unknown.
 *
 * sim_scenario_t is a few kilobytes: keep it static (-Wstack-usage=1024).
 */

/* Constants -------------------------------------------------------------------------------------*/
#define SIM_PACKET_MAX			2048	// bytes: a snapshot of 240 passengers and 4 flights fits
#define SIM_SCENE_BUSY_MS		12000u	// all five views have content (see above)

#define SIM_STEP_MS				50u		// the model steps, and datagrams are due, on this grid
#define SIM_SNAPSHOT_MS			2000u	// snapshot period
#define SIM_QUIET_MS			15300u	// the model freezes after this step
#define SIM_END_MS				22000u	// the last datagram

#define SIM_FLIGHTS				4
#define SIM_PAX_PER_FLIGHT		60		// passenger slots per flight (N is at most this)
#define SIM_PAX					(SIM_FLIGHTS * SIM_PAX_PER_FLIGHT)
#define SIM_LANES				34		// 12 check-in, 6 passport, 4 security, 4 lounge, 4 boarding, 4 deplane
#define SIM_LANE_MAX			64		// passengers per lane (a lane never holds more than 60)


/* Types -----------------------------------------------------------------------------------------*/
/** A scripted passenger (internal to sim_scenario.c). */
typedef struct {
	uint8_t state;				// not arrived, walking in, in a lane, gone
	uint8_t location;			// wire location while in a lane
	uint16_t id;				// run-unique passenger_id, given on arrival
	tick_t arrival;				// tick of arrival (PASSENGER_CREATED)
	tick_t join;				// one of its flight's boarding join times (not its own)
} sim_pax_t;

/** A scripted lane (internal to sim_scenario.c). */
typedef struct {
	uint8_t count;
	bool busy;					// the head is in service
	tick_t end;					// ... until this tick
	uint8_t pax[SIM_LANE_MAX];	// passenger slots, head (index 0) to tail
} sim_lane_t;

typedef struct {
	uint32_t next_ms;			// scenario time of the next step: no datagram is due before it
	uint8_t phase;				// within the step: update, snapshot, heartbeat
	uint16_t seq;				// seq of the next update or snapshot
	tick_t tick;				// the scenario's simulation tick (of the current step)
	bool sent_any;
	uint32_t last_sent_ms;		// scenario time of the last datagram
	bool done;
	// Internal model of the scripted airport (owned by sim_scenario.c)
	uint32_t rng;				// xorshift32 state
	tick_t model_tick;			// tick the model was last stepped to
	uint16_t next_id;			// next passenger_id
	uint8_t pending_joins[SIM_FLIGHTS];	// boarding joins due while the gate waiting area is empty
	bool drop;					// the update being built is the one to drop
	bool announced[SIM_FLIGHTS];	// FLIGHT_CREATED sent (SCENARIO_ANNOUNCE_MIN before departure)
	sim_pax_t pax[SIM_PAX];		// slot = flight * SIM_PAX_PER_FLIGHT + k
	sim_lane_t lanes[SIM_LANES];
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
