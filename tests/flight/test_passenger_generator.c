#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

#include "unity.h"
#include "clock.h"
#include "flight.h"
#include "passenger.h"
#include "passenger_generator.h"
#include "stages/check_in.h"


#define TEST_PASSENGER_COUNT	((uint8_t)8u)


/* Private variables -----------------------------------------------------------------------------*/
static _Atomic tick_t fake_tick;
static flight_t flight;
static passenger_t passengers[TEST_PASSENGER_COUNT];
static passenger_generator_t generator;

static _Atomic uint8_t routed_total;
static bool reject_all;
static bool fail_alarms;


/* External functions ---------------------------------------------------------------------------*/
clock_status_e clock_set_alarm(tick_t duration) {
	if (fail_alarms == true) {
		return CLOCK_STATUS_ALARMS_FULL;
	}
	atomic_fetch_add_explicit(&fake_tick, duration, memory_order_relaxed);
	return CLOCK_STATUS_OK;
}

clock_status_e clock_set_alarm_until(tick_t deadline) {
	tick_t now = atomic_load_explicit(&fake_tick, memory_order_relaxed);

	if (deadline > now) {
		atomic_fetch_add_explicit(&fake_tick, (tick_t)(deadline - now),
			memory_order_relaxed);
	}
	return CLOCK_STATUS_OK;
}

tick_t clock_get_tick_count(void) {
	return atomic_load_explicit(&fake_tick, memory_order_relaxed);
}


/* Helper functions ------------------------------------------------------------------------------*/
static router_status_e fake_router(stage_t* stage, const passenger_t* passenger,
		const router_params_t* params) {
	(void)stage;
	(void)passenger;
	(void)params;

	if (reject_all == true) {
		return ROUTER_STATUS_LANES_FULL;
	}
	atomic_fetch_add_explicit(&routed_total, 1u, memory_order_relaxed);
	return ROUTER_STATUS_OK;
}

static stage_t fake_stage = {
	.lanes = NULL,
	.lane_count = 0u,
	.router = fake_router,
};

static void init_flight_and_generator(void) {
	flight_init(&flight, 3u, 1u, TEST_PASSENGER_COUNT,
		(tick_t)STAGE_MINUTES_TO_TICKS(300u));
	TEST_ASSERT_EQUAL_INT(PASSENGER_GENERATOR_STATUS_OK,
		passenger_generator_init(&generator, &flight, passengers, &fake_stage));
}


/* Unit tests -----------------------------------------------------------------------------------*/
/**
 * @brief Creation yields N passengers with a sorted, in-window check-in arrival schedule.
 */
void test_init_creates_sorted_schedule_within_window(void) {
	init_flight_and_generator();

	const tick_t opens = (tick_t)(flight.departure_time - STAGE_CHECK_IN_OPENS_T_MINUS_TICKS);
	const tick_t closes = (tick_t)(flight.departure_time - STAGE_CHECK_IN_CLOSES_T_MINUS_TICKS);

	TEST_ASSERT_EQUAL_UINT8(TEST_PASSENGER_COUNT, generator.passenger_count);
	for (uint8_t i = 0u; i < TEST_PASSENGER_COUNT; i++) {
		TEST_ASSERT_EQUAL_UINT16((uint16_t)(3u * FLIGHT_MAX_REGISTRATIONS + i),
			passengers[i].id);
		TEST_ASSERT_EQUAL_PTR(&flight, passengers[i].flight);
		TEST_ASSERT_TRUE(generator.arrival_times[i] >= opens);
		TEST_ASSERT_TRUE(generator.arrival_times[i] < closes);
		if (i > 0u) {
			TEST_ASSERT_TRUE(generator.arrival_times[i - 1u]
				<= generator.arrival_times[i]);
		}
	}
}

/**
 * @brief Every passenger is routed to check-in when the lanes accept them.
 */
void test_start_routes_every_passenger(void) {
	init_flight_and_generator();
	reject_all = false;

	TEST_ASSERT_EQUAL_INT(PASSENGER_GENERATOR_STATUS_OK,
		passenger_generator_start(&generator));
	TEST_ASSERT_EQUAL_INT(PASSENGER_GENERATOR_STATUS_OK,
		passenger_generator_join(&generator));

	TEST_ASSERT_EQUAL_UINT8(TEST_PASSENGER_COUNT, generator.routed_count);
	TEST_ASSERT_EQUAL_UINT8(0u, generator.unrouted_count);
	TEST_ASSERT_EQUAL_UINT8(TEST_PASSENGER_COUNT,
		atomic_load_explicit(&routed_total, memory_order_relaxed));
}

/**
 * @brief Passengers that cannot be routed before T-60 are counted as unrouted.
 */
void test_unroutable_passengers_are_unrouted(void) {
	init_flight_and_generator();
	reject_all = true;

	TEST_ASSERT_EQUAL_INT(PASSENGER_GENERATOR_STATUS_OK,
		passenger_generator_start(&generator));
	TEST_ASSERT_EQUAL_INT(PASSENGER_GENERATOR_STATUS_OK,
		passenger_generator_join(&generator));

	TEST_ASSERT_EQUAL_UINT8(0u, generator.routed_count);
	TEST_ASSERT_EQUAL_UINT8(TEST_PASSENGER_COUNT, generator.unrouted_count);
	TEST_ASSERT_EQUAL_UINT8(0u,
		atomic_load_explicit(&routed_total, memory_order_relaxed));
}

/**
 * @brief A clock that refuses an alarm makes the worker report CLOCK_ERROR with no counts.
 */
void test_clock_failure_reports_error(void) {
	init_flight_and_generator();
	fail_alarms = true;

	TEST_ASSERT_EQUAL_INT(PASSENGER_GENERATOR_STATUS_OK,
		passenger_generator_start(&generator));
	TEST_ASSERT_EQUAL_INT(PASSENGER_GENERATOR_STATUS_CLOCK_ERROR,
		passenger_generator_join(&generator));

	TEST_ASSERT_EQUAL_UINT8(0u, generator.routed_count);
	TEST_ASSERT_EQUAL_UINT8(0u, generator.unrouted_count);
}

/**
 * @brief Bad arguments and a departure that cannot fit the check-in window are rejected.
 */
void test_invalid_arguments_are_rejected(void) {
	stage_t stage_without_router = {
		.lanes = NULL,
		.lane_count = 0u,
		.router = NULL,
	};

	flight_init(&flight, 3u, 1u, TEST_PASSENGER_COUNT,
		(tick_t)STAGE_MINUTES_TO_TICKS(300u));

	TEST_ASSERT_EQUAL_INT(PASSENGER_GENERATOR_STATUS_INVALID,
		passenger_generator_init(NULL, &flight, passengers, &fake_stage));
	TEST_ASSERT_EQUAL_INT(PASSENGER_GENERATOR_STATUS_INVALID,
		passenger_generator_init(&generator, NULL, passengers, &fake_stage));
	TEST_ASSERT_EQUAL_INT(PASSENGER_GENERATOR_STATUS_INVALID,
		passenger_generator_init(&generator, &flight, NULL, &fake_stage));
	TEST_ASSERT_EQUAL_INT(PASSENGER_GENERATOR_STATUS_INVALID,
		passenger_generator_init(&generator, &flight, passengers, NULL));
	TEST_ASSERT_EQUAL_INT(PASSENGER_GENERATOR_STATUS_INVALID,
		passenger_generator_init(&generator, &flight, passengers, &stage_without_router));

	flight.departure_time = (tick_t)(STAGE_CHECK_IN_OPENS_T_MINUS_TICKS - 1u);
	TEST_ASSERT_EQUAL_INT(PASSENGER_GENERATOR_STATUS_INVALID,
		passenger_generator_init(&generator, &flight, passengers, &fake_stage));

	flight.departure_time = (tick_t)STAGE_MINUTES_TO_TICKS(300u);
	flight.registrations_count = (uint8_t)(FLIGHT_MAX_REGISTRATIONS + 1u);
	TEST_ASSERT_EQUAL_INT(PASSENGER_GENERATOR_STATUS_INVALID,
		passenger_generator_init(&generator, &flight, passengers, &fake_stage));
}

/**
 * @brief A rejected init leaves the generator uninitialised rather than indeterminate.
 */
void test_failed_init_leaves_uninitialised(void) {
	generator.flight = &flight;
	generator.started = false;
	generator.finished = false;

	TEST_ASSERT_EQUAL_INT(PASSENGER_GENERATOR_STATUS_INVALID,
		passenger_generator_init(&generator, NULL, passengers, &fake_stage));
	TEST_ASSERT_NULL(generator.flight);
	TEST_ASSERT_EQUAL_INT(PASSENGER_GENERATOR_STATUS_INVALID,
		passenger_generator_start(&generator));
}

/**
 * @brief start/join are a one-shot lifecycle: misuse is rejected, not replayed.
 */
void test_lifecycle_is_one_shot(void) {
	init_flight_and_generator();

	TEST_ASSERT_EQUAL_INT(PASSENGER_GENERATOR_STATUS_INVALID,
		passenger_generator_join(&generator));
	TEST_ASSERT_EQUAL_INT(PASSENGER_GENERATOR_STATUS_OK,
		passenger_generator_start(&generator));
	TEST_ASSERT_EQUAL_INT(PASSENGER_GENERATOR_STATUS_INVALID,
		passenger_generator_start(&generator));
	TEST_ASSERT_EQUAL_INT(PASSENGER_GENERATOR_STATUS_OK,
		passenger_generator_join(&generator));
	TEST_ASSERT_EQUAL_INT(PASSENGER_GENERATOR_STATUS_INVALID,
		passenger_generator_start(&generator));

	TEST_ASSERT_EQUAL_INT(PASSENGER_GENERATOR_STATUS_INVALID,
		passenger_generator_start(NULL));
	TEST_ASSERT_EQUAL_INT(PASSENGER_GENERATOR_STATUS_INVALID,
		passenger_generator_join(NULL));
}


/* Unity harness ---------------------------------------------------------------------------------*/
void setUp(void) {
	atomic_store_explicit(&fake_tick, 0u, memory_order_relaxed);
	atomic_store_explicit(&routed_total, 0u, memory_order_relaxed);
	reject_all = false;
	fail_alarms = false;
}

void tearDown(void) {
}

int main(void) {
	UNITY_BEGIN();

	RUN_TEST(test_init_creates_sorted_schedule_within_window);
	RUN_TEST(test_start_routes_every_passenger);
	RUN_TEST(test_unroutable_passengers_are_unrouted);
	RUN_TEST(test_clock_failure_reports_error);
	RUN_TEST(test_invalid_arguments_are_rejected);
	RUN_TEST(test_failed_init_leaves_uninitialised);
	RUN_TEST(test_lifecycle_is_one_shot);

	return UNITY_END();
}
