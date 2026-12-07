#include <stdint.h>
#include <stdbool.h>

#include "unity.h"

#include "arrival_flight.h"


/* Private variables -----------------------------------------------------------------------------*/
static arrival_flight_t flights[ARRIVAL_SIMULATION_MAX_FLIGHTS];


/* Unit tests ------------------------------------------------------------------------------------*/
void test_default_config_sets_bounded_arrival_schedule(void) {
	arrival_flight_generator_config_t config = {0};
	arrival_flight_generator_config_default(&config);

	TEST_ASSERT_EQUAL_UINT8(8u, config.flight_count);
	TEST_ASSERT_EQUAL_UINT8(30u, config.min_passengers);
	TEST_ASSERT_EQUAL_UINT8(60u, config.max_passengers);
	TEST_ASSERT_EQUAL_UINT8(50u, config.international_percent);
	TEST_ASSERT_EQUAL_UINT32(1u, config.seed);
	TEST_ASSERT_EQUAL_UINT32(43200u, config.horizon_ticks);
	TEST_ASSERT_EQUAL_UINT32(3600u, config.bags_delay_ticks);
}

void test_generate_sorts_touchdowns_and_keeps_all_fields_in_range(void) {
	arrival_flight_generator_config_t config = {0};
	bool seen[ARRIVAL_SIMULATION_MAX_FLIGHTS] = {false};
	arrival_flight_generator_config_default(&config);

	TEST_ASSERT_EQUAL_INT(ARRIVAL_FLIGHT_GENERATOR_STATUS_OK,
		arrival_flight_generator_generate(&config, flights, ARRIVAL_SIMULATION_MAX_FLIGHTS));
	for (uint8_t i = 0u; i < config.flight_count; i++) {
		TEST_ASSERT_TRUE(flights[i].id < config.flight_count);
		TEST_ASSERT_FALSE(seen[flights[i].id]);
		seen[flights[i].id] = true;
		TEST_ASSERT_TRUE(flights[i].passenger_count >= config.min_passengers);
		TEST_ASSERT_TRUE(flights[i].passenger_count <= config.max_passengers);
		TEST_ASSERT_TRUE(flights[i].touchdown_tick < config.horizon_ticks);
		TEST_ASSERT_EQUAL_UINT32(flights[i].touchdown_tick + config.bags_delay_ticks,
			flights[i].bags_ready_tick);
		if (i > 0u) {
			TEST_ASSERT_TRUE(flights[i - 1u].touchdown_tick <= flights[i].touchdown_tick);
		}
	}
}

void test_equal_seed_and_config_produce_identical_schedule(void) {
	arrival_flight_generator_config_t config = {0};
	arrival_flight_t expected[ARRIVAL_SIMULATION_MAX_FLIGHTS];
	arrival_flight_generator_config_default(&config);

	TEST_ASSERT_EQUAL_INT(ARRIVAL_FLIGHT_GENERATOR_STATUS_OK,
		arrival_flight_generator_generate(&config, expected, ARRIVAL_SIMULATION_MAX_FLIGHTS));
	TEST_ASSERT_EQUAL_INT(ARRIVAL_FLIGHT_GENERATOR_STATUS_OK,
		arrival_flight_generator_generate(&config, flights, ARRIVAL_SIMULATION_MAX_FLIGHTS));
	for (uint8_t i = 0u; i < config.flight_count; i++) {
		TEST_ASSERT_EQUAL_UINT8(expected[i].id, flights[i].id);
		TEST_ASSERT_EQUAL_UINT8(expected[i].passenger_count, flights[i].passenger_count);
		TEST_ASSERT_EQUAL_INT(expected[i].category, flights[i].category);
		TEST_ASSERT_EQUAL_UINT32(expected[i].touchdown_tick, flights[i].touchdown_tick);
		TEST_ASSERT_EQUAL_UINT32(expected[i].bags_ready_tick, flights[i].bags_ready_tick);
	}
}

void test_category_percent_edges_are_exact(void) {
	arrival_flight_generator_config_t config = {0};
	arrival_flight_generator_config_default(&config);
	config.international_percent = 0u;
	TEST_ASSERT_EQUAL_INT(ARRIVAL_FLIGHT_GENERATOR_STATUS_OK,
		arrival_flight_generator_generate(&config, flights, ARRIVAL_SIMULATION_MAX_FLIGHTS));
	for (uint8_t i = 0u; i < config.flight_count; i++) {
		TEST_ASSERT_EQUAL_INT(ARRIVAL_FLIGHT_DOMESTIC, flights[i].category);
	}

	config.international_percent = 100u;
	TEST_ASSERT_EQUAL_INT(ARRIVAL_FLIGHT_GENERATOR_STATUS_OK,
		arrival_flight_generator_generate(&config, flights, ARRIVAL_SIMULATION_MAX_FLIGHTS));
	for (uint8_t i = 0u; i < config.flight_count; i++) {
		TEST_ASSERT_EQUAL_INT(ARRIVAL_FLIGHT_INTERNATIONAL, flights[i].category);
	}
}

void test_duplicate_touchdown_ticks_are_sorted_by_flight_id(void) {
	arrival_flight_generator_config_t config = {0};
	arrival_flight_generator_config_default(&config);
	config.horizon_ticks = 1u;
	config.touchdown_granularity_ticks = 1u;

	TEST_ASSERT_EQUAL_INT(ARRIVAL_FLIGHT_GENERATOR_STATUS_OK,
		arrival_flight_generator_generate(&config, flights, ARRIVAL_SIMULATION_MAX_FLIGHTS));
	for (uint8_t i = 0u; i < config.flight_count; i++) {
		TEST_ASSERT_EQUAL_UINT8(i, flights[i].id);
		TEST_ASSERT_EQUAL_UINT32(0u, flights[i].touchdown_tick);
	}
}

void test_schedule_after_old_16_bit_horizon_is_valid(void) {
	arrival_flight_generator_config_t config = {0};
	arrival_flight_generator_config_default(&config);
	config.flight_count = 1u;
	config.earliest_touchdown = 70000u;
	config.horizon_ticks = 1200u;
	config.touchdown_granularity_ticks = 600u;

	TEST_ASSERT_EQUAL_INT(ARRIVAL_FLIGHT_GENERATOR_STATUS_OK,
		arrival_flight_generator_generate(&config, flights, ARRIVAL_SIMULATION_MAX_FLIGHTS));
	TEST_ASSERT_TRUE(flights[0].touchdown_tick >= 70000u);
}

void test_invalid_arguments_and_tick_overflow_are_rejected(void) {
	arrival_flight_generator_config_t config = {0};
	arrival_flight_generator_config_default(&config);
	TEST_ASSERT_EQUAL_INT(ARRIVAL_FLIGHT_GENERATOR_STATUS_INVALID,
		arrival_flight_generator_generate(NULL, flights, ARRIVAL_SIMULATION_MAX_FLIGHTS));
	TEST_ASSERT_EQUAL_INT(ARRIVAL_FLIGHT_GENERATOR_STATUS_INVALID,
		arrival_flight_generator_generate(&config, NULL, ARRIVAL_SIMULATION_MAX_FLIGHTS));
	TEST_ASSERT_EQUAL_INT(ARRIVAL_FLIGHT_GENERATOR_STATUS_INVALID,
		arrival_flight_generator_generate(&config, flights, 1u));

	config.earliest_touchdown = UINT32_MAX - 2u;
	config.horizon_ticks = 4u;
	TEST_ASSERT_EQUAL_INT(ARRIVAL_FLIGHT_GENERATOR_STATUS_INVALID,
		arrival_flight_generator_generate(&config, flights, ARRIVAL_SIMULATION_MAX_FLIGHTS));

	config.earliest_touchdown = UINT32_MAX - 100u;
	config.horizon_ticks = 10u;
	config.bags_delay_ticks = 200u;
	TEST_ASSERT_EQUAL_INT(ARRIVAL_FLIGHT_GENERATOR_STATUS_INVALID,
		arrival_flight_generator_generate(&config, flights, ARRIVAL_SIMULATION_MAX_FLIGHTS));
}


/* Unity runner ----------------------------------------------------------------------------------*/
void setUp(void) {}
void tearDown(void) {}

int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_default_config_sets_bounded_arrival_schedule);
	RUN_TEST(test_generate_sorts_touchdowns_and_keeps_all_fields_in_range);
	RUN_TEST(test_equal_seed_and_config_produce_identical_schedule);
	RUN_TEST(test_category_percent_edges_are_exact);
	RUN_TEST(test_duplicate_touchdown_ticks_are_sorted_by_flight_id);
	RUN_TEST(test_schedule_after_old_16_bit_horizon_is_valid);
	RUN_TEST(test_invalid_arguments_and_tick_overflow_are_rejected);
	return UNITY_END();
}
