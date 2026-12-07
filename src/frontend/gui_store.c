/* Includes ------------------------------------------------------------------*/
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "gui_store.h"


/* Macros --------------------------------------------------------------------*/
#ifndef BUILD_TESTING
#define STATIC static
#else
#define STATIC
#endif

#define STORE_GROUPS		(GUI_CHECKIN_LANES / 3u)	// check-in lane groups, one per flight
#define STORE_NO_LOCATION	GUI_LOCATION_REMOVED		// "no previous location" in a snapshot
#define STORE_SEQ_BACKWARDS	(0x8000u)					// seq this far behind: a sender restart


/* Types ---------------------------------------------------------------------*/
/** Book-keeping of the snapshot being applied (indices as in gui_store_t). */
typedef struct {
	bool pax_seen[GUI_MAX_PAX];				// listed by the snapshot
	uint8_t pax_old_location[GUI_MAX_PAX];	// location before it, STORE_NO_LOCATION if new
	bool flight_seen[GUI_STORE_FLIGHTS];	// listed by the snapshot
	bool flight_was_assigned[GUI_STORE_FLIGHTS];	// assigned before it
	bool aircraft_seen[GUI_STORE_AIRCRAFT];	// listed by the snapshot
} store_snapshot_t;


/* Private variables ---------------------------------------------------------*/
// Lanes per stage, and where each stage's records start in gui_store_t.lanes
STATIC const uint8_t store_lanes[GUI_STAGE_COUNT] = {
	GUI_CHECKIN_LANES, GUI_PASSPORT_LANES, GUI_SECURITY_LANES, GUI_GATES, GUI_GATES, GUI_GATES,
};
STATIC const uint8_t store_first[GUI_STAGE_COUNT] = {0, 12, 18, 22, 26, 30};

// Scratch of gui_store_apply() for a snapshot: the front end applies one datagram at a time
STATIC store_snapshot_t store_snap;

_Static_assert(GUI_CHECKIN_LANES + GUI_PASSPORT_LANES + GUI_SECURITY_LANES + (3 * GUI_GATES)
	== GUI_LANES, "lane records must cover every stage");
_Static_assert(GUI_MAX_PAX <= 255, "lanes hold passenger indices as uint8_t");


/* Private functions ---------------------------------------------------------*/
/**
 * @brief Mutable lane record of a wire location.
 *
 * @param store: the store
 * @param location: a wire location (GUI_LOC_UNROUTED and GUI_LOCATION_REMOVED give NULL)
 *
 * @return the lane, or NULL when the location is not a lane
 */
STATIC gui_lane_t* store_lane_at(gui_store_t* store, uint8_t location) {
	int32_t index = gui_store_lane_index(GUI_LOCATION_STAGE(location),
		GUI_LOCATION_LANE(location));

	if (index < 0) {
		return NULL;
	}

	return &store->lanes[index];
}

/**
 * @brief Takes a passenger out of the lane it stands in; the ones behind it move up.
 *
 * @param store: the store
 * @param pax_index: index in gui_store_t.pax
 *
 * @return its position in the lane before (0 for the head), or -1 when it was in no lane
 */
STATIC int32_t store_lane_take(gui_store_t* store, int32_t pax_index) {
	gui_lane_t* lane = store_lane_at(store, store->pax[pax_index].location);
	if (lane == NULL) {
		return -1;
	}

	for (int32_t i = 0; i < (int32_t)lane->count; i++) {
		if ((int32_t)lane->pax[i] == pax_index) {
			for (int32_t j = i + 1; j < (int32_t)lane->count; j++) {
				lane->pax[j - 1] = lane->pax[j];
			}
			lane->count--;
			return i;
		}
	}

	return -1;
}

/**
 * @brief Appends a passenger at the tail of a lane and records its new location.
 *
 * @param store: the store
 * @param pax_index: index in gui_store_t.pax (in no lane)
 * @param location: a valid lane location
 */
STATIC void store_lane_append(gui_store_t* store, int32_t pax_index, uint8_t location) {
	gui_lane_t* lane = store_lane_at(store, location);
	if (lane == NULL) {
		return;
	}

	// Cannot overflow: a lane holds GUI_MAX_PAX indices and each passenger stands in one lane
	lane->pax[lane->count] = (uint8_t)pax_index;
	lane->count++;
	store->pax[pax_index].location = location;
}

/**
 * @brief Allocates a passenger record: unrouted, flight unknown, not missed.
 *
 * @param store: the store
 * @param id: passenger_id
 *
 * @return its index in gui_store_t.pax, or -1 when the table is full
 */
STATIC int32_t store_pax_alloc(gui_store_t* store, uint16_t id) {
	for (int32_t i = 0; i < GUI_MAX_PAX; i++) {
		gui_pax_t* p = &store->pax[i];
		if (p->used == false) {
			(void)memset(p, 0, sizeof(*p));
			p->used = true;
			p->id = id;
			p->slot = GUI_SLOT_UNKNOWN;
			p->location = GUI_LOC_UNROUTED;
			return i;
		}
	}

	return -1;
}

/**
 * @brief Tag slot of a flight: its gate when assigned.
 *
 * @param store: the store
 * @param flight_id: wire flight_id
 *
 * @return the gate, or GUI_SLOT_UNKNOWN when the flight is not stored or not assigned
 */
STATIC uint8_t store_flight_slot(const gui_store_t* store, uint8_t flight_id) {
	int32_t fi = gui_store_find_flight(store, flight_id);

	if ((fi < 0) || (store->flights[fi].assigned == false)) {
		return GUI_SLOT_UNKNOWN;
	}

	return store->flights[fi].gate;
}

/**
 * @brief Signed difference of two wire ticks, modulo 2^16 (as gui_tick_diff(), which lives in
 * gui_derive).
 *
 * @param a: a tick
 * @param b: a tick
 *
 * @return a - b in -32768..32767
 */
STATIC int32_t store_tick_diff(tick_t a, tick_t b) {
	uint16_t d = (uint16_t)(a - b);

	if (d >= 0x8000u) {
		return (int32_t)d - 0x10000;
	}

	return (int32_t)d;
}

/**
 * @brief The flight a passenger first seen in a snapshot belongs to, from where it stands.
 *
 * @param store: the store
 * @param location: a valid lane location
 *
 * @return index of the assigned flight that the check-in lane group serves at the snapshot's
 * tick (gui_store_flight_of_group()), or of the one listed by this snapshot that holds the gate;
 * -1 for the shared passport and security lanes, or when there is no such flight
 *
 * @note A snapshot clears every assignment when it starts, so an assigned flight is one this
 * snapshot has assigned.
 */
STATIC int32_t store_flight_of_lane(const gui_store_t* store, uint8_t location) {
	uint8_t stage = GUI_LOCATION_STAGE(location);
	uint8_t lane = GUI_LOCATION_LANE(location);

	if (stage == (uint8_t)GUI_STAGE_CHECKIN) {
		return gui_store_flight_of_group(store, (uint8_t)(lane / 3u), store->tick);
	}
	if ((stage != (uint8_t)GUI_STAGE_LOUNGE) && (stage != (uint8_t)GUI_STAGE_BOARDING)) {
		return -1;
	}

	for (int32_t i = 0; i < GUI_STORE_FLIGHTS; i++) {
		const gui_flight_t* f = &store->flights[i];
		if ((f->used == true) && (f->assigned == true) && (store_snap.flight_seen[i] == true)
			&& (f->gate == lane)) {
			return i;
		}
	}

	return -1;
}

/**
 * @brief The record a new flight takes when the table is full during a snapshot: one the
 * snapshot has not listed, preferring one that was unassigned before the snapshot.
 *
 * @param store: the store
 *
 * @return its index in gui_store_t.flights, or -1 when the snapshot has listed every record
 */
STATIC int32_t store_flight_unlisted(const gui_store_t* store) {
	int32_t was_assigned = -1;

	for (int32_t i = 0; i < GUI_STORE_FLIGHTS; i++) {
		if ((store->flights[i].used == false) || (store_snap.flight_seen[i] == true)) {
			continue;
		}
		if (store_snap.flight_was_assigned[i] == false) {
			return i;
		}
		if (was_assigned < 0) {
			was_assigned = i;
		}
	}

	return was_assigned;
}

/**
 * @brief Applies FLIGHT_CREATED: adds a flight, or refreshes the departure of a known one.
 *
 * @param store: the store
 * @param e: the element
 * @param snapshot: whether it comes from a snapshot
 *
 * @details A new flight takes a free record. With a full table, a snapshot first evicts a flight
 * it has not listed (store_flight_unlisted()), which its end would drop anyway; otherwise the
 * first unassigned flight is evicted, and the new one is ignored if every record is assigned.
 */
STATIC void store_flight_created(gui_store_t* store, const gui_element_t* e, bool snapshot) {
	int32_t fi = gui_store_find_flight(store, e->flight_id);

	if (fi < 0) {
		for (int32_t i = 0; (i < GUI_STORE_FLIGHTS) && (fi < 0); i++) {
			if (store->flights[i].used == false) {
				fi = i;
			}
		}
		if ((fi < 0) && (snapshot == true)) {
			fi = store_flight_unlisted(store);
		}
		for (int32_t i = 0; (i < GUI_STORE_FLIGHTS) && (fi < 0); i++) {
			if (store->flights[i].assigned == false) {
				fi = i;
			}
		}
		if (fi < 0) {
			store->ignored++;
			return;
		}
		(void)memset(&store->flights[fi], 0, sizeof(store->flights[fi]));
		store->flights[fi].used = true;
		store->flights[fi].id = e->flight_id;
	}

	store->flights[fi].departure = e->departure_tick;
	if (snapshot == true) {
		store_snap.flight_seen[fi] = true;
	}
}

/**
 * @brief Applies FLIGHT_ASSIGNED: sets the group and gate of a known flight, evicts any other
 * flight holding that gate and gives the flight's passengers the gate as their tag slot.
 *
 * @param store: the store
 * @param e: the element
 * @param snapshot: whether it comes from a snapshot
 */
STATIC void store_flight_assigned(gui_store_t* store, const gui_element_t* e, bool snapshot) {
	int32_t fi = gui_store_find_flight(store, e->flight_id);

	if ((fi < 0) || (e->check_in_group >= STORE_GROUPS) || (e->gate >= GUI_GATES)) {
		store->ignored++;
		return;
	}

	for (int32_t i = 0; i < GUI_STORE_FLIGHTS; i++) {
		gui_flight_t* other = &store->flights[i];
		if ((i != fi) && (other->used == true) && (other->assigned == true)
			&& (other->gate == e->gate)) {
			other->used = false;
		}
	}

	gui_flight_t* f = &store->flights[fi];
	f->assigned = true;
	f->group = e->check_in_group;
	f->gate = e->gate;
	if (snapshot == true) {
		store_snap.flight_seen[fi] = true;
	}

	for (int32_t i = 0; i < GUI_MAX_PAX; i++) {
		gui_pax_t* p = &store->pax[i];
		if ((p->used == true) && (p->flight_known == true) && (p->flight_id == f->id)) {
			p->slot = f->gate;
		}
	}
}

/**
 * @brief Applies PASSENGER_CREATED: adds an unrouted passenger, or sets the flight of a known
 * one.
 *
 * @param store: the store
 * @param e: the element
 * @param snapshot: whether it comes from a snapshot (the passenger counts as listed)
 */
STATIC void store_pax_created(gui_store_t* store, const gui_element_t* e, bool snapshot) {
	int32_t pi = gui_store_find_pax(store, e->passenger_id);

	if (pi < 0) {
		pi = store_pax_alloc(store, e->passenger_id);
		if (pi < 0) {
			store->ignored++;
			return;
		}
	}

	gui_pax_t* p = &store->pax[pi];
	/* Arriving passengers have no flight record (their flight is an aircraft record); a
	 * departure passenger's flight was created before them. The ID range alone cannot tell
	 * them apart: the synthetic feed numbers departures FL104, FL207, ... */
	p->arriving = (gui_store_find_flight(store, e->flight_id) < 0);
	p->flight_known = true;
	p->flight_id = e->flight_id;
	p->slot = store_flight_slot(store, e->flight_id);
	if (snapshot == true) {
		store_snap.pax_seen[pi] = true;
	}
}

/**
 * @brief Removes a passenger from its lane and the table, counting what its leaving means.
 *
 * @param store: the store
 * @param pax_index: index in gui_store_t.pax
 *
 * @details Leaving from the head of a boarding lane while not missed counts `boarded` of its
 * flight; leaving while missed counts `missed_gone` (both only if the flight record exists).
 * Leaving a lane counts an exit of its stage.
 */
STATIC void store_pax_remove(gui_store_t* store, int32_t pax_index) {
	gui_pax_t* p = &store->pax[pax_index];
	uint8_t stage = GUI_LOCATION_STAGE(p->location);
	int32_t position = store_lane_take(store, pax_index);

	if (position >= 0) {
		store->exits[stage]++;
	}

	int32_t fi = -1;
	if (p->flight_known == true) {
		fi = gui_store_find_flight(store, p->flight_id);
	}
	if (fi >= 0) {
		if (p->missed == true) {
			store->flights[fi].missed_gone++;
		} else if ((stage == (uint8_t)GUI_STAGE_BOARDING) && (position == 0)) {
			store->flights[fi].boarded++;
		} else {
			// left from elsewhere (went home): not counted
		}
	}

	p->used = false;
}

/**
 * @brief Applies PASSENGER_MOVED of an update: the passenger goes to the tail of the lane (even
 * its own), or leaves on GUI_LOCATION_REMOVED.
 *
 * @param store: the store
 * @param e: the element
 */
STATIC void store_pax_moved(gui_store_t* store, const gui_element_t* e) {
	int32_t pi = gui_store_find_pax(store, e->passenger_id);

	if (pi < 0) {
		store->ignored++;
		return;
	}
	if (e->location == GUI_LOCATION_REMOVED) {
		store_pax_remove(store, pi);
		return;
	}
	if (store_lane_at(store, e->location) == NULL) {
		store->ignored++;
		return;
	}

	gui_pax_t* p = &store->pax[pi];
	uint8_t old_stage = GUI_LOCATION_STAGE(p->location);
	if ((store_lane_take(store, pi) >= 0) && (old_stage != GUI_LOCATION_STAGE(e->location))) {
		store->exits[old_stage]++;
	}

	store_lane_append(store, pi, e->location);
	p->joined = store->tick;
	p->joined_known = true;
}

/**
 * @brief Applies PASSENGER_MOVED of a snapshot: the passenger is placed at the tail of its lane.
 *
 * @param store: the store
 * @param e: the element
 *
 * @details A removal, a bad lane or a second listing of the same passenger is ignored. A
 * passenger first seen here takes its flight from its check-in lane group or gate.
 */
STATIC void store_pax_listed(gui_store_t* store, const gui_element_t* e) {
	if ((e->location == GUI_LOCATION_REMOVED) || (store_lane_at(store, e->location) == NULL)) {
		store->ignored++;
		return;
	}

	int32_t pi = gui_store_find_pax(store, e->passenger_id);
	if ((pi >= 0) && (store->pax[pi].location != GUI_LOC_UNROUTED)) {
		store->ignored++;	// already placed by this snapshot: keeps its first place
		return;
	}

	if (pi < 0) {
		pi = store_pax_alloc(store, e->passenger_id);
		if (pi < 0) {
			store->ignored++;
			return;
		}

		store->pax[pi].from_snapshot = true;
		/* Snapshot-first-seen in the deplane lane is certainly arriving; in shared lanes
		 * the snapshot cannot tell, so it stays a departure until an update says otherwise
		 * (its CREATED element is not in snapshots). */
		store->pax[pi].arriving =
			(GUI_LOCATION_STAGE(e->location) == (uint8_t)GUI_STAGE_DEPLANE);
		int32_t fi = store_flight_of_lane(store, e->location);
		if (fi >= 0) {
			store->pax[pi].flight_known = true;
			store->pax[pi].flight_id = store->flights[fi].id;
			store->pax[pi].slot = store->flights[fi].gate;
		}
	}

	store_lane_append(store, pi, e->location);
	store_snap.pax_seen[pi] = true;
}

/**
 * @brief Starts applying a snapshot: lanes empty, everything unlisted, every flight unassigned
 * (its FLIGHT_ASSIGNED sets it again), every passenger unrouted.
 *
 * @param store: the store
 */
STATIC void store_snapshot_begin(gui_store_t* store) {
	store->aircraft_capable = false;
	store->arrivals_capable = false;
	for (int32_t i = 0; i < GUI_LANES; i++) {
		store->lanes[i].count = 0;
	}
	for (int32_t i = 0; i < GUI_STORE_FLIGHTS; i++) {
		store_snap.flight_seen[i] = false;
		store_snap.flight_was_assigned[i] = (store->flights[i].used == true)
			&& (store->flights[i].assigned == true);
		store->flights[i].assigned = false;
	}
	for (int32_t i = 0; i < GUI_STORE_AIRCRAFT; i++) {
		store_snap.aircraft_seen[i] = false;
	}
	for (int32_t i = 0; i < GUI_MAX_PAX; i++) {
		gui_pax_t* p = &store->pax[i];
		store_snap.pax_seen[i] = false;
		store_snap.pax_old_location[i] = STORE_NO_LOCATION;
		if (p->used == true) {
			store_snap.pax_old_location[i] = p->location;
			p->location = GUI_LOC_UNROUTED;
		}
	}
}

/**
 * @brief Finishes applying a snapshot: drops what it did not list, and forgets when a passenger
 * joined its lane if the snapshot shows it somewhere else.
 *
 * @param store: the store
 *
 * @details Snapshots list passengers by their lanes, so one cannot list a passenger that was
 * unrouted before it: such a passenger is kept, unrouted, the first time, and dropped by the next
 * snapshot that does not list it either.
 */
STATIC void store_snapshot_end(gui_store_t* store) {
	for (int32_t i = 0; i < GUI_STORE_FLIGHTS; i++) {
		if (store_snap.flight_seen[i] == false) {
			store->flights[i].used = false;
		}
	}
	for (int32_t i = 0; i < GUI_STORE_AIRCRAFT; i++) {
		if (store_snap.aircraft_seen[i] == false) {
			store->aircraft[i].used = false;
		}
	}
	for (int32_t i = 0; i < GUI_MAX_PAX; i++) {
		gui_pax_t* p = &store->pax[i];
		if (store_snap.pax_seen[i] == false) {
			if ((store_snap.pax_old_location[i] == GUI_LOC_UNROUTED)
				&& (p->survived_snapshot == false)) {
				p->survived_snapshot = true;	// kept once, still unrouted
			} else {
				p->used = false;	// in no lane: the lanes were emptied
			}
		} else if (p->location != store_snap.pax_old_location[i]) {
			p->joined_known = false;
		} else {
			// same lane as before: `joined` still holds
		}
	}
}

/**
 * @brief Applies AIRCRAFT_MOVED: sets the aircraft record's phase, creating it on first sight.
 *
 * @param store: the store
 * @param e: the element
 * @param snapshot: whether it comes from a snapshot (the record counts as listed)
 */
STATIC void store_aircraft_moved(gui_store_t* store, const gui_element_t* e, bool snapshot) {
	if (e->aircraft_phase > (uint8_t)GUI_AIRCRAFT_REMOVED) {
		store->ignored++;
		return;
	}

	int32_t ai = -1;

	for (int32_t i = 0; (ai < 0) && (i < GUI_STORE_AIRCRAFT); i++) {
		if ((store->aircraft[i].used == true)
				&& (store->aircraft[i].flight_id == e->flight_id)) {
			ai = i;
		}
	}
	for (int32_t i = 0; (ai < 0) && (i < GUI_STORE_AIRCRAFT); i++) {
		if (store->aircraft[i].used == false) {
			ai = i;
		}
	}
	if (ai < 0) {
		store->ignored++;
		return;
	}

	store->aircraft[ai] = (gui_aircraft_t){
		.used = true,
		.flight_id = e->flight_id,
		.phase = e->aircraft_phase,
		.duration_code = e->aircraft_duration_code,
		.gate = e->aircraft_gate,
		.phase_start = store->tick,
	};
	if (snapshot == true) {
		store_snap.aircraft_seen[ai] = true;
	}
}

/**
 * @brief Applies one decoded element.
 *
 * @param store: the store
 * @param e: the element
 * @param snapshot: whether it comes from a snapshot
 */
STATIC void store_apply_element(gui_store_t* store, const gui_element_t* e, bool snapshot) {
	switch (e->type) {
	case (uint8_t)GUI_ELEMENT_FLIGHT_CREATED:
		store_flight_created(store, e, snapshot);
		break;
	case (uint8_t)GUI_ELEMENT_FLIGHT_ASSIGNED:
		store_flight_assigned(store, e, snapshot);
		break;
	case (uint8_t)GUI_ELEMENT_PASSENGER_CREATED:
		store_pax_created(store, e, snapshot);
		break;
	case (uint8_t)GUI_ELEMENT_PASSENGER_MOVED:
		if (snapshot == true) {
			store_pax_listed(store, e);
		} else {
			store_pax_moved(store, e);
		}
		break;
	case (uint8_t)GUI_ELEMENT_AIRCRAFT_MOVED:
		store_aircraft_moved(store, e, snapshot);
		break;
	case (uint8_t)GUI_ELEMENT_CAPABILITY:
		store->aircraft_capable = (e->capability_mask & GUI_CAPABILITY_AIRCRAFT) != 0u;
		store->arrivals_capable = (e->capability_mask & GUI_CAPABILITY_ARRIVALS) != 0u;
		break;
	default:
		break;
	}
}

/**
 * @brief Records the `seq` of an update or a snapshot in the dropped-packet counter.
 *
 * @param store: the store
 * @param seq: the `seq` of the packet
 *
 * @details A `seq` behind the expected one (by half the 16-bit range or more) is not a gap of
 * tens of thousands of packets but a sender that restarted (or a duplicate): the tracker starts
 * again at it and counts nothing; the count so far is kept.
 */
STATIC void store_seq_observe(gui_store_t* store, uint16_t seq) {
	if ((store->seq.started == true)
		&& ((uint16_t)(seq - store->seq.next) >= STORE_SEQ_BACKWARDS)) {
		uint32_t dropped = store->seq.dropped;
		gui_seq_init(&store->seq);
		store->seq.dropped = dropped;
	}

	gui_seq_observe(&store->seq, seq);
}

/**
 * @brief Advances the length of the dump text by what snprintf() reported.
 *
 * @param len: length so far, kept below @p cap
 * @param written: the return value of snprintf()
 * @param cap: size of the buffer in bytes (non-zero)
 */
STATIC void store_dump_advance(size_t* len, int written, size_t cap) {
	if (written < 0) {
		return;
	}

	*len += (size_t)written;
	if (*len >= cap) {
		*len = cap - 1u;	// truncated
	}
}


/* Public functions ----------------------------------------------------------*/
void gui_store_init(gui_store_t* store) {
	(void)memset(store, 0, sizeof(*store));
	gui_seq_init(&store->seq);
	for (int32_t i = 0; i < GUI_MAX_PAX; i++) {
		store->pax[i].slot = GUI_SLOT_UNKNOWN;
		store->pax[i].location = GUI_LOC_UNROUTED;
	}
}

gui_protocol_status_e gui_store_apply(gui_store_t* store, const uint8_t* buf, size_t len,
	gui_header_t* out_header) {
	gui_header_t header = {0};
	gui_element_t e = {0};
	gui_protocol_status_e status = gui_header_decode(buf, len, &header);

	// Decode every element first: one unknown type discards the whole datagram
	for (uint32_t i = 0; (i < (uint32_t)header.count) && (status == GUI_PROTOCOL_OK); i++) {
		status = gui_element_decode(&buf[GUI_HEADER_SIZE + (i * GUI_ELEMENT_SIZE)], &e);
	}
	if (status != GUI_PROTOCOL_OK) {
		store->rejected++;
		return status;
	}

	bool snapshot = (header.kind == (uint8_t)GUI_PACKET_SNAPSHOT);
	if (header.kind != (uint8_t)GUI_PACKET_HEARTBEAT) {
		store_seq_observe(store, header.seq);
	}
	store->have_tick = true;
	store->tick = header.tick;
	store->packets++;

	if (snapshot == true) {
		store_snapshot_begin(store);
	}
	for (uint32_t i = 0; i < (uint32_t)header.count; i++) {
		if (gui_element_decode(&buf[GUI_HEADER_SIZE + (i * GUI_ELEMENT_SIZE)], &e)
			== GUI_PROTOCOL_OK) {
			store_apply_element(store, &e, snapshot);
		}
	}
	if (snapshot == true) {
		store_snapshot_end(store);
	}

	if (out_header != NULL) {
		*out_header = header;
	}

	return GUI_PROTOCOL_OK;
}

uint8_t gui_store_stage_lanes(uint8_t stage) {
	if (stage >= (uint8_t)GUI_STAGE_COUNT) {
		return 0;
	}

	return store_lanes[stage];
}

int32_t gui_store_lane_index(uint8_t stage, uint8_t lane) {
	if (lane >= gui_store_stage_lanes(stage)) {
		return -1;
	}

	return (int32_t)store_first[stage] + (int32_t)lane;
}

const gui_lane_t* gui_store_lane(const gui_store_t* store, uint8_t stage, uint8_t lane) {
	int32_t index = gui_store_lane_index(stage, lane);

	if (index < 0) {
		return NULL;
	}

	return &store->lanes[index];
}

int32_t gui_store_find_pax(const gui_store_t* store, uint16_t id) {
	for (int32_t i = 0; i < GUI_MAX_PAX; i++) {
		if ((store->pax[i].used == true) && (store->pax[i].id == id)) {
			return i;
		}
	}

	return -1;
}

int32_t gui_store_pax_position(const gui_store_t* store, int32_t pax_index) {
	if ((pax_index < 0) || (pax_index >= GUI_MAX_PAX) || (store->pax[pax_index].used == false)) {
		return -1;
	}

	uint8_t loc = store->pax[pax_index].location;
	const gui_lane_t* lane = gui_store_lane(store, GUI_LOCATION_STAGE(loc), GUI_LOCATION_LANE(loc));
	if (lane == NULL) {
		return -1;
	}

	for (int32_t i = 0; i < (int32_t)lane->count; i++) {
		if ((int32_t)lane->pax[i] == pax_index) {
			return i;
		}
	}

	return -1;
}

int32_t gui_store_find_flight(const gui_store_t* store, uint8_t flight_id) {
	for (int32_t i = 0; i < GUI_STORE_FLIGHTS; i++) {
		if ((store->flights[i].used == true) && (store->flights[i].id == flight_id)) {
			return i;
		}
	}

	return -1;
}

int32_t gui_store_flight_at_gate(const gui_store_t* store, uint8_t gate) {
	for (int32_t i = 0; i < GUI_STORE_FLIGHTS; i++) {
		const gui_flight_t* f = &store->flights[i];
		if ((f->used == true) && (f->assigned == true) && (f->gate == gate)) {
			return i;
		}
	}

	return -1;
}

int32_t gui_store_flight_of_group(const gui_store_t* store, uint8_t group, tick_t now) {
	int32_t open = -1;			// check-in still open: the earliest departure
	int32_t open_d = 0;
	int32_t closed = -1;		// none open: the latest departure
	int32_t closed_d = 0;

	for (int32_t i = 0; i < GUI_STORE_FLIGHTS; i++) {
		const gui_flight_t* f = &store->flights[i];
		if ((f->used == false) || (f->assigned == false) || (f->group != group)) {
			continue;
		}
		int32_t d = store_tick_diff(f->departure, now);
		if (d > GUI_T_CHECKIN_CLOSE) {
			if ((open < 0) || (d < open_d)) {
				open = i;
				open_d = d;
			}
		} else if ((closed < 0) || (d > closed_d)) {
			closed = i;
			closed_d = d;
		} else {
			// closed, and departs before the latest one found
		}
	}

	return (open >= 0) ? open : closed;
}

/*
 * Dump format, one '\n'-terminated line each:
 *   tick T dropped D                                      T is '-' before any packet
 *   flight ID dep T gate G group R boarded B missedgone M one per stored flight, table order;
 *                                                         G and R are '-' when unassigned
 *   lane S.L: ID/SLOT[M] ...                              one per non-empty lane, stages then
 *                                                         lanes in order, head to tail; SLOT is
 *                                                         '?' for GUI_SLOT_UNKNOWN, 'M' = missed
 * Unrouted passengers stand in no lane and are not listed.
 */
size_t gui_store_dump(const gui_store_t* store, char* out, size_t cap) {
	size_t len = 0;

	if (cap == 0u) {
		return 0;
	}
	out[0] = '\0';

	if (store->have_tick == true) {
		store_dump_advance(&len, snprintf(&out[len], cap - len, "tick %u dropped %lu\n",
			(unsigned int)store->tick, (unsigned long)store->seq.dropped), cap);
	} else {
		store_dump_advance(&len, snprintf(&out[len], cap - len, "tick - dropped %lu\n",
			(unsigned long)store->seq.dropped), cap);
	}

	for (int32_t i = 0; i < GUI_STORE_FLIGHTS; i++) {
		const gui_flight_t* f = &store->flights[i];
		if (f->used == false) {
			continue;
		}
		store_dump_advance(&len, snprintf(&out[len], cap - len, "flight %u dep %u",
			(unsigned int)f->id, (unsigned int)f->departure), cap);
		if (f->assigned == true) {
			store_dump_advance(&len, snprintf(&out[len], cap - len, " gate %u group %u",
				(unsigned int)f->gate, (unsigned int)f->group), cap);
		} else {
			store_dump_advance(&len, snprintf(&out[len], cap - len, " gate - group -"), cap);
		}
		store_dump_advance(&len, snprintf(&out[len], cap - len, " boarded %u missedgone %u\n",
			(unsigned int)f->boarded, (unsigned int)f->missed_gone), cap);
	}

	for (uint8_t s = 0; s < (uint8_t)GUI_STAGE_COUNT; s++) {
		for (uint8_t l = 0; l < gui_store_stage_lanes(s); l++) {
			const gui_lane_t* lane = gui_store_lane(store, s, l);
			if ((lane == NULL) || (lane->count == 0u)) {
				continue;
			}
			store_dump_advance(&len, snprintf(&out[len], cap - len, "lane %u.%u:",
				(unsigned int)s, (unsigned int)l), cap);
			for (int32_t k = 0; k < (int32_t)lane->count; k++) {
				const gui_pax_t* p = &store->pax[lane->pax[k]];
				const char* missed = (p->missed == true) ? "M" : "";
				if (p->slot == GUI_SLOT_UNKNOWN) {
					store_dump_advance(&len, snprintf(&out[len], cap - len, " %u/?%s",
						(unsigned int)p->id, missed), cap);
				} else {
					store_dump_advance(&len, snprintf(&out[len], cap - len, " %u/%u%s",
						(unsigned int)p->id, (unsigned int)p->slot, missed), cap);
				}
			}
			store_dump_advance(&len, snprintf(&out[len], cap - len, "\n"), cap);
		}
	}

	return len;
}
