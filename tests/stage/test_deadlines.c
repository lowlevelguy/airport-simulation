#include <sched.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

#include "unity.h"
#include "clock.h"
#include "flight.h"
#include "passenger.h"
#include "stages/stages.h"


/* STATIC functions ------------------------------------------------------------------------------*/
// gate_take/gate_size/gate_abandon/gate_shuffle are declared by gate.h under BUILD_TESTING.


#define TEST_PASSENGER_COUNT	((uint8_t)3u)


/* Private variables -----------------------------------------------------------------------------*/
static _Atomic tick_t fake_tick;
static flight_t flight;
static passenger_t passengers[TEST_PASSENGER_COUNT];


/* External functions ---------------------------------------------------------------------------*/
clock_status_e clock_set_alarm(tick_t duration) {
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
static void init_passenger(uint8_t index) {
	passengers[index].id = index;
	passengers[index].flight = &flight;
}

static void route_to_lane(stage_t* stage, uint8_t lane, const passenger_t* passenger) {
	const router_params_t params = {
		.lane_group_offset = lane,
		.lane_group_size = 1u,
	};

	TEST_ASSERT_EQUAL_INT(ROUTER_STATUS_OK, stage->router(stage, passenger, &params));
}

static passenger_t* gate_area_staging[TEST_PASSENGER_COUNT];

static uint8_t gate_area_size(void) {
	return gate_size(&flight);
}

static bool gate_area_contains(const passenger_t* passenger) {
	bool found = false;
	uint8_t count = 0u;

	while (gate_take(&flight, &gate_area_staging[count])
			== QUEUE_STATUS_OK) {
		if (gate_area_staging[count] == passenger) {
			found = true;
		}
		count++;
	}

	for (uint8_t i = 0u; i < count; i++) {
		gate_add(&flight, gate_area_staging[i]);
	}

	return found;
}


/* Unit tests -----------------------------------------------------------------------------------*/
/**
 * @brief Passengers still queued at check-in close are missed and abandoned there.
 */
void test_check_in_deadline_abandons_queued_passengers(void) {
	flight_init(&flight, 1u, 0u, TEST_PASSENGER_COUNT,
		(tick_t)(STAGE_CHECK_IN_CLOSES_T_MINUS_TICKS - 1u));
	for (uint8_t i = 0u; i < TEST_PASSENGER_COUNT; i++) {
		init_passenger(i);
	}

	stages_init();
	for (uint8_t i = 0u; i < TEST_PASSENGER_COUNT; i++) {
		route_to_lane(&check_in_stage, i, &passengers[i]);
	}
	stages_deinit();

	// Both lanes must be drained and nothing may reach the gate.
	for (uint8_t i = 0u; i < TEST_PASSENGER_COUNT; i++) {
		TEST_ASSERT_EQUAL_UINT8(0u, check_in_stage.lanes[i].queue.size);
	}
	TEST_ASSERT_EQUAL_UINT8(0u,  gate_area_size());
}

/**
 * @brief A passenger in service when check-in closes finishes and reaches the gate area.
 */
void test_passenger_in_service_at_check_in_deadline_reaches_gate_area(void) {
	flight_init(&flight, 1u, 0u, 1u, (tick_t)(STAGE_CHECK_IN_CLOSES_T_MINUS_TICKS + 1u));
	init_passenger(0u);

	stages_init();
	route_to_lane(&check_in_stage, 0u, &passengers[0u]);

	uint32_t spins = 0u;
	while ((gate_area_size() < 1u) && (spins < 100000u)) {
		sched_yield();
		spins++;
	}

	TEST_ASSERT_EQUAL_UINT8(1u, gate_area_size());
	TEST_ASSERT_TRUE(gate_area_contains(&passengers[0u]));

	stages_deinit();
}

/**
 * @brief Passengers still queued at gate close are missed and abandoned there.
 */
void test_gate_deadline_abandons_queued_passengers(void) {
	flight_init(&flight, 1u, 0u, 1u, (tick_t)(STAGE_GATE_CLOSES_T_MINUS_TICKS - 1u));
	init_passenger(0u);

	stages_init();
	route_to_lane(&gate_stage, 0u,  &passengers[0u]);
	stages_deinit();

	// Abandoned without service: the lane is drained and the clock never advanced.
	TEST_ASSERT_EQUAL_UINT8(0u, gate_stage.lanes[0u].queue.size);
	TEST_ASSERT_EQUAL_UINT8(0u,  gate_area_size());
	TEST_ASSERT_EQUAL_UINT16(0u, clock_get_tick_count());
}

/**
 * @brief A passenger in service when the gate closes finishes boarding.
 */
void test_passenger_in_service_at_gate_deadline_completes(void) {
	flight_init(&flight, 1u, 0u, 1u, (tick_t)(STAGE_GATE_CLOSES_T_MINUS_TICKS + 1u));
	init_passenger(0u);

	stages_init();
	route_to_lane(&gate_stage, 0u,  &passengers[0u]);
	stages_deinit();

	// In service at close: the lane is drained and a service time was spent.
	TEST_ASSERT_EQUAL_UINT8(0u, gate_stage.lanes[0u].queue.size);
	TEST_ASSERT_TRUE(clock_get_tick_count() > 0u);
}


/**
 * @brief Passengers still in the gate waiting area at gate close are missed there.
 */
void test_gate_waiting_area_abandoned_at_deadline(void) {
	flight_init(&flight, 1u, 0u, 1u, (tick_t)(STAGE_GATE_CLOSES_T_MINUS_TICKS - 1u));
	init_passenger(0u);

	stages_init();
	TEST_ASSERT_EQUAL_INT(QUEUE_STATUS_OK,
		gate_add(&flight, &passengers[0u]));
	gate_abandon(&flight);

	TEST_ASSERT_EQUAL_UINT8(0u, gate_area_size());
	stages_deinit();
}


/**
 * @brief Shuffling the waiting area keeps every passenger and does not lose any.
 */
void test_gate_shuffle_preserves_passengers(void) {
	flight_init(&flight, 1u, 0u, TEST_PASSENGER_COUNT,
		(tick_t)(STAGE_BOARDING_LINEUP_STARTS_T_MINUS_TICKS + 100u));
	for (uint8_t i = 0u; i < TEST_PASSENGER_COUNT; i++) {
		init_passenger(i);
	}

	stages_init();
	for (uint8_t i = 0u; i < TEST_PASSENGER_COUNT; i++) {
		TEST_ASSERT_EQUAL_INT(QUEUE_STATUS_OK, gate_add(&flight, &passengers[i]));
	}

	gate_shuffle(&flight);

	TEST_ASSERT_EQUAL_UINT8(TEST_PASSENGER_COUNT, gate_area_size());
	for (uint8_t i = 0u; i < TEST_PASSENGER_COUNT; i++) {
		TEST_ASSERT_TRUE(gate_area_contains(&passengers[i]));
	}

	stages_deinit();
}

/**
 * @brief Shuffling a partly-drained waiting area keeps exactly the live passengers.
 *
 * The ring's live window no longer starts at index 0 once the area has been popped from, which
 * happens when a gate slot is reused by a later flight.
 */
void test_gate_shuffle_after_a_pop_keeps_live_passengers(void) {
	flight_init(&flight, 1u, 0u, TEST_PASSENGER_COUNT,
		(tick_t)(STAGE_BOARDING_LINEUP_STARTS_T_MINUS_TICKS + 100u));
	for (uint8_t i = 0u; i < TEST_PASSENGER_COUNT; i++) {
		init_passenger(i);
	}

	stages_init();
	if (TEST_PROTECT()) {
		for (uint8_t i = 0u; i < TEST_PASSENGER_COUNT; i++) {
			TEST_ASSERT_EQUAL_INT(QUEUE_STATUS_OK, gate_add(&flight, &passengers[i]));
		}

		passenger_t* popped = NULL;
		TEST_ASSERT_EQUAL_INT(QUEUE_STATUS_OK, gate_take(&flight, &popped));
		TEST_ASSERT_EQUAL_PTR(&passengers[0u], popped);

		// Several rounds so the random permutation reliably moves a stale slot into the live
		// window under the old index-0 assumption.
		for (uint8_t round = 0u; round < 16u; round++) {
			gate_shuffle(&flight);

			TEST_ASSERT_EQUAL_UINT8((uint8_t)(TEST_PASSENGER_COUNT - 1u), gate_area_size());
			TEST_ASSERT_FALSE(gate_area_contains(&passengers[0u]));
			for (uint8_t i = 1u; i < TEST_PASSENGER_COUNT; i++) {
				TEST_ASSERT_TRUE(gate_area_contains(&passengers[i]));
			}
		}
	}
	stages_deinit();
}

/**
 * @brief The gate feeder moves waiting passengers into the gate lane and drains the area.
 */
void test_gate_feeder_moves_waiting_passengers_to_gate(void) {
	flight_init(&flight, 1u, 0u, TEST_PASSENGER_COUNT,
		(tick_t)(STAGE_BOARDING_LINEUP_STARTS_T_MINUS_TICKS + 100u));
	for (uint8_t i = 0u; i < TEST_PASSENGER_COUNT; i++) {
		init_passenger(i);
	}

	stages_init();
	for (uint8_t i = 0u; i < TEST_PASSENGER_COUNT; i++) {
		TEST_ASSERT_EQUAL_INT(QUEUE_STATUS_OK, gate_add(&flight, &passengers[i]));
	}

	stages_start_gate_feeder(&flight);
	stages_deinit();

	TEST_ASSERT_EQUAL_UINT8(0u, gate_area_size());
}

/**
 * @brief A feeder over an empty waiting area runs to close and terminates (no busy-wait hang).
 */
void test_gate_feeder_empty_area_terminates(void) {
	flight_init(&flight, 1u, 0u, 1u,
		(tick_t)(STAGE_BOARDING_LINEUP_STARTS_T_MINUS_TICKS + 100u));
	init_passenger(0u);

	stages_init();

	stages_start_gate_feeder(&flight);
	stages_deinit();

	TEST_ASSERT_EQUAL_UINT8(0u, gate_area_size());
}

/**
 * @brief A passenger cleared by security after the gate closed is not queued in the area.
 */
void test_security_after_gate_close_does_not_queue(void) {
	flight_init(&flight, 1u, 0u, 1u, (tick_t)(STAGE_GATE_CLOSES_T_MINUS_TICKS - 1u));
	init_passenger(0u);

	stages_init();
	route_to_lane(&departure_security_stage, 0u, &passengers[0u]);
	stages_deinit();

	TEST_ASSERT_EQUAL_UINT8(0u, gate_area_size());
}


/* Unity harness ---------------------------------------------------------------------------------*/
void setUp(void) {
	atomic_store_explicit(&fake_tick, 0u,  memory_order_relaxed);
}

void tearDown(void) {
}

int main(void) {
	UNITY_BEGIN();

	RUN_TEST(test_check_in_deadline_abandons_queued_passengers);
	RUN_TEST(test_passenger_in_service_at_check_in_deadline_reaches_gate_area);
	RUN_TEST(test_gate_deadline_abandons_queued_passengers);
	RUN_TEST(test_passenger_in_service_at_gate_deadline_completes);
	RUN_TEST(test_gate_waiting_area_abandoned_at_deadline);
	RUN_TEST(test_gate_shuffle_preserves_passengers);
	RUN_TEST(test_gate_shuffle_after_a_pop_keeps_live_passengers);
	RUN_TEST(test_gate_feeder_moves_waiting_passengers_to_gate);
	RUN_TEST(test_gate_feeder_empty_area_terminates);
	RUN_TEST(test_security_after_gate_close_does_not_queue);

	return UNITY_END();
}
