#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "gui_protocol.h"
#include "gui_store.h"
#include "sim_scenario.h"


/* Test fixtures -------------------------------------------------------------*/
#define REC_MAX					2048	// datagrams recorded
#define REC_BYTES				65536
#define IDS						1024	// passenger_id range checked
#define MIN						120u	// ticks per minute
#define NO_FLIGHT				0xFFu
#define UNROUTED				0xFEu
#define GONE					0xFFu

/** One recorded datagram. */
typedef struct {
	uint32_t t_ms;				// scenario time it was produced at
	gui_header_t header;
	uint32_t offset;			// into rec_bytes
	uint32_t len;
} rec_t;

static sim_scenario_t scenario;
static sim_scenario_t twin;
static uint8_t packet[SIM_PACKET_MAX];
static uint8_t twin_packet[SIM_PACKET_MAX];
static rec_t recs[REC_MAX];
static uint32_t rec_count;
static uint8_t rec_bytes[REC_BYTES];
static uint32_t rec_used;
static bool recorded;

/**
 * A minimal front-end-side model, built only from the decoded datagrams, as the store would:
 * a move for an unknown passenger is ignored; a snapshot replaces the state.
 */
typedef struct {
	bool live;
	uint8_t id;
	tick_t departure;
	uint8_t group;
	uint8_t gate;
} model_flight_t;

static model_flight_t flights[GUI_STORE_FLIGHTS];
static bool known[IDS];
static uint8_t pax_flight[IDS];			// wire flight_id, or NO_FLIGHT (unknown-flight tag)
static uint8_t pax_loc[IDS];			// location, UNROUTED or GONE
static uint16_t lanes[GUI_LANES][GUI_MAX_PAX];
static uint8_t lane_count[GUI_LANES];
static bool created[IDS];				// a PASSENGER_CREATED was received
static bool moved_unknown[IDS];			// a move arrived before the front end knew the passenger
static uint32_t mismatched_snapshots;
static uint32_t snapshot_index;
static bool after_gap;					// the next snapshot repairs the dropped packet
static uint16_t expected_seq;
static bool seq_started;
static uint32_t unknown_taught_shared;	// passengers first seen in a snapshot in passport/security

static uint16_t snap_lanes[GUI_LANES][GUI_MAX_PAX];
static uint8_t snap_count[GUI_LANES];

void setUp(void) {
}

void tearDown(void) {
}

static void record_all(void) {
	if (recorded == true) {
		return;
	}

	sim_scenario_init(&scenario);
	for (uint32_t t = 0; (t <= 40000u) && (sim_scenario_done(&scenario) == false); t++) {
		size_t len = sim_scenario_next(&scenario, t, packet, sizeof(packet));
		while (len > 0u) {
			TEST_ASSERT_TRUE(rec_count < REC_MAX);
			TEST_ASSERT_TRUE(rec_used + len <= REC_BYTES);
			rec_t* r = &recs[rec_count];
			r->t_ms = t;
			r->offset = rec_used;
			r->len = (uint32_t)len;
			TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, gui_header_decode(packet, len, &r->header));
			memcpy(&rec_bytes[rec_used], packet, len);
			rec_used += (uint32_t)len;
			rec_count++;
			len = sim_scenario_next(&scenario, t, packet, sizeof(packet));
		}
	}

	recorded = true;
}

static void element_at(const rec_t* r, uint32_t i, gui_element_t* e) {
	const uint8_t* in = &rec_bytes[r->offset + GUI_HEADER_SIZE + (i * GUI_ELEMENT_SIZE)];
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, gui_element_decode(in, e));
}

static int32_t lane_index(uint8_t location) {
	static const uint8_t first[GUI_STAGE_COUNT] = {0, 12, 18, 22, 26};
	static const uint8_t n[GUI_STAGE_COUNT] = {12, 6, 4, 4, 4};
	uint8_t stage = GUI_LOCATION_STAGE(location);
	uint8_t lane = GUI_LOCATION_LANE(location);

	if ((stage >= (uint8_t)GUI_STAGE_COUNT) || (lane >= n[stage])) {
		return -1;
	}
	return (int32_t)first[stage] + (int32_t)lane;
}

static model_flight_t* model_flight(uint8_t id, bool create) {
	for (uint32_t i = 0; i < GUI_STORE_FLIGHTS; i++) {
		if ((flights[i].live == true) && (flights[i].id == id)) {
			return &flights[i];
		}
	}
	for (uint32_t i = 0; (i < GUI_STORE_FLIGHTS) && (create == true); i++) {
		if (flights[i].live == false) {
			flights[i] = (model_flight_t){0};
			flights[i].live = true;
			flights[i].id = id;
			return &flights[i];
		}
	}
	return NULL;
}

static model_flight_t* model_flight_where(bool by_gate, uint8_t value) {
	for (uint32_t i = 0; i < GUI_STORE_FLIGHTS; i++) {
		if ((flights[i].live == true) && (((by_gate == true) ? flights[i].gate : flights[i].group)
			== value)) {
			return &flights[i];
		}
	}
	return NULL;
}

static void model_unlink(uint16_t id) {
	int32_t index = (pax_loc[id] == UNROUTED) || (pax_loc[id] == GONE) ? -1 : lane_index(pax_loc[id]);
	if (index < 0) {
		return;
	}
	for (uint32_t i = 0; i < lane_count[index]; i++) {
		if (lanes[index][i] == id) {
			memmove(&lanes[index][i], &lanes[index][i + 1u],
				(size_t)(lane_count[index] - i - 1u) * sizeof(uint16_t));
			lane_count[index]--;
			return;
		}
	}
	TEST_FAIL_MESSAGE("passenger missing from its lane");
}

static void model_append(uint16_t id, uint8_t location) {
	int32_t index = lane_index(location);
	TEST_ASSERT_TRUE_MESSAGE(index >= 0, "location out of range");
	TEST_ASSERT_TRUE(lane_count[index] < GUI_MAX_PAX);
	lanes[index][lane_count[index]] = id;
	lane_count[index]++;
	pax_loc[id] = location;
}

static void model_apply_element(const gui_element_t* e, bool snapshot) {
	model_flight_t* f = NULL;

	TEST_ASSERT_TRUE(e->passenger_id < IDS);
	switch (e->type) {
	case GUI_ELEMENT_FLIGHT_CREATED:
		f = model_flight(e->flight_id, true);
		TEST_ASSERT_NOT_NULL(f);
		f->departure = e->departure_tick;
		break;
	case GUI_ELEMENT_FLIGHT_ASSIGNED:
		f = model_flight(e->flight_id, false);
		TEST_ASSERT_NOT_NULL_MESSAGE(f, "FLIGHT_ASSIGNED without FLIGHT_CREATED");
		f->group = e->check_in_group;
		f->gate = e->gate;
		break;
	case GUI_ELEMENT_PASSENGER_CREATED:
		TEST_ASSERT_FALSE_MESSAGE(snapshot, "a snapshot carries no PASSENGER_CREATED");
		TEST_ASSERT_FALSE_MESSAGE(created[e->passenger_id], "passenger created twice");
		created[e->passenger_id] = true;
		known[e->passenger_id] = true;
		pax_flight[e->passenger_id] = e->flight_id;
		pax_loc[e->passenger_id] = UNROUTED;
		break;
	default:
		if (known[e->passenger_id] == false) {
			if (snapshot == false) {
				moved_unknown[e->passenger_id] = true;
				return;			// ignored until a snapshot teaches it
			}
			known[e->passenger_id] = true;
			pax_loc[e->passenger_id] = GONE;
			uint8_t stage = GUI_LOCATION_STAGE(e->location);
			uint8_t lane = GUI_LOCATION_LANE(e->location);
			pax_flight[e->passenger_id] = NO_FLIGHT;
			if (stage == (uint8_t)GUI_STAGE_CHECKIN) {
				f = model_flight_where(false, (uint8_t)(lane / 3u));
			} else if (stage >= (uint8_t)GUI_STAGE_LOUNGE) {
				f = model_flight_where(true, lane);
			} else {
				unknown_taught_shared++;
			}
			if (f != NULL) {
				pax_flight[e->passenger_id] = f->id;
			}
		}
		model_unlink(e->passenger_id);
		if (e->location == GUI_LOCATION_REMOVED) {
			known[e->passenger_id] = false;
			pax_loc[e->passenger_id] = GONE;
		} else {
			model_append(e->passenger_id, e->location);
		}
		break;
	}
}

static void model_apply(const rec_t* r) {
	if (r->header.kind == (uint8_t)GUI_PACKET_HEARTBEAT) {
		return;
	}

	if (seq_started == true) {
		if (r->header.seq != expected_seq) {
			after_gap = true;
		}
	}
	seq_started = true;
	expected_seq = (uint16_t)(r->header.seq + 1u);

	if (r->header.kind == (uint8_t)GUI_PACKET_SNAPSHOT) {
		// Compare the state the updates built with the snapshot, lane by lane
		memset(snap_count, 0, sizeof(snap_count));
		for (uint32_t i = 0; i < r->header.count; i++) {
			gui_element_t e;
			element_at(r, i, &e);
			if (e.type == (uint8_t)GUI_ELEMENT_PASSENGER_MOVED) {
				int32_t index = lane_index(e.location);
				TEST_ASSERT_TRUE(index >= 0);
				snap_lanes[index][snap_count[index]] = e.passenger_id;
				snap_count[index]++;
			}
		}
		bool same = memcmp(snap_count, lane_count, sizeof(snap_count)) == 0;
		for (uint32_t l = 0; (l < GUI_LANES) && (same == true); l++) {
			same = memcmp(snap_lanes[l], lanes[l], (size_t)snap_count[l] * sizeof(uint16_t)) == 0;
		}
		for (uint32_t id = 0; (id < IDS) && (same == true); id++) {
			same = !((known[id] == true) && (pax_loc[id] == UNROUTED));	// would be dropped
		}
		if ((same == false) && (after_gap == false)) {
			mismatched_snapshots++;
		}
		after_gap = false;
		snapshot_index++;

		// Replace: what the snapshot omits is removed
		for (uint32_t i = 0; i < GUI_STORE_FLIGHTS; i++) {
			flights[i].live = false;
		}
		memset(lane_count, 0, sizeof(lane_count));
		for (uint32_t id = 0; id < IDS; id++) {
			if (known[id] == true) {
				pax_loc[id] = GONE;
			}
		}
	}

	for (uint32_t i = 0; i < r->header.count; i++) {
		gui_element_t e;
		element_at(r, i, &e);
		model_apply_element(&e, r->header.kind == (uint8_t)GUI_PACKET_SNAPSHOT);
	}

	if (r->header.kind == (uint8_t)GUI_PACKET_SNAPSHOT) {
		for (uint32_t id = 0; id < IDS; id++) {
			if ((known[id] == true) && (pax_loc[id] == GONE)) {
				known[id] = false;
			}
		}
	}
}

static void model_reset(void) {
	memset(flights, 0, sizeof(flights));
	memset(known, 0, sizeof(known));
	memset(pax_loc, GONE, sizeof(pax_loc));
	memset(lane_count, 0, sizeof(lane_count));
	memset(created, 0, sizeof(created));
	memset(moved_unknown, 0, sizeof(moved_unknown));
	mismatched_snapshots = 0;
	snapshot_index = 0;
	after_gap = false;
	seq_started = false;
	unknown_taught_shared = 0;
}

/** Applies every datagram produced at or before a scenario time; returns the last tick. */
static tick_t model_play(uint32_t until_ms) {
	tick_t tick = 0;

	record_all();
	model_reset();
	for (uint32_t i = 0; (i < rec_count) && (recs[i].t_ms <= until_ms); i++) {
		model_apply(&recs[i]);
		tick = recs[i].header.tick;
	}
	return tick;
}

static uint32_t stage_total(uint8_t stage) {
	static const uint8_t n[GUI_STAGE_COUNT] = {12, 6, 4, 4, 4};
	uint32_t total = 0;
	for (uint8_t lane = 0; lane < n[stage]; lane++) {
		total += lane_count[lane_index(GUI_LOCATION(stage, lane))];
	}
	return total;
}

static int32_t minutes_to_departure(const model_flight_t* f, tick_t now) {
	return ((int32_t)f->departure - (int32_t)now) / (int32_t)MIN;
}


/* Tests ---------------------------------------------------------------------*/
static void test_every_datagram_is_valid_and_fits(void) {
	record_all();
	TEST_ASSERT_TRUE(rec_count > 100u);

	for (uint32_t i = 0; i < rec_count; i++) {
		const rec_t* r = &recs[i];
		TEST_ASSERT_TRUE(r->len <= SIM_PACKET_MAX);
		TEST_ASSERT_EQUAL_UINT32(GUI_HEADER_SIZE + (r->header.count * GUI_ELEMENT_SIZE), r->len);
		if (r->header.kind == (uint8_t)GUI_PACKET_HEARTBEAT) {
			TEST_ASSERT_EQUAL_UINT32(GUI_HEADER_SIZE, r->len);
		} else {
			TEST_ASSERT_TRUE(r->header.count > 0u);
		}

		for (uint32_t k = 0; k < r->header.count; k++) {
			gui_element_t e;
			gui_element_t next;
			element_at(r, k, &e);
			if (e.type == (uint8_t)GUI_ELEMENT_FLIGHT_CREATED) {
				// FLIGHT_ASSIGNED follows right after
				TEST_ASSERT_TRUE(k + 1u < r->header.count);
				element_at(r, k + 1u, &next);
				TEST_ASSERT_EQUAL_UINT8(GUI_ELEMENT_FLIGHT_ASSIGNED, next.type);
				TEST_ASSERT_EQUAL_UINT8(e.flight_id, next.flight_id);
				TEST_ASSERT_TRUE(next.gate < GUI_GATES);
				TEST_ASSERT_TRUE(next.check_in_group < (GUI_CHECKIN_LANES / 3));
			}
			if (e.type == (uint8_t)GUI_ELEMENT_PASSENGER_MOVED) {
				TEST_ASSERT_TRUE((e.location == GUI_LOCATION_REMOVED) || (lane_index(e.location) >= 0));
			}
		}
	}
}

static void test_exactly_one_seq_gap(void) {
	gui_seq_tracker_t tracker;
	gui_seq_init(&tracker);

	record_all();
	for (uint32_t i = 0; i < rec_count; i++) {
		if (recs[i].header.kind != (uint8_t)GUI_PACKET_HEARTBEAT) {
			gui_seq_observe(&tracker, recs[i].header.seq);
		}
	}

	TEST_ASSERT_EQUAL_UINT32(1, tracker.dropped);
}

static void test_snapshots_are_periodic_and_one_precedes_the_busy_scene(void) {
	uint32_t count = 0;
	uint32_t before_busy = 0;
	uint32_t last = 0;

	record_all();
	for (uint32_t i = 0; i < rec_count; i++) {
		if (recs[i].header.kind == (uint8_t)GUI_PACKET_SNAPSHOT) {
			TEST_ASSERT_TRUE(recs[i].t_ms - last <= SIM_SNAPSHOT_MS);
			last = recs[i].t_ms;
			count++;
			if (recs[i].t_ms < SIM_SCENE_BUSY_MS) {
				before_busy++;
			}
		}
	}

	TEST_ASSERT_TRUE(count >= 8u);
	TEST_ASSERT_TRUE(before_busy >= 2u);
	TEST_ASSERT_EQUAL_UINT32(sim_scenario_duration_ms(), last);	// the last datagram
}

static void test_heartbeat_only_when_nothing_else_was_sent_in_its_period(void) {
	record_all();
	for (uint32_t i = 1; i < rec_count; i++) {
		uint32_t gap = recs[i].t_ms - recs[i - 1u].t_ms;
		TEST_ASSERT_TRUE_MESSAGE(gap <= 100u, "the sender stays alive: a packet every period");
		if (recs[i].header.kind == (uint8_t)GUI_PACKET_HEARTBEAT) {
			TEST_ASSERT_TRUE_MESSAGE(gap >= 100u, "heartbeat while another packet was recent");
		}
	}
}

static void test_a_heartbeat_only_stretch_of_a_second_with_ticks_advancing(void) {
	uint32_t best = 0;
	uint32_t from = 0;

	record_all();
	for (uint32_t i = 0; i < rec_count; i++) {
		if (recs[i].header.kind != (uint8_t)GUI_PACKET_HEARTBEAT) {
			from = i;
			continue;
		}
		uint32_t span = recs[i].t_ms - recs[from].t_ms;
		if ((span > best) && (recs[i].header.tick > recs[from].header.tick)) {
			best = span;
		}
	}

	TEST_ASSERT_TRUE(best >= 1000u);
}

static void test_ticks_never_go_back(void) {
	record_all();
	for (uint32_t i = 1; i < rec_count; i++) {
		TEST_ASSERT_TRUE(recs[i].header.tick >= recs[i - 1u].header.tick);	// never wraps here
	}
	TEST_ASSERT_TRUE(recs[rec_count - 1u].header.tick > recs[0].header.tick);
}

static void test_quiet_end_crosses_no_deadline(void) {
	static const uint32_t offsets[] = {180u, 75u, 60u, 40u, 25u, 15u};
	uint32_t end = sim_scenario_duration_ms();
	tick_t first = 0;
	bool have_first = false;

	TEST_ASSERT_TRUE((end >= 20000u) && (end <= 30000u));
	(void)model_play(end);		// flights and their departures

	for (uint32_t i = 0; i < rec_count; i++) {
		if (recs[i].t_ms + 4000u < end) {
			first = recs[i].header.tick;	// the tick when the quiet window starts
			have_first = true;
			continue;
		}
		TEST_ASSERT_NOT_EQUAL_MESSAGE(GUI_PACKET_UPDATE, recs[i].header.kind,
			"only heartbeats and snapshots in the last 4 s");
	}
	TEST_ASSERT_TRUE(have_first);

	tick_t last = recs[rec_count - 1u].header.tick;
	TEST_ASSERT_TRUE(last > first);
	for (uint32_t f = 0; f < GUI_STORE_FLIGHTS; f++) {
		for (uint32_t k = 0; (k < 6u) && (flights[f].live == true); k++) {
			uint32_t deadline = (uint32_t)flights[f].departure - (offsets[k] * MIN);
			TEST_ASSERT_FALSE_MESSAGE((deadline > first) && (deadline <= last),
				"a deadline is crossed in the quiet end");
		}
	}
}

static void test_done_at_the_end_and_nothing_after(void) {
	record_all();
	TEST_ASSERT_TRUE(sim_scenario_done(&scenario));
	TEST_ASSERT_EQUAL_UINT32(sim_scenario_duration_ms(), recs[rec_count - 1u].t_ms);
	TEST_ASSERT_EQUAL_size_t(0, sim_scenario_next(&scenario, 0xFFFFFFFFu, packet, sizeof(packet)));

	// Nothing is due before its time
	sim_scenario_init(&twin);
	TEST_ASSERT_FALSE(sim_scenario_done(&twin));
	TEST_ASSERT_TRUE(sim_scenario_next(&twin, 0, twin_packet, sizeof(twin_packet)) > 0u);
	TEST_ASSERT_EQUAL_size_t(0, sim_scenario_next(&twin, 0, twin_packet, sizeof(twin_packet)));
	TEST_ASSERT_EQUAL_size_t(0, sim_scenario_next(&twin, 49, twin_packet, sizeof(twin_packet)));
}

static void test_two_runs_are_byte_identical(void) {
	uint32_t i = 0;

	record_all();
	sim_scenario_init(&twin);
	for (uint32_t t = 0; sim_scenario_done(&twin) == false; t += 7u) {
		size_t len = sim_scenario_next(&twin, t, twin_packet, sizeof(twin_packet));
		while (len > 0u) {
			TEST_ASSERT_TRUE(i < rec_count);
			TEST_ASSERT_EQUAL_UINT32(recs[i].len, len);
			TEST_ASSERT_EQUAL_UINT8_ARRAY(&rec_bytes[recs[i].offset], twin_packet, len);
			i++;
			len = sim_scenario_next(&twin, t, twin_packet, sizeof(twin_packet));
		}
	}
	TEST_ASSERT_EQUAL_UINT32(rec_count, i);
}

static void test_updates_rebuild_every_snapshot_except_after_the_drop(void) {
	uint32_t unknown = 0;
	uint32_t max_created = 0;

	(void)model_play(sim_scenario_duration_ms());
	TEST_ASSERT_EQUAL_UINT32(0, mismatched_snapshots);
	TEST_ASSERT_TRUE(snapshot_index >= 8u);

	// Every move is of a passenger the scenario created. IDs are given in order from 1, so the
	// IDs missing below the largest are exactly those created in the dropped packet, and
	// exactly those were moved before the front end knew them
	for (uint32_t id = 0; id < IDS; id++) {
		if (created[id] == true) {
			max_created = id;
		}
	}
	TEST_ASSERT_TRUE(max_created <= GUI_MAX_PAX);
	TEST_ASSERT_FALSE(created[0]);
	for (uint32_t id = 1; id < IDS; id++) {
		bool missing = (created[id] == false) && (id < max_created);
		TEST_ASSERT_EQUAL(missing, moved_unknown[id]);
		if (missing == true) {
			unknown++;
		}
	}
	TEST_ASSERT_TRUE((unknown >= 1u) && (unknown <= 3u));
}

static void test_dropped_passenger_is_taught_in_a_shared_lane(void) {
	record_all();

	// Play up to the first snapshot after the gap: the dropped passenger appears there in a
	// passport or security lane, with no known flight
	uint32_t until = 0;
	gui_seq_tracker_t tracker;
	gui_seq_init(&tracker);
	bool gap = false;
	for (uint32_t i = 0; i < rec_count; i++) {
		if (recs[i].header.kind == (uint8_t)GUI_PACKET_HEARTBEAT) {
			continue;
		}
		gui_seq_observe(&tracker, recs[i].header.seq);
		gap = gap || (tracker.dropped > 0u);
		if ((gap == true) && (recs[i].header.kind == (uint8_t)GUI_PACKET_SNAPSHOT)) {
			until = recs[i].t_ms;
			break;
		}
	}
	TEST_ASSERT_TRUE(until > 0u);
	TEST_ASSERT_TRUE(until < SIM_SCENE_BUSY_MS);

	(void)model_play(until);
	TEST_ASSERT_TRUE(unknown_taught_shared >= 1u);
	TEST_ASSERT_TRUE(stage_total(GUI_STAGE_PASSPORT) + stage_total(GUI_STAGE_SECURITY) >= 1u);
}

static void test_busy_scene_has_content_in_every_view(void) {
	tick_t now = model_play(SIM_SCENE_BUSY_MS);
	const model_flight_t* sched = NULL;
	const model_flight_t* checkin = NULL;
	const model_flight_t* boarding = NULL;
	const model_flight_t* late = NULL;
	uint32_t live_pax = 0;
	uint32_t missed = 0;

	for (uint32_t i = 0; i < GUI_STORE_FLIGHTS; i++) {
		const model_flight_t* f = &flights[i];
		if (f->live == false) {
			continue;
		}
		int32_t t_minus = minutes_to_departure(f, now);
		if (t_minus > 180) {
			sched = f;
		} else if (t_minus > 60) {
			checkin = f;
		} else if (t_minus > 15) {
			uint32_t lounge = lane_count[lane_index(GUI_LOCATION(GUI_STAGE_LOUNGE, f->gate))];
			uint32_t queue = lane_count[lane_index(GUI_LOCATION(GUI_STAGE_BOARDING, f->gate))];
			if ((t_minus <= 40) && (lounge > 0u) && (queue > 0u)) {
				boarding = f;
			} else {
				late = f;
			}
		} else {
			TEST_FAIL_MESSAGE("no flight is closed at the busy moment");
		}
	}
	TEST_ASSERT_NOT_NULL(sched);
	TEST_ASSERT_NOT_NULL(checkin);
	TEST_ASSERT_NOT_NULL(boarding);
	TEST_ASSERT_NOT_NULL(late);

	// Check-in: queues in all three lanes of the flight in check-in
	for (uint8_t lane = 0; lane < 3u; lane++) {
		uint8_t l = (uint8_t)((3u * checkin->group) + lane);
		TEST_ASSERT_TRUE(lane_count[lane_index(GUI_LOCATION(GUI_STAGE_CHECKIN, l))] >= 1u);
	}

	// Passport and security, with passengers of the flight past check-in
	TEST_ASSERT_TRUE(stage_total(GUI_STAGE_PASSPORT) >= 6u);
	TEST_ASSERT_TRUE(stage_total(GUI_STAGE_SECURITY) >= 2u);
	uint32_t late_in_shared = 0;
	for (uint32_t id = 0; id < IDS; id++) {
		if ((known[id] == true) && (pax_loc[id] != GONE) && (pax_loc[id] != UNROUTED)) {
			uint8_t stage = GUI_LOCATION_STAGE(pax_loc[id]);
			live_pax++;
			if (((stage == (uint8_t)GUI_STAGE_PASSPORT) || (stage == (uint8_t)GUI_STAGE_SECURITY))
				&& (pax_flight[id] == late->id)) {
				late_in_shared++;
			}
		}
	}
	TEST_ASSERT_TRUE(late_in_shared >= 1u);
	TEST_ASSERT_TRUE(live_pax <= GUI_MAX_PAX);

	// Missed, as the front end derives it: in check-in after T-60 and not at the head
	for (uint32_t i = 0; i < GUI_STORE_FLIGHTS; i++) {
		const model_flight_t* f = &flights[i];
		if ((f->live == false) || (minutes_to_departure(f, now) >= 60)) {
			continue;
		}
		for (uint8_t lane = 0; lane < 3u; lane++) {
			uint8_t l = (uint8_t)((3u * f->group) + lane);
			uint8_t count = lane_count[lane_index(GUI_LOCATION(GUI_STAGE_CHECKIN, l))];
			if (count > 1u) {
				missed += (uint32_t)count - 1u;
			}
		}
	}
	TEST_ASSERT_TRUE(missed >= 1u);
}


int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_every_datagram_is_valid_and_fits);
	RUN_TEST(test_exactly_one_seq_gap);
	RUN_TEST(test_snapshots_are_periodic_and_one_precedes_the_busy_scene);
	RUN_TEST(test_heartbeat_only_when_nothing_else_was_sent_in_its_period);
	RUN_TEST(test_a_heartbeat_only_stretch_of_a_second_with_ticks_advancing);
	RUN_TEST(test_ticks_never_go_back);
	RUN_TEST(test_quiet_end_crosses_no_deadline);
	RUN_TEST(test_done_at_the_end_and_nothing_after);
	RUN_TEST(test_two_runs_are_byte_identical);
	RUN_TEST(test_updates_rebuild_every_snapshot_except_after_the_drop);
	RUN_TEST(test_dropped_passenger_is_taught_in_a_shared_lane);
	RUN_TEST(test_busy_scene_has_content_in_every_view);
	return UNITY_END();
}
