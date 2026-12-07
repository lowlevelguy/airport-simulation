#include <string.h>

#include "unity.h"
#include "gui_protocol.h"


void setUp(void) {
}

void tearDown(void) {
}


/* Tests ---------------------------------------------------------------------*/
static void test_header_is_eight_bytes_on_the_wire(void) {
	TEST_ASSERT_EQUAL_UINT(8, GUI_HEADER_SIZE);
	TEST_ASSERT_EQUAL_UINT(4, sizeof(tick_t));	// the simulation tick is 32-bit; wire remains fixed
}

static void test_encoding_is_little_endian_at_fixed_offsets(void) {
	gui_header_t h = {GUI_PACKET_SNAPSHOT, 0x0102, 0x0304, 0x0506};
	uint8_t buf[GUI_HEADER_SIZE];

	gui_header_encode(buf, &h);

	const uint8_t expected[GUI_HEADER_SIZE] = {0xA5, 0x01, 0x02, 0x01, 0x04, 0x03, 0x06, 0x05};
	TEST_ASSERT_EQUAL_UINT8_ARRAY(expected, buf, GUI_HEADER_SIZE);
}

static void test_update_and_snapshot_round_trip(void) {
	for (uint8_t kind = GUI_PACKET_UPDATE; kind <= GUI_PACKET_SNAPSHOT; kind++) {
		gui_header_t in = {kind, 37, 0xFFFE, 1234};
		gui_header_t out = {0};
		uint8_t buf[GUI_HEADER_SIZE + 37 * GUI_ELEMENT_SIZE] = {0};

		gui_header_encode(buf, &in);

		TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, gui_header_decode(buf, sizeof(buf), &out));
		TEST_ASSERT_EQUAL_UINT8(kind, out.kind);
		TEST_ASSERT_EQUAL_UINT16(37, out.count);
		TEST_ASSERT_EQUAL_UINT16(0xFFFE, out.seq);
		TEST_ASSERT_EQUAL_UINT16(1234, out.tick);
	}
}

static void test_heartbeat_reserved_fields_are_written_as_zero_and_ignored(void) {
	gui_header_t in = {GUI_PACKET_HEARTBEAT, 99, 77, 4321};
	uint8_t buf[GUI_HEADER_SIZE];
	gui_header_encode(buf, &in);
	TEST_ASSERT_EQUAL_UINT8(0, buf[2] | buf[3] | buf[4] | buf[5]);

	// Whatever a sender wrote there, the receiver reads zero
	buf[2] = 0x55;
	buf[5] = 0x66;
	gui_header_t out = {0};
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, gui_header_decode(buf, sizeof(buf), &out));
	TEST_ASSERT_EQUAL_UINT16(0, out.count);
	TEST_ASSERT_EQUAL_UINT16(0, out.seq);
	TEST_ASSERT_EQUAL_UINT16(4321, out.tick);
}

static void test_datagram_longer_than_a_header_is_accepted(void) {
	uint8_t buf[GUI_HEADER_SIZE + 2 * GUI_ELEMENT_SIZE + 5] = {0};
	gui_header_t in = {GUI_PACKET_UPDATE, 2, 1, 1};
	gui_header_t out;

	gui_header_encode(buf, &in);

	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, gui_header_decode(buf, sizeof(buf), &out));
}

static void test_short_datagram_is_rejected(void) {
	uint8_t buf[GUI_HEADER_SIZE] = {0xA5, 0, 0, 0, 0, 0, 0, 0};
	gui_header_t out;

	TEST_ASSERT_EQUAL(GUI_PROTOCOL_ERR_SHORT, gui_header_decode(buf, 0, &out));
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_ERR_SHORT, gui_header_decode(buf, GUI_HEADER_SIZE - 1, &out));
}

static void test_bad_magic_is_rejected(void) {
	uint8_t buf[GUI_HEADER_SIZE] = {0xA4, 0, 0, 0, 0, 0, 0, 0};
	gui_header_t out;

	TEST_ASSERT_EQUAL(GUI_PROTOCOL_ERR_MAGIC, gui_header_decode(buf, sizeof(buf), &out));
}

static void test_unknown_kind_is_rejected(void) {
	uint8_t buf[GUI_HEADER_SIZE] = {0xA5, 3, 0, 0, 0, 0, 0, 0};
	gui_header_t out;

	TEST_ASSERT_EQUAL(GUI_PROTOCOL_ERR_KIND, gui_header_decode(buf, sizeof(buf), &out));
	buf[1] = 0xFF;
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_ERR_KIND, gui_header_decode(buf, sizeof(buf), &out));
}

static void test_datagram_shorter_than_count_elements_is_rejected(void) {
	uint8_t buf[GUI_HEADER_SIZE + 2 * GUI_ELEMENT_SIZE] = {0};
	gui_header_t in = {GUI_PACKET_SNAPSHOT, 3, 1, 1};
	gui_header_t out;

	gui_header_encode(buf, &in);

	TEST_ASSERT_EQUAL(GUI_PROTOCOL_ERR_SHORT, gui_header_decode(buf, sizeof(buf), &out));
	in.count = 2;
	gui_header_encode(buf, &in);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, gui_header_decode(buf, sizeof(buf), &out));
}

static void test_an_element_is_four_bytes_with_fixed_offsets(void) {
	uint8_t buf[GUI_ELEMENT_SIZE];

	gui_element_t flight = {.type = GUI_ELEMENT_FLIGHT_CREATED, .flight_id = 7, .departure_tick = 0x0302};
	gui_element_encode(buf, &flight);
	TEST_ASSERT_EQUAL_HEX8_ARRAY(((uint8_t[]){0, 7, 0x02, 0x03}), buf, 4);

	gui_element_t assigned = {.type = GUI_ELEMENT_FLIGHT_ASSIGNED, .flight_id = 9, .check_in_group = 2, .gate = 3};
	gui_element_encode(buf, &assigned);
	TEST_ASSERT_EQUAL_HEX8_ARRAY(((uint8_t[]){3, 9, 2, 3}), buf, 4);

	gui_element_t created = {.type = GUI_ELEMENT_PASSENGER_CREATED, .flight_id = 2, .passenger_id = 0x0504};
	gui_element_encode(buf, &created);
	TEST_ASSERT_EQUAL_HEX8_ARRAY(((uint8_t[]){1, 2, 0x04, 0x05}), buf, 4);

	gui_element_t moved = {.type = GUI_ELEMENT_PASSENGER_MOVED, .location = GUI_LOCATION(3, 1), .passenger_id = 0x0706};
	gui_element_encode(buf, &moved);
	TEST_ASSERT_EQUAL_HEX8_ARRAY(((uint8_t[]){2, 0x13, 0x06, 0x07}), buf, 4);
}

static void test_each_element_type_round_trips(void) {
	gui_element_t in[] = {
		{.type = GUI_ELEMENT_FLIGHT_CREATED, .flight_id = 255, .departure_tick = 65535},
		{.type = GUI_ELEMENT_FLIGHT_ASSIGNED, .flight_id = 200, .check_in_group = 3, .gate = 1},
		{.type = GUI_ELEMENT_PASSENGER_CREATED, .flight_id = 3, .passenger_id = 40000},
		{.type = GUI_ELEMENT_PASSENGER_MOVED, .location = GUI_LOCATION(4, 15), .passenger_id = 1},
		{.type = GUI_ELEMENT_AIRCRAFT_MOVED, .flight_id = 201, .aircraft_phase = GUI_AIRCRAFT_TAXI_IN, .aircraft_duration_code = 150},
		{.type = GUI_ELEMENT_CAPABILITY, .capability_mask = GUI_CAPABILITY_AIRCRAFT},
	};

	for (size_t i = 0; i < sizeof(in) / sizeof(in[0]); i++) {
		uint8_t buf[GUI_ELEMENT_SIZE];
		gui_element_t out;

		gui_element_encode(buf, &in[i]);

		TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, gui_element_decode(buf, &out));
		TEST_ASSERT_EQUAL_MEMORY(&in[i], &out, sizeof(out));
	}
}

static void test_location_packs_stage_low_and_lane_high(void) {
	uint8_t loc = GUI_LOCATION(0xA, 0x5);

	TEST_ASSERT_EQUAL_HEX8(0x5A, loc);
	TEST_ASSERT_EQUAL_UINT8(0xA, GUI_LOCATION_STAGE(loc));
	TEST_ASSERT_EQUAL_UINT8(0x5, GUI_LOCATION_LANE(loc));
	TEST_ASSERT_EQUAL_UINT8(0xF, GUI_LOCATION_STAGE(GUI_LOCATION_REMOVED));
	TEST_ASSERT_EQUAL_UINT8(0xF, GUI_LOCATION_LANE(GUI_LOCATION_REMOVED));
}

static void test_unknown_element_type_is_rejected(void) {
	uint8_t buf[GUI_ELEMENT_SIZE] = {6, 0, 0, 0};
	gui_element_t out;

	TEST_ASSERT_EQUAL(GUI_PROTOCOL_ERR_TYPE, gui_element_decode(buf, &out));
}

static void test_first_packet_is_never_a_gap(void) {
	gui_seq_tracker_t t;
	gui_seq_init(&t);

	gui_seq_observe(&t, 1000);

	TEST_ASSERT_EQUAL_UINT32(0, t.dropped);
}

static void test_consecutive_packets_drop_nothing(void) {
	gui_seq_tracker_t t;
	gui_seq_init(&t);

	for (uint16_t s = 5; s < 20; s++) {
		gui_seq_observe(&t, s);
	}

	TEST_ASSERT_EQUAL_UINT32(0, t.dropped);
}

static void test_gap_counts_the_missing_packets(void) {
	gui_seq_tracker_t t;
	gui_seq_init(&t);

	gui_seq_observe(&t, 10);
	gui_seq_observe(&t, 11);
	gui_seq_observe(&t, 15);	// 12, 13 and 14 were lost
	gui_seq_observe(&t, 16);
	gui_seq_observe(&t, 18);	// 17 was lost

	TEST_ASSERT_EQUAL_UINT32(4, t.dropped);
}

static void test_wrap_around_is_not_a_gap(void) {
	gui_seq_tracker_t t;
	gui_seq_init(&t);

	gui_seq_observe(&t, 0xFFFE);
	gui_seq_observe(&t, 0xFFFF);
	gui_seq_observe(&t, 0);
	gui_seq_observe(&t, 1);
	TEST_ASSERT_EQUAL_UINT32(0, t.dropped);

	gui_seq_observe(&t, 3);		// 2 was lost, across the wrap
	TEST_ASSERT_EQUAL_UINT32(1, t.dropped);
}


int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_header_is_eight_bytes_on_the_wire);
	RUN_TEST(test_encoding_is_little_endian_at_fixed_offsets);
	RUN_TEST(test_update_and_snapshot_round_trip);
	RUN_TEST(test_heartbeat_reserved_fields_are_written_as_zero_and_ignored);
	RUN_TEST(test_datagram_longer_than_a_header_is_accepted);
	RUN_TEST(test_short_datagram_is_rejected);
	RUN_TEST(test_bad_magic_is_rejected);
	RUN_TEST(test_unknown_kind_is_rejected);
	RUN_TEST(test_datagram_shorter_than_count_elements_is_rejected);
	RUN_TEST(test_an_element_is_four_bytes_with_fixed_offsets);
	RUN_TEST(test_each_element_type_round_trips);
	RUN_TEST(test_location_packs_stage_low_and_lane_high);
	RUN_TEST(test_unknown_element_type_is_rejected);
	RUN_TEST(test_first_packet_is_never_a_gap);
	RUN_TEST(test_consecutive_packets_drop_nothing);
	RUN_TEST(test_gap_counts_the_missing_packets);
	RUN_TEST(test_wrap_around_is_not_a_gap);
	return UNITY_END();
}
