#include <string.h>

#include "unity.h"
#include "gui_protocol.h"
#include "gui_store.h"


/* Helpers -------------------------------------------------------------------*/
#define MAX_ELEMENTS	(GUI_MAX_PAX + 8)

static gui_store_t store;
static uint8_t pkt[GUI_HEADER_SIZE + (MAX_ELEMENTS * GUI_ELEMENT_SIZE)];
static uint16_t pkt_count;
static uint16_t next_seq;
static char text[4096];

void setUp(void) {
	gui_store_init(&store);
	pkt_count = 0;
	next_seq = 0;
}

void tearDown(void) {
}

static void add(const gui_element_t* e) {
	gui_element_encode(&pkt[GUI_HEADER_SIZE + ((size_t)pkt_count * GUI_ELEMENT_SIZE)], e);
	pkt_count++;
}

static void add_flight(uint8_t id, tick_t departure) {
	gui_element_t e = {.type = GUI_ELEMENT_FLIGHT_CREATED, .flight_id = id,
		.departure_tick = departure};
	add(&e);
}

static void add_assign(uint8_t id, uint8_t group, uint8_t gate) {
	gui_element_t e = {.type = GUI_ELEMENT_FLIGHT_ASSIGNED, .flight_id = id,
		.check_in_group = group, .gate = gate};
	add(&e);
}

static void add_pax(uint8_t flight, uint16_t id) {
	gui_element_t e = {.type = GUI_ELEMENT_PASSENGER_CREATED, .flight_id = flight,
		.passenger_id = id};
	add(&e);
}

static void add_location(uint8_t location, uint16_t id) {
	gui_element_t e = {.type = GUI_ELEMENT_PASSENGER_MOVED, .location = location,
		.passenger_id = id};
	add(&e);
}

static void add_move(uint8_t stage, uint8_t lane, uint16_t id) {
	add_location(GUI_LOCATION(stage, lane), id);
}

static void add_remove(uint16_t id) {
	add_location(GUI_LOCATION_REMOVED, id);
}

static void add_aircraft_code(uint8_t flight, uint8_t phase, uint8_t duration_code) {
	gui_element_t e = {.type = GUI_ELEMENT_AIRCRAFT_MOVED, .flight_id = flight,
		.aircraft_phase = phase, .aircraft_duration_code = duration_code};
	add(&e);
}

static void add_aircraft(uint8_t flight, uint8_t phase) {
	add_aircraft_code(flight, phase, 0u);
}

static void add_capability(uint16_t mask) {
	gui_element_t e = {.type = GUI_ELEMENT_CAPABILITY, .capability_mask = mask};
	add(&e);
}

// Sends the elements added so far as one datagram, then starts a new one
static gui_protocol_status_e send_seq(uint8_t kind, uint16_t seq, tick_t tick) {
	gui_header_t h = {kind, pkt_count, seq, tick};
	size_t len = GUI_HEADER_SIZE + ((size_t)pkt_count * GUI_ELEMENT_SIZE);

	gui_header_encode(pkt, &h);
	pkt_count = 0;
	return gui_store_apply(&store, pkt, len, NULL);
}

static gui_protocol_status_e send(uint8_t kind, tick_t tick) {
	return send_seq(kind, next_seq++, tick);
}

static const char* dump(void) {
	(void)gui_store_dump(&store, text, sizeof(text));
	return text;
}

static const gui_pax_t* pax(uint16_t id) {
	int32_t i = gui_store_find_pax(&store, id);
	TEST_ASSERT_TRUE_MESSAGE(i >= 0, "passenger not stored");
	return &store.pax[i];
}

static const gui_flight_t* flight(uint8_t id) {
	int32_t i = gui_store_find_flight(&store, id);
	TEST_ASSERT_TRUE_MESSAGE(i >= 0, "flight not stored");
	return &store.flights[i];
}

static const gui_aircraft_t* aircraft(uint8_t flight_id) {
	for (int32_t i = 0; i < GUI_STORE_AIRCRAFT; i++) {
		if ((store.aircraft[i].used == true)
				&& (store.aircraft[i].flight_id == flight_id)) {
			return &store.aircraft[i];
		}
	}
	TEST_FAIL_MESSAGE("aircraft not stored");
	return NULL;
}

static bool has_aircraft(uint8_t flight_id) {
	for (int32_t i = 0; i < GUI_STORE_AIRCRAFT; i++) {
		if ((store.aircraft[i].used == true)
				&& (store.aircraft[i].flight_id == flight_id)) {
			return true;
		}
	}
	return false;
}

// Flight 7 (group 1, gate 2) and flight 9 (group 0, gate 3), as one update at tick 10
static void two_flights(void) {
	add_flight(7, 3000);
	add_assign(7, 1, 2);
	add_flight(9, 4000);
	add_assign(9, 0, 3);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 10));
}


/* Tests: updates ------------------------------------------------------------*/
static void test_init_is_empty(void) {
	TEST_ASSERT_EQUAL_STRING("tick - dropped 0\n", dump());
	TEST_ASSERT_FALSE(store.have_tick);
	TEST_ASSERT_EQUAL_UINT32(0, store.packets);
	TEST_ASSERT_EQUAL_INT32(-1, gui_store_find_pax(&store, 0));
	TEST_ASSERT_EQUAL_INT32(-1, gui_store_find_flight(&store, 0));
	TEST_ASSERT_EQUAL_INT32(-1, gui_store_flight_at_gate(&store, 0));
	for (int32_t i = 0; i < GUI_LANES; i++) {
		TEST_ASSERT_EQUAL_UINT8(0, store.lanes[i].count);
	}
}

static void test_update_adds_flight_then_assignment(void) {
	add_flight(7, 3000);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 5));
	TEST_ASSERT_EQUAL_STRING(
		"tick 5 dropped 0\n"
		"flight 7 dep 3000 gate - group - boarded 0 missedgone 0\n", dump());

	add_assign(7, 1, 2);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 6));
	TEST_ASSERT_EQUAL_STRING(
		"tick 6 dropped 0\n"
		"flight 7 dep 3000 gate 2 group 1 boarded 0 missedgone 0\n", dump());
	TEST_ASSERT_EQUAL_INT32(gui_store_find_flight(&store, 7), gui_store_flight_at_gate(&store, 2));
	TEST_ASSERT_EQUAL_UINT32(2, store.packets);
}

static void test_flight_created_again_refreshes_departure_only(void) {
	two_flights();
	add_pax(7, 1);
	add_move(GUI_STAGE_BOARDING, 2, 1);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 11));
	add_remove(1);
	add_flight(7, 3100);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 12));

	TEST_ASSERT_EQUAL_UINT16(3100, flight(7)->departure);
	TEST_ASSERT_TRUE(flight(7)->assigned);
	TEST_ASSERT_EQUAL_UINT8(2, flight(7)->gate);
	TEST_ASSERT_EQUAL_UINT16(1, flight(7)->boarded);
}

static void test_new_flight_with_full_table_evicts_first_unassigned(void) {
	add_flight(1, 100);
	add_assign(1, 0, 0);
	for (uint8_t id = 2; id <= GUI_STORE_FLIGHTS; id++) {
		add_flight(id, 100);
	}
	add_flight(50, 200);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 1));

	TEST_ASSERT_TRUE(gui_store_find_flight(&store, 1) >= 0);
	TEST_ASSERT_EQUAL_INT32(-1, gui_store_find_flight(&store, 2));
	TEST_ASSERT_EQUAL_INT32(1, gui_store_find_flight(&store, 50));
}

static void test_assignment_ignores_unknown_flight_and_bad_group_or_gate(void) {
	add_flight(7, 3000);
	add_assign(8, 0, 0);
	add_assign(7, 4, 0);
	add_assign(7, 0, GUI_GATES);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 1));

	TEST_ASSERT_FALSE(flight(7)->assigned);
	TEST_ASSERT_EQUAL_INT32(-1, gui_store_find_flight(&store, 8));
	TEST_ASSERT_EQUAL_UINT32(3, store.ignored);
}

static void test_assignment_evicts_holder_of_gate_and_passengers_keep_slot(void) {
	add_flight(7, 3000);
	add_assign(7, 1, 2);
	add_pax(7, 1);
	add_flight(9, 4000);
	add_pax(9, 2);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 1));
	TEST_ASSERT_EQUAL_UINT8(2, pax(1)->slot);
	TEST_ASSERT_EQUAL_UINT8(GUI_SLOT_UNKNOWN, pax(2)->slot);

	add_assign(9, 0, 2);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 2));

	TEST_ASSERT_EQUAL_INT32(-1, gui_store_find_flight(&store, 7));
	TEST_ASSERT_EQUAL_INT32(gui_store_find_flight(&store, 9), gui_store_flight_at_gate(&store, 2));
	TEST_ASSERT_EQUAL_UINT8(2, pax(1)->slot);	// its flight has gone, the tag stays
	TEST_ASSERT_TRUE(pax(1)->flight_known);
	TEST_ASSERT_EQUAL_UINT8(2, pax(2)->slot);	// now known
}

static void test_created_passenger_is_unrouted(void) {
	two_flights();
	add_pax(7, 1);
	add_pax(42, 2);	// flight not stored
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 11));

	TEST_ASSERT_EQUAL_UINT8(GUI_LOC_UNROUTED, pax(1)->location);
	TEST_ASSERT_TRUE(pax(1)->flight_known);
	TEST_ASSERT_EQUAL_UINT8(7, pax(1)->flight_id);
	TEST_ASSERT_EQUAL_UINT8(2, pax(1)->slot);
	TEST_ASSERT_FALSE(pax(1)->joined_known);
	TEST_ASSERT_FALSE(pax(1)->missed);
	TEST_ASSERT_EQUAL_INT32(-1, gui_store_pax_position(&store, gui_store_find_pax(&store, 1)));
	TEST_ASSERT_TRUE(pax(2)->flight_known);
	TEST_ASSERT_EQUAL_UINT8(GUI_SLOT_UNKNOWN, pax(2)->slot);
}

static void test_moves_append_at_tail_in_arrival_order(void) {
	two_flights();
	add_pax(7, 1);
	add_pax(7, 2);
	add_pax(7, 3);
	add_move(GUI_STAGE_CHECKIN, 3, 3);
	add_move(GUI_STAGE_CHECKIN, 3, 1);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 11));
	add_move(GUI_STAGE_CHECKIN, 3, 2);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 12));

	const gui_lane_t* lane = gui_store_lane(&store, GUI_STAGE_CHECKIN, 3);
	TEST_ASSERT_EQUAL_UINT8(3, lane->count);
	TEST_ASSERT_EQUAL_INT32(0, gui_store_pax_position(&store, gui_store_find_pax(&store, 3)));
	TEST_ASSERT_EQUAL_INT32(2, gui_store_pax_position(&store, gui_store_find_pax(&store, 2)));
	TEST_ASSERT_TRUE(pax(3)->joined_known);
	TEST_ASSERT_EQUAL_UINT16(11, pax(3)->joined);
	TEST_ASSERT_EQUAL_UINT16(12, pax(2)->joined);
	TEST_ASSERT_EQUAL_STRING(
		"tick 12 dropped 0\n"
		"flight 7 dep 3000 gate 2 group 1 boarded 0 missedgone 0\n"
		"flight 9 dep 4000 gate 3 group 0 boarded 0 missedgone 0\n"
		"lane 0.3: 3/2 1/2 2/2\n", dump());
}

static void test_move_to_same_lane_goes_to_tail(void) {
	two_flights();
	add_pax(7, 1);
	add_pax(7, 2);
	add_move(GUI_STAGE_PASSPORT, 0, 1);
	add_move(GUI_STAGE_PASSPORT, 0, 2);
	add_move(GUI_STAGE_PASSPORT, 0, 1);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 11));

	TEST_ASSERT_EQUAL_INT32(0, gui_store_pax_position(&store, gui_store_find_pax(&store, 2)));
	TEST_ASSERT_EQUAL_INT32(1, gui_store_pax_position(&store, gui_store_find_pax(&store, 1)));
	TEST_ASSERT_EQUAL_UINT8(2, gui_store_lane(&store, GUI_STAGE_PASSPORT, 0)->count);
}

static void test_exits_count_moves_out_of_a_stage(void) {
	two_flights();
	add_pax(7, 1);
	add_move(GUI_STAGE_CHECKIN, 3, 1);	// from unrouted: not an exit
	add_move(GUI_STAGE_CHECKIN, 4, 1);	// same stage: not an exit
	add_move(GUI_STAGE_PASSPORT, 2, 1);
	add_move(GUI_STAGE_SECURITY, 1, 1);
	add_remove(1);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 11));

	TEST_ASSERT_EQUAL_UINT32(1, store.exits[GUI_STAGE_CHECKIN]);
	TEST_ASSERT_EQUAL_UINT32(1, store.exits[GUI_STAGE_PASSPORT]);
	TEST_ASSERT_EQUAL_UINT32(1, store.exits[GUI_STAGE_SECURITY]);
	TEST_ASSERT_EQUAL_UINT32(0, store.exits[GUI_STAGE_LOUNGE]);
}

static void test_removal_from_boarding_head_counts_boarded(void) {
	two_flights();
	add_pax(7, 1);
	add_pax(7, 2);
	add_pax(7, 3);
	add_move(GUI_STAGE_BOARDING, 2, 1);
	add_move(GUI_STAGE_BOARDING, 2, 2);
	add_move(GUI_STAGE_LOUNGE, 2, 3);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 11));

	add_remove(2);	// not the head
	add_remove(3);	// from the lounge
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 12));
	TEST_ASSERT_EQUAL_UINT16(0, flight(7)->boarded);

	add_remove(1);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 13));
	TEST_ASSERT_EQUAL_UINT16(1, flight(7)->boarded);
	TEST_ASSERT_EQUAL_UINT16(0, flight(7)->missed_gone);
	TEST_ASSERT_EQUAL_INT32(-1, gui_store_find_pax(&store, 1));
	TEST_ASSERT_EQUAL_UINT8(0, gui_store_lane(&store, GUI_STAGE_BOARDING, 2)->count);
	TEST_ASSERT_EQUAL_UINT32(2, store.exits[GUI_STAGE_BOARDING]);
}

static void test_removal_of_missed_passenger_counts_missed_gone(void) {
	two_flights();
	add_pax(7, 1);
	add_pax(7, 2);
	add_move(GUI_STAGE_BOARDING, 2, 1);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 11));
	store.pax[gui_store_find_pax(&store, 1)].missed = true;
	store.pax[gui_store_find_pax(&store, 2)].missed = true;

	add_remove(1);	// head of boarding, but missed
	add_remove(2);	// unrouted
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 12));

	TEST_ASSERT_EQUAL_UINT16(0, flight(7)->boarded);
	TEST_ASSERT_EQUAL_UINT16(2, flight(7)->missed_gone);
}

static void test_move_of_unknown_passenger_is_ignored(void) {
	two_flights();
	add_move(GUI_STAGE_CHECKIN, 0, 99);
	add_remove(98);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 11));

	TEST_ASSERT_EQUAL_INT32(-1, gui_store_find_pax(&store, 99));
	TEST_ASSERT_EQUAL_UINT8(0, gui_store_lane(&store, GUI_STAGE_CHECKIN, 0)->count);
	TEST_ASSERT_EQUAL_UINT32(2, store.ignored);
	TEST_ASSERT_EQUAL_UINT16(11, store.tick);
}

static void test_move_to_bad_stage_or_lane_is_ignored(void) {
	two_flights();
	add_pax(7, 1);
	add_move(GUI_STAGE_SECURITY, 3, 1);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 11));

	add_move(GUI_STAGE_COUNT, 0, 1);
	add_move(GUI_STAGE_CHECKIN, GUI_CHECKIN_LANES, 1);
	add_move(GUI_STAGE_PASSPORT, GUI_PASSPORT_LANES, 1);
	add_move(GUI_STAGE_BOARDING, GUI_GATES, 1);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 12));

	TEST_ASSERT_EQUAL_UINT32(4, store.ignored);
	TEST_ASSERT_EQUAL_UINT8(GUI_LOCATION(GUI_STAGE_SECURITY, 3), pax(1)->location);
	TEST_ASSERT_EQUAL_UINT16(11, pax(1)->joined);
	TEST_ASSERT_EQUAL_UINT32(0, store.exits[GUI_STAGE_SECURITY]);
}

static void test_unknown_element_type_rejects_whole_datagram(void) {
	add_flight(7, 3000);
	add_pax(7, 1);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 1));
	const char* before = "tick 1 dropped 0\n"
		"flight 7 dep 3000 gate - group - boarded 0 missedgone 0\n";
	TEST_ASSERT_EQUAL_STRING(before, dump());

	add_flight(8, 3000);
	add_move(GUI_STAGE_CHECKIN, 0, 1);
	uint8_t bad[GUI_ELEMENT_SIZE] = {9, 0, 0, 0};
	(void)memcpy(&pkt[GUI_HEADER_SIZE + ((size_t)pkt_count * GUI_ELEMENT_SIZE)], bad, sizeof(bad));
	pkt_count++;
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_ERR_TYPE, send(GUI_PACKET_UPDATE, 2));

	TEST_ASSERT_EQUAL_STRING(before, dump());
	TEST_ASSERT_EQUAL_UINT8(GUI_LOC_UNROUTED, pax(1)->location);
	TEST_ASSERT_EQUAL_UINT32(1, store.rejected);
	TEST_ASSERT_EQUAL_UINT32(1, store.packets);
}

static void test_short_or_bad_datagram_is_rejected(void) {
	add_flight(7, 3000);
	add_flight(8, 3000);
	gui_header_t h = {GUI_PACKET_UPDATE, 2, 0, 5};
	gui_header_encode(pkt, &h);

	TEST_ASSERT_EQUAL(GUI_PROTOCOL_ERR_SHORT,
		gui_store_apply(&store, pkt, GUI_HEADER_SIZE + GUI_ELEMENT_SIZE, NULL));
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_ERR_SHORT, gui_store_apply(&store, pkt, 3, NULL));
	pkt[0] = 0x5A;
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_ERR_MAGIC,
		gui_store_apply(&store, pkt, GUI_HEADER_SIZE + (2 * GUI_ELEMENT_SIZE), NULL));

	TEST_ASSERT_EQUAL_UINT32(3, store.rejected);
	TEST_ASSERT_EQUAL_UINT32(0, store.packets);
	TEST_ASSERT_FALSE(store.have_tick);
	TEST_ASSERT_EQUAL_STRING("tick - dropped 0\n", dump());
}

static void test_heartbeat_sets_tick_only(void) {
	two_flights();	// seq 0
	gui_header_t h = {GUI_PACKET_HEARTBEAT, 0, 0, 77};
	gui_header_t out = {0};
	gui_header_encode(pkt, &h);
	pkt[4] = 0x34;	// a heartbeat's seq is ignored, whatever it holds
	pkt[2] = 0x12;

	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, gui_store_apply(&store, pkt, GUI_HEADER_SIZE, &out));
	TEST_ASSERT_EQUAL_UINT8(GUI_PACKET_HEARTBEAT, out.kind);
	TEST_ASSERT_EQUAL_UINT16(77, store.tick);
	TEST_ASSERT_EQUAL_UINT32(2, store.packets);
	TEST_ASSERT_TRUE(gui_store_find_flight(&store, 7) >= 0);

	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 78));	// seq 1
	TEST_ASSERT_EQUAL_UINT32(0, store.seq.dropped);
}

static void test_seq_gap_is_counted_as_dropped(void) {
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send_seq(GUI_PACKET_UPDATE, 0xFFFE, 1));
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send_seq(GUI_PACKET_SNAPSHOT, 0xFFFF, 2));
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send_seq(GUI_PACKET_UPDATE, 2, 3));	// 0 and 1 lost

	TEST_ASSERT_EQUAL_UINT32(2, store.seq.dropped);
	TEST_ASSERT_EQUAL_STRING("tick 3 dropped 2\n", dump());
}

static void test_backwards_seq_is_a_restart_not_a_gap(void) {
	// The sender restarted: no drop counted, tracking resumes from the new seq
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send_seq(GUI_PACKET_UPDATE, 500, 1));
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send_seq(GUI_PACKET_UPDATE, 0, 2));
	TEST_ASSERT_EQUAL_UINT32(0, store.seq.dropped);

	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send_seq(GUI_PACKET_UPDATE, 1, 3));
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send_seq(GUI_PACKET_UPDATE, 4, 4));	// 2 and 3 lost
	TEST_ASSERT_EQUAL_UINT32(2, store.seq.dropped);

	// A restart keeps what was counted before it; a duplicate counts nothing
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send_seq(GUI_PACKET_SNAPSHOT, 3, 5));
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send_seq(GUI_PACKET_UPDATE, 3, 6));
	TEST_ASSERT_EQUAL_UINT32(2, store.seq.dropped);

	// The wrap is neither a restart nor a gap
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send_seq(GUI_PACKET_UPDATE, 65534, 7));	// restart
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send_seq(GUI_PACKET_UPDATE, 65535, 8));
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send_seq(GUI_PACKET_UPDATE, 0, 9));
	TEST_ASSERT_EQUAL_UINT32(2, store.seq.dropped);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send_seq(GUI_PACKET_UPDATE, 2, 10));	// 1 lost
	TEST_ASSERT_EQUAL_UINT32(3, store.seq.dropped);
}


/* Tests: snapshots ----------------------------------------------------------*/
static void test_snapshot_replaces_state(void) {
	two_flights();
	add_pax(7, 1);
	add_pax(7, 2);
	add_pax(9, 3);
	add_pax(9, 4);	// unrouted
	add_move(GUI_STAGE_CHECKIN, 3, 1);
	add_move(GUI_STAGE_CHECKIN, 3, 2);
	add_move(GUI_STAGE_PASSPORT, 0, 3);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 11));

	// Flight 9 and passengers 2 and 4 are omitted; 3 has moved ahead of 1
	add_flight(7, 3000);
	add_assign(7, 1, 2);
	add_move(GUI_STAGE_CHECKIN, 3, 3);
	add_move(GUI_STAGE_CHECKIN, 3, 1);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_SNAPSHOT, 20));

	TEST_ASSERT_EQUAL_STRING(
		"tick 20 dropped 0\n"
		"flight 7 dep 3000 gate 2 group 1 boarded 0 missedgone 0\n"
		"lane 0.3: 3/3 1/2\n", dump());
	TEST_ASSERT_EQUAL_INT32(-1, gui_store_find_pax(&store, 2));
	TEST_ASSERT_EQUAL_UINT8(GUI_LOC_UNROUTED, pax(4)->location);	// unrouted: kept once
	TEST_ASSERT_TRUE(pax(4)->survived_snapshot);
	TEST_ASSERT_EQUAL_UINT8(0, gui_store_lane(&store, GUI_STAGE_PASSPORT, 0)->count);
	TEST_ASSERT_EQUAL_UINT8(9, pax(3)->flight_id);	// keeps its flight and slot
	TEST_ASSERT_EQUAL_UINT32(0, store.exits[GUI_STAGE_PASSPORT]);	// snapshots are not exits
}

static void test_snapshot_first_seen_passenger_takes_flight_from_lane(void) {
	add_flight(7, 3000);
	add_assign(7, 1, 2);
	add_flight(9, 4000);
	add_assign(9, 0, 3);
	add_move(GUI_STAGE_CHECKIN, 4, 10);		// group 1: flight 7
	add_move(GUI_STAGE_LOUNGE, 3, 11);		// gate 3: flight 9
	add_move(GUI_STAGE_BOARDING, 2, 12);	// gate 2: flight 7
	add_move(GUI_STAGE_PASSPORT, 0, 13);	// shared: unknown
	add_move(GUI_STAGE_CHECKIN, 9, 14);		// group 3: no flight
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_SNAPSHOT, 1));

	TEST_ASSERT_EQUAL_UINT8(7, pax(10)->flight_id);
	TEST_ASSERT_EQUAL_UINT8(2, pax(10)->slot);
	TEST_ASSERT_EQUAL_UINT8(9, pax(11)->flight_id);
	TEST_ASSERT_EQUAL_UINT8(3, pax(11)->slot);
	TEST_ASSERT_EQUAL_UINT8(7, pax(12)->flight_id);
	TEST_ASSERT_FALSE(pax(13)->flight_known);
	TEST_ASSERT_EQUAL_UINT8(GUI_SLOT_UNKNOWN, pax(13)->slot);
	TEST_ASSERT_FALSE(pax(14)->flight_known);
	TEST_ASSERT_FALSE(pax(10)->joined_known);
	TEST_ASSERT_FALSE(pax(10)->missed);

	// It keeps the unknown tag when it moves on
	add_move(GUI_STAGE_SECURITY, 0, 13);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 2));
	TEST_ASSERT_EQUAL_UINT8(GUI_SLOT_UNKNOWN, pax(13)->slot);
}

static void test_snapshot_keeps_missed_flag_counters_and_joined(void) {
	two_flights();
	add_pax(7, 1);
	add_pax(7, 2);
	add_pax(7, 3);
	add_move(GUI_STAGE_BOARDING, 2, 3);
	add_move(GUI_STAGE_LOUNGE, 2, 1);
	add_move(GUI_STAGE_SECURITY, 0, 2);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 11));
	add_remove(3);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 12));
	store.pax[gui_store_find_pax(&store, 1)].missed = true;

	add_flight(7, 3000);
	add_assign(7, 1, 2);
	add_move(GUI_STAGE_LOUNGE, 2, 1);	// same lane
	add_move(GUI_STAGE_LOUNGE, 2, 2);	// moved on unseen
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_SNAPSHOT, 20));

	TEST_ASSERT_EQUAL_UINT16(1, flight(7)->boarded);
	TEST_ASSERT_TRUE(pax(1)->missed);
	TEST_ASSERT_TRUE(pax(1)->joined_known);
	TEST_ASSERT_EQUAL_UINT16(11, pax(1)->joined);
	TEST_ASSERT_FALSE(pax(2)->joined_known);
	TEST_ASSERT_EQUAL_STRING(
		"tick 20 dropped 0\n"
		"flight 7 dep 3000 gate 2 group 1 boarded 1 missedgone 0\n"
		"lane 3.2: 1/2M 2/2\n", dump());
}

static void test_snapshot_duplicate_and_removal_are_ignored(void) {
	add_flight(7, 3000);
	add_assign(7, 1, 2);
	add_move(GUI_STAGE_CHECKIN, 3, 1);
	add_move(GUI_STAGE_CHECKIN, 4, 1);
	add_move(GUI_STAGE_CHECKIN, 3, 2);
	add_remove(2);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_SNAPSHOT, 1));

	TEST_ASSERT_EQUAL_STRING(
		"tick 1 dropped 0\n"
		"flight 7 dep 3000 gate 2 group 1 boarded 0 missedgone 0\n"
		"lane 0.3: 1/2 2/2\n", dump());
	TEST_ASSERT_EQUAL_UINT32(2, store.ignored);
}

static void test_snapshot_with_created_passenger_keeps_it_unrouted(void) {
	two_flights();
	add_pax(7, 1);
	add_move(GUI_STAGE_CHECKIN, 3, 1);
	add_pax(7, 2);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 11));

	add_flight(7, 3000);
	add_assign(7, 1, 2);
	add_pax(7, 1);	// listed, but in no lane
	add_pax(7, 3);	// new
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_SNAPSHOT, 20));

	TEST_ASSERT_EQUAL_UINT8(GUI_LOC_UNROUTED, pax(1)->location);
	TEST_ASSERT_FALSE(pax(1)->joined_known);
	TEST_ASSERT_FALSE(pax(1)->survived_snapshot);	// listed
	TEST_ASSERT_EQUAL_UINT8(2, pax(3)->slot);
	TEST_ASSERT_TRUE(pax(2)->survived_snapshot);	// unrouted and not listed: kept once
	TEST_ASSERT_EQUAL_UINT8(0, gui_store_lane(&store, GUI_STAGE_CHECKIN, 3)->count);
}

static void test_snapshot_keeps_unrouted_passenger_it_cannot_list(void) {
	two_flights();
	add_pax(7, 1);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 11));

	// Snapshots list passengers by lane: one still walking in cannot be listed
	add_flight(7, 3000);
	add_assign(7, 1, 2);
	add_flight(9, 4000);
	add_assign(9, 0, 3);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_SNAPSHOT, 20));
	TEST_ASSERT_EQUAL_UINT8(GUI_LOC_UNROUTED, pax(1)->location);
	TEST_ASSERT_FALSE(pax(1)->from_snapshot);

	add_move(GUI_STAGE_CHECKIN, 3, 1);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 21));
	TEST_ASSERT_EQUAL_UINT8(1, gui_store_lane(&store, GUI_STAGE_CHECKIN, 3)->count);
	TEST_ASSERT_TRUE(pax(1)->flight_known);
	TEST_ASSERT_EQUAL_UINT8(7, pax(1)->flight_id);
	TEST_ASSERT_EQUAL_UINT8(2, pax(1)->slot);
	TEST_ASSERT_EQUAL_STRING(
		"tick 21 dropped 0\n"
		"flight 7 dep 3000 gate 2 group 1 boarded 0 missedgone 0\n"
		"flight 9 dep 4000 gate 3 group 0 boarded 0 missedgone 0\n"
		"lane 0.3: 1/2\n", dump());
}

static void test_second_snapshot_drops_passenger_never_routed(void) {
	two_flights();
	add_pax(7, 1);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 11));

	add_flight(7, 3000);
	add_assign(7, 1, 2);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_SNAPSHOT, 20));
	TEST_ASSERT_TRUE(gui_store_find_pax(&store, 1) >= 0);

	// A whole snapshot period without being routed: the back end has dropped it
	add_flight(7, 3000);
	add_assign(7, 1, 2);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_SNAPSHOT, 30));
	TEST_ASSERT_EQUAL_INT32(-1, gui_store_find_pax(&store, 1));
}

static void test_snapshot_full_flight_table_evicts_unlisted_flights_first(void) {
	// Flights 1..4 hold gates 0..3, flights 5..8 are not assigned: the table is full
	for (uint8_t id = 1; id <= 8u; id++) {
		add_flight(id, 3000);
		if (id <= 4u) {
			add_assign(id, (uint8_t)(id - 1u), (uint8_t)(id - 1u));
		}
	}
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 1));

	// A snapshot listing eight other flights, assigned ones first
	for (uint8_t id = 20; id <= 27u; id++) {
		add_flight(id, 4000);
		if (id <= 23u) {
			add_assign(id, (uint8_t)(id - 20u), (uint8_t)(id - 20u));
		}
	}
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_SNAPSHOT, 2));

	for (uint8_t id = 20; id <= 27u; id++) {
		TEST_ASSERT_TRUE_MESSAGE(gui_store_find_flight(&store, id) >= 0, "listed flight lost");
	}
	for (uint8_t id = 1; id <= 8u; id++) {
		TEST_ASSERT_EQUAL_INT32(-1, gui_store_find_flight(&store, id));
	}
	for (uint8_t gate = 0; gate < GUI_GATES; gate++) {
		TEST_ASSERT_EQUAL_INT32(gui_store_find_flight(&store, (uint8_t)(20u + gate)),
			gui_store_flight_at_gate(&store, gate));
	}
	TEST_ASSERT_EQUAL_UINT32(0, store.ignored);
}

static void test_snapshot_clears_assignment_it_does_not_repeat(void) {
	add_flight(7, 3000);
	add_assign(7, 1, 2);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 1));
	add_pax(7, 1);
	add_move(GUI_STAGE_BOARDING, 2, 1);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 2));
	add_remove(1);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 3));

	add_flight(7, 3000);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_SNAPSHOT, 4));

	TEST_ASSERT_FALSE(flight(7)->assigned);
	TEST_ASSERT_EQUAL_INT32(-1, gui_store_flight_at_gate(&store, 2));
	TEST_ASSERT_EQUAL_UINT16(1, flight(7)->boarded);	// counters of a listed flight stay
	TEST_ASSERT_EQUAL_STRING(
		"tick 4 dropped 0\n"
		"flight 7 dep 3000 gate - group - boarded 1 missedgone 0\n", dump());
}

static void test_flight_of_group_prefers_open_check_in(void) {
	// Flight 7 (departs 20000) and 9 (departs 40000) share group 1
	add_flight(7, 20000);
	add_assign(7, 1, 2);
	add_flight(9, 40000);
	add_assign(9, 1, 3);
	add_flight(5, 30000);
	add_assign(5, 0, 0);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 1));
	int32_t f7 = gui_store_find_flight(&store, 7);
	int32_t f9 = gui_store_find_flight(&store, 9);
	const uint32_t min = 60000u / (uint32_t)SIMULATION_MS_PER_TICK;

	// Both open: the earliest departure
	TEST_ASSERT_EQUAL_INT32(f7, gui_store_flight_of_group(&store, 1, 10000));
	// 7 closes exactly at T-60: then 9
	TEST_ASSERT_EQUAL_INT32(f7, gui_store_flight_of_group(&store, 1,
		(tick_t)(20000u - (60u * min) - 1u)));
	TEST_ASSERT_EQUAL_INT32(f9, gui_store_flight_of_group(&store, 1,
		(tick_t)(20000u - (60u * min))));
	TEST_ASSERT_EQUAL_INT32(f9, gui_store_flight_of_group(&store, 1,
		(tick_t)(40000u - (100u * min))));
	// Both closed: the latest departure
	TEST_ASSERT_EQUAL_INT32(f9, gui_store_flight_of_group(&store, 1, 39000));
	// Other groups
	TEST_ASSERT_EQUAL_INT32(gui_store_find_flight(&store, 5),
		gui_store_flight_of_group(&store, 0, 10000));
	TEST_ASSERT_EQUAL_INT32(-1, gui_store_flight_of_group(&store, 2, 10000));
}

static void test_snapshot_first_seen_check_in_passenger_takes_open_flight_of_group(void) {
	tick_t now = (tick_t)(40000u - (100u * (60000u / SIMULATION_MS_PER_TICK)));

	add_flight(7, 20000);
	add_assign(7, 1, 2);
	add_flight(9, 40000);
	add_assign(9, 1, 3);
	add_move(GUI_STAGE_CHECKIN, 3, 50);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_SNAPSHOT, now));

	TEST_ASSERT_EQUAL_UINT8(9, pax(50)->flight_id);
	TEST_ASSERT_EQUAL_UINT8(3, pax(50)->slot);
	TEST_ASSERT_TRUE(pax(50)->from_snapshot);
}

static void test_full_passenger_table_ignores_more(void) {
	add_flight(7, 3000);
	for (uint16_t id = 0; id < GUI_MAX_PAX; id++) {
		add_pax(7, (uint16_t)(1000u + id));
	}
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 1));
	add_pax(7, 5000);
	add_move(GUI_STAGE_CHECKIN, 0, 5000);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 2));

	TEST_ASSERT_EQUAL_INT32(-1, gui_store_find_pax(&store, 5000));
	TEST_ASSERT_EQUAL_UINT32(2, store.ignored);

	// The omitted passengers fill the table until the snapshot ends, so a new one is ignored
	// too; being unrouted they are kept by this snapshot and dropped by the next one, and the
	// snapshot after that has room
	add_flight(7, 3000);
	add_move(GUI_STAGE_CHECKIN, 0, 5000);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_SNAPSHOT, 3));
	TEST_ASSERT_EQUAL_INT32(-1, gui_store_find_pax(&store, 5000));
	TEST_ASSERT_TRUE(gui_store_find_pax(&store, 1000) >= 0);			// unrouted: kept once

	add_flight(7, 3000);
	add_move(GUI_STAGE_CHECKIN, 0, 5000);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_SNAPSHOT, 4));
	TEST_ASSERT_EQUAL_INT32(-1, gui_store_find_pax(&store, 5000));
	TEST_ASSERT_EQUAL_INT32(-1, gui_store_find_pax(&store, 1000));	// omitted again: dropped

	add_flight(7, 3000);
	add_move(GUI_STAGE_CHECKIN, 0, 5000);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_SNAPSHOT, 5));
	TEST_ASSERT_TRUE(gui_store_find_pax(&store, 5000) >= 0);
}

static void test_dump_is_deterministic(void) {
	static char first[sizeof(text)];

	add_flight(9, 4000);
	add_flight(7, 3000);
	add_assign(7, 1, 2);
	add_pax(7, 1);
	add_pax(7, 2);
	add_move(GUI_STAGE_BOARDING, 2, 2);
	add_move(GUI_STAGE_BOARDING, 2, 1);
	add_move(GUI_STAGE_PASSPORT, 5, 30);	// unknown: ignored
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 65535));
	add_move(GUI_STAGE_PASSPORT, 5, 30);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_SNAPSHOT, 0));
	(void)memcpy(first, dump(), sizeof(first));

	TEST_ASSERT_EQUAL_STRING(first, dump());
	TEST_ASSERT_EQUAL_STRING(
		"tick 0 dropped 0\n"
		"lane 1.5: 30/?\n", first);

	// Truncation keeps the text terminated and reports what was written
	char small[8];
	TEST_ASSERT_TRUE(gui_store_dump(&store, small, sizeof(small)) == 7u);
	TEST_ASSERT_EQUAL_STRING("tick 0 ", small);
	TEST_ASSERT_TRUE(gui_store_dump(&store, small, 0) == 0u);
}

static void test_dump_lists_flights_in_table_order_and_missed_marks(void) {
	add_flight(9, 4000);
	add_flight(7, 3000);
	add_assign(7, 1, 2);
	add_pax(7, 1);
	add_pax(7, 2);
	add_move(GUI_STAGE_BOARDING, 2, 2);
	add_move(GUI_STAGE_BOARDING, 2, 1);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 300));
	store.pax[gui_store_find_pax(&store, 1)].missed = true;

	TEST_ASSERT_EQUAL_STRING(
		"tick 300 dropped 0\n"
		"flight 9 dep 4000 gate - group - boarded 0 missedgone 0\n"
		"flight 7 dep 3000 gate 2 group 1 boarded 0 missedgone 0\n"
		"lane 4.2: 2/2 1/2M\n", dump());
}


static void test_aircraft_moved_sets_phase_and_creates_arrival_record(void) {
	two_flights();
	add_aircraft_code(7, GUI_AIRCRAFT_TAXI_OUT, 100u);
	add_aircraft(129, GUI_AIRCRAFT_APPROACH);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 20));

	TEST_ASSERT_EQUAL_UINT8(GUI_AIRCRAFT_TAXI_OUT, aircraft(7)->phase);
	TEST_ASSERT_EQUAL_UINT8(100u, aircraft(7)->duration_code);
	TEST_ASSERT_EQUAL_UINT16(20u, aircraft(7)->phase_start);
	TEST_ASSERT_EQUAL_UINT8(GUI_AIRCRAFT_APPROACH, aircraft(129)->phase);
	// An arrival aircraft is its own record, not a flight record.
	TEST_ASSERT_EQUAL_INT32(-1, gui_store_find_flight(&store, 129));

	const uint32_t ignored_before = store.ignored;
	add_aircraft(7, 200u);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_UPDATE, 21));
	TEST_ASSERT_EQUAL_UINT32(ignored_before + 1u, store.ignored);
	TEST_ASSERT_EQUAL_UINT8(GUI_AIRCRAFT_TAXI_OUT, aircraft(7)->phase);
}

static void test_snapshot_carries_capability_and_aircraft(void) {
	add_capability(GUI_CAPABILITY_AIRCRAFT);
	add_flight(7, 3000);
	add_assign(7, 1, 2);
	add_aircraft(7, GUI_AIRCRAFT_HOLD);
	add_aircraft(129, GUI_AIRCRAFT_AT_STAND);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_SNAPSHOT, 30));

	TEST_ASSERT_TRUE(store.aircraft_capable);
	TEST_ASSERT_EQUAL_UINT8(GUI_AIRCRAFT_HOLD, aircraft(7)->phase);
	TEST_ASSERT_EQUAL_UINT8(GUI_AIRCRAFT_AT_STAND, aircraft(129)->phase);

	// A snapshot listing neither drops the aircraft records (and the flight) it omits.
	add_capability(GUI_CAPABILITY_AIRCRAFT);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_SNAPSHOT, 31));
	TEST_ASSERT_TRUE(store.aircraft_capable);
	TEST_ASSERT_FALSE(has_aircraft(7));
	TEST_ASSERT_FALSE(has_aircraft(129));

	// A snapshot without a capability element clears the flag (an older back end).
	add_flight(7, 3000);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, send(GUI_PACKET_SNAPSHOT, 32));
	TEST_ASSERT_FALSE(store.aircraft_capable);
}


int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_init_is_empty);
	RUN_TEST(test_update_adds_flight_then_assignment);
	RUN_TEST(test_flight_created_again_refreshes_departure_only);
	RUN_TEST(test_new_flight_with_full_table_evicts_first_unassigned);
	RUN_TEST(test_assignment_ignores_unknown_flight_and_bad_group_or_gate);
	RUN_TEST(test_assignment_evicts_holder_of_gate_and_passengers_keep_slot);
	RUN_TEST(test_created_passenger_is_unrouted);
	RUN_TEST(test_moves_append_at_tail_in_arrival_order);
	RUN_TEST(test_move_to_same_lane_goes_to_tail);
	RUN_TEST(test_exits_count_moves_out_of_a_stage);
	RUN_TEST(test_removal_from_boarding_head_counts_boarded);
	RUN_TEST(test_removal_of_missed_passenger_counts_missed_gone);
	RUN_TEST(test_move_of_unknown_passenger_is_ignored);
	RUN_TEST(test_move_to_bad_stage_or_lane_is_ignored);
	RUN_TEST(test_unknown_element_type_rejects_whole_datagram);
	RUN_TEST(test_short_or_bad_datagram_is_rejected);
	RUN_TEST(test_heartbeat_sets_tick_only);
	RUN_TEST(test_seq_gap_is_counted_as_dropped);
	RUN_TEST(test_backwards_seq_is_a_restart_not_a_gap);
	RUN_TEST(test_snapshot_replaces_state);
	RUN_TEST(test_snapshot_first_seen_passenger_takes_flight_from_lane);
	RUN_TEST(test_snapshot_keeps_missed_flag_counters_and_joined);
	RUN_TEST(test_snapshot_duplicate_and_removal_are_ignored);
	RUN_TEST(test_snapshot_with_created_passenger_keeps_it_unrouted);
	RUN_TEST(test_snapshot_keeps_unrouted_passenger_it_cannot_list);
	RUN_TEST(test_second_snapshot_drops_passenger_never_routed);
	RUN_TEST(test_snapshot_full_flight_table_evicts_unlisted_flights_first);
	RUN_TEST(test_snapshot_clears_assignment_it_does_not_repeat);
	RUN_TEST(test_flight_of_group_prefers_open_check_in);
	RUN_TEST(test_snapshot_first_seen_check_in_passenger_takes_open_flight_of_group);
	RUN_TEST(test_full_passenger_table_ignores_more);
	RUN_TEST(test_dump_is_deterministic);
	RUN_TEST(test_dump_lists_flights_in_table_order_and_missed_marks);
	RUN_TEST(test_aircraft_moved_sets_phase_and_creates_arrival_record);
	RUN_TEST(test_snapshot_carries_capability_and_aircraft);
	return UNITY_END();
}
