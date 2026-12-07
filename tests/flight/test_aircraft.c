#include "unity.h"

#include "aircraft.h"


/* Private functions -----------------------------------------------------------------------------*/
tick_t clock_get_tick_count(void) {
	return 0u;
}

static bool push_event(uint8_t flight_id) {
	const on_block_event_t event = {
		.flight_id = flight_id,
		.lane_group = 1u,
		.passenger_count = 1u,
		.tick = (tick_t)(100u + flight_id),
	};

	return aircraft_on_block_push(&event);
}

static void drain_queue(void) {
	on_block_event_t event = {0};

	for (uint8_t i = 0u; i < AIRCRAFT_ON_BLOCK_CAPACITY; i++) {
		(void)aircraft_on_block_next(&event);
	}
}


/* Unit tests -----------------------------------------------------------------------------------*/
/**
 * @brief Popping an empty queue (or a NULL destination) reports false.
 */
void test_on_block_next_on_empty_queue(void) {
	on_block_event_t event = {0};

	TEST_ASSERT_FALSE(aircraft_on_block_next(&event));
	TEST_ASSERT_FALSE(aircraft_on_block_next(NULL));
	TEST_ASSERT_FALSE(aircraft_on_block_push(NULL));
}

/**
 * @brief Events come back oldest-first with every field intact.
 */
void test_on_block_push_pop_preserves_order(void) {
	on_block_event_t event = {0};

	TEST_ASSERT_TRUE(push_event(128u));
	TEST_ASSERT_TRUE(push_event(129u));
	TEST_ASSERT_TRUE(push_event(130u));

	for (uint8_t expected = 128u; expected <= 130u; expected++) {
		TEST_ASSERT_TRUE(aircraft_on_block_next(&event));
		TEST_ASSERT_EQUAL_UINT8(expected, event.flight_id);
		TEST_ASSERT_EQUAL_UINT8(1u, event.lane_group);
		TEST_ASSERT_EQUAL_UINT8(1u, event.passenger_count);
		TEST_ASSERT_EQUAL_UINT16((uint16_t)(100u + expected), event.tick);
	}
	TEST_ASSERT_FALSE(aircraft_on_block_next(&event));
}

/**
 * @brief A full queue rejects further pushes and keeps what it already holds.
 */
void test_on_block_full_queue_rejects_push(void) {
	on_block_event_t event = {0};

	for (uint8_t i = 0u; i < AIRCRAFT_ON_BLOCK_CAPACITY; i++) {
		TEST_ASSERT_TRUE(push_event((uint8_t)(128u + i)));
	}
	TEST_ASSERT_FALSE(push_event(200u));

	for (uint8_t i = 0u; i < AIRCRAFT_ON_BLOCK_CAPACITY; i++) {
		TEST_ASSERT_TRUE(aircraft_on_block_next(&event));
		TEST_ASSERT_EQUAL_UINT8((uint8_t)(128u + i), event.flight_id);
	}
	TEST_ASSERT_FALSE(aircraft_on_block_next(&event));
}

/**
 * @brief The ring wraps: slots freed by pops are reused by later pushes, still in order.
 */
void test_on_block_ring_wraps(void) {
	on_block_event_t event = {0};

	for (uint8_t i = 0u; i < AIRCRAFT_ON_BLOCK_CAPACITY; i++) {
		TEST_ASSERT_TRUE(push_event((uint8_t)(128u + i)));
	}
	TEST_ASSERT_TRUE(aircraft_on_block_next(&event));
	TEST_ASSERT_EQUAL_UINT8(128u, event.flight_id);
	TEST_ASSERT_TRUE(aircraft_on_block_next(&event));
	TEST_ASSERT_EQUAL_UINT8(129u, event.flight_id);
	TEST_ASSERT_TRUE(push_event(136u));
	TEST_ASSERT_TRUE(push_event(137u));

	for (uint8_t expected = 130u; expected <= 137u; expected++) {
		TEST_ASSERT_TRUE(aircraft_on_block_next(&event));
		TEST_ASSERT_EQUAL_UINT8(expected, event.flight_id);
	}
	TEST_ASSERT_FALSE(aircraft_on_block_next(&event));
}


/* Unity harness ----------------------------------------------------------------------------------*/
void setUp(void) {
	aircraft_init();
	drain_queue();
}

void tearDown(void) {
}

int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_on_block_next_on_empty_queue);
	RUN_TEST(test_on_block_push_pop_preserves_order);
	RUN_TEST(test_on_block_full_queue_rejects_push);
	RUN_TEST(test_on_block_ring_wraps);
	return UNITY_END();
}
