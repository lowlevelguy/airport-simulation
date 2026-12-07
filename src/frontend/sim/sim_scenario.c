/* Includes ------------------------------------------------------------------*/
#include <string.h>

#include "gui_link.h"
#include "gui_store.h"
#include "sim_scenario.h"


/* Macros --------------------------------------------------------------------*/
#ifndef BUILD_TESTING
#define STATIC static
#else
#define STATIC
#endif

#define SCENARIO_SEED			(0x2545F491u)	// xorshift32 state at time 0 (never zero)
#define SCENARIO_MIN			(60000u / (uint32_t)SIMULATION_MS_PER_TICK)	// 120 ticks per minute

// Tick per scenario millisecond: 1.5 (750x) while the model runs, then 0.16 (80x)
#define SCENARIO_FAST_NUM		3u
#define SCENARIO_FAST_DEN		2u
#define SCENARIO_SLOW_NUM		((uint32_t)REALTIME_TO_SIMULATION_MULTIPLIER)
#define SCENARIO_SLOW_DEN		((uint32_t)SIMULATION_MS_PER_TICK)

// Minutes before departure (docs/iteration-1/plan.md, sections 5.3 and 5.4)
#define SCENARIO_T_OPEN			180u	// check-in opens; early arrivals until T-150
#define SCENARIO_T_RUSH			150u	// rush until T-90
#define SCENARIO_T_LATE			90u		// late arrivals until T-60
#define SCENARIO_T_CLOSE		60u		// check-in closes
#define SCENARIO_T_SEND_AWAY	45u		// check-in leftovers are sent away
#define SCENARIO_T_LINEUP		50u		// boarding joins start (early line-up until T-40)
#define SCENARIO_T_BOARD		40u		// boarding service opens
#define SCENARIO_T_GATE			15u		// gate closes
#define SCENARIO_T_CLEAR		10u		// the gate waiting area and boarding lane are cleared

// Mean service times in ticks, scaled up from the iteration 1 values so that queues build
#define SCENARIO_MEAN_CHECKIN	(6u * SCENARIO_MIN)
#define SCENARIO_MEAN_PASSPORT	(8u * SCENARIO_MIN)
#define SCENARIO_MEAN_SECURITY	(3u * SCENARIO_MIN)
#define SCENARIO_MEAN_BOARDING	(20u)	// 10 s

// The passenger whose creation is in the dropped update, and the latecomers
#define SCENARIO_DROP_FLIGHT	3u
#define SCENARIO_DROP_SLOT		(SCENARIO_DROP_FLIGHT * (uint32_t)SIM_PAX_PER_FLIGHT)
#define SCENARIO_DROP_ARRIVAL	(40u * SCENARIO_MIN)
#define SCENARIO_DROP_CHECKIN	(3u * SCENARIO_MIN)
#define SCENARIO_DROP_PASSPORT	(9u * SCENARIO_MIN)
#define SCENARIO_LATE_FLIGHT	3u
#define SCENARIO_LATE_COUNT		9u		// passenger slots 1..9 of the flight
#define SCENARIO_LATE_FROM		62u		// minutes before departure
#define SCENARIO_LATE_GAP		10u		// ticks between two latecomers

// A flight is announced (FLIGHT_CREATED, FLIGHT_ASSIGNED) this long before its departure, well
// inside the half tick range a receiver can tell ahead from past (protocol gap 9: ~273 minutes)
#define SCENARIO_ANNOUNCE_MIN	240u

_Static_assert(SIM_END_MS % SIM_SNAPSHOT_MS == 0u, "the last datagram is a snapshot");
_Static_assert(SIM_QUIET_MS % SIM_STEP_MS == 0u, "the model freezes on a step");
_Static_assert(SIM_LANE_MAX >= SIM_PAX_PER_FLIGHT, "a lane can hold a whole flight");
_Static_assert(SIM_LANES == GUI_LANES, "one lane record per wire lane");


/* Types ---------------------------------------------------------------------*/
typedef enum {
	SCENARIO_PAX_UNUSED,		// slot beyond the flight's N
	SCENARIO_PAX_WAITING,		// not arrived yet
	SCENARIO_PAX_WALKING,		// created, routed to check-in at the next step
	SCENARIO_PAX_IN_LANE,
	SCENARIO_PAX_GONE,
} scenario_pax_state_e;

typedef enum {
	SCENARIO_PHASE_UPDATE,
	SCENARIO_PHASE_SNAPSHOT,
	SCENARIO_PHASE_HEARTBEAT,
} scenario_phase_e;

typedef struct {
	uint8_t id;					// wire flight_id
	uint8_t n;					// registered passengers
	uint16_t departure_min;		// minutes from the start (tick 0)
} scenario_flight_t;

/** A datagram being written: elements go after the header, which is written last. */
typedef struct {
	uint8_t* out;
	size_t cap;
	uint16_t count;
	bool overflow;				// an element did not fit (the datagram is not sent)
} scenario_writer_t;


/* Private variables ---------------------------------------------------------*/
// Slot (= gate = check-in group) order; see sim_scenario.h for their state at the busy moment
STATIC const scenario_flight_t scenario_flights[SIM_FLIGHTS] = {
	{104u, 60u, 265u},
	{207u, 48u, 187u},
	{231u, 40u, 365u},
	{218u, 54u, 202u},
};

STATIC const uint8_t scenario_first_lane[GUI_STAGE_COUNT] = {0u, 12u, 18u, 22u, 26u};
STATIC const uint8_t scenario_stage_lanes[GUI_STAGE_COUNT] = {
	GUI_CHECKIN_LANES, GUI_PASSPORT_LANES, GUI_SECURITY_LANES, GUI_GATES, GUI_GATES,
};

_Static_assert((365u * SCENARIO_MIN) < 0x10000u, "no tick of the scenario wraps");


/* Private functions ---------------------------------------------------------*/
/**
 * @brief Draws from the scenario's xorshift32 generator.
 *
 * @param s: the scenario
 *
 * @return the next pseudo-random value
 */
STATIC uint32_t scenario_rand(sim_scenario_t* s) {
	uint32_t x = s->rng;

	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	s->rng = x;
	return x;
}

/**
 * @brief Draws uniformly below a bound.
 *
 * @param s: the scenario
 * @param n: the bound (at least 1)
 *
 * @return 0..n - 1
 */
STATIC uint32_t scenario_below(sim_scenario_t* s, uint32_t n) {
	return scenario_rand(s) % n;
}

/**
 * @brief A tick some minutes before a flight's departure.
 *
 * @param flight: 0..SIM_FLIGHTS - 1
 * @param minutes: minutes before departure (at most the departure's own)
 *
 * @return the tick
 */
STATIC uint32_t scenario_before(uint32_t flight, uint32_t minutes) {
	return ((uint32_t)scenario_flights[flight].departure_min - minutes) * SCENARIO_MIN;
}

/**
 * @brief The scenario's simulation tick at a scenario time.
 *
 * @param t_ms: scenario time
 *
 * @return the tick (fast until SIM_QUIET_MS, at 80x after it)
 */
STATIC tick_t scenario_tick_at(uint32_t t_ms) {
	uint32_t quiet = SIM_QUIET_MS * SCENARIO_FAST_NUM / SCENARIO_FAST_DEN;

	if (t_ms <= SIM_QUIET_MS) {
		return (tick_t)(t_ms * SCENARIO_FAST_NUM / SCENARIO_FAST_DEN);
	}

	return (tick_t)(quiet + ((t_ms - SIM_QUIET_MS) * SCENARIO_SLOW_NUM / SCENARIO_SLOW_DEN));
}

/**
 * @brief Appends an element to a datagram, or marks it overflowed.
 *
 * @param w: the datagram
 * @param element: the element
 */
STATIC void scenario_put(scenario_writer_t* w, const gui_element_t* element) {
	size_t offset = GUI_HEADER_SIZE + ((size_t)w->count * GUI_ELEMENT_SIZE);

	if ((offset + GUI_ELEMENT_SIZE) > w->cap) {
		w->overflow = true;
		return;
	}

	gui_element_encode(&w->out[offset], element);
	w->count++;
}

/**
 * @brief Appends a PASSENGER_MOVED element.
 *
 * @param w: the datagram
 * @param location: wire location, or GUI_LOCATION_REMOVED
 * @param id: passenger_id
 */
STATIC void scenario_put_moved(scenario_writer_t* w, uint8_t location, uint16_t id) {
	gui_element_t e = {0};

	e.type = (uint8_t)GUI_ELEMENT_PASSENGER_MOVED;
	e.location = location;
	e.passenger_id = id;
	scenario_put(w, &e);
}

/**
 * @brief Whether a flight is due to be announced at a tick: SCENARIO_ANNOUNCE_MIN before its
 * departure, or at once for a flight departing sooner.
 *
 * @param flight: the flight's slot
 * @param tick: the scenario's tick
 *
 * @return true once the flight may be announced
 */
STATIC bool scenario_announced_at(uint32_t flight, tick_t tick) {
	uint32_t departure = scenario_before(flight, 0u);
	uint32_t ahead = SCENARIO_ANNOUNCE_MIN * SCENARIO_MIN;

	return ((uint32_t)tick + ahead) >= departure;
}

/**
 * @brief Appends FLIGHT_CREATED and FLIGHT_ASSIGNED for a flight (its gate and check-in group
 * are its slot).
 *
 * @param w: the datagram
 * @param flight: 0..SIM_FLIGHTS - 1
 */
STATIC void scenario_put_flight(scenario_writer_t* w, uint32_t flight) {
	gui_element_t e = {0};

	e.type = (uint8_t)GUI_ELEMENT_FLIGHT_CREATED;
	e.flight_id = scenario_flights[flight].id;
	e.departure_tick = (tick_t)scenario_before(flight, 0u);
	scenario_put(w, &e);

	e = (gui_element_t){0};
	e.type = (uint8_t)GUI_ELEMENT_FLIGHT_ASSIGNED;
	e.flight_id = scenario_flights[flight].id;
	e.check_in_group = (uint8_t)flight;
	e.gate = (uint8_t)flight;
	scenario_put(w, &e);
}

/**
 * @brief Writes the header of a datagram.
 *
 * @param w: the datagram
 * @param kind: a gui_packet_kind_e value
 * @param seq: its seq (ignored for a heartbeat)
 * @param tick: its tick
 *
 * @return its length, or 0 when it overflowed @p w's buffer
 */
STATIC size_t scenario_finish(scenario_writer_t* w, uint8_t kind, uint16_t seq, tick_t tick) {
	gui_header_t h = {0};

	if ((w->overflow == true) || (w->cap < GUI_HEADER_SIZE)) {
		return 0;
	}

	h.kind = kind;
	h.count = w->count;
	h.seq = seq;
	h.tick = tick;
	gui_header_encode(w->out, &h);
	return GUI_HEADER_SIZE + ((size_t)w->count * GUI_ELEMENT_SIZE);
}

/**
 * @brief The lane record of a stage and lane.
 *
 * @param s: the scenario
 * @param stage: a gui_stage_e value
 * @param lane: lane within the stage
 *
 * @return the lane
 */
STATIC sim_lane_t* scenario_lane(sim_scenario_t* s, uint32_t stage, uint32_t lane) {
	return &s->lanes[(uint32_t)scenario_first_lane[stage] + lane];
}

/**
 * @brief The shortest of a range of lanes (the lowest index on a tie).
 *
 * @param s: the scenario
 * @param stage: a gui_stage_e value
 * @param first: first lane of the range
 * @param n: number of lanes
 *
 * @return the lane within the stage
 */
STATIC uint32_t scenario_shortest(sim_scenario_t* s, uint32_t stage, uint32_t first, uint32_t n) {
	uint32_t best = first;

	for (uint32_t lane = first + 1u; lane < (first + n); lane++) {
		if (scenario_lane(s, stage, lane)->count < scenario_lane(s, stage, best)->count) {
			best = lane;
		}
	}

	return best;
}

/**
 * @brief Appends a passenger at the tail of a lane and reports the move.
 *
 * @param s: the scenario
 * @param w: the update
 * @param slot: passenger slot
 * @param stage: a gui_stage_e value
 * @param lane: lane within the stage
 */
STATIC void scenario_join(sim_scenario_t* s, scenario_writer_t* w, uint32_t slot, uint32_t stage,
	uint32_t lane) {
	sim_lane_t* l = scenario_lane(s, stage, lane);
	sim_pax_t* p = &s->pax[slot];

	if (l->count >= (uint8_t)SIM_LANE_MAX) {
		return;					// cannot happen: a lane never holds more than a flight
	}

	l->pax[l->count] = (uint8_t)slot;
	l->count++;
	p->state = (uint8_t)SCENARIO_PAX_IN_LANE;
	p->location = GUI_LOCATION(stage, lane);
	scenario_put_moved(w, p->location, p->id);
}

/**
 * @brief Takes the passenger at a position out of a lane (the head's service ends with it).
 *
 * @param l: the lane
 * @param index: position, 0 for the head
 *
 * @return the passenger slot
 */
STATIC uint32_t scenario_take(sim_lane_t* l, uint32_t index) {
	uint32_t slot = l->pax[index];

	(void)memmove(&l->pax[index], &l->pax[index + 1u], (size_t)l->count - index - 1u);
	l->count--;
	if (index == 0u) {
		l->busy = false;
	}

	return slot;
}

/**
 * @brief Removes a passenger from the airport (boarded, sent away or sent back).
 *
 * @param s: the scenario
 * @param w: the update
 * @param slot: passenger slot, already taken out of its lane
 */
STATIC void scenario_leave(sim_scenario_t* s, scenario_writer_t* w, uint32_t slot) {
	s->pax[slot].state = (uint8_t)SCENARIO_PAX_GONE;
	scenario_put_moved(w, (uint8_t)GUI_LOCATION_REMOVED, s->pax[slot].id);
}

/**
 * @brief Removes every passenger of a lane.
 *
 * @param s: the scenario
 * @param w: the update
 * @param stage: a gui_stage_e value
 * @param lane: lane within the stage
 */
STATIC void scenario_clear(sim_scenario_t* s, scenario_writer_t* w, uint32_t stage, uint32_t lane) {
	sim_lane_t* l = scenario_lane(s, stage, lane);

	while (l->count > 0u) {
		scenario_leave(s, w, scenario_take(l, 0u));
	}
}

/**
 * @brief Draws a service time.
 *
 * @param s: the scenario
 * @param stage: a gui_stage_e value with a server
 * @param slot: the passenger served
 *
 * @return ticks, uniform over 0.25..1.75 times the stage's mean (fixed for the dropped
 * passenger, so that it is in a passport lane at the next snapshot)
 */
STATIC uint32_t scenario_service(sim_scenario_t* s, uint32_t stage, uint32_t slot) {
	uint32_t mean = SCENARIO_MEAN_BOARDING;

	switch (stage) {
	case GUI_STAGE_CHECKIN:
		if (slot == SCENARIO_DROP_SLOT) {
			return SCENARIO_DROP_CHECKIN;
		}
		mean = SCENARIO_MEAN_CHECKIN;
		break;
	case GUI_STAGE_PASSPORT:
		if (slot == SCENARIO_DROP_SLOT) {
			return SCENARIO_DROP_PASSPORT;
		}
		mean = SCENARIO_MEAN_PASSPORT;
		break;
	case GUI_STAGE_SECURITY:
		mean = SCENARIO_MEAN_SECURITY;
		break;
	default:
		break;
	}

	return (mean / 4u) + scenario_below(s, (mean * 3u) / 2u);
}

/**
 * @brief Whether the head of a lane may start service, and when.
 *
 * @param stage: a gui_stage_e value with a server
 * @param lane: lane within the stage
 * @param start: in: the earliest start; out: the start (boarding waits for T-40)
 * @param now: the tick the model is stepped to
 *
 * @return true when service starts at *start: check-in before T-60, boarding from T-40 to T-15
 */
STATIC bool scenario_may_start(uint32_t stage, uint32_t lane, uint32_t* start, uint32_t now) {
	bool allowed = true;

	switch (stage) {
	case GUI_STAGE_CHECKIN:
		allowed = *start < scenario_before(lane / 3u, SCENARIO_T_CLOSE);
		break;
	case GUI_STAGE_BOARDING:
		if (*start < scenario_before(lane, SCENARIO_T_BOARD)) {
			*start = scenario_before(lane, SCENARIO_T_BOARD);
		}
		allowed = (*start <= now) && (*start < scenario_before(lane, SCENARIO_T_GATE));
		break;
	default:
		break;
	}

	return allowed;
}

/**
 * @brief Sends a passenger on after service at a stage.
 *
 * @param s: the scenario
 * @param w: the update
 * @param slot: passenger slot, already taken out of its lane
 * @param stage: the stage it was served at
 * @param now: the tick the model is stepped to
 */
STATIC void scenario_route(sim_scenario_t* s, scenario_writer_t* w, uint32_t slot, uint32_t stage,
	uint32_t now) {
	uint32_t flight = slot / (uint32_t)SIM_PAX_PER_FLIGHT;

	switch (stage) {
	case GUI_STAGE_CHECKIN:
		scenario_join(s, w, slot, GUI_STAGE_PASSPORT,
			scenario_shortest(s, GUI_STAGE_PASSPORT, 0u, GUI_PASSPORT_LANES));
		break;
	case GUI_STAGE_PASSPORT:
		scenario_join(s, w, slot, GUI_STAGE_SECURITY,
			scenario_shortest(s, GUI_STAGE_SECURITY, 0u, GUI_SECURITY_LANES));
		break;
	case GUI_STAGE_SECURITY:
		if (now >= scenario_before(flight, SCENARIO_T_GATE)) {
			scenario_leave(s, w, slot);		// missed: sent back after security (SDD-08)
		} else {
			scenario_join(s, w, slot, GUI_STAGE_LOUNGE, flight);
		}
		break;
	default:
		scenario_leave(s, w, slot);			// boarded
		break;
	}
}

/**
 * @brief Serves the head of a lane until its service ends after @p now: each passenger served
 * moves on, and the next service starts when the previous one ended.
 *
 * @param s: the scenario
 * @param w: the update
 * @param stage: a gui_stage_e value with a server
 * @param lane: lane within the stage
 * @param now: the tick the model is stepped to
 */
STATIC void scenario_serve(sim_scenario_t* s, scenario_writer_t* w, uint32_t stage, uint32_t lane,
	uint32_t now) {
	sim_lane_t* l = scenario_lane(s, stage, lane);
	uint32_t free_at = now;

	while (l->count > 0u) {
		if (l->busy == false) {
			uint32_t start = free_at;
			if (scenario_may_start(stage, lane, &start, now) == false) {
				break;
			}
			l->busy = true;
			l->end = (tick_t)(start + scenario_service(s, stage, l->pax[0]));
		}
		if ((uint32_t)l->end > now) {
			break;
		}

		free_at = l->end;
		scenario_route(s, w, scenario_take(l, 0u), stage, now);
	}
}

/**
 * @brief Serves every lane of a stage.
 *
 * @param s: the scenario
 * @param w: the update
 * @param stage: a gui_stage_e value with a server
 * @param now: the tick the model is stepped to
 */
STATIC void scenario_serve_stage(sim_scenario_t* s, scenario_writer_t* w, uint32_t stage,
	uint32_t now) {
	for (uint32_t lane = 0u; lane < (uint32_t)scenario_stage_lanes[stage]; lane++) {
		scenario_serve(s, w, stage, lane, now);
	}
}

/**
 * @brief Moves passengers from a flight's gate waiting area into its boarding lane, one per
 * boarding join time due, each drawn at random (SDD-07); a join waits while the area is empty.
 *
 * @param s: the scenario
 * @param w: the update
 * @param flight: 0..SIM_FLIGHTS - 1
 * @param prev: the tick the model was stepped to before
 * @param now: the tick the model is stepped to
 */
STATIC void scenario_board_joins(sim_scenario_t* s, scenario_writer_t* w, uint32_t flight,
	uint32_t prev, uint32_t now) {
	uint32_t first = flight * (uint32_t)SIM_PAX_PER_FLIGHT;
	sim_lane_t* lounge = scenario_lane(s, GUI_STAGE_LOUNGE, flight);

	if (now >= scenario_before(flight, SCENARIO_T_GATE)) {
		s->pending_joins[flight] = 0u;
		return;
	}

	for (uint32_t k = 0u; k < (uint32_t)scenario_flights[flight].n; k++) {
		uint32_t join = s->pax[first + k].join;
		if ((join > prev) && (join <= now)) {
			s->pending_joins[flight]++;
		}
	}

	while ((s->pending_joins[flight] > 0u) && (lounge->count > 0u)) {
		uint32_t slot = scenario_take(lounge, scenario_below(s, lounge->count));
		scenario_join(s, w, slot, GUI_STAGE_BOARDING, flight);
		s->pending_joins[flight]--;
	}
}

/**
 * @brief Applies a flight's clean-up deadlines crossed in (prev, now]: check-in leftovers are sent
 * away at T-45, and the gate waiting area and the boarding lane are cleared at T-10.
 *
 * @param s: the scenario
 * @param w: the update
 * @param flight: 0..SIM_FLIGHTS - 1
 * @param prev: the tick the model was stepped to before
 * @param now: the tick the model is stepped to
 */
STATIC void scenario_deadlines(sim_scenario_t* s, scenario_writer_t* w, uint32_t flight,
	uint32_t prev, uint32_t now) {
	uint32_t send_away = scenario_before(flight, SCENARIO_T_SEND_AWAY);
	uint32_t clear = scenario_before(flight, SCENARIO_T_CLEAR);

	if ((send_away > prev) && (send_away <= now)) {
		for (uint32_t lane = 3u * flight; lane < ((3u * flight) + 3u); lane++) {
			scenario_clear(s, w, GUI_STAGE_CHECKIN, lane);
		}
	}
	if ((clear > prev) && (clear <= now)) {
		scenario_clear(s, w, GUI_STAGE_LOUNGE, flight);
		scenario_clear(s, w, GUI_STAGE_BOARDING, flight);
	}
}

/**
 * @brief Steps the model to a tick, reporting every change in an update.
 *
 * @param s: the scenario
 * @param w: the update
 * @param now: the tick to step to
 * @param no_arrivals: a snapshot follows this update, or the model freezes after it, so no
 * passenger is created now (one created now would still be walking, absent from a snapshot)
 */
STATIC void scenario_step(sim_scenario_t* s, scenario_writer_t* w, uint32_t now,
	bool no_arrivals) {
	uint32_t prev = s->model_tick;

	// Passengers created at the previous step reach the check-in hall
	for (uint32_t slot = 0u; slot < (uint32_t)SIM_PAX; slot++) {
		if (s->pax[slot].state == (uint8_t)SCENARIO_PAX_WALKING) {
			uint32_t group = slot / (uint32_t)SIM_PAX_PER_FLIGHT;
			scenario_join(s, w, slot, GUI_STAGE_CHECKIN,
				scenario_shortest(s, GUI_STAGE_CHECKIN, 3u * group, 3u));
		}
	}

	// Arrivals
	for (uint32_t slot = 0u; (slot < (uint32_t)SIM_PAX) && (no_arrivals == false); slot++) {
		sim_pax_t* p = &s->pax[slot];
		if ((p->state == (uint8_t)SCENARIO_PAX_WAITING) && ((uint32_t)p->arrival <= now)) {
			gui_element_t e = {0};
			p->state = (uint8_t)SCENARIO_PAX_WALKING;
			p->id = s->next_id;
			s->next_id++;
			e.type = (uint8_t)GUI_ELEMENT_PASSENGER_CREATED;
			e.flight_id = scenario_flights[slot / (uint32_t)SIM_PAX_PER_FLIGHT].id;
			e.passenger_id = p->id;
			scenario_put(w, &e);
			if (slot == SCENARIO_DROP_SLOT) {
				s->drop = true;
			}
		}
	}

	scenario_serve_stage(s, w, GUI_STAGE_CHECKIN, now);
	scenario_serve_stage(s, w, GUI_STAGE_PASSPORT, now);
	scenario_serve_stage(s, w, GUI_STAGE_SECURITY, now);
	for (uint32_t flight = 0u; flight < (uint32_t)SIM_FLIGHTS; flight++) {
		scenario_board_joins(s, w, flight, prev, now);
	}
	scenario_serve_stage(s, w, GUI_STAGE_BOARDING, now);
	for (uint32_t flight = 0u; flight < (uint32_t)SIM_FLIGHTS; flight++) {
		scenario_deadlines(s, w, flight, prev, now);
	}

	s->model_tick = (tick_t)now;
}

/**
 * @brief Builds the update of the current step (flights at time 0, then the model's changes).
 *
 * @param s: the scenario
 * @param step_ms: scenario time of the step
 * @param out: the datagram
 * @param cap: room in @p out
 *
 * @return its length, or 0 when nothing changed or the update is the one dropped (its seq is
 * consumed all the same)
 */
STATIC size_t scenario_update(sim_scenario_t* s, uint32_t step_ms, uint8_t* out, size_t cap) {
	scenario_writer_t w = {out, cap, 0u, false};

	for (uint32_t flight = 0u; flight < (uint32_t)SIM_FLIGHTS; flight++) {
		if ((s->announced[flight] == false) && (scenario_announced_at(flight, s->tick) == true)) {
			scenario_put_flight(&w, flight);
			s->announced[flight] = true;
		}
	}
	if (step_ms <= SIM_QUIET_MS) {
		bool no_arrivals = ((step_ms > 0u) && ((step_ms % SIM_SNAPSHOT_MS) == 0u))
			|| (step_ms == SIM_QUIET_MS);
		scenario_step(s, &w, s->tick, no_arrivals);
	}
	if ((w.count == 0u) && (w.overflow == false)) {
		return 0;
	}

	uint16_t seq = s->seq;
	s->seq++;
	if (s->drop == true) {
		s->drop = false;
		return 0;
	}

	return scenario_finish(&w, (uint8_t)GUI_PACKET_UPDATE, seq, s->tick);
}

/**
 * @brief Builds a snapshot: every flight not yet departed (CREATED then ASSIGNED), then every
 * passenger in a lane, lane by lane, head to tail.
 *
 * @param s: the scenario
 * @param out: the datagram
 * @param cap: room in @p out
 *
 * @return its length
 */
STATIC size_t scenario_snapshot(sim_scenario_t* s, uint8_t* out, size_t cap) {
	scenario_writer_t w = {out, cap, 0u, false};

	for (uint32_t flight = 0u; flight < (uint32_t)SIM_FLIGHTS; flight++) {
		if ((s->announced[flight] == true) && ((uint32_t)s->tick < scenario_before(flight, 0u))) {
			scenario_put_flight(&w, flight);
		}
	}
	for (uint32_t index = 0u; index < (uint32_t)SIM_LANES; index++) {
		const sim_lane_t* l = &s->lanes[index];
		for (uint32_t i = 0u; i < (uint32_t)l->count; i++) {
			const sim_pax_t* p = &s->pax[l->pax[i]];
			scenario_put_moved(&w, p->location, p->id);
		}
	}

	uint16_t seq = s->seq;
	s->seq++;
	return scenario_finish(&w, (uint8_t)GUI_PACKET_SNAPSHOT, seq, s->tick);
}

/**
 * @brief Builds a heartbeat.
 *
 * @param s: the scenario
 * @param out: the datagram
 * @param cap: room in @p out
 *
 * @return its length
 */
STATIC size_t scenario_heartbeat(const sim_scenario_t* s, uint8_t* out, size_t cap) {
	scenario_writer_t w = {out, cap, 0u, false};

	return scenario_finish(&w, (uint8_t)GUI_PACKET_HEARTBEAT, 0u, s->tick);
}

/**
 * @brief Draws a passenger's arrival tick (iteration 1 profile: 12.5 % early, 75 % rush, 12.5 %
 * late), or the scripted one of the dropped passenger and of the latecomers.
 *
 * @param s: the scenario
 * @param flight: 0..SIM_FLIGHTS - 1
 * @param k: passenger within the flight
 *
 * @return the tick
 */
STATIC uint32_t scenario_draw_arrival(sim_scenario_t* s, uint32_t flight, uint32_t k) {
	uint32_t from = SCENARIO_T_RUSH;
	uint32_t to = SCENARIO_T_LATE;
	uint32_t phase = scenario_below(s, 8u);

	if ((flight == SCENARIO_DROP_FLIGHT) && (k == 0u)) {
		return SCENARIO_DROP_ARRIVAL;
	}
	if ((flight == SCENARIO_LATE_FLIGHT) && (k >= 1u) && (k <= SCENARIO_LATE_COUNT)) {
		return scenario_before(flight, SCENARIO_LATE_FROM) + ((k - 1u) * SCENARIO_LATE_GAP);
	}

	if (phase == 0u) {
		from = SCENARIO_T_OPEN;
		to = SCENARIO_T_RUSH;
	} else if (phase == 7u) {
		from = SCENARIO_T_LATE;
		to = SCENARIO_T_CLOSE;
	} else {
		// rush
	}

	return scenario_before(flight, from) + scenario_below(s, (from - to) * SCENARIO_MIN);
}

/**
 * @brief Draws one of a flight's boarding join times (66.7 % over T-50..T-40, 33.3 % over
 * T-40..T-15).
 *
 * @param s: the scenario
 * @param flight: 0..SIM_FLIGHTS - 1
 *
 * @return the tick
 */
STATIC uint32_t scenario_draw_join(sim_scenario_t* s, uint32_t flight) {
	if (scenario_below(s, 3u) < 2u) {
		return scenario_before(flight, SCENARIO_T_LINEUP)
			+ scenario_below(s, (SCENARIO_T_LINEUP - SCENARIO_T_BOARD) * SCENARIO_MIN);
	}

	return scenario_before(flight, SCENARIO_T_BOARD)
		+ scenario_below(s, (SCENARIO_T_BOARD - SCENARIO_T_GATE) * SCENARIO_MIN);
}


/* Public functions ----------------------------------------------------------*/
void sim_scenario_init(sim_scenario_t* scenario) {
	(void)memset(scenario, 0, sizeof(*scenario));
	scenario->rng = SCENARIO_SEED;
	scenario->next_id = 1u;

	for (uint32_t flight = 0u; flight < (uint32_t)SIM_FLIGHTS; flight++) {
		for (uint32_t k = 0u; k < (uint32_t)scenario_flights[flight].n; k++) {
			sim_pax_t* p = &scenario->pax[(flight * (uint32_t)SIM_PAX_PER_FLIGHT) + k];
			p->state = (uint8_t)SCENARIO_PAX_WAITING;
			p->arrival = (tick_t)scenario_draw_arrival(scenario, flight, k);
			p->join = (tick_t)scenario_draw_join(scenario, flight);
		}
	}
}

size_t sim_scenario_next(sim_scenario_t* scenario, uint32_t t_ms, uint8_t* out, size_t cap) {
	while ((scenario->done == false) && (scenario->next_ms <= t_ms)) {
		uint32_t step_ms = scenario->next_ms;
		size_t len = 0;

		switch (scenario->phase) {
		case SCENARIO_PHASE_UPDATE:
			scenario->phase = (uint8_t)SCENARIO_PHASE_SNAPSHOT;
			scenario->tick = scenario_tick_at(step_ms);
			len = scenario_update(scenario, step_ms, out, cap);
			break;
		case SCENARIO_PHASE_SNAPSHOT:
			scenario->phase = (uint8_t)SCENARIO_PHASE_HEARTBEAT;
			if ((step_ms > 0u) && ((step_ms % SIM_SNAPSHOT_MS) == 0u)) {
				len = scenario_snapshot(scenario, out, cap);
			}
			if (step_ms >= SIM_END_MS) {
				scenario->done = true;
			}
			break;
		default:
			scenario->phase = (uint8_t)SCENARIO_PHASE_UPDATE;
			if ((scenario->sent_any == false)
				|| ((step_ms - scenario->last_sent_ms) >= (uint32_t)GUI_HEARTBEAT_MS)) {
				len = scenario_heartbeat(scenario, out, cap);
			}
			scenario->next_ms += SIM_STEP_MS;
			break;
		}

		if (len > 0u) {
			scenario->sent_any = true;
			scenario->last_sent_ms = step_ms;
			return len;
		}
	}

	return 0;
}

bool sim_scenario_done(const sim_scenario_t* scenario) {
	return scenario->done;
}

uint32_t sim_scenario_duration_ms(void) {
	return SIM_END_MS;
}
