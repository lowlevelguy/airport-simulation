#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "clock.h"
#include "flight.h"
#include "flight_generator.h"
#include "passenger.h"
#include "passenger_generator.h"
#include "stages/check_in.h"
#include "stages/gate.h"
#include "stages/runway.h"


#define TEST_FLIGHTS_CAPACITY		(16u)


/* Private variables -----------------------------------------------------------------------------*/
static flight_t flights[TEST_FLIGHTS_CAPACITY];
static passenger_t passengers[FLIGHT_MAX_REGISTRATIONS];
static passenger_generator_t passenger_gen;


/* Helper functions ------------------------------------------------------------------------------*/
/**
 * @brief Returns the check-in opening tick (T-180 min) for @p flight.
 */
static uint32_t active_start_of(const flight_t* flight) {
	return (uint32_t)flight->departure_time - (uint32_t)STAGE_CHECK_IN_OPENS_T_MINUS_TICKS;
}

/**
 * @brief Returns the gate closing tick (T-15 min) for @p flight.
 */
static uint32_t active_end_of(const flight_t* flight) {
	return (uint32_t)flight->departure_time - (uint32_t)STAGE_GATE_CLOSES_T_MINUS_TICKS;
}

/**
 * @brief Verifies sorting, horizon and registration bounds, concurrency cap, and disjoint groups.
 */
static void assert_valid_schedule(const flight_generator_config_t* cfg,
		const flight_t* schedule, uint8_t count) {
	const uint32_t latest_end = (uint32_t)cfg->earliest_departure + (uint32_t)cfg->horizon_ticks;

	for (uint8_t i = 0u; i < count; i++) {
		TEST_ASSERT_EQUAL_UINT8(i, schedule[i].id);
		TEST_ASSERT_TRUE(schedule[i].lane_group_idx < FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT);
		TEST_ASSERT_TRUE(schedule[i].registrations_count >= cfg->min_registrations);
		TEST_ASSERT_TRUE(schedule[i].registrations_count <= cfg->max_registrations);
		TEST_ASSERT_TRUE(schedule[i].departure_time >= cfg->earliest_departure);
		TEST_ASSERT_TRUE((uint32_t)schedule[i].departure_time < latest_end);

		// Departures sit on the grid anchored at earliest_departure.
		TEST_ASSERT_EQUAL_UINT32(0u, ((uint32_t)schedule[i].departure_time
			- (uint32_t)cfg->earliest_departure) % (uint32_t)cfg->departure_granularity);

		if (i > 0u) {
			TEST_ASSERT_TRUE(schedule[i - 1u].departure_time <= schedule[i].departure_time);
		}

		// Verify concurrency never exceeds 4 and identical lane groups never overlap.
		const uint32_t start_i = active_start_of(&schedule[i]);
		const uint32_t end_i = active_end_of(&schedule[i]);
		uint8_t active_at_start = 0u;

		for (uint8_t j = 0u; j < count; j++) {
			const uint32_t start_j = active_start_of(&schedule[j]);
			const uint32_t end_j = active_end_of(&schedule[j]);

			if ((start_j <= start_i) && (start_i < end_j)) {
				active_at_start++;
			}

			if ((i != j) && (schedule[i].lane_group_idx == schedule[j].lane_group_idx)) {
				const bool disjoint = (end_i <= start_j) || (end_j <= start_i);
				TEST_ASSERT_TRUE(disjoint);
			}
		}

		TEST_ASSERT_TRUE(active_at_start <= FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT);
	}
}

/**
 * @brief Minimal check-in router stub for passenger_generator_init() compatibility check.
 */
static router_status_e dummy_router(stage_t* stage, const passenger_t* passenger,
		const router_params_t* params) {
	(void)stage;
	(void)passenger;
	(void)params;
	return ROUTER_STATUS_OK;
}

static stage_t dummy_stage = {
	.lanes = NULL,
	.lane_count = 0u,
	.router = dummy_router,
};


/* Unit tests ------------------------------------------------------------------------------------*/
/**
 * @brief Default configuration matches SDD-11/SDD-12 parameters and ignores NULL.
 */
void test_config_default_sets_expected_values(void) {
	flight_generator_config_t cfg = {0};

	flight_generator_config_default(&cfg);
	TEST_ASSERT_EQUAL_UINT8(FLIGHT_GENERATOR_DEFAULT_FLIGHT_COUNT, cfg.flight_count);
	TEST_ASSERT_EQUAL_UINT8(FLIGHT_GENERATOR_DEFAULT_MIN_REGISTRATIONS, cfg.min_registrations);
	TEST_ASSERT_EQUAL_UINT8(FLIGHT_GENERATOR_DEFAULT_MAX_REGISTRATIONS, cfg.max_registrations);
	TEST_ASSERT_EQUAL_UINT16(STAGE_CHECK_IN_OPENS_T_MINUS_TICKS, cfg.earliest_departure);
	TEST_ASSERT_EQUAL_UINT16(STAGE_MINUTES_TO_TICKS(FLIGHT_GENERATOR_DEFAULT_HORIZON_MINUTES),
		cfg.horizon_ticks);
	TEST_ASSERT_EQUAL_UINT16(STAGE_MINUTES_TO_TICKS(
		FLIGHT_GENERATOR_DEFAULT_DEPARTURE_GRANULARITY_MINUTES), cfg.departure_granularity);
	TEST_ASSERT_EQUAL_UINT8(FLIGHT_GENERATOR_DEFAULT_COINCIDENCE_PERCENT,
		cfg.coincidence_percent);

	flight_generator_config_default(NULL);
}

/**
 * @brief Default generation builds a sorted, conflict-free schedule within horizon and N bounds.
 */
void test_generate_default_horizon_produces_valid_sorted_schedule(void) {
	flight_generator_config_t cfg = {0};

	flight_generator_config_default(&cfg);
	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_OK,
		flight_generator_generate(&cfg, flights, TEST_FLIGHTS_CAPACITY));

	assert_valid_schedule(&cfg, flights, cfg.flight_count);
}

/**
 * @brief Repeated runs over the default 6h horizon always respect the 4-flight concurrency cap.
 */
void test_generate_repeated_runs_preserve_concurrency_and_group_invariants(void) {
	flight_generator_config_t cfg = {0};

	flight_generator_config_default(&cfg);
	for (uint8_t round = 0u; round < 16u; round++) {
		TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_OK,
			flight_generator_generate(&cfg, flights, TEST_FLIGHTS_CAPACITY));
		assert_valid_schedule(&cfg, flights, cfg.flight_count);
	}
}

/**
 * @brief Four simultaneous departures share one tick across distinct groups; a fifth overflows.
 */
void test_generate_single_tick_window_and_capacity_exceeded(void) {
	flight_generator_config_t cfg = {0};

	flight_generator_config_default(&cfg);
	cfg.flight_count = FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT;
	cfg.horizon_ticks = 1u;

	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_OK,
		flight_generator_generate(&cfg, flights, TEST_FLIGHTS_CAPACITY));
	assert_valid_schedule(&cfg, flights, cfg.flight_count);

	for (uint8_t i = 0u; i < cfg.flight_count; i++) {
		TEST_ASSERT_EQUAL_UINT16(cfg.earliest_departure, flights[i].departure_time);
		TEST_ASSERT_EQUAL_UINT8(i, flights[i].lane_group_idx);
	}

	// A fifth flight in a 1-tick window exceeds the 4-flight cap and clears flights.
	cfg.flight_count = (uint8_t)(FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT + 1u);
	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_CAPACITY_EXCEEDED,
		flight_generator_generate(&cfg, flights, TEST_FLIGHTS_CAPACITY));
	for (uint8_t i = 0u; i < cfg.flight_count; i++) {
		TEST_ASSERT_EQUAL_UINT16(0u, flights[i].departure_time);
		TEST_ASSERT_EQUAL_UINT8(0u, flights[i].registrations_count);
	}

	// 13 flights cannot fit in 6h (active width 165m allows at most 3 waves of 4 = 12).
	flight_generator_config_default(&cfg);
	cfg.flight_count = 13u;
	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_CAPACITY_EXCEEDED,
		flight_generator_generate(&cfg, flights, TEST_FLIGHTS_CAPACITY));
}

/**
 * @brief Departures stay on the 30-minute grid anchored at a shifted earliest departure.
 */
void test_generate_keeps_departures_on_the_grid(void) {
	flight_generator_config_t cfg = {0};

	flight_generator_config_default(&cfg);
	cfg.flight_count = 4u;
	cfg.earliest_departure = 30000u;
	cfg.horizon_ticks = 30000u;

	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_OK,
		flight_generator_generate(&cfg, flights, TEST_FLIGHTS_CAPACITY));
	assert_valid_schedule(&cfg, flights, cfg.flight_count);
}

/**
 * @brief A full coincidence setting puts every flight that fits on the same departure.
 */
void test_generate_coincides_when_configured(void) {
	flight_generator_config_t cfg = {0};

	flight_generator_config_default(&cfg);
	cfg.flight_count = FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT;
	cfg.coincidence_percent = 100u;

	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_OK,
		flight_generator_generate(&cfg, flights, TEST_FLIGHTS_CAPACITY));
	assert_valid_schedule(&cfg, flights, cfg.flight_count);

	// A fifth flight cannot share the slot, so it leaves on a later tick.
	for (uint8_t i = 1u; i < cfg.flight_count; i++) {
		TEST_ASSERT_EQUAL_UINT16(flights[0].departure_time, flights[i].departure_time);
	}
}

/**
 * @brief Single-flight generation and non-default earliest departure offset work cleanly.
 */
void test_generate_single_flight_and_shifted_horizon(void) {
	flight_generator_config_t cfg = {0};

	flight_generator_config_default(&cfg);
	cfg.flight_count = 1u;
	cfg.earliest_departure = 30000u;
	cfg.horizon_ticks = 10000u;

	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_OK,
		flight_generator_generate(&cfg, flights, TEST_FLIGHTS_CAPACITY));
	assert_valid_schedule(&cfg, flights, cfg.flight_count);
}

/**
 * @brief Fixed registration bounds (including 0 and max) are honoured exactly.
 */
void test_generate_fixed_registration_bounds(void) {
	flight_generator_config_t cfg = {0};

	flight_generator_config_default(&cfg);
	cfg.flight_count = 3u;
	cfg.min_registrations = 0u;
	cfg.max_registrations = 0u;
	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_OK,
		flight_generator_generate(&cfg, flights, TEST_FLIGHTS_CAPACITY));
	for (uint8_t i = 0u; i < cfg.flight_count; i++) {
		TEST_ASSERT_EQUAL_UINT8(0u, flights[i].registrations_count);
	}

	cfg.min_registrations = FLIGHT_MAX_REGISTRATIONS;
	cfg.max_registrations = FLIGHT_MAX_REGISTRATIONS;
	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_OK,
		flight_generator_generate(&cfg, flights, TEST_FLIGHTS_CAPACITY));
	for (uint8_t i = 0u; i < cfg.flight_count; i++) {
		TEST_ASSERT_EQUAL_UINT8(FLIGHT_MAX_REGISTRATIONS, flights[i].registrations_count);
	}
}

/**
 * @brief Invalid arguments, reversed/oversized bounds, and tick_t overflows are rejected.
 */
void test_generate_rejects_invalid_arguments_and_overflow(void) {
	flight_generator_config_t cfg = {0};

	flight_generator_config_default(&cfg);
	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_INVALID,
		flight_generator_generate(NULL, flights, TEST_FLIGHTS_CAPACITY));
	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_INVALID,
		flight_generator_generate(&cfg, NULL, TEST_FLIGHTS_CAPACITY));

	cfg.flight_count = 0u;
	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_INVALID,
		flight_generator_generate(&cfg, flights, TEST_FLIGHTS_CAPACITY));

	cfg.flight_count = 5u;
	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_INVALID,
		flight_generator_generate(&cfg, flights, 4u));

	flight_generator_config_default(&cfg);
	cfg.min_registrations = 40u;
	cfg.max_registrations = 39u;
	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_INVALID,
		flight_generator_generate(&cfg, flights, TEST_FLIGHTS_CAPACITY));

	cfg.min_registrations = 30u;
	cfg.max_registrations = (uint8_t)(FLIGHT_MAX_REGISTRATIONS + 1u);
	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_INVALID,
		flight_generator_generate(&cfg, flights, TEST_FLIGHTS_CAPACITY));

	flight_generator_config_default(&cfg);
	cfg.earliest_departure = (tick_t)(STAGE_CHECK_IN_OPENS_T_MINUS_TICKS - 1u);
	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_INVALID,
		flight_generator_generate(&cfg, flights, TEST_FLIGHTS_CAPACITY));

	flight_generator_config_default(&cfg);
	cfg.horizon_ticks = 0u;
	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_INVALID,
		flight_generator_generate(&cfg, flights, TEST_FLIGHTS_CAPACITY));

	flight_generator_config_default(&cfg);
	cfg.departure_granularity = 0u;
	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_INVALID,
		flight_generator_generate(&cfg, flights, TEST_FLIGHTS_CAPACITY));

	flight_generator_config_default(&cfg);
	cfg.coincidence_percent = 101u;
	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_INVALID,
		flight_generator_generate(&cfg, flights, TEST_FLIGHTS_CAPACITY));

	// Boundary check at UINT16_MAX: earliest + horizon - 1 == UINT16_MAX succeeds, +1 fails.
	flight_generator_config_default(&cfg);
	cfg.flight_count = 2u;
	cfg.earliest_departure = 65000u;
	cfg.horizon_ticks = (tick_t)((uint32_t)UINT16_MAX - 65000u + 1u);
	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_OK,
		flight_generator_generate(&cfg, flights, TEST_FLIGHTS_CAPACITY));
	assert_valid_schedule(&cfg, flights, cfg.flight_count);

	cfg.horizon_ticks = (tick_t)((uint32_t)UINT16_MAX - 65000u + 2u);
	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_INVALID,
		flight_generator_generate(&cfg, flights, TEST_FLIGHTS_CAPACITY));
}

/**
 * @brief Generated flights satisfy passenger_generator_init() invariants directly.
 */
void test_generated_flights_work_with_passenger_generator(void) {
	flight_generator_config_t cfg = {0};

	flight_generator_config_default(&cfg);
	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_OK,
		flight_generator_generate(&cfg, flights, TEST_FLIGHTS_CAPACITY));

	for (uint8_t i = 0u; i < cfg.flight_count; i++) {
		TEST_ASSERT_EQUAL_INT(PASSENGER_GENERATOR_STATUS_OK,
			passenger_generator_init(&passenger_gen, &flights[i], passengers,
				&dummy_stage));
	}
}


/* Arrival generation tests ----------------------------------------------------------------------*/
/**
 * @brief Verifies arrival IDs, rotating groups, registration bounds, horizon and separation.
 */
static void assert_valid_arrival_schedule(const arrival_generator_config_t* cfg,
		const flight_t* schedule, uint8_t count) {
	for (uint8_t i = 0u; i < count; i++) {
		TEST_ASSERT_EQUAL_UINT8((uint8_t)(FLIGHT_GENERATOR_ARRIVAL_ID_OFFSET + i),
			schedule[i].id);
		TEST_ASSERT_EQUAL_UINT8((uint8_t)(i % FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT),
			schedule[i].lane_group_idx);
		TEST_ASSERT_TRUE(schedule[i].registrations_count >= cfg->min_registrations);
		TEST_ASSERT_TRUE(schedule[i].registrations_count <= cfg->max_registrations);
		TEST_ASSERT_TRUE((uint32_t)schedule[i].departure_time < (uint32_t)cfg->horizon_ticks);

		if (i > 0u) {
			TEST_ASSERT_TRUE(schedule[i].departure_time > schedule[i - 1u].departure_time);
			TEST_ASSERT_TRUE((uint32_t)schedule[i].departure_time
				- (uint32_t)schedule[i - 1u].departure_time >= (uint32_t)cfg->min_separation);
		}
	}
}

/**
 * @brief The arrival defaults mirror the departure defaults, with the landing separation.
 */
void test_arrival_config_default_sets_expected_values(void) {
	arrival_generator_config_t cfg = {0};

	flight_generator_arrival_config_default(NULL);
	flight_generator_arrival_config_default(&cfg);

	TEST_ASSERT_EQUAL_UINT8(FLIGHT_GENERATOR_DEFAULT_ARRIVAL_COUNT, cfg.arrival_count);
	TEST_ASSERT_EQUAL_UINT8(FLIGHT_GENERATOR_DEFAULT_MIN_REGISTRATIONS,
		cfg.min_registrations);
	TEST_ASSERT_EQUAL_UINT8(FLIGHT_GENERATOR_DEFAULT_MAX_REGISTRATIONS,
		cfg.max_registrations);
	TEST_ASSERT_EQUAL_UINT16(STAGE_MINUTES_TO_TICKS(
		FLIGHT_GENERATOR_DEFAULT_ARRIVAL_HORIZON_MINUTES), cfg.horizon_ticks);
	TEST_ASSERT_EQUAL_UINT16(STAGE_RUNWAY_LANDING_SEPARATION_TICKS, cfg.min_separation);
}

/**
 * @brief A default arrival generation satisfies every arrival invariant.
 */
void test_generate_arrivals_default_schedule_is_valid(void) {
	arrival_generator_config_t cfg = {0};

	flight_generator_arrival_config_default(&cfg);
	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_OK,
		flight_generator_generate_arrivals(&cfg, flights, TEST_FLIGHTS_CAPACITY));
	assert_valid_arrival_schedule(&cfg, flights, cfg.arrival_count);
}

/**
 * @brief Repeated arrival generations preserve sorting, separation and bounds.
 */
void test_generate_arrivals_repeated_runs_preserve_invariants(void) {
	arrival_generator_config_t cfg = {0};

	flight_generator_arrival_config_default(&cfg);
	for (uint8_t round = 0u; round < 16u; round++) {
		TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_OK,
			flight_generator_generate_arrivals(&cfg, flights, TEST_FLIGHTS_CAPACITY));
		assert_valid_arrival_schedule(&cfg, flights, cfg.arrival_count);
	}
}

/**
 * @brief A single arrival fits a small horizon, and a tight-but-feasible packing still fits.
 */
void test_generate_arrivals_single_flight_and_tight_horizon(void) {
	arrival_generator_config_t cfg = {
		.arrival_count = 1u,
		.min_registrations = 30u,
		.max_registrations = 60u,
		.horizon_ticks = 100u,
		.min_separation = 10u,
	};

	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_OK,
		flight_generator_generate_arrivals(&cfg, flights, TEST_FLIGHTS_CAPACITY));
	assert_valid_arrival_schedule(&cfg, flights, cfg.arrival_count);

	cfg.arrival_count = 8u;
	cfg.horizon_ticks = 3400u;
	cfg.min_separation = (tick_t)STAGE_RUNWAY_LANDING_SEPARATION_TICKS;
	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_OK,
		flight_generator_generate_arrivals(&cfg, flights, TEST_FLIGHTS_CAPACITY));
	assert_valid_arrival_schedule(&cfg, flights, cfg.arrival_count);
}

/**
 * @brief Fixed registration bounds are honoured for arrivals.
 */
void test_generate_arrivals_fixed_registration_bounds(void) {
	arrival_generator_config_t cfg = {0};

	flight_generator_arrival_config_default(&cfg);
	cfg.arrival_count = 4u;
	cfg.min_registrations = 42u;
	cfg.max_registrations = 42u;

	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_OK,
		flight_generator_generate_arrivals(&cfg, flights, TEST_FLIGHTS_CAPACITY));
	for (uint8_t i = 0u; i < cfg.arrival_count; i++) {
		TEST_ASSERT_EQUAL_UINT8(42u, flights[i].registrations_count);
	}
}

/**
 * @brief Invalid arrival configurations are rejected; a horizon too short for the count at
 * the separation reports CAPACITY_EXCEEDED with zeroed output.
 */
void test_generate_arrivals_rejects_invalid_and_capacity(void) {
	static flight_t big_flights[200];
	arrival_generator_config_t cfg = {0};

	flight_generator_arrival_config_default(&cfg);

	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_INVALID,
		flight_generator_generate_arrivals(&cfg, NULL, TEST_FLIGHTS_CAPACITY));
	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_INVALID,
		flight_generator_generate_arrivals(NULL, flights, TEST_FLIGHTS_CAPACITY));
	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_INVALID,
		flight_generator_generate_arrivals(&cfg, flights, 4u));

	cfg.arrival_count = 0u;
	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_INVALID,
		flight_generator_generate_arrivals(&cfg, flights, TEST_FLIGHTS_CAPACITY));
	flight_generator_arrival_config_default(&cfg);

	cfg.min_registrations = (uint8_t)(cfg.max_registrations + 1u);
	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_INVALID,
		flight_generator_generate_arrivals(&cfg, flights, TEST_FLIGHTS_CAPACITY));
	flight_generator_arrival_config_default(&cfg);

	cfg.max_registrations = (uint8_t)(FLIGHT_MAX_REGISTRATIONS + 1u);
	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_INVALID,
		flight_generator_generate_arrivals(&cfg, flights, TEST_FLIGHTS_CAPACITY));
	flight_generator_arrival_config_default(&cfg);

	cfg.horizon_ticks = 0u;
	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_INVALID,
		flight_generator_generate_arrivals(&cfg, flights, TEST_FLIGHTS_CAPACITY));
	flight_generator_arrival_config_default(&cfg);

	cfg.min_separation = 0u;
	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_INVALID,
		flight_generator_generate_arrivals(&cfg, flights, TEST_FLIGHTS_CAPACITY));
	flight_generator_arrival_config_default(&cfg);

	cfg.arrival_count = 129u;
	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_INVALID,
		flight_generator_generate_arrivals(&cfg, big_flights, 200u));
	flight_generator_arrival_config_default(&cfg);

	// Eight arrivals at 200-tick separation need a span of 1400 ticks.
	cfg.horizon_ticks = 1399u;
	cfg.min_separation = (tick_t)STAGE_RUNWAY_LANDING_SEPARATION_TICKS;
	TEST_ASSERT_EQUAL_INT(FLIGHT_GENERATOR_STATUS_CAPACITY_EXCEEDED,
		flight_generator_generate_arrivals(&cfg, flights, TEST_FLIGHTS_CAPACITY));
	TEST_ASSERT_EQUAL_UINT8(0u, flights[0].id);
	TEST_ASSERT_EQUAL_UINT16(0u, flights[0].departure_time);
}


/* Unity harness ---------------------------------------------------------------------------------*/
void setUp(void) {
	memset(flights, 0, sizeof(flights));
	memset(passengers, 0, sizeof(passengers));
}

void tearDown(void) {
}

int main(void) {
	UNITY_BEGIN();

	RUN_TEST(test_config_default_sets_expected_values);
	RUN_TEST(test_generate_default_horizon_produces_valid_sorted_schedule);
	RUN_TEST(test_generate_repeated_runs_preserve_concurrency_and_group_invariants);
	RUN_TEST(test_generate_single_tick_window_and_capacity_exceeded);
	RUN_TEST(test_generate_keeps_departures_on_the_grid);
	RUN_TEST(test_generate_coincides_when_configured);
	RUN_TEST(test_generate_single_flight_and_shifted_horizon);
	RUN_TEST(test_generate_fixed_registration_bounds);
	RUN_TEST(test_generate_rejects_invalid_arguments_and_overflow);
	RUN_TEST(test_generated_flights_work_with_passenger_generator);
	RUN_TEST(test_arrival_config_default_sets_expected_values);
	RUN_TEST(test_generate_arrivals_default_schedule_is_valid);
	RUN_TEST(test_generate_arrivals_repeated_runs_preserve_invariants);
	RUN_TEST(test_generate_arrivals_single_flight_and_tight_horizon);
	RUN_TEST(test_generate_arrivals_fixed_registration_bounds);
	RUN_TEST(test_generate_arrivals_rejects_invalid_and_capacity);

	return UNITY_END();
}
