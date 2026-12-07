#include <stdbool.h>
#include <stdint.h>

#include "unity.h"

#include "arrival_passenger.h"


/* Private variables -----------------------------------------------------------------------------*/
static arrival_flight_t flight;
static arrival_passenger_t passengers[ARRIVAL_MAX_PASSENGERS_PER_FLIGHT];
static arrival_passenger_t expected[ARRIVAL_MAX_PASSENGERS_PER_FLIGHT];


/* Unit tests ------------------------------------------------------------------------------------*/
void test_default_release_profile_has_expected_delays(void) {
	arrival_passenger_generator_config_t config = {0};
	arrival_passenger_generator_config_default(&config, 1u);

	TEST_ASSERT_EQUAL_UINT32(600u, config.release_start_delay_ticks);
	TEST_ASSERT_EQUAL_UINT32(1200u, config.release_window_ticks);
	TEST_ASSERT_EQUAL_UINT32(1u, config.seed);
}

void test_init_creates_unique_passengers_with_sorted_release_times(void) {
	arrival_passenger_generator_config_t config = {0};
	arrival_passenger_generator_config_default(&config, 42u);
	flight = (arrival_flight_t){
		.id = 3u,
		.passenger_count = 60u,
		.category = ARRIVAL_FLIGHT_INTERNATIONAL,
		.touchdown_tick = 1000u,
		.bags_ready_tick = 4600u,
	};
	config.flight = &flight;
	config.passengers = passengers;

	TEST_ASSERT_EQUAL_INT(ARRIVAL_PASSENGER_GENERATOR_STATUS_OK,
		arrival_passenger_generator_init(&config));
	for (uint8_t i = 0u; i < flight.passenger_count; i++) {
		TEST_ASSERT_EQUAL_PTR(&flight, passengers[i].flight);
		TEST_ASSERT_EQUAL_INT(ARRIVAL_PASSENGER_CREATED, passengers[i].state);
		TEST_ASSERT_TRUE(passengers[i].release_tick >= 1600u);
		TEST_ASSERT_TRUE(passengers[i].release_tick < 2800u);
		TEST_ASSERT_TRUE(passengers[i].id >= 180u);
		TEST_ASSERT_TRUE(passengers[i].id < 240u);
		if (i > 0u) {
			TEST_ASSERT_TRUE(passengers[i - 1u].release_tick <= passengers[i].release_tick);
			if (passengers[i - 1u].release_tick == passengers[i].release_tick) {
				TEST_ASSERT_TRUE(passengers[i - 1u].id < passengers[i].id);
			}
		}
	}
}

void test_equal_seed_produces_same_release_schedule_after_interleaving(void) {
	arrival_passenger_generator_config_t config = {0};
	arrival_flight_generator_config_t flight_config = {0};
	arrival_flight_t flights[ARRIVAL_SIMULATION_MAX_FLIGHTS];
	arrival_passenger_generator_config_default(&config, 123u);
	arrival_flight_generator_config_default(&flight_config);
	TEST_ASSERT_EQUAL_INT(ARRIVAL_FLIGHT_GENERATOR_STATUS_OK,
		arrival_flight_generator_generate(&flight_config, flights,
			ARRIVAL_SIMULATION_MAX_FLIGHTS));

	config.flight = &flights[0];
	config.passengers = expected;
	TEST_ASSERT_EQUAL_INT(ARRIVAL_PASSENGER_GENERATOR_STATUS_OK,
		arrival_passenger_generator_init(&config));
	config.flight = &flights[1];
	config.passengers = passengers;
	TEST_ASSERT_EQUAL_INT(ARRIVAL_PASSENGER_GENERATOR_STATUS_OK,
		arrival_passenger_generator_init(&config));
	config.flight = &flights[0];
	config.passengers = passengers;
	TEST_ASSERT_EQUAL_INT(ARRIVAL_PASSENGER_GENERATOR_STATUS_OK,
		arrival_passenger_generator_init(&config));
	for (uint8_t i = 0u; i < flights[0].passenger_count; i++) {
		TEST_ASSERT_EQUAL_UINT16(expected[i].id, passengers[i].id);
		TEST_ASSERT_EQUAL_UINT32(expected[i].release_tick, passengers[i].release_tick);
	}
}

void test_invalid_arguments_and_release_tick_overflow_are_rejected(void) {
	arrival_passenger_generator_config_t config = {0};
	arrival_passenger_generator_config_default(&config, 7u);
	flight = (arrival_flight_t){ .id = 0u, .passenger_count = 1u };
	config.flight = &flight;
	config.passengers = passengers;

	TEST_ASSERT_EQUAL_INT(ARRIVAL_PASSENGER_GENERATOR_STATUS_INVALID,
		arrival_passenger_generator_init(NULL));
	config.release_window_ticks = 0u;
	TEST_ASSERT_EQUAL_INT(ARRIVAL_PASSENGER_GENERATOR_STATUS_INVALID,
		arrival_passenger_generator_init(&config));

	config.release_window_ticks = 1200u;
	config.release_start_delay_ticks = 600u;
	flight.touchdown_tick = UINT16_MAX - 1000u;
	TEST_ASSERT_EQUAL_INT(ARRIVAL_PASSENGER_GENERATOR_STATUS_INVALID,
		arrival_passenger_generator_init(&config));
}


/* Unity runner ----------------------------------------------------------------------------------*/
void setUp(void) {}
void tearDown(void) {}

int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_default_release_profile_has_expected_delays);
	RUN_TEST(test_init_creates_unique_passengers_with_sorted_release_times);
	RUN_TEST(test_equal_seed_produces_same_release_schedule_after_interleaving);
	RUN_TEST(test_invalid_arguments_and_release_tick_overflow_are_rejected);
	return UNITY_END();
}
