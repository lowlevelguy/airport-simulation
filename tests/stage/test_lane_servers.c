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
		(void)atomic_fetch_add_explicit(&alarm_count, 1u, memory_order_relaxed);
		(void)atomic_fetch_add_explicit(&fake_tick_count, duration, memory_order_relaxed);
		return CLOCK_STATUS_OK;
	}
	return CLOCK_STATUS_OK;
}

/**
 * @brief Test clock stub that returns its accumulated simulated tick count.
 *
 * @return accumulated ticks requested through clock_set_alarm()
 */
tick_t clock_get_tick_count(void) {
	return atomic_load_explicit(&fake_tick_count, memory_order_relaxed);
}


/* Unit tests -----------------------------------------------------------------------------------*/
/**
 * @brief Returns the passenger count in the flight's gate waiting area.
 *
 * @return number of passengers in the gate waiting area
 */
static uint8_t gate_waiting_area_size(void) {
	(void)pthread_mutex_lock(&flight.gate_waiting_area.mutex);
	uint8_t size = flight.gate_waiting_area.passenger_count;
	(void)pthread_mutex_unlock(&flight.gate_waiting_area.mutex);
	return size;
}

/**
 * @brief Checks whether the flight gate area contains a passenger.
 *
 * @param passenger: passenger to search for
 * @return true if the passenger is present
 */
static bool gate_waiting_area_contains(const passenger_t* passenger) {
	bool found = false;
	(void)pthread_mutex_lock(&flight.gate_waiting_area.mutex);
	for (uint8_t i = 0u; i < flight.gate_waiting_area.passenger_count; i++) {
		if (flight.gate_waiting_area.passengers[i] == passenger) {
			found = true;
			break;
		}
	}
	(void)pthread_mutex_unlock(&flight.gate_waiting_area.mutex);
	return found;
}

/**
 * @brief Checks that each service stage forwards passengers into the flight gate area.
 */
void test_all_stage_servers_forward_passengers_to_gate_area(void) {
	const router_params_t check_in_groups[TEST_PASSENGER_COUNT] = {
		{.lane_group_offset = 0u, .lane_group_size = 1u},
		{.lane_group_offset = 1u, .lane_group_size = 1u},
		{.lane_group_offset = 2u, .lane_group_size = 1u},
	};
	router_status_e route_status = ROUTER_STATUS_OK;
	
	flight_init(&flight, 1u, TEST_PASSENGER_COUNT, 0u);
	for (uint8_t i = 0u; i < TEST_PASSENGER_COUNT; i++) {
		passengers[i].id = i;
		passengers[i].flight = &flight;
	}
	atomic_store_explicit(&alarm_count, 0u, memory_order_relaxed);
	atomic_store_explicit(&fake_tick_count, 0u, memory_order_relaxed);

	stages_init();
	for (uint8_t i = 0u; i < TEST_PASSENGER_COUNT; i++) {
		route_status = check_in_stage.router(&check_in_stage, &passengers[i],
				&check_in_groups[i]);
		if (route_status != ROUTER_STATUS_OK) {
			break;
		}
	}
	stages_deinit();

	const uint8_t gate_area_size = gate_waiting_area_size();
	bool all_passengers_reached_gate = gate_area_size == TEST_PASSENGER_COUNT;
	for (uint8_t i = 0u; i < TEST_PASSENGER_COUNT; i++) {
		if (gate_waiting_area_contains(&passengers[i]) == false) {
			all_passengers_reached_gate = false;
		}
	}
	const uint32_t alarms_observed = atomic_load_explicit(&alarm_count, memory_order_relaxed);
	const tick_t ticks_observed = atomic_load_explicit(&fake_tick_count, memory_order_relaxed);
	flight_deinit(&flight);

	TEST_ASSERT_EQUAL_INT(ROUTER_STATUS_OK, route_status);
	TEST_ASSERT_TRUE(all_passengers_reached_gate);
	TEST_ASSERT_EQUAL_UINT32(3u * TEST_PASSENGER_COUNT, alarms_observed);
	TEST_ASSERT_TRUE(ticks_observed > 0u);
}


/* Unity harness -------------------------------------------------------------------------------*/
/**
 * @brief Unity setup hook; stage state is initialised inside the test.
 */
void setUp(void) {
}

/**
 * @brief Unity teardown hook; stage state is released inside the test.
 */
void tearDown(void) {
}

int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_all_stage_servers_forward_passengers_to_gate_area);
	return UNITY_END();
}
