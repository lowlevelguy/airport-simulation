#include "unity.h"
#include "gui_protocol.h"


void setUp(void) {
}

void tearDown(void) {
}


/* Tests -----------------------------------------------------------------------------------------*/
void test_header_uses_fixed_little_endian_layout(void) {
	const gui_header_t header = {GUI_PACKET_SNAPSHOT, 0x0102u, 0x0304u, 0x0506u};
	uint8_t bytes[GUI_HEADER_SIZE];

	gui_header_encode(bytes, &header);

	const uint8_t expected[GUI_HEADER_SIZE] = {
		0xA5u, 0x01u, 0x02u, 0x01u, 0x04u, 0x03u, 0x06u, 0x05u,
	};
	TEST_ASSERT_EQUAL_UINT8_ARRAY(expected, bytes, GUI_HEADER_SIZE);
}

void test_heartbeat_clears_reserved_header_fields(void) {
	const gui_header_t header = {GUI_PACKET_HEARTBEAT, 9u, 7u, 42u};
	uint8_t bytes[GUI_HEADER_SIZE];
	gui_header_t decoded = {0};

	gui_header_encode(bytes, &header);

	TEST_ASSERT_EQUAL_UINT8(0u, bytes[2] | bytes[3] | bytes[4] | bytes[5]);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, gui_header_decode(bytes, sizeof(bytes), &decoded));
	TEST_ASSERT_EQUAL_UINT8(GUI_PACKET_HEARTBEAT, decoded.kind);
	TEST_ASSERT_EQUAL_UINT16(0u, decoded.count);
	TEST_ASSERT_EQUAL_UINT16(0u, decoded.seq);
	TEST_ASSERT_EQUAL_UINT16(42u, decoded.tick);
}

void test_elements_encode_all_wire_fields(void) {
	const gui_element_t flight = {
		.type = GUI_ELEMENT_FLIGHT_CREATED, .flight_id = 7u, .departure_tick = 0x0302u,
	};
	const gui_element_t assigned = {
		.type = GUI_ELEMENT_FLIGHT_ASSIGNED, .flight_id = 9u,
		.check_in_group = 2u, .gate = 3u,
	};
	const gui_element_t moved = {
		.type = GUI_ELEMENT_PASSENGER_MOVED, .location = GUI_LOCATION(GUI_STAGE_BOARDING, 1u),
		.passenger_id = 0x0706u,
	};
	uint8_t bytes[GUI_ELEMENT_SIZE];

	gui_element_encode(bytes, &flight);
	TEST_ASSERT_EQUAL_HEX8_ARRAY(((uint8_t[]){0u, 7u, 2u, 3u}), bytes, sizeof(bytes));
	gui_element_encode(bytes, &assigned);
	TEST_ASSERT_EQUAL_HEX8_ARRAY(((uint8_t[]){3u, 9u, 2u, 3u}), bytes, sizeof(bytes));
	gui_element_encode(bytes, &moved);
	TEST_ASSERT_EQUAL_HEX8_ARRAY(((uint8_t[]){2u, 0x14u, 6u, 7u}), bytes, sizeof(bytes));

	const gui_element_t aircraft = {
		.type = GUI_ELEMENT_AIRCRAFT_MOVED, .flight_id = 129u,
		.aircraft_phase = GUI_AIRCRAFT_TAXI_IN, .aircraft_duration_code = 150u,
	};
	const gui_element_t capability = {
		.type = GUI_ELEMENT_CAPABILITY, .capability_mask = GUI_CAPABILITY_AIRCRAFT,
	};

	gui_element_encode(bytes, &aircraft);
	TEST_ASSERT_EQUAL_HEX8_ARRAY(((uint8_t[]){4u, 129u, 2u, 150u}), bytes, sizeof(bytes));
	gui_element_encode(bytes, &capability);
	TEST_ASSERT_EQUAL_HEX8_ARRAY(((uint8_t[]){5u, 0u, 1u, 0u}), bytes, sizeof(bytes));
}

void test_header_rejects_truncated_elements(void) {
	uint8_t bytes[GUI_HEADER_SIZE + GUI_ELEMENT_SIZE] = {0};
	gui_header_t header = {GUI_PACKET_UPDATE, 2u, 0u, 1u};
	gui_header_t decoded = {0};

	gui_header_encode(bytes, &header);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_ERR_SHORT,
		gui_header_decode(bytes, sizeof(bytes), &decoded));
}

void test_sequence_tracker_counts_gaps_across_wrap(void) {
	gui_seq_tracker_t tracker;
	gui_seq_init(&tracker);
	gui_seq_observe(&tracker, 0xFFFEu);
	gui_seq_observe(&tracker, 0xFFFFu);
	gui_seq_observe(&tracker, 1u);

	TEST_ASSERT_EQUAL_UINT32(1u, tracker.dropped);
}

int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_header_uses_fixed_little_endian_layout);
	RUN_TEST(test_heartbeat_clears_reserved_header_fields);
	RUN_TEST(test_elements_encode_all_wire_fields);
	RUN_TEST(test_header_rejects_truncated_elements);
	RUN_TEST(test_sequence_tracker_counts_gaps_across_wrap);
	return UNITY_END();
}
