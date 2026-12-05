#include <sched.h>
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
 * @brief Returns the total occupancy of all security lanes.
 *
 * @return number of passengers waiting in security
 */
static uint16_t security_queue_size(void) {
	uint16_t size = 0u;
	for (uint8_t i = 0u; i < departure_security_stage.lane_count; i++) {
		size = (uint16_t)(size + departure_security_stage.lanes[i].queue.size);
	}
	return size;
}

/**
 * @brief Checks that check-in and passport servers each serve a passenger and forward it onward.
 */
void test_check_in_and_passport_servers_forward_passenger_to_security(void) {
	const router_params_t check_in_groups[TEST_PASSENGER_COUNT] = {
		{.lane_group_offset = 0u, .lane_group_size = 1u},
		{.lane_group_offset = 1u, .lane_group_size = 1u},
		{.lane_group_offset = 2u, .lane_group_size = 1u},
	};
	uint32_t spins = 0u;
	router_status_e route_status = ROUTER_STATUS_OK;
	
	flight.id = 1u;
	flight.registrations_count = 1u;
	/* Keep the passengers inside the check-in window (T-180 to T-60). */
	flight.departure_time = STAGE_MINUTES_TO_TICKS(120u);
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

	while ((route_status == ROUTER_STATUS_OK) &&
			(security_queue_size() < TEST_PASSENGER_COUNT) &&
			(spins < 1000000u)) {
		(void)sched_yield();
		spins++;
	}
	const bool reached_security = security_queue_size() == TEST_PASSENGER_COUNT;
	const uint32_t alarms_observed = atomic_load_explicit(&alarm_count, memory_order_relaxed);
	const tick_t ticks_observed = atomic_load_explicit(&fake_tick_count, memory_order_relaxed);
	stages_deinit();

	TEST_ASSERT_EQUAL_INT(ROUTER_STATUS_OK, route_status);
	TEST_ASSERT_TRUE(reached_security);
	TEST_ASSERT_EQUAL_UINT32(2u * TEST_PASSENGER_COUNT, alarms_observed);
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
	RUN_TEST(test_check_in_and_passport_servers_forward_passenger_to_security);
	return UNITY_END();
}
