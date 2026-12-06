#include <stdbool.h>
#include <stdatomic.h>
#include <stdint.h>

#include "unity.h"
#include "clock.h"
#include "flight.h"
#include "passenger.h"
#include "stage.h"


#define TEST_PASSENGER_COUNT ((uint8_t)3u)


/* Private variables -----------------------------------------------------------------------------*/
static _Atomic uint32_t alarm_count;
static _Atomic tick_t fake_tick_count;
static flight_t flight;
static passenger_t passengers[TEST_PASSENGER_COUNT];


/* External functions ---------------------------------------------------------------------------*/
/**
 * @brief Test clock stub that completes every non-zero alarm immediately.
 *
 * @param duration requested alarm duration
 * @return CLOCK_STATUS_OK for non-zero durations
 */
clock_status_e clock_set_alarm(tick_t duration) {
	if (duration > 0u) {
		atomic_fetch_add_explicit(&alarm_count, 1u, memory_order_relaxed);
		atomic_fetch_add_explicit(&fake_tick_count, duration, memory_order_relaxed);
	}
	return CLOCK_STATUS_OK;
}

/**
 * @brief Uses the mean service duration for deterministic deadline tests.
 */
float __wrap_random_exp(float mean, float cap) {
	(void)cap;
	return mean;
}

/**
 * @brief Test clock stub that returns its accumulated simulated tick count.
 *
 * @return accumulated ticks requested through clock_set_alarm()
 */
tick_t clock_get_tick_count(void) {
	return atomic_load_explicit(&fake_tick_count, memory_order_relaxed);
}


/* Helper functions ------------------------------------------------------------------------------*/
/**
 * @brief Returns the passenger count in the flight's gate waiting area.
 */
static uint8_t gate_waiting_area_size(void) {
	pthread_mutex_lock(&flight.gate_waiting_area.mutex);
	uint8_t size = flight.gate_waiting_area.passenger_count;
	pthread_mutex_unlock(&flight.gate_waiting_area.mutex);

	return size;
}

/**
 * @brief Checks whether the flight gate area contains @p passenger.
 */
static bool gate_waiting_area_contains(const passenger_t* passenger) {
	bool found = false;

	pthread_mutex_lock(&flight.gate_waiting_area.mutex);
	for (uint8_t i = 0u; i < flight.gate_waiting_area.passenger_count; i++) {
		if (flight.gate_waiting_area.passengers[i] == passenger) {
			found = true;
			break;
		}
	}
	pthread_mutex_unlock(&flight.gate_waiting_area.mutex);

	return found;
}


/* Unit tests -----------------------------------------------------------------------------------*/
/**
 * @brief Checks that check-in, passport and security servers hand passengers to the gate area.
 */
void test_all_stage_servers_forward_passengers_to_gate_area(void) {
	router_status_e route_status = ROUTER_STATUS_OK;

	/* Keep the passengers inside the check-in window (T-180 to T-60). */
	flight_init(&flight, 1u, TEST_PASSENGER_COUNT, STAGE_MINUTES_TO_TICKS(120u), 1u);
	TEST_ASSERT_TRUE(flight_assign_gate_slot(&flight, 0u));
	for (uint8_t i = 0u; i < TEST_PASSENGER_COUNT; i++) {
		passengers[i].id = i;
		passengers[i].flight = &flight;
	}
	atomic_store_explicit(&alarm_count, 0u, memory_order_relaxed);
	atomic_store_explicit(&fake_tick_count, 0u, memory_order_relaxed);

	stages_init();
	for (uint8_t i = 0u; i < TEST_PASSENGER_COUNT; i++) {
		route_status = stage_route_passenger(&check_in_stage, &passengers[i]);
		if (route_status != ROUTER_STATUS_OK) {
			break;
		}
	}
	stages_deinit();

	bool all_passengers_reached_gate = gate_waiting_area_size() == TEST_PASSENGER_COUNT;
	for (uint8_t i = 0u; i < TEST_PASSENGER_COUNT; i++) {
		if (gate_waiting_area_contains(&passengers[i]) == false) {
			all_passengers_reached_gate = false;
		}
	}
	const uint32_t alarms_observed = atomic_load_explicit(&alarm_count, memory_order_relaxed);
	const tick_t ticks_observed = atomic_load_explicit(&fake_tick_count, memory_order_relaxed);
	const uint8_t checked_in_count = atomic_load_explicit(&flight.checked_in_count,
			memory_order_relaxed);
	const uint8_t missed_at_check_in_count = atomic_load_explicit(
			&flight.missed_at_check_in_count, memory_order_relaxed);
	flight_deinit(&flight);

	TEST_ASSERT_EQUAL_INT(ROUTER_STATUS_OK, route_status);
	TEST_ASSERT_TRUE(all_passengers_reached_gate);
	TEST_ASSERT_EQUAL_UINT8(TEST_PASSENGER_COUNT, checked_in_count);
	TEST_ASSERT_EQUAL_UINT8(0u, missed_at_check_in_count);
	TEST_ASSERT_EQUAL_UINT32(3u * TEST_PASSENGER_COUNT, alarms_observed);
	TEST_ASSERT_TRUE(ticks_observed > 0u);
}

/**
 * @brief Records a passenger as missed if check-in has already closed when it is served.
 */
void test_check_in_completion_after_cutoff_is_counted_as_missed(void) {
	flight_init(&flight, 3u, 1u, STAGE_CHECK_IN_CLOSES_T_MINUS_TICKS, 3u);
	TEST_ASSERT_TRUE(flight_assign_gate_slot(&flight, 0u));
	passengers[0].id = 0u;
	passengers[0].flight = &flight;
	atomic_store_explicit(&alarm_count, 0u, memory_order_relaxed);
	atomic_store_explicit(&fake_tick_count, 0u, memory_order_relaxed);

	stages_init();
	const router_status_e route_status = stage_route_passenger(&check_in_stage,
			&passengers[0]);
	stages_deinit();

	const uint8_t checked_in_count = atomic_load_explicit(&flight.checked_in_count,
			memory_order_relaxed);
	const uint8_t missed_at_check_in_count = atomic_load_explicit(
			&flight.missed_at_check_in_count, memory_order_relaxed);
	flight_deinit(&flight);

	TEST_ASSERT_EQUAL_INT(ROUTER_STATUS_OK, route_status);
	TEST_ASSERT_EQUAL_UINT8(0u, checked_in_count);
	TEST_ASSERT_EQUAL_UINT8(1u, missed_at_check_in_count);
}

/**
 * @brief Counts check-in service that finishes after the cutoff as missed.
 */
void test_check_in_service_finishing_after_cutoff_is_counted_as_missed(void) {
	flight_init(&flight, 4u, 1u,
			(tick_t)(STAGE_CHECK_IN_CLOSES_T_MINUS_TICKS + 1u), 4u);
	TEST_ASSERT_TRUE(flight_assign_gate_slot(&flight, 0u));
	passengers[0].id = 0u;
	passengers[0].flight = &flight;
	atomic_store_explicit(&alarm_count, 0u, memory_order_relaxed);
	atomic_store_explicit(&fake_tick_count, 0u, memory_order_relaxed);

	stages_init();
	const router_status_e route_status = stage_route_passenger(&check_in_stage,
			&passengers[0]);
	stages_deinit();

	const uint8_t checked_in_count = atomic_load_explicit(&flight.checked_in_count,
			memory_order_relaxed);
	const uint8_t missed_at_check_in_count = atomic_load_explicit(
			&flight.missed_at_check_in_count, memory_order_relaxed);
	const uint32_t alarms_observed = atomic_load_explicit(&alarm_count,
			memory_order_relaxed);
	flight_deinit(&flight);

	TEST_ASSERT_EQUAL_INT(ROUTER_STATUS_OK, route_status);
	TEST_ASSERT_EQUAL_UINT8(0u, checked_in_count);
	TEST_ASSERT_EQUAL_UINT8(1u, missed_at_check_in_count);
	TEST_ASSERT_EQUAL_UINT32(1u, alarms_observed);
}

/**
 * @brief Records security completions as gate-missed if the flight area is already closed.
 */
void test_security_completion_after_gate_close_is_counted_as_missed(void) {
	flight_init(&flight, 2u, 1u, STAGE_MINUTES_TO_TICKS(120u), 2u);
	TEST_ASSERT_TRUE(flight_assign_gate_slot(&flight, 0u));
	passengers[0].id = 0u;
	passengers[0].flight = &flight;
	gate_waiting_area_close(&flight.gate_waiting_area);
	atomic_store_explicit(&alarm_count, 0u, memory_order_relaxed);
	atomic_store_explicit(&fake_tick_count, 0u, memory_order_relaxed);

	stages_init();
	const router_status_e route_status = stage_route_passenger(&check_in_stage,
			&passengers[0]);
	stages_deinit();

	const uint8_t missed_count = atomic_load_explicit(&flight.missed_at_gate_count,
			memory_order_relaxed);
	const uint8_t waiting_count = gate_waiting_area_size();
	flight_deinit(&flight);
	TEST_ASSERT_EQUAL_INT(ROUTER_STATUS_OK, route_status);
	TEST_ASSERT_EQUAL_UINT8(1u, missed_count);
	TEST_ASSERT_EQUAL_UINT8(0u, waiting_count);
}


/* Unity harness ---------------------------------------------------------------------------------*/
void setUp(void) {
}

void tearDown(void) {
}

int main(void) {
	UNITY_BEGIN();

	RUN_TEST(test_all_stage_servers_forward_passengers_to_gate_area);
	RUN_TEST(test_check_in_completion_after_cutoff_is_counted_as_missed);
	RUN_TEST(test_check_in_service_finishing_after_cutoff_is_counted_as_missed);
	RUN_TEST(test_security_completion_after_gate_close_is_counted_as_missed);

	return UNITY_END();
}
