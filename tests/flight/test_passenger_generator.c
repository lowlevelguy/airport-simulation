#include <stdbool.h>
#include <stdint.h>

#include "unity.h"

#include "flight.h"
#include "passenger_generator.h"


#define TEST_PASSENGER_COUNT	((uint8_t)GATE_WAITING_AREA_CAPACITY)
#define TEST_CHECK_IN_LANE_COUNT	(STAGE_CHECK_IN_LANE_COUNT_PER_FLIGHT * \
		FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT)
#define TEST_FLIGHT_SLOT	((uint8_t)2u)
#define TEST_DEPARTURE_TIME	STAGE_MINUTES_TO_TICKS(240u)


/* Private variables -----------------------------------------------------------------------------*/
static tick_t fake_tick_count;
static lane_t fake_lanes[TEST_CHECK_IN_LANE_COUNT];
static stage_t fake_check_in_stage = {
	.lanes = fake_lanes,
	.lane_count = TEST_CHECK_IN_LANE_COUNT,
	.lanes_per_flight = STAGE_CHECK_IN_LANE_COUNT_PER_FLIGHT,
	.router = NULL,
};
static flight_t flight;
static passenger_t passengers[TEST_PASSENGER_COUNT];
static passenger_generator_t generator;
static const passenger_t* routed_passengers[TEST_PASSENGER_COUNT];
static tick_t routed_ticks[TEST_PASSENGER_COUNT];
static uint8_t routed_lane_group_offsets[TEST_PASSENGER_COUNT];
static uint8_t routed_lane_group_sizes[TEST_PASSENGER_COUNT];
static uint8_t routed_count;
static uint32_t route_attempt_count;
static uint8_t forced_full_attempts;
static bool always_full;
static bool invalid_routing_parameters;


/* External functions ---------------------------------------------------------------------------*/
/**
 * @brief Advances the fake clock immediately.
 */
clock_status_e clock_set_alarm(tick_t duration) {
	fake_tick_count = (tick_t)(fake_tick_count + duration);
	return CLOCK_STATUS_OK;
}

/**
 * @brief Returns the fake clock tick count.
 */
tick_t clock_get_tick_count(void) {
	return fake_tick_count;
}


/* Test helpers ----------------------------------------------------------------------------------*/
/**
 * @brief Records routed passengers and optionally simulates full check-in lanes.
 */
static router_status_e recording_check_in_router(stage_t* stage, const passenger_t* passenger,
		const router_params_t* params) {
	(void)stage;
	route_attempt_count++;
	if ((passenger == NULL) || (params == NULL)) {
		invalid_routing_parameters = true;
		return ROUTER_STATUS_INVALID;
	}
	if ((always_full == true) || (forced_full_attempts > 0u)) {
		if (forced_full_attempts > 0u) {
			forced_full_attempts--;
		}
		return ROUTER_STATUS_LANES_FULL;
	}

	if (routed_count < TEST_PASSENGER_COUNT) {
		routed_passengers[routed_count] = passenger;
		routed_ticks[routed_count] = clock_get_tick_count();
		routed_lane_group_offsets[routed_count] = params->lane_group_offset;
		routed_lane_group_sizes[routed_count] = params->lane_group_size;
		routed_count++;
	}
	return ROUTER_STATUS_OK;
}

/**
 * @brief Resets observable state and installs the recording router.
 */
static void reset_test_state(tick_t now) {
	fake_tick_count = now;
	routed_count = 0u;
	route_attempt_count = 0u;
	forced_full_attempts = 0u;
	always_full = false;
	invalid_routing_parameters = false;
	fake_check_in_stage.router = recording_check_in_router;
}

/**
 * @brief Initialises a flight with its assigned lane group and check-in schedule.
 */
static passenger_generator_status_e generator_setup(uint8_t passenger_count, uint32_t seed,
		tick_t now) {
	reset_test_state(now);
	flight_init(&flight, 7u, passenger_count, TEST_DEPARTURE_TIME, seed);
	if (flight_assign_gate_slot(&flight, TEST_FLIGHT_SLOT) == false) {
		flight_deinit(&flight);
		return PASSENGER_GENERATOR_STATUS_INVALID;
	}
	return passenger_generator_init(&generator, &flight, passengers, &fake_check_in_stage);
}


/* Unit tests ------------------------------------------------------------------------------------*/
/**
 * @brief Generates one passenger per registration inside the correct check-in phase.
 */
void test_generator_builds_sorted_schedule_and_routes_flight_passengers(void) {
	const tick_t first_arrival = (tick_t)(TEST_DEPARTURE_TIME -
			STAGE_CHECK_IN_OPENS_T_MINUS_TICKS);
	TEST_ASSERT_EQUAL_INT(PASSENGER_GENERATOR_STATUS_OK,
			generator_setup(TEST_PASSENGER_COUNT, 0x1234u, first_arrival));

	const tick_t early_start = first_arrival;
	const tick_t early_end = (tick_t)(TEST_DEPARTURE_TIME -
			STAGE_MINUTES_TO_TICKS(150u));
	const tick_t rush_end = (tick_t)(TEST_DEPARTURE_TIME -
			STAGE_MINUTES_TO_TICKS(90u));
	const tick_t close_tick = (tick_t)(TEST_DEPARTURE_TIME -
			STAGE_CHECK_IN_CLOSES_T_MINUS_TICKS);
	uint8_t early_count = 0u;
	uint8_t rush_count = 0u;
	uint8_t late_count = 0u;
	for (uint8_t i = 0u; i < generator.passenger_count; i++) {
		TEST_ASSERT_EQUAL_UINT8(i, passengers[i].id);
		TEST_ASSERT_EQUAL_PTR(&flight, passengers[i].flight);
		if (i > 0u) {
			TEST_ASSERT_TRUE(generator.arrival_times[i - 1u] <=
					generator.arrival_times[i]);
		}

		const tick_t arrival_time = generator.arrival_times[i];
		if ((arrival_time >= early_start) && (arrival_time < early_end)) {
			early_count++;
		} else if ((arrival_time >= early_end) && (arrival_time < rush_end)) {
			rush_count++;
		} else if ((arrival_time >= rush_end) && (arrival_time < close_tick)) {
			late_count++;
		} else {
			TEST_FAIL_MESSAGE("Check-in arrival lies outside its configured phases");
		}
	}
	TEST_ASSERT_TRUE((early_count >= 1u) && (early_count <= 16u));
	TEST_ASSERT_TRUE((rush_count >= 30u) && (rush_count <= 58u));
	TEST_ASSERT_TRUE((late_count >= 1u) && (late_count <= 16u));

	TEST_ASSERT_EQUAL_INT(PASSENGER_GENERATOR_STATUS_OK,
			passenger_generator_start(&generator));
	TEST_ASSERT_EQUAL_INT(PASSENGER_GENERATOR_STATUS_OK,
			passenger_generator_join(&generator));

	TEST_ASSERT_EQUAL_UINT8(TEST_PASSENGER_COUNT, generator.routed_count);
	TEST_ASSERT_EQUAL_UINT8(0u, generator.missed_count);
	TEST_ASSERT_EQUAL_UINT8(TEST_PASSENGER_COUNT, routed_count);
	TEST_ASSERT_FALSE(invalid_routing_parameters);
	for (uint8_t i = 0u; i < routed_count; i++) {
		TEST_ASSERT_EQUAL_PTR(&passengers[i], routed_passengers[i]);
		TEST_ASSERT_EQUAL_UINT8(TEST_FLIGHT_SLOT * STAGE_CHECK_IN_LANE_COUNT_PER_FLIGHT,
				routed_lane_group_offsets[i]);
		TEST_ASSERT_EQUAL_UINT8(STAGE_CHECK_IN_LANE_COUNT_PER_FLIGHT,
				routed_lane_group_sizes[i]);
		TEST_ASSERT_EQUAL_UINT16(generator.arrival_times[i], routed_ticks[i]);
	}
	TEST_ASSERT_EQUAL_UINT8(0u, atomic_load_explicit(&flight.checked_in_count,
			memory_order_relaxed));
	TEST_ASSERT_EQUAL_UINT8(0u, atomic_load_explicit(&flight.missed_at_check_in_count,
			memory_order_relaxed));
	flight_deinit(&flight);
}

/**
 * @brief Retries the same passenger when its eligible check-in lanes are full.
 */
void test_generator_retries_full_lane_without_changing_passenger(void) {
	TEST_ASSERT_EQUAL_INT(PASSENGER_GENERATOR_STATUS_OK,
			generator_setup(1u, 42u, TEST_DEPARTURE_TIME));
	forced_full_attempts = 2u;
	fake_tick_count = generator.arrival_times[0];

	TEST_ASSERT_EQUAL_INT(PASSENGER_GENERATOR_STATUS_OK,
			passenger_generator_start(&generator));
	TEST_ASSERT_EQUAL_INT(PASSENGER_GENERATOR_STATUS_OK,
			passenger_generator_join(&generator));

	TEST_ASSERT_EQUAL_UINT32(3u, route_attempt_count);
	TEST_ASSERT_EQUAL_UINT8(1u, routed_count);
	TEST_ASSERT_EQUAL_PTR(&passengers[0], routed_passengers[0]);
	TEST_ASSERT_EQUAL_UINT16((uint16_t)(generator.arrival_times[0] + 2u), routed_ticks[0]);
	flight_deinit(&flight);
}

/**
 * @brief Counts a passenger missed when its check-in lanes remain full through T-60.
 */
void test_generator_marks_unroutable_passenger_missed_at_check_in_close(void) {
	TEST_ASSERT_EQUAL_INT(PASSENGER_GENERATOR_STATUS_OK,
			generator_setup(1u, 43u, TEST_DEPARTURE_TIME));
	always_full = true;
	fake_tick_count = generator.arrival_times[0];

	TEST_ASSERT_EQUAL_INT(PASSENGER_GENERATOR_STATUS_OK,
			passenger_generator_start(&generator));
	TEST_ASSERT_EQUAL_INT(PASSENGER_GENERATOR_STATUS_OK,
			passenger_generator_join(&generator));

	TEST_ASSERT_EQUAL_UINT8(0u, generator.routed_count);
	TEST_ASSERT_EQUAL_UINT8(1u, generator.missed_count);
	TEST_ASSERT_EQUAL_UINT8(1u, atomic_load_explicit(&flight.missed_at_check_in_count,
			memory_order_relaxed));
	TEST_ASSERT_EQUAL_UINT16(TEST_DEPARTURE_TIME - STAGE_CHECK_IN_CLOSES_T_MINUS_TICKS,
			fake_tick_count);
	flight_deinit(&flight);
}

/**
 * @brief Rejects a flight without an assigned check-in lane group.
 */
void test_generator_rejects_unassigned_flight(void) {
	flight_init(&flight, 7u, 1u, TEST_DEPARTURE_TIME, 44u);
	reset_test_state(0u);

	TEST_ASSERT_EQUAL_INT(PASSENGER_GENERATOR_STATUS_INVALID,
			passenger_generator_init(&generator, &flight, passengers,
					&fake_check_in_stage));
	flight_deinit(&flight);
}


/* Unity harness ---------------------------------------------------------------------------------*/
void setUp(void) {
}

void tearDown(void) {
}

int main(void) {
	UNITY_BEGIN();

	RUN_TEST(test_generator_builds_sorted_schedule_and_routes_flight_passengers);
	RUN_TEST(test_generator_retries_full_lane_without_changing_passenger);
	RUN_TEST(test_generator_marks_unroutable_passenger_missed_at_check_in_close);
	RUN_TEST(test_generator_rejects_unassigned_flight);

	return UNITY_END();
}
