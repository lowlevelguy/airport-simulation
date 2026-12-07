#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "gui_protocol.h"
#include "gui_store.h"
#include "gui_derive.h"


/* Helpers -------------------------------------------------------------------*/
#define MAX_ELEMENTS	(64)
#define DEP7			(40000)		// departure of flight 7 (group 1, gate 2)
#define DEP9			(1000)		// departure of flight 9 (group 0, gate 0): wraps below 0
#define MIN				GUI_TICKS_PER_MIN

static gui_store_t store;
static uint8_t pkt[GUI_HEADER_SIZE + (MAX_ELEMENTS * GUI_ELEMENT_SIZE)];
static uint16_t pkt_count;
static uint16_t next_seq;

void setUp(void) {
	gui_store_init(&store);
	pkt_count = 0;
	next_seq = 0;
}

void tearDown(void) {
}

// The tick at which a flight leaving at `departure` is `d` ticks away
static tick_t at(int32_t departure, int32_t d) {
	return (tick_t)(departure - d);
}

static void add(const gui_element_t* e) {
	gui_element_encode(&pkt[GUI_HEADER_SIZE + ((size_t)pkt_count * GUI_ELEMENT_SIZE)], e);
	pkt_count++;
}

static void add_flight(uint8_t id, tick_t departure, uint8_t group, uint8_t gate) {
	gui_element_t created = {.type = GUI_ELEMENT_FLIGHT_CREATED, .flight_id = id,
		.departure_tick = departure};
	gui_element_t assigned = {.type = GUI_ELEMENT_FLIGHT_ASSIGNED, .flight_id = id,
		.check_in_group = group, .gate = gate};
	add(&created);
	add(&assigned);
}

static void add_pax(uint8_t flight, uint16_t id) {
	gui_element_t e = {.type = GUI_ELEMENT_PASSENGER_CREATED, .flight_id = flight,
		.passenger_id = id};
	add(&e);
}

static void add_move(uint8_t stage, uint8_t lane, uint16_t id) {
	gui_element_t e = {.type = GUI_ELEMENT_PASSENGER_MOVED, .location = GUI_LOCATION(stage, lane),
		.passenger_id = id};
	add(&e);
}

static void add_remove(uint16_t id) {
	gui_element_t e = {.type = GUI_ELEMENT_PASSENGER_MOVED, .location = GUI_LOCATION_REMOVED,
		.passenger_id = id};
	add(&e);
}

static void send_at(uint8_t kind, tick_t tick) {
	gui_header_t h = {kind, pkt_count, next_seq, tick};
	size_t len = GUI_HEADER_SIZE + ((size_t)pkt_count * GUI_ELEMENT_SIZE);

	next_seq++;
	gui_header_encode(pkt, &h);
	pkt_count = 0;
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, gui_store_apply(&store, pkt, len, NULL));
}

static void send(uint8_t kind) {
	send_at(kind, 1);
}

static void flights(void) {
	add_flight(7, DEP7, 1, 2);
	add_flight(9, DEP9, 0, 0);
	send(GUI_PACKET_UPDATE);
}

static bool missed(uint16_t id) {
	int32_t i = gui_store_find_pax(&store, id);
	TEST_ASSERT_TRUE_MESSAGE(i >= 0, "passenger not stored");
	return store.pax[i].missed;
}

static void banner(gui_banner_event_t* e, gui_banner_kind_e kind, const char* text) {
	(void)memset(e, 0, sizeof(*e));
	e->kind = kind;
	(void)strncpy(e->text, text, sizeof(e->text) - 1u);
}


/* Tests: time ---------------------------------------------------------------*/
static void test_tick_diff_wraps(void) {
	TEST_ASSERT_EQUAL_INT32(11, gui_tick_diff(5, 65530));
	TEST_ASSERT_EQUAL_INT32(-11, gui_tick_diff(65530, 5));
	TEST_ASSERT_EQUAL_INT32(0, gui_tick_diff(1234, 1234));
	TEST_ASSERT_EQUAL_INT32(32767, gui_tick_diff(0x7FFF, 0));
	TEST_ASSERT_EQUAL_INT32(-32768, gui_tick_diff(0x8000, 0));
}

static void test_flight_state_boundaries(void) {
	const int32_t deps[2] = {DEP7, DEP9};

	for (int32_t k = 0; k < 2; k++) {
		int32_t dep = deps[k];
		tick_t t = (tick_t)dep;
		TEST_ASSERT_EQUAL(GUI_FLIGHT_SCHED, gui_flight_state(t, at(dep, GUI_T_CHECKIN_OPEN + 1)));
		TEST_ASSERT_EQUAL(GUI_FLIGHT_CHECKIN, gui_flight_state(t, at(dep, GUI_T_CHECKIN_OPEN)));
		TEST_ASSERT_EQUAL(GUI_FLIGHT_CHECKIN, gui_flight_state(t, at(dep, GUI_T_CHECKIN_CLOSE + 1)));
		TEST_ASSERT_EQUAL(GUI_FLIGHT_GATE, gui_flight_state(t, at(dep, GUI_T_CHECKIN_CLOSE)));
		TEST_ASSERT_EQUAL(GUI_FLIGHT_GATE, gui_flight_state(t, at(dep, GUI_T_BOARD_OPEN + 1)));
		TEST_ASSERT_EQUAL(GUI_FLIGHT_BOARD, gui_flight_state(t, at(dep, GUI_T_BOARD_OPEN)));
		TEST_ASSERT_EQUAL(GUI_FLIGHT_BOARD, gui_flight_state(t, at(dep, GUI_T_GATE_CLOSE + 1)));
		TEST_ASSERT_EQUAL(GUI_FLIGHT_CLOSED, gui_flight_state(t, at(dep, GUI_T_GATE_CLOSE)));
		TEST_ASSERT_EQUAL(GUI_FLIGHT_CLOSED, gui_flight_state(t, at(dep, -100)));
	}
}

static void test_countdown_rounds_up_and_colours(void) {
	gui_countdown_t c;

	gui_flight_countdown(DEP7, at(DEP7, GUI_T_CHECKIN_CLOSE + 1), &c);
	TEST_ASSERT_EQUAL(GUI_COUNTDOWN_CHK, c.kind);
	TEST_ASSERT_EQUAL_INT32(1, c.minutes);	// one tick left reads one minute
	TEST_ASSERT_TRUE(c.amber);
	TEST_ASSERT_TRUE(c.red);

	gui_flight_countdown(DEP7, at(DEP7, GUI_T_CHECKIN_CLOSE + MIN), &c);
	TEST_ASSERT_EQUAL_INT32(1, c.minutes);
	gui_flight_countdown(DEP7, at(DEP7, GUI_T_CHECKIN_CLOSE + MIN + 1), &c);
	TEST_ASSERT_EQUAL_INT32(2, c.minutes);

	gui_flight_countdown(DEP7, at(DEP7, GUI_T_CHECKIN_CLOSE + (3 * MIN) - 1), &c);
	TEST_ASSERT_TRUE(c.red);
	gui_flight_countdown(DEP7, at(DEP7, GUI_T_CHECKIN_CLOSE + (3 * MIN)), &c);
	TEST_ASSERT_FALSE(c.red);
	TEST_ASSERT_TRUE(c.amber);
	gui_flight_countdown(DEP7, at(DEP7, GUI_T_CHECKIN_CLOSE + (10 * MIN) - 1), &c);
	TEST_ASSERT_TRUE(c.amber);
	gui_flight_countdown(DEP7, at(DEP7, GUI_T_CHECKIN_CLOSE + (10 * MIN)), &c);
	TEST_ASSERT_FALSE(c.amber);
	TEST_ASSERT_EQUAL_INT32(10, c.minutes);

	// Before check-in opens: never amber or red
	gui_flight_countdown(DEP7, at(DEP7, GUI_T_CHECKIN_OPEN + 1), &c);
	TEST_ASSERT_EQUAL(GUI_COUNTDOWN_OPENS, c.kind);
	TEST_ASSERT_EQUAL_INT32(1, c.minutes);
	TEST_ASSERT_FALSE(c.amber);
	TEST_ASSERT_FALSE(c.red);

	// Gate countdown from check-in close (state GATE) and while boarding
	gui_flight_countdown(DEP7, at(DEP7, GUI_T_CHECKIN_CLOSE), &c);
	TEST_ASSERT_EQUAL(GUI_COUNTDOWN_GATE, c.kind);
	TEST_ASSERT_EQUAL_INT32(45, c.minutes);
	gui_flight_countdown(DEP7, at(DEP7, GUI_T_GATE_CLOSE + 1), &c);
	TEST_ASSERT_EQUAL(GUI_COUNTDOWN_GATE, c.kind);
	TEST_ASSERT_EQUAL_INT32(1, c.minutes);
	TEST_ASSERT_TRUE(c.red);

	gui_flight_countdown(DEP7, at(DEP7, GUI_T_GATE_CLOSE), &c);
	TEST_ASSERT_EQUAL(GUI_COUNTDOWN_NONE, c.kind);
	TEST_ASSERT_EQUAL_INT32(0, c.minutes);
	TEST_ASSERT_FALSE(c.amber);
	TEST_ASSERT_FALSE(c.red);
}

static void test_clock_observes_forward_only_and_wraps(void) {
	gui_clock_t clock;

	gui_clock_init(&clock);
	gui_clock_observe(&clock, 1000);
	TEST_ASSERT_EQUAL_UINT32(1000, clock.ticks);	// starts at the tick's own value
	gui_clock_observe(&clock, 1100);
	TEST_ASSERT_EQUAL_UINT32(1100, clock.ticks);
	gui_clock_observe(&clock, 1050);				// behind: ignored
	TEST_ASSERT_EQUAL_UINT32(1100, clock.ticks);
	gui_clock_observe(&clock, 1101);
	TEST_ASSERT_EQUAL_UINT32(1101, clock.ticks);

	gui_clock_init(&clock);
	gui_clock_observe(&clock, 65530);
	gui_clock_observe(&clock, 10);					// across the wire wrap
	TEST_ASSERT_EQUAL_UINT32(65546, clock.ticks);
}

static void test_format_clock(void) {
	char out[9];

	gui_format_clock(0, false, out);
	TEST_ASSERT_EQUAL_STRING("00:00", out);
	gui_format_clock(7200, false, out);				// 3600 s
	TEST_ASSERT_EQUAL_STRING("01:00", out);
	gui_format_clock(7322, true, out);				// 3661 s
	TEST_ASSERT_EQUAL_STRING("01:01:01", out);
	gui_format_clock(7323, true, out);				// half seconds round down
	TEST_ASSERT_EQUAL_STRING("01:01:01", out);
	gui_format_clock(172800, false, out);			// 24 h
	TEST_ASSERT_EQUAL_STRING("00:00", out);
	gui_format_clock(172800 + 7200 + 119, true, out);
	TEST_ASSERT_EQUAL_STRING("01:00:59", out);
	gui_format_clock(UINT32_MAX, true, out);		// 2147483647.5 s
	TEST_ASSERT_EQUAL_STRING("03:14:07", out);
}

static void test_flight_label(void) {
	char out[6];

	gui_flight_label(7, out);
	TEST_ASSERT_EQUAL_STRING("FL007", out);
	gui_flight_label(104, out);
	TEST_ASSERT_EQUAL_STRING("FL104", out);
	gui_flight_label(255, out);
	TEST_ASSERT_EQUAL_STRING("FL255", out);
}


/* Tests: missed and counts --------------------------------------------------*/
static void test_missed_at_check_in_close(void) {
	flights();
	add_pax(7, 1);
	add_pax(7, 2);
	add_pax(7, 3);
	add_pax(7, 4);
	add_move(GUI_STAGE_CHECKIN, 3, 1);	// head: in service, may finish
	add_move(GUI_STAGE_CHECKIN, 3, 2);
	add_move(GUI_STAGE_PASSPORT, 0, 4);
	send(GUI_PACKET_UPDATE);			// 3 stays unrouted

	gui_derive_update(&store, at(DEP7, GUI_T_CHECKIN_CLOSE + 1));
	TEST_ASSERT_FALSE(missed(2));
	TEST_ASSERT_FALSE(missed(3));

	gui_derive_update(&store, at(DEP7, GUI_T_CHECKIN_CLOSE));
	TEST_ASSERT_FALSE(missed(1));
	TEST_ASSERT_TRUE(missed(2));
	TEST_ASSERT_TRUE(missed(3));
	TEST_ASSERT_FALSE(missed(4));

	// 2 becomes the head when 1 leaves: it stays missed
	add_move(GUI_STAGE_PASSPORT, 0, 1);
	send(GUI_PACKET_UPDATE);
	gui_derive_update(&store, at(DEP7, GUI_T_CHECKIN_CLOSE - 1));
	TEST_ASSERT_TRUE(missed(2));
	TEST_ASSERT_FALSE(missed(1));
}

static void test_missed_at_gate_close(void) {
	flights();
	add_pax(7, 1);
	add_pax(7, 2);
	add_pax(7, 3);
	add_pax(7, 4);
	add_move(GUI_STAGE_BOARDING, 2, 1);
	add_move(GUI_STAGE_BOARDING, 2, 2);
	add_move(GUI_STAGE_LOUNGE, 2, 3);
	add_move(GUI_STAGE_SECURITY, 1, 4);
	add_move(GUI_STAGE_SECURITY, 1, 50);	// unknown passenger: ignored by the store
	send(GUI_PACKET_UPDATE);

	gui_derive_update(&store, at(DEP7, GUI_T_GATE_CLOSE + 1));
	TEST_ASSERT_FALSE(missed(2));
	TEST_ASSERT_FALSE(missed(4));

	gui_derive_update(&store, at(DEP7, GUI_T_GATE_CLOSE));
	TEST_ASSERT_FALSE(missed(1));
	TEST_ASSERT_TRUE(missed(2));
	TEST_ASSERT_TRUE(missed(3));
	TEST_ASSERT_TRUE(missed(4));
}

static void test_missed_needs_known_stored_flight(void) {
	flights();
	add_pax(42, 1);						// flight not stored
	send(GUI_PACKET_UPDATE);
	add_flight(7, DEP7, 1, 2);
	add_move(GUI_STAGE_PASSPORT, 0, 2);	// first seen in a shared lane: flight unknown
	add_pax(42, 1);
	send(GUI_PACKET_SNAPSHOT);

	gui_derive_update(&store, at(DEP7, -1000));
	TEST_ASSERT_FALSE(missed(1));
	TEST_ASSERT_FALSE(missed(2));
}

static void test_flight_stats(void) {
	gui_flight_stats_t s;

	flights();
	add_pax(7, 1);
	add_pax(7, 2);
	add_pax(7, 3);
	add_pax(7, 4);
	add_pax(7, 5);
	add_pax(7, 6);
	add_pax(9, 7);
	add_move(GUI_STAGE_BOARDING, 2, 1);
	add_move(GUI_STAGE_BOARDING, 2, 2);
	add_move(GUI_STAGE_LOUNGE, 2, 3);
	add_move(GUI_STAGE_CHECKIN, 4, 4);
	add_move(GUI_STAGE_CHECKIN, 4, 5);	// 6 unrouted
	send(GUI_PACKET_UPDATE);
	add_remove(1);						// boarded
	send(GUI_PACKET_UPDATE);
	store.pax[gui_store_find_pax(&store, 5)].missed = true;
	store.pax[gui_store_find_pax(&store, 6)].missed = true;
	add_remove(6);						// missed and gone
	send(GUI_PACKET_UPDATE);

	TEST_ASSERT_TRUE(gui_flight_stats(&store, 2, &s));
	TEST_ASSERT_EQUAL_UINT16(1, s.boarded);
	TEST_ASSERT_EQUAL_UINT16(2, s.missed);		// 5, plus 6 gone
	TEST_ASSERT_EQUAL_UINT16(3, s.in_system);	// 2, 3, 4
	TEST_ASSERT_EQUAL_UINT16(2, s.stage[GUI_STAGE_CHECKIN]);	// 4 and missed 5
	TEST_ASSERT_EQUAL_UINT16(0, s.stage[GUI_STAGE_PASSPORT]);
	TEST_ASSERT_EQUAL_UINT16(1, s.stage[GUI_STAGE_LOUNGE]);
	TEST_ASSERT_EQUAL_UINT16(1, s.stage[GUI_STAGE_BOARDING]);

	TEST_ASSERT_TRUE(gui_flight_stats(&store, 0, &s));
	TEST_ASSERT_EQUAL_UINT16(1, s.in_system);	// 7, unrouted
	TEST_ASSERT_EQUAL_UINT16(0, s.stage[GUI_STAGE_CHECKIN]);

	TEST_ASSERT_FALSE(gui_flight_stats(&store, 1, &s));	// idle slot
	TEST_ASSERT_EQUAL_UINT16(0, s.in_system);
	TEST_ASSERT_FALSE(gui_flight_stats(&store, GUI_SLOT_UNKNOWN, &s));
}

static void test_bar_split(void) {
	int32_t w[4];

	// Largest remainder, ties to the lower index; sums to the width
	const uint16_t card[4] = {14, 30, 2, 2};
	gui_bar_split(card, 4, 48, 128, w);
	TEST_ASSERT_EQUAL_INT32_ARRAY(((int32_t[]){38, 80, 5, 5}), w, 4);

	// Sum below the total: the bar is partly empty
	const uint16_t half[2] = {1, 1};
	gui_bar_split(half, 2, 4, 10, w);
	TEST_ASSERT_EQUAL_INT32_ARRAY(((int32_t[]){3, 2}), w, 2);

	// A non-zero count gets at least 1 px, taken from the widest
	const uint16_t tiny[3] = {1000, 1, 1};
	gui_bar_split(tiny, 3, 1002, 10, w);
	TEST_ASSERT_EQUAL_INT32_ARRAY(((int32_t[]){8, 1, 1}), w, 3);

	// ... unless the target cannot afford it
	const uint16_t few[3] = {1, 1, 1};
	gui_bar_split(few, 3, 1000, 10, w);
	TEST_ASSERT_EQUAL_INT32_ARRAY(((int32_t[]){0, 0, 0}), w, 3);
	gui_bar_split(few, 3, 30, 1, w);	// target round(0.1) = 0
	TEST_ASSERT_EQUAL_INT32_ARRAY(((int32_t[]){0, 0, 0}), w, 3);

	// Zero total draws nothing
	gui_bar_split(card, 4, 0, 128, w);
	TEST_ASSERT_EQUAL_INT32_ARRAY(((int32_t[]){0, 0, 0, 0}), w, 4);

	// Every split sums to round(width * sum / total)
	for (uint16_t a = 0; a < 20; a++) {
		const uint16_t c[4] = {a, (uint16_t)(19u - a), (uint16_t)(a % 3u), 1};
		int32_t sum = (int32_t)c[0] + (int32_t)c[1] + (int32_t)c[2] + (int32_t)c[3];
		for (int32_t total = sum; total < sum + 30; total += 7) {
			gui_bar_split(c, 4, total, 128, w);
			int32_t target = ((2 * 128 * sum) + total) / (2 * total);
			TEST_ASSERT_EQUAL_INT32(target, w[0] + w[1] + w[2] + w[3]);
			for (int32_t i = 0; i < 4; i++) {
				TEST_ASSERT_TRUE((c[i] == 0u) ? (w[i] == 0) : (w[i] >= 1));
			}
		}
	}
}


/* Tests: lanes and alerts ---------------------------------------------------*/
static void test_lane_serving(void) {
	flights();
	add_pax(7, 1);
	add_pax(7, 2);
	add_pax(7, 3);
	add_pax(7, 4);
	add_pax(7, 5);
	add_pax(7, 6);
	add_move(GUI_STAGE_CHECKIN, 3, 1);		// group 1: flight 7
	add_move(GUI_STAGE_CHECKIN, 9, 2);		// group 3: no flight
	add_move(GUI_STAGE_PASSPORT, 1, 3);
	add_move(GUI_STAGE_LOUNGE, 2, 4);
	add_move(GUI_STAGE_BOARDING, 2, 5);
	add_move(GUI_STAGE_SECURITY, 3, 6);
	send(GUI_PACKET_UPDATE);
	tick_t checkin = at(DEP7, GUI_T_CHECKIN_CLOSE + 1);
	tick_t board = at(DEP7, GUI_T_BOARD_OPEN);

	TEST_ASSERT_TRUE(gui_lane_serving(&store, GUI_STAGE_CHECKIN, 3, checkin));
	TEST_ASSERT_FALSE(gui_lane_serving(&store, GUI_STAGE_CHECKIN, 3, board));
	TEST_ASSERT_FALSE(gui_lane_serving(&store, GUI_STAGE_CHECKIN, 4, checkin));	// empty
	TEST_ASSERT_FALSE(gui_lane_serving(&store, GUI_STAGE_CHECKIN, 9, checkin));
	TEST_ASSERT_TRUE(gui_lane_serving(&store, GUI_STAGE_PASSPORT, 1, checkin));
	TEST_ASSERT_FALSE(gui_lane_serving(&store, GUI_STAGE_PASSPORT, 0, checkin));
	TEST_ASSERT_TRUE(gui_lane_serving(&store, GUI_STAGE_SECURITY, 3, board));
	TEST_ASSERT_FALSE(gui_lane_serving(&store, GUI_STAGE_LOUNGE, 2, board));
	TEST_ASSERT_FALSE(gui_lane_serving(&store, GUI_STAGE_BOARDING, 2, checkin));
	TEST_ASSERT_TRUE(gui_lane_serving(&store, GUI_STAGE_BOARDING, 2, board));
	TEST_ASSERT_FALSE(gui_lane_serving(&store, GUI_STAGE_COUNT, 0, board));
	TEST_ASSERT_FALSE(gui_lane_serving(&store, GUI_STAGE_PASSPORT, GUI_PASSPORT_LANES, board));
}

static void test_shared_check_in_group_serves_the_open_flight(void) {
	// Flight 7 has closed; flight 9, assigned the same group, is in check-in
	tick_t now = (tick_t)(40000 - (100 * MIN));
	add_flight(7, 20000, 1, 2);
	add_flight(9, 40000, 1, 3);
	add_move(GUI_STAGE_CHECKIN, 3, 50);		// first seen: in the group's lanes
	send_at(GUI_PACKET_SNAPSHOT, now);

	int32_t i = gui_store_find_pax(&store, 50);
	TEST_ASSERT_TRUE(i >= 0);
	TEST_ASSERT_EQUAL_UINT8(9, store.pax[i].flight_id);
	TEST_ASSERT_EQUAL_UINT8(3, store.pax[i].slot);
	TEST_ASSERT_TRUE(gui_lane_serving(&store, GUI_STAGE_CHECKIN, 3, now));
	gui_derive_update(&store, now);
	TEST_ASSERT_FALSE(missed(50));			// the head of an open check-in lane
}

static void test_building_alert_check_in(void) {
	flights();
	add_pax(7, 1);
	send(GUI_PACKET_UPDATE);			// unrouted counts as still to check in

	TEST_ASSERT_FALSE(gui_building_alert(&store, GUI_STAGE_CHECKIN,
		at(DEP7, GUI_T_CHECKIN_CLOSE + (15 * MIN) + 1)));
	TEST_ASSERT_TRUE(gui_building_alert(&store, GUI_STAGE_CHECKIN,
		at(DEP7, GUI_T_CHECKIN_CLOSE + (15 * MIN))));
	TEST_ASSERT_TRUE(gui_building_alert(&store, GUI_STAGE_CHECKIN,
		at(DEP7, GUI_T_CHECKIN_CLOSE + 1)));
	TEST_ASSERT_FALSE(gui_building_alert(&store, GUI_STAGE_CHECKIN,
		at(DEP7, GUI_T_CHECKIN_CLOSE)));	// closed: no longer an alert

	add_move(GUI_STAGE_CHECKIN, 3, 1);
	send(GUI_PACKET_UPDATE);
	TEST_ASSERT_TRUE(gui_building_alert(&store, GUI_STAGE_CHECKIN, at(DEP7, GUI_T_CHECKIN_CLOSE + 1)));
	add_move(GUI_STAGE_PASSPORT, 0, 1);
	send(GUI_PACKET_UPDATE);
	TEST_ASSERT_FALSE(gui_building_alert(&store, GUI_STAGE_CHECKIN, at(DEP7, GUI_T_CHECKIN_CLOSE + 1)));
}

static void test_building_alert_passport_and_security(void) {
	flights();
	add_pax(7, 1);
	add_move(GUI_STAGE_PASSPORT, 0, 1);
	send(GUI_PACKET_UPDATE);

	TEST_ASSERT_FALSE(gui_building_alert(&store, GUI_STAGE_PASSPORT,
		at(DEP7, GUI_T_GATE_CLOSE + (10 * MIN) + 1)));
	TEST_ASSERT_TRUE(gui_building_alert(&store, GUI_STAGE_PASSPORT,
		at(DEP7, GUI_T_GATE_CLOSE + (10 * MIN))));
	TEST_ASSERT_TRUE(gui_building_alert(&store, GUI_STAGE_PASSPORT, at(DEP7, GUI_T_GATE_CLOSE + 1)));
	TEST_ASSERT_FALSE(gui_building_alert(&store, GUI_STAGE_PASSPORT, at(DEP7, GUI_T_GATE_CLOSE)));
	TEST_ASSERT_FALSE(gui_building_alert(&store, GUI_STAGE_SECURITY, at(DEP7, GUI_T_GATE_CLOSE + 1)));
	TEST_ASSERT_FALSE(gui_building_alert(&store, GUI_STAGE_LOUNGE, at(DEP7, GUI_T_GATE_CLOSE + 1)));
	TEST_ASSERT_FALSE(gui_building_alert(&store, GUI_STAGE_BOARDING, at(DEP7, GUI_T_GATE_CLOSE + 1)));

	add_move(GUI_STAGE_SECURITY, 2, 1);
	send(GUI_PACKET_UPDATE);
	TEST_ASSERT_TRUE(gui_building_alert(&store, GUI_STAGE_SECURITY, at(DEP7, GUI_T_GATE_CLOSE + 1)));
	TEST_ASSERT_FALSE(gui_building_alert(&store, GUI_STAGE_PASSPORT, at(DEP7, GUI_T_GATE_CLOSE + 1)));
}


/* Tests: banners ------------------------------------------------------------*/
static void test_banners_on_crossing_in_slot_order(void) {
	gui_banner_event_t out[8];

	// Both flights 60 minutes from departure at the same tick
	add_flight(7, DEP7, 1, 2);
	add_flight(9, (tick_t)DEP7, 0, 0);
	send(GUI_PACKET_UPDATE);

	tick_t prev = at(DEP7, GUI_T_CHECKIN_CLOSE + 1);
	tick_t now = at(DEP7, GUI_T_CHECKIN_CLOSE);
	TEST_ASSERT_EQUAL_INT32(2, gui_derive_banners(&store, prev, now, out, 8));
	TEST_ASSERT_EQUAL(GUI_BANNER_CHECKIN_CLOSED, out[0].kind);
	TEST_ASSERT_EQUAL_UINT8(0, out[0].slot);
	TEST_ASSERT_EQUAL_STRING("FL009 CHECK-IN CLOSED", out[0].text);
	TEST_ASSERT_FALSE(out[0].alert);
	TEST_ASSERT_EQUAL_UINT8(2, out[1].slot);
	TEST_ASSERT_EQUAL_STRING("FL007 CHECK-IN CLOSED", out[1].text);

	// The next step does not cross it again
	TEST_ASSERT_EQUAL_INT32(0, gui_derive_banners(&store, now, (tick_t)(now + 1u), out, 8));

	// Capacity is respected
	TEST_ASSERT_EQUAL_INT32(1, gui_derive_banners(&store, prev, now, out, 1));
	TEST_ASSERT_EQUAL_UINT8(0, out[0].slot);
}

static void test_banner_texts_and_alerts(void) {
	gui_banner_event_t out[8];
	const struct {
		int32_t minutes;
		gui_banner_kind_e kind;
		bool alert;
		const char* text;
	} cases[6] = {
		{180, GUI_BANNER_CHECKIN_OPEN, false, "FL007 CHECK-IN OPEN"},
		{75, GUI_BANNER_CHECKIN_WARN, true, "FL007 CHECK-IN CLOSES T-15M"},
		{60, GUI_BANNER_CHECKIN_CLOSED, false, "FL007 CHECK-IN CLOSED"},
		{40, GUI_BANNER_BOARD_OPEN, false, "FL007 BOARDING OPEN"},
		{25, GUI_BANNER_GATE_WARN, true, "FL007 GATE CLOSES T-10M"},
		{15, GUI_BANNER_GATE_CLOSED, false, "FL007 GATE CLOSED"},
	};

	add_flight(7, DEP7, 1, 2);
	send(GUI_PACKET_UPDATE);

	for (int32_t i = 0; i < 6; i++) {
		int32_t th = cases[i].minutes * MIN;
		TEST_ASSERT_EQUAL_INT32(1, gui_derive_banners(&store, at(DEP7, th + 5), at(DEP7, th - 5),
			out, 8));
		TEST_ASSERT_EQUAL(cases[i].kind, out[0].kind);
		TEST_ASSERT_EQUAL(cases[i].alert, out[0].alert);
		TEST_ASSERT_EQUAL_STRING(cases[i].text, out[0].text);
		// Leaving the threshold (it was reached in the previous frame) is not a crossing
		TEST_ASSERT_EQUAL_INT32(0, gui_derive_banners(&store, at(DEP7, th), at(DEP7, th - 1),
			out, 8));
	}
}

static void test_no_banners_on_jumps_or_unassigned(void) {
	gui_banner_event_t out[8];
	gui_element_t created = {.type = GUI_ELEMENT_FLIGHT_CREATED, .flight_id = 3,
		.departure_tick = DEP7};

	add(&created);	// not assigned: no slot, no banner
	send(GUI_PACKET_UPDATE);
	TEST_ASSERT_EQUAL_INT32(0, gui_derive_banners(&store, at(DEP7, GUI_T_CHECKIN_CLOSE + 1),
		at(DEP7, GUI_T_CHECKIN_CLOSE), out, 8));

	add_flight(7, DEP7, 1, 2);
	send(GUI_PACKET_UPDATE);
	tick_t before = at(DEP7, GUI_T_CHECKIN_CLOSE + 60);
	TEST_ASSERT_EQUAL_INT32(0, gui_derive_banners(&store, before,
		at(DEP7, GUI_T_CHECKIN_CLOSE + 60 - MIN), out, 8));	// a minute: a resync
	TEST_ASSERT_EQUAL_INT32(1, gui_derive_banners(&store, before,
		at(DEP7, GUI_T_CHECKIN_CLOSE + 61 - MIN), out, 8));
	TEST_ASSERT_EQUAL_INT32(0, gui_derive_banners(&store, at(DEP7, GUI_T_CHECKIN_CLOSE),
		at(DEP7, GUI_T_CHECKIN_CLOSE + 1), out, 8));		// backwards
	TEST_ASSERT_EQUAL_INT32(0, gui_derive_banners(&store, before, before, out, 8));
}

static void test_banner_ring_timing(void) {
	gui_banners_t ring;
	gui_banner_event_t a;
	gui_banner_event_t b;
	banner(&a, GUI_BANNER_CHECKIN_OPEN, "A");
	banner(&b, GUI_BANNER_BOARD_OPEN, "B");

	gui_banners_init(&ring);
	TEST_ASSERT_NULL(gui_banners_current(&ring));
	gui_banners_update(&ring, 5000);
	TEST_ASSERT_NULL(gui_banners_current(&ring));

	gui_banners_push(&ring, &a);
	gui_banners_update(&ring, GUI_BANNER_MS - 1);
	TEST_ASSERT_EQUAL_STRING("A", gui_banners_current(&ring)->text);
	gui_banners_update(&ring, 1);
	TEST_ASSERT_NULL(gui_banners_current(&ring));

	// Another one waiting shortens the shown one
	gui_banners_push(&ring, &a);
	gui_banners_push(&ring, &b);
	gui_banners_update(&ring, GUI_BANNER_SHORT_MS - 1);
	TEST_ASSERT_EQUAL_STRING("A", gui_banners_current(&ring)->text);
	gui_banners_update(&ring, 1);
	TEST_ASSERT_EQUAL_STRING("B", gui_banners_current(&ring)->text);
	gui_banners_update(&ring, GUI_BANNER_SHORT_MS);
	TEST_ASSERT_EQUAL_STRING("B", gui_banners_current(&ring)->text);	// alone: full time
	gui_banners_update(&ring, GUI_BANNER_MS - GUI_BANNER_SHORT_MS);
	TEST_ASSERT_NULL(gui_banners_current(&ring));
}

static void test_banner_ring_drops_oldest_on_overflow(void) {
	gui_banners_t ring;
	char name[2] = {0};

	gui_banners_init(&ring);
	for (int32_t i = 0; i <= GUI_MAX_BANNERS; i++) {
		name[0] = (char)('0' + i);
		gui_banner_event_t e;
		banner(&e, GUI_BANNER_GATE_WARN, name);
		gui_banners_push(&ring, &e);
	}

	TEST_ASSERT_EQUAL_INT32(GUI_MAX_BANNERS, ring.count);
	TEST_ASSERT_EQUAL_STRING("1", gui_banners_current(&ring)->text);
	for (int32_t i = 1; i <= GUI_MAX_BANNERS; i++) {
		name[0] = (char)('0' + i);
		TEST_ASSERT_EQUAL_STRING(name, gui_banners_current(&ring)->text);
		gui_banners_update(&ring, GUI_BANNER_MS);
	}
	TEST_ASSERT_NULL(gui_banners_current(&ring));
}

static void test_banner_current_while_its_state_lasts(void) {
	gui_banner_event_t out[8];
	const struct {
		int32_t minutes;		// the banner's deadline
		int32_t until;			// ... and the end of the state it announces
	} cases[6] = {
		{180, 60}, {75, 60}, {60, 40}, {40, 15}, {25, 15}, {15, -32768},
	};

	add_flight(7, DEP7, 1, 2);
	send(GUI_PACKET_UPDATE);

	for (int32_t i = 0; i < 6; i++) {
		int32_t th = cases[i].minutes * MIN;
		TEST_ASSERT_EQUAL_INT32(1, gui_derive_banners(&store, at(DEP7, th + 1), at(DEP7, th),
			out, 8));
		TEST_ASSERT_EQUAL_UINT8(7, out[0].flight_id);
		TEST_ASSERT_TRUE(gui_banner_current(&store, &out[0], at(DEP7, th)));
		if (cases[i].until > -32768) {
			int32_t end = cases[i].until * MIN;
			TEST_ASSERT_TRUE(gui_banner_current(&store, &out[0], at(DEP7, end + 1)));
			TEST_ASSERT_FALSE(gui_banner_current(&store, &out[0], at(DEP7, end)));
		} else {
			TEST_ASSERT_TRUE(gui_banner_current(&store, &out[0], at(DEP7, 0)));
		}
	}

	// Another flight in its slot, or none: not current
	TEST_ASSERT_EQUAL_INT32(1, gui_derive_banners(&store, at(DEP7, (40 * MIN) + 1),
		at(DEP7, 40 * MIN), out, 8));
	add_flight(8, DEP7, 0, 2);		// takes gate 2 from flight 7
	send(GUI_PACKET_UPDATE);
	TEST_ASSERT_FALSE(gui_banner_current(&store, &out[0], at(DEP7, 40 * MIN)));
	out[0].slot = 3;
	TEST_ASSERT_FALSE(gui_banner_current(&store, &out[0], at(DEP7, 40 * MIN)));
	out[0].slot = GUI_SLOT_UNKNOWN;
	TEST_ASSERT_FALSE(gui_banner_current(&store, &out[0], at(DEP7, 40 * MIN)));
}

static void test_banner_prune_drops_passed_events_in_order(void) {
	static gui_banners_t ring;	// static: the ring alone is near the stack-usage limit
	gui_banner_event_t out[8];
	gui_banner_event_t warn;
	gui_banner_event_t board;
	gui_banner_event_t gone;

	add_flight(7, DEP7, 1, 2);
	add_flight(9, (tick_t)(DEP7 + (10 * MIN)), 0, 0);
	send(GUI_PACKET_UPDATE);

	// Flight 7's gate warning (current until its T-15); flight 9, leaving 10 minutes later, has
	// opened boarding (current until its own T-15); and a banner of a flight never stored
	TEST_ASSERT_EQUAL_INT32(1, gui_derive_banners(&store, at(DEP7, (25 * MIN) + 1),
		at(DEP7, 25 * MIN), out, 8));
	warn = out[0];
	TEST_ASSERT_EQUAL_INT32(1, gui_derive_banners(&store, at(DEP7 + (10 * MIN), (40 * MIN) + 1),
		at(DEP7 + (10 * MIN), 40 * MIN), out, 8));
	board = out[0];
	TEST_ASSERT_EQUAL_STRING("FL009 BOARDING OPEN", board.text);
	gone = warn;
	gone.flight_id = 3;
	(void)strncpy(gone.text, "GONE", sizeof(gone.text));

	gui_banners_init(&ring);
	gui_banners_push(&ring, &warn);
	gui_banners_push(&ring, &gone);
	gui_banners_push(&ring, &board);
	gui_banners_update(&ring, 100);

	// Everything current but the unknown flight: the shown one keeps its time
	TEST_ASSERT_EQUAL_INT32(1, gui_banners_prune(&ring, &store, at(DEP7, 25 * MIN)));
	TEST_ASSERT_EQUAL_INT32(2, ring.count);
	TEST_ASSERT_EQUAL_UINT32(100, ring.shown_ms);
	TEST_ASSERT_EQUAL_STRING(warn.text, gui_banners_current(&ring)->text);

	// Flight 7's gate closes: its warning has passed and is dropped; flight 9's banner is next
	TEST_ASSERT_EQUAL_INT32(1, gui_banners_prune(&ring, &store, at(DEP7, 15 * MIN)));
	TEST_ASSERT_EQUAL_INT32(1, ring.count);
	TEST_ASSERT_EQUAL_UINT32(0, ring.shown_ms);
	TEST_ASSERT_EQUAL_STRING("FL009 BOARDING OPEN", gui_banners_current(&ring)->text);

	TEST_ASSERT_EQUAL_INT32(1, gui_banners_prune(&ring, &store, at(DEP7 + (10 * MIN), 15 * MIN)));
	TEST_ASSERT_NULL(gui_banners_current(&ring));
	TEST_ASSERT_EQUAL_INT32(0, gui_banners_prune(&ring, &store, at(DEP7, 0)));
}

static void test_latest_banner_is_the_most_recent_crossing(void) {
	gui_banner_event_t e;

	// Nothing before the first deadline, nor without a flight at a gate
	TEST_ASSERT_FALSE(gui_derive_latest_banner(&store, at(DEP7, GUI_T_CHECKIN_OPEN), &e));
	add_flight(7, DEP7, 1, 2);
	add_flight(9, (tick_t)(DEP7 + (10 * MIN)), 0, 0);
	send(GUI_PACKET_UPDATE);
	TEST_ASSERT_FALSE(gui_derive_latest_banner(&store, at(DEP7, GUI_T_CHECKIN_OPEN + 1), &e));

	// Flight 7 opens check-in; flight 9 ten minutes later
	TEST_ASSERT_TRUE(gui_derive_latest_banner(&store, at(DEP7, GUI_T_CHECKIN_OPEN), &e));
	TEST_ASSERT_EQUAL_STRING("FL007 CHECK-IN OPEN", e.text);
	TEST_ASSERT_EQUAL_UINT8(2, e.slot);
	TEST_ASSERT_EQUAL_UINT8(7, e.flight_id);
	TEST_ASSERT_TRUE(gui_derive_latest_banner(&store, at(DEP7, GUI_T_CHECKIN_OPEN - (10 * MIN)),
		&e));
	TEST_ASSERT_EQUAL_STRING("FL009 CHECK-IN OPEN", e.text);
	TEST_ASSERT_EQUAL_UINT8(0, e.slot);

	// Flight 7's gate warning (T-25) is more recent than flight 9's boarding (its T-40, at
	// flight 7's T-30), and stays the latest event long after its banner has gone
	TEST_ASSERT_TRUE(gui_derive_latest_banner(&store, at(DEP7, 20 * MIN), &e));
	TEST_ASSERT_EQUAL_STRING("FL007 GATE CLOSES T-10M", e.text);
	TEST_ASSERT_TRUE(e.alert);
	TEST_ASSERT_EQUAL(GUI_BANNER_GATE_WARN, e.kind);

	// Same tick: the one gui_derive_banners() lists last (the higher slot)
	add_flight(8, DEP7, 0, 0);		// takes gate 0 from flight 9
	send(GUI_PACKET_UPDATE);
	TEST_ASSERT_TRUE(gui_derive_latest_banner(&store, at(DEP7, GUI_T_GATE_CLOSE), &e));
	TEST_ASSERT_EQUAL_STRING("FL007 GATE CLOSED", e.text);
}


/* Tests: flow ---------------------------------------------------------------*/
static void test_flow_rate(void) {
	gui_flow_t flow;
	uint32_t exits[GUI_STAGE_COUNT] = {0};

	gui_flow_init(&flow);
	TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, gui_flow_rate(&flow, 0));
	gui_flow_sample(&flow, exits, 0);
	TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, gui_flow_rate(&flow, 0));	// one sample

	exits[0] = 9;
	gui_flow_sample(&flow, exits, 10);	// too soon: not stored
	TEST_ASSERT_EQUAL_INT32(1, flow.count);

	exits[0] = 5;
	exits[2] = 1;
	gui_flow_sample(&flow, exits, 100);
	TEST_ASSERT_FLOAT_WITHIN(0.001f, 50.0f, gui_flow_rate(&flow, 0));
	TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, gui_flow_rate(&flow, 1));
	TEST_ASSERT_FLOAT_WITHIN(0.001f, 10.0f, gui_flow_rate(&flow, 2));
	TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, gui_flow_rate(&flow, 3));
	TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, gui_flow_rate(&flow, -1));

	// One exit every 100 ms: the window holds the last second only
	for (uint32_t t = 200; t <= 3000; t += 100) {
		exits[1] += 1u;
		gui_flow_sample(&flow, exits, t);
	}
	TEST_ASSERT_FLOAT_WITHIN(0.001f, 10.0f, gui_flow_rate(&flow, 1));
	TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, gui_flow_rate(&flow, 0));	// idle now

	// A gap longer than the window: no usable pair
	gui_flow_sample(&flow, exits, 5000);
	TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, gui_flow_rate(&flow, 1));
}

static void test_flow_rate_across_time_wrap(void) {
	gui_flow_t flow;
	uint32_t exits[GUI_STAGE_COUNT] = {0};
	uint32_t t = UINT32_MAX - 150u;

	gui_flow_init(&flow);
	for (int32_t i = 0; i < 5; i++) {
		gui_flow_sample(&flow, exits, t);
		exits[0] += 2u;
		t += 100u;
	}

	TEST_ASSERT_EQUAL_INT32(5, flow.count);
	TEST_ASSERT_FLOAT_WITHIN(0.001f, 20.0f, gui_flow_rate(&flow, 0));
}


int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_tick_diff_wraps);
	RUN_TEST(test_flight_state_boundaries);
	RUN_TEST(test_countdown_rounds_up_and_colours);
	RUN_TEST(test_clock_observes_forward_only_and_wraps);
	RUN_TEST(test_format_clock);
	RUN_TEST(test_flight_label);
	RUN_TEST(test_missed_at_check_in_close);
	RUN_TEST(test_missed_at_gate_close);
	RUN_TEST(test_missed_needs_known_stored_flight);
	RUN_TEST(test_flight_stats);
	RUN_TEST(test_bar_split);
	RUN_TEST(test_lane_serving);
	RUN_TEST(test_shared_check_in_group_serves_the_open_flight);
	RUN_TEST(test_building_alert_check_in);
	RUN_TEST(test_building_alert_passport_and_security);
	RUN_TEST(test_banners_on_crossing_in_slot_order);
	RUN_TEST(test_banner_texts_and_alerts);
	RUN_TEST(test_no_banners_on_jumps_or_unassigned);
	RUN_TEST(test_banner_ring_timing);
	RUN_TEST(test_banner_ring_drops_oldest_on_overflow);
	RUN_TEST(test_banner_current_while_its_state_lasts);
	RUN_TEST(test_banner_prune_drops_passed_events_in_order);
	RUN_TEST(test_latest_banner_is_the_most_recent_crossing);
	RUN_TEST(test_flow_rate);
	RUN_TEST(test_flow_rate_across_time_wrap);
	return UNITY_END();
}
