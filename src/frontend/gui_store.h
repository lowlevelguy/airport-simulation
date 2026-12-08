#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "gui_protocol.h"


/**
 * The front end's copy of the airport, built only from what the wire says (docs/gui/plan.md,
 * section 6). Updates apply on top of it; a snapshot replaces it and drops whatever it omits.
 * Pure C: no socket, no clock, no graphics. Everything derived (flight state, missed flags,
 * counts) lives in gui_derive; the sticky `missed` flag is stored here but written there.
 */

/* Constants -------------------------------------------------------------------------------------*/
// Capacities the views are hand-fitted to (docs/gui/frontend-plan.md, sections 4 and 6.2)
#define GUI_FLIGHTS				4		// active departing flights = gates = tag slots 0..3
#define GUI_GATES				4
#define GUI_CHECKIN_LANES		12		// 3 per flight: lanes 3 * group .. 3 * group + 2
#define GUI_PASSPORT_LANES		6
#define GUI_SECURITY_LANES		4
#define GUI_LANES				30		// lane records over all stages, see gui_store_lane_index()
#define GUI_MAX_PAX				240		// 4 flights of at most 60 passengers
#define GUI_STORE_FLIGHTS		8		// flight records: active ones plus created ones
										// not assigned yet
#define GUI_STORE_AIRCRAFT		16		// aircraft records: live departures plus arrivals

#define GUI_SLOT_UNKNOWN		8u		// tag slot of a passenger whose flight is not known
#define GUI_LOC_UNROUTED		0xFEu	// created, not routed to a lane yet (never on the wire)

// Check-in closes this many ticks before departure: gui_derive's GUI_T_CHECKIN_CLOSE (asserted
// equal there), repeated here because gui_store.h cannot include gui_derive.h
#define GUI_STORE_T_CHECKIN_CLOSE	((int32_t)(60 * (60000 / SIMULATION_MS_PER_TICK)))


/* Types -----------------------------------------------------------------------------------------*/
/**
 * Stage of a location (its low nibble): the values are the wire stages of gui_protocol.h
 * (gui_stage_e). The front end's CHECKIN and LOUNGE names are kept as aliases of CHECK_IN and
 * GATE_WAITING; COUNT is one past the last stage.
 */
#define GUI_STAGE_CHECKIN	GUI_STAGE_CHECK_IN
#define GUI_STAGE_LOUNGE	GUI_STAGE_GATE_WAITING
#define GUI_STAGE_COUNT		((int)GUI_STAGE_BOARDING + 1)

typedef struct {
	bool used;
	uint8_t id;					// wire flight_id
	tick_t departure;			// wire departure_tick
	bool assigned;				// a FLIGHT_ASSIGNED was received
	uint8_t group;				// check-in lanes 3 * group .. 3 * group + 2
	uint8_t gate;				// also the tag slot
	uint16_t boarded;			// left from the head of its boarding lane (seen by this front end)
	uint16_t missed_gone;		// left while marked missed (seen by this front end)
} gui_flight_t;

typedef struct {
	bool used;
	uint8_t flight_id;			// wire flight_id (departure or arrival range)
	uint8_t phase;				// a gui_aircraft_phase_e value
	uint8_t duration_code;		// planned phase duration / GUI_AIRCRAFT_DURATION_TICKS_PER_CODE; 0 = unknown
	tick_t phase_start;			// tick of the packet that reported the current phase
} gui_aircraft_t;

typedef struct {
	bool used;
	uint16_t id;				// run-unique passenger_id
	bool flight_known;
	uint8_t flight_id;			// valid when flight_known
	uint8_t slot;				// tag slot 0..3, or GUI_SLOT_UNKNOWN; kept when the flight goes
	uint8_t location;			// wire location, or GUI_LOC_UNROUTED
	bool joined_known;			// whether `joined` is known (false when first seen in a snapshot)
	tick_t joined;				// tick of the packet that put it in its current lane
	bool missed;				// sticky, written by gui_derive_update()
	bool from_snapshot;			// first learnt from a snapshot, not from a PASSENGER_CREATED
	bool survived_snapshot;		// unrouted, kept once by a snapshot that could not list it
} gui_pax_t;

typedef struct {
	uint8_t count;
	uint8_t pax[GUI_MAX_PAX];	// indices into gui_store_t.pax, head (index 0) to tail
} gui_lane_t;

typedef struct {
	gui_flight_t flights[GUI_STORE_FLIGHTS];
	gui_aircraft_t aircraft[GUI_STORE_AIRCRAFT];
	gui_pax_t pax[GUI_MAX_PAX];
	gui_lane_t lanes[GUI_LANES];
	gui_seq_tracker_t seq;		// dropped-packet counter (updates and snapshots only)
	bool have_tick;
	tick_t tick;				// tick of the last accepted packet of any kind
	uint32_t packets;			// accepted datagrams of any kind
	uint32_t rejected;			// discarded datagrams (bad header or element)
	uint32_t ignored;			// elements ignored: unknown passenger, bad location, full table
	uint32_t exits[GUI_STAGE_COUNT];	// cumulative update moves out of each stage (flow meters)
	bool aircraft_capable;		// last snapshot carried GUI_CAPABILITY_AIRCRAFT
} gui_store_t;


/* Function prototypes----------------------------------------------------------------------------*/
/**
 * @brief Empties the store.
 *
 * @param store: the store
 */
void gui_store_init(gui_store_t* store);

/**
 * @brief Decodes one datagram and applies it.
 *
 * @param store: the store
 * @param buf: the datagram
 * @param len: its length in bytes
 * @param out_header: filled with the header on success; may be NULL
 *
 * @return GUI_PROTOCOL_OK, or why the whole datagram was discarded (nothing is applied then)
 *
 * @details Every element is decoded before any is applied. An update applies on top of the
 * stored state: FLIGHT_CREATED adds or refreshes a flight; FLIGHT_ASSIGNED sets its group and
 * gate and evicts any other flight holding that gate; PASSENGER_CREATED adds an unrouted
 * passenger; PASSENGER_MOVED appends a known passenger at the tail of a lane (or removes it on
 * GUI_LOCATION_REMOVED, counting `boarded` or `missed_gone`). A move for an unknown passenger,
 * or to a stage or lane out of range, is ignored. A snapshot replaces the stored state: flights
 * and passengers it omits are removed; a passenger first seen in it takes its flight from its
 * check-in lane group (gui_store_flight_of_group() at the snapshot's tick) or gate, or
 * GUI_SLOT_UNKNOWN. A snapshot clears every flight's assignment first (its FLIGHT_ASSIGNED
 * elements set them again) and keeps `boarded` and `missed_gone` of the flights it lists; a new
 * flight in a full table evicts one the snapshot has not listed (unassigned before it first).
 * Snapshots list passengers by their lanes only, so an unrouted passenger cannot be listed: a
 * snapshot keeps one it did not list once (`survived_snapshot`), and removes it at the next one
 * if it is still unrouted then (a whole snapshot period without being routed means the back end
 * has dropped it). A `seq` behind the expected one (by half the range or more) is a sender
 * restart: the dropped counter restarts its tracking there and counts nothing. Any accepted
 * packet sets `tick`.
 */
gui_protocol_status_e gui_store_apply(gui_store_t* store, const uint8_t* buf, size_t len,
	gui_header_t* out_header);

/**
 * @brief Number of lanes of a stage.
 *
 * @param stage: a gui_stage_e value
 *
 * @return 12, 6, 4, 4 or 4; 0 for an unknown stage
 */
uint8_t gui_store_stage_lanes(uint8_t stage);

/**
 * @brief Index of a lane record in gui_store_t.lanes.
 *
 * @param stage: a gui_stage_e value
 * @param lane: lane within the stage
 *
 * @return 0..GUI_LANES - 1, or -1 when the stage or the lane is out of range
 */
int32_t gui_store_lane_index(uint8_t stage, uint8_t lane);

/**
 * @brief Lane record of a stage and lane.
 *
 * @param store: the store
 * @param stage: a gui_stage_e value
 * @param lane: lane within the stage
 *
 * @return the lane, or NULL when out of range
 */
const gui_lane_t* gui_store_lane(const gui_store_t* store, uint8_t stage, uint8_t lane);

/**
 * @brief Finds a passenger by run-unique ID.
 *
 * @param store: the store
 * @param id: passenger_id
 *
 * @return its index in gui_store_t.pax, or -1
 */
int32_t gui_store_find_pax(const gui_store_t* store, uint16_t id);

/**
 * @brief Position of a passenger in its lane.
 *
 * @param store: the store
 * @param pax_index: index in gui_store_t.pax
 *
 * @return 0 for the head, or -1 when the passenger is unrouted or unused
 */
int32_t gui_store_pax_position(const gui_store_t* store, int32_t pax_index);

/**
 * @brief Finds a flight by wire ID.
 *
 * @param store: the store
 * @param flight_id: wire flight_id
 *
 * @return its index in gui_store_t.flights, or -1
 */
int32_t gui_store_find_flight(const gui_store_t* store, uint8_t flight_id);

/**
 * @brief The assigned flight that holds a gate (tag slot).
 *
 * @param store: the store
 * @param gate: 0..GUI_GATES - 1
 *
 * @return its index in gui_store_t.flights, or -1
 */
int32_t gui_store_flight_at_gate(const gui_store_t* store, uint8_t gate);

/**
 * @brief The assigned flight a check-in lane group serves at a tick.
 *
 * @param store: the store
 * @param group: check-in lane group (lane / 3)
 * @param now: the current tick
 *
 * @return its index in gui_store_t.flights, or -1 when no assigned flight holds the group
 *
 * @details Two flights may hold one group (the next one is assigned before the previous one
 * departs). The group serves, among them, the one with the earliest departure whose check-in has
 * not closed yet (more than GUI_STORE_T_CHECKIN_CLOSE ticks before departure); when none is
 * still open, the one with the latest departure. Used by the store (the flight of a passenger
 * first seen in a check-in lane) and by gui_derive (check-in server LEDs).
 */
int32_t gui_store_flight_of_group(const gui_store_t* store, uint8_t group, tick_t now);

/**
 * @brief Writes a deterministic text summary of the store, for tests: the last tick, the dropped
 * counter, one line per flight (in table order) and one line per non-empty lane listing its
 * passenger IDs head to tail, each with its slot and an 'M' when missed.
 *
 * @param store: the store
 * @param out: the buffer
 * @param cap: its size in bytes (the text is truncated to fit and always terminated)
 *
 * @return the length of the text written
 */
size_t gui_store_dump(const gui_store_t* store, char* out, size_t cap);
