#include <stdio.h>
#include <time.h>

#include "unity.h"

#include "arrival_passport.h"
#include "clock.h"
#include "event_log.h"

#define TEST_EVENT_PATH "test_arrival_passport_events.csv"

static arrival_passport_t passport;
static arrival_flight_t flight;
static arrival_passenger_t passengers[3];

void test_invalid_lane_count_capacity_and_service_rate_are_rejected(void) {
	arrival_passport_config_t config = {
		.lane_count = 0u, .capacity = 1u, .mean_service_seconds = 1u, .seed = 1u,
	};
	TEST_ASSERT_FALSE(arrival_passport_init(&passport, &config));
	config.lane_count = 1u; config.capacity = 0u;
	TEST_ASSERT_FALSE(arrival_passport_init(&passport, &config));
	config.capacity = 1u; config.mean_service_seconds = 0u;
	TEST_ASSERT_FALSE(arrival_passport_init(&passport, &config));
	config.mean_service_seconds = 1u; config.lane_count = ARRIVAL_PASSPORT_MAX_LANES + 1u;
	TEST_ASSERT_FALSE(arrival_passport_init(&passport, &config));
}

void test_bounded_lane_preserves_fifo_and_completes_every_passenger(void) {
	const arrival_passport_config_t config = {
		.lane_count = 1u, .capacity = 1u, .mean_service_seconds = 1u, .seed = 19u,
	};
	flight = (arrival_flight_t){ .id = 2u, .passenger_count = 3u,
		.category = ARRIVAL_FLIGHT_INTERNATIONAL };
	for (uint16_t i = 0u; i < 3u; i++) {
		passengers[i] = (arrival_passenger_t){ .id = i, .flight = &flight,
			.state = ARRIVAL_PASSENGER_RELEASED };
	}
	TEST_ASSERT_EQUAL_INT(EVENT_LOG_STATUS_OK, event_log_init(TEST_EVENT_PATH));
	TEST_ASSERT_TRUE(arrival_passport_init(&passport, &config));
	TEST_ASSERT_TRUE(arrival_passport_start(&passport));
	for (uint8_t i = 0u; i < 3u; i++) {
		uint8_t lane = UINT8_MAX;
		TEST_ASSERT_TRUE(arrival_passport_submit(&passport, &passengers[i], &lane));
		TEST_ASSERT_EQUAL_UINT8(0u, lane);
	}
	arrival_passport_stop(&passport);
	for (uint8_t i = 0u; i < 3u; i++)
		TEST_ASSERT_EQUAL_INT(ARRIVAL_PASSENGER_PASSPORT_DONE, passengers[i].state);
	arrival_passport_deinit(&passport);
	TEST_ASSERT_EQUAL_INT(EVENT_LOG_STATUS_OK, event_log_deinit());

	FILE* stream = fopen(TEST_EVENT_PATH, "r");
	TEST_ASSERT_NOT_NULL(stream);
	char line[128];
	uint8_t service_order = 0u;
	while (fgets(line, sizeof(line), stream) != NULL) {
		unsigned id = 0u;
		if (sscanf(line, "%*u,arrival_passport_service_start,%u", &id) == 1) {
			TEST_ASSERT_TRUE(service_order < 3u);
			TEST_ASSERT_EQUAL_UINT(service_order, id);
			service_order++;
		}
	}
	(void)fclose(stream);
	TEST_ASSERT_EQUAL_UINT8(3u, service_order);
}

void setUp(void) {}
void tearDown(void) {}

int main(void) {
	clock_init();
	UNITY_BEGIN();
	RUN_TEST(test_invalid_lane_count_capacity_and_service_rate_are_rejected);
	RUN_TEST(test_bounded_lane_preserves_fifo_and_completes_every_passenger);
	return UNITY_END();
}
