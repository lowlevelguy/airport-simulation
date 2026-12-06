#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>

#include "unity.h"

#include "boarding_timeline.h"
#include "clock.h"
#include "flight.h"
#include "passenger.h"


#define TEST_DEPARTURE_TIME	STAGE_MINUTES_TO_TICKS(240u)
#define TEST_PASSENGER_COUNT	((uint8_t)60u)
#define TEST_GATE_LANE_COUNT	(FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT)


/* Private variables -----------------------------------------------------------------------------*/
static pthread_mutex_t fake_clock_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t fake_clock_changed = PTHREAD_COND_INITIALIZER;
static tick_t fake_tick_count;
static pthread_mutex_t router_mutex = PTHREAD_MUTEX_INITIALIZER;
static const passenger_t* routed_passengers[GATE_WAITING_AREA_CAPACITY];
static tick_t routed_ticks[GATE_WAITING_AREA_CAPACITY];
static const passenger_t* route_attempt_passengers[GATE_WAITING_AREA_CAPACITY * 3u];
static uint8_t routed_count;
static uint8_t route_attempt_count;
static uint8_t forced_full_attempts;
static flight_t flight;
static boarding_timeline_t timeline;
static stage_t fake_gate_stage = {
	.lanes = NULL,
	.lane_count = TEST_GATE_LANE_COUNT,
	.router = NULL,
};
static passenger_t passengers[TEST_PASSENGER_COUNT];


/* External functions -----------------------------------------------------------------------------*/
/**
 * @brief Advances the fake simulation clock immediately and wakes test waiters.
 */
clock_status_e clock_set_alarm(tick_t duration) {
	(void)pthread_mutex_lock(&fake_clock_mutex);
	fake_tick_count = (tick_t)(fake_tick_count + duration);
	(void)pthread_cond_broadcast(&fake_clock_changed);
	(void)pthread_mutex_unlock(&fake_clock_mutex);
	return CLOCK_STATUS_OK;
}

/**
 * @brief Returns the fake clock tick count.
 */
tick_t clock_get_tick_count(void) {
	(void)pthread_mutex_lock(&fake_clock_mutex);
	const tick_t now = fake_tick_count;
	(void)pthread_mutex_unlock(&fake_clock_mutex);
	return now;
}


/* Test helpers ----------------------------------------------------------------------------------*/
/**
 * @brief Records gate routing and can simulate a temporarily full gate lane.
 */
static router_status_e recording_gate_router(stage_t* stage, const passenger_t* passenger,
		const router_params_t* params) {
	(void)stage;
	(void)params;

	(void)pthread_mutex_lock(&router_mutex);
	if (route_attempt_count < (uint8_t)(sizeof(route_attempt_passengers) /
			sizeof(route_attempt_passengers[0]))) {
		route_attempt_passengers[route_attempt_count] = passenger;
	}
	route_attempt_count++;
	if (forced_full_attempts > 0u) {
		forced_full_attempts--;
		(void)pthread_mutex_unlock(&router_mutex);
		return ROUTER_STATUS_LANES_FULL;
	}
	if (routed_count < GATE_WAITING_AREA_CAPACITY) {
		routed_passengers[routed_count] = passenger;
		routed_ticks[routed_count] = clock_get_tick_count();
		routed_count++;
	}
	(void)pthread_mutex_unlock(&router_mutex);
	return ROUTER_STATUS_OK;
}

/**
 * @brief Resets observable test clock and router state.
 */
static void reset_test_state(tick_t now) {
	(void)pthread_mutex_lock(&fake_clock_mutex);
	fake_tick_count = now;
	(void)pthread_mutex_unlock(&fake_clock_mutex);

	(void)pthread_mutex_lock(&router_mutex);
	routed_count = 0u;
	route_attempt_count = 0u;
	forced_full_attempts = 0u;
	(void)pthread_mutex_unlock(&router_mutex);
	fake_gate_stage.router = recording_gate_router;
}

/**
 * @brief Initialises a flight, assigns its gate lane and builds its join schedule.
 */
static boarding_timeline_status_e timeline_setup(uint8_t passenger_count, uint32_t seed,
		tick_t now) {
	reset_test_state(now);
	flight_init(&flight, 4u, passenger_count, TEST_DEPARTURE_TIME, seed);
	if (flight_assign_gate_slot(&flight, 0u) == false) {
		flight_deinit(&flight);
		return BOARDING_TIMELINE_STATUS_INVALID;
	}
	return boarding_timeline_init(&timeline, &flight, &fake_gate_stage);
}

/**
 * @brief Waits until the fake clock reaches the requested tick.
 */
static void wait_for_fake_tick(tick_t target) {
	(void)pthread_mutex_lock(&fake_clock_mutex);
	while (fake_tick_count < target) {
		(void)pthread_cond_wait(&fake_clock_changed, &fake_clock_mutex);
	}
	(void)pthread_mutex_unlock(&fake_clock_mutex);
}

/**
 * @brief Adds the registered passengers to the flight's gate waiting area.
 */
static void add_registered_passengers(uint8_t count) {
	for (uint8_t i = 0u; i < count; i++) {
		passengers[i].id = i;
		passengers[i].flight = &flight;
		TEST_ASSERT_EQUAL_INT(GATE_WAITING_AREA_STATUS_OK,
				gate_waiting_area_add(&flight.gate_waiting_area, &passengers[i]));
	}
}


/* Unit tests -------------------------------------------------------------------------------------*/
/**
 * @brief Generates one ordered join per registration and routes each passenger once.
 */
void test_timeline_schedules_and_routes_all_passengers(void) {
	const tick_t arrivals_start = (tick_t)(TEST_DEPARTURE_TIME -
			STAGE_BOARDING_ARRIVALS_OPEN_T_MINUS_TICKS);
	const tick_t gate_close = (tick_t)(TEST_DEPARTURE_TIME -
			STAGE_GATE_CLOSES_T_MINUS_TICKS);
	TEST_ASSERT_EQUAL_INT(BOARDING_TIMELINE_STATUS_OK,
			timeline_setup(TEST_PASSENGER_COUNT, 0x1234u, arrivals_start));
	TEST_ASSERT_EQUAL_UINT8(TEST_PASSENGER_COUNT, timeline.join_count);

	for (uint8_t i = 0u; i < timeline.join_count; i++) {
		TEST_ASSERT_TRUE(timeline.join_times[i] >= arrivals_start);
		TEST_ASSERT_TRUE(timeline.join_times[i] < gate_close);
		if (i > 0u) {
			TEST_ASSERT_TRUE(timeline.join_times[i - 1u] <= timeline.join_times[i]);
		}
	}

	add_registered_passengers(TEST_PASSENGER_COUNT);
	TEST_ASSERT_EQUAL_INT(BOARDING_TIMELINE_STATUS_OK, boarding_timeline_start(&timeline));
	TEST_ASSERT_EQUAL_INT(BOARDING_TIMELINE_STATUS_OK, boarding_timeline_join(&timeline));
	TEST_ASSERT_EQUAL_UINT8(TEST_PASSENGER_COUNT, timeline.joined_count);
	TEST_ASSERT_EQUAL_UINT8(0u, timeline.missed_count);
	TEST_ASSERT_EQUAL_UINT8(0u, timeline.cancelled_join_count);
	TEST_ASSERT_EQUAL_UINT8(TEST_PASSENGER_COUNT, routed_count);
	TEST_ASSERT_EQUAL_UINT8(0u, flight.gate_waiting_area.passenger_count);
	bool passenger_seen[TEST_PASSENGER_COUNT] = {false};
	for (uint8_t i = 0u; i < routed_count; i++) {
		bool found = false;
		for (uint8_t j = 0u; j < TEST_PASSENGER_COUNT; j++) {
			if (routed_passengers[i] == &passengers[j]) {
				TEST_ASSERT_FALSE(passenger_seen[j]);
				passenger_seen[j] = true;
				found = true;
				break;
			}
		}
		TEST_ASSERT_TRUE(found);
		TEST_ASSERT_EQUAL_UINT16(timeline.join_times[i], routed_ticks[i]);
	}
	for (uint8_t i = 0u; i < TEST_PASSENGER_COUNT; i++) {
		TEST_ASSERT_TRUE(passenger_seen[i]);
	}
	flight_deinit(&flight);
}

/**
 * @brief Keeps a scheduled join pending until security adds its first passenger.
 */
void test_timeline_waits_for_passenger_at_scheduled_join(void) {
	const tick_t arrivals_start = (tick_t)(TEST_DEPARTURE_TIME -
			STAGE_BOARDING_ARRIVALS_OPEN_T_MINUS_TICKS);
	TEST_ASSERT_EQUAL_INT(BOARDING_TIMELINE_STATUS_OK,
			timeline_setup(1u, 42u, (tick_t)(arrivals_start - (tick_t)1u)));
	const tick_t due_tick = timeline.join_times[0];
	TEST_ASSERT_EQUAL_INT(BOARDING_TIMELINE_STATUS_OK, boarding_timeline_start(&timeline));
	wait_for_fake_tick(due_tick);

	TEST_ASSERT_EQUAL_UINT8(0u, routed_count);
	passengers[0].id = 0u;
	passengers[0].flight = &flight;
	TEST_ASSERT_EQUAL_INT(GATE_WAITING_AREA_STATUS_OK,
			gate_waiting_area_add(&flight.gate_waiting_area, &passengers[0]));
	TEST_ASSERT_EQUAL_INT(BOARDING_TIMELINE_STATUS_OK, boarding_timeline_join(&timeline));
	TEST_ASSERT_EQUAL_UINT8(1u, routed_count);
	TEST_ASSERT_EQUAL_PTR(&passengers[0], routed_passengers[0]);
	flight_deinit(&flight);
}

/**
 * @brief Retries a full assigned gate lane without drawing another passenger.
 */
void test_timeline_retries_same_passenger_when_gate_lane_is_full(void) {
	TEST_ASSERT_EQUAL_INT(BOARDING_TIMELINE_STATUS_OK,
			timeline_setup(1u, 42u, (tick_t)(TEST_DEPARTURE_TIME -
					STAGE_BOARDING_ARRIVALS_OPEN_T_MINUS_TICKS)));
	add_registered_passengers(1u);
	forced_full_attempts = 2u;

	TEST_ASSERT_EQUAL_INT(BOARDING_TIMELINE_STATUS_OK, boarding_timeline_start(&timeline));
	TEST_ASSERT_EQUAL_INT(BOARDING_TIMELINE_STATUS_OK, boarding_timeline_join(&timeline));
	TEST_ASSERT_EQUAL_UINT8(1u, routed_count);
	TEST_ASSERT_EQUAL_UINT8(3u, route_attempt_count);
	TEST_ASSERT_EQUAL_PTR(route_attempt_passengers[0], route_attempt_passengers[1]);
	TEST_ASSERT_EQUAL_PTR(route_attempt_passengers[1], route_attempt_passengers[2]);
	TEST_ASSERT_EQUAL_PTR(&passengers[0], routed_passengers[0]);
	TEST_ASSERT_EQUAL_UINT8(1u, timeline.joined_count);
	flight_deinit(&flight);
}

/**
 * @brief Waits correctly for absolute simulation ticks above INT16_MAX.
 */
void test_timeline_waits_for_late_flight_ticks(void) {
	const tick_t departure_time = STAGE_MINUTES_TO_TICKS(350u);
	reset_test_state(0u);
	flight_init(&flight, 4u, 1u, departure_time, 42u);
	TEST_ASSERT_TRUE(flight_assign_gate_slot(&flight, 0u));
	TEST_ASSERT_EQUAL_INT(BOARDING_TIMELINE_STATUS_OK,
			boarding_timeline_init(&timeline, &flight, &fake_gate_stage));
	TEST_ASSERT_TRUE(timeline.join_times[0] > INT16_MAX);
	add_registered_passengers(1u);

	TEST_ASSERT_EQUAL_INT(BOARDING_TIMELINE_STATUS_OK, boarding_timeline_start(&timeline));
	TEST_ASSERT_EQUAL_INT(BOARDING_TIMELINE_STATUS_OK, boarding_timeline_join(&timeline));
	TEST_ASSERT_EQUAL_UINT16(timeline.join_times[0], fake_tick_count);
	TEST_ASSERT_EQUAL_UINT8(1u, routed_count);
	flight_deinit(&flight);
}

/**
 * @brief Closing a flight wakes a join blocked on an empty area and cancels pending joins.
 */
void test_timeline_close_wakes_empty_join_and_cancels_schedule(void) {
	const tick_t arrivals_start = (tick_t)(TEST_DEPARTURE_TIME -
			STAGE_BOARDING_ARRIVALS_OPEN_T_MINUS_TICKS);
	TEST_ASSERT_EQUAL_INT(BOARDING_TIMELINE_STATUS_OK,
			timeline_setup(3u, 42u, (tick_t)(arrivals_start - (tick_t)1u)));
	const tick_t due_tick = timeline.join_times[0];
	TEST_ASSERT_EQUAL_INT(BOARDING_TIMELINE_STATUS_OK, boarding_timeline_start(&timeline));
	wait_for_fake_tick(due_tick);

	boarding_timeline_close(&timeline);
	TEST_ASSERT_EQUAL_INT(BOARDING_TIMELINE_STATUS_CLOSED,
			boarding_timeline_join(&timeline));
	TEST_ASSERT_EQUAL_UINT8(0u, routed_count);
	TEST_ASSERT_EQUAL_UINT8(3u, timeline.cancelled_join_count);
	TEST_ASSERT_EQUAL_UINT8(0u, timeline.missed_count);
	flight_deinit(&flight);
}

/**
 * @brief Marks passengers already waiting when the gate closes as missed.
 */
void test_timeline_drains_closed_area_as_missed(void) {
	const tick_t close_tick = (tick_t)(TEST_DEPARTURE_TIME -
			STAGE_GATE_CLOSES_T_MINUS_TICKS);
	TEST_ASSERT_EQUAL_INT(BOARDING_TIMELINE_STATUS_OK,
			timeline_setup(2u, 42u, close_tick));
	add_registered_passengers(2u);

	TEST_ASSERT_EQUAL_INT(BOARDING_TIMELINE_STATUS_OK, boarding_timeline_start(&timeline));
	TEST_ASSERT_EQUAL_INT(BOARDING_TIMELINE_STATUS_CLOSED,
			boarding_timeline_join(&timeline));
	TEST_ASSERT_EQUAL_UINT8(2u, timeline.missed_count);
	TEST_ASSERT_EQUAL_UINT8(2u,
			atomic_load_explicit(&flight.missed_at_gate_count, memory_order_relaxed));
	TEST_ASSERT_EQUAL_UINT8(2u, timeline.cancelled_join_count);
	TEST_ASSERT_EQUAL_UINT8(0u, flight.gate_waiting_area.passenger_count);
	TEST_ASSERT_EQUAL_UINT8(0u, routed_count);
	flight_deinit(&flight);
}


/* Unity harness ----------------------------------------------------------------------------------*/
void setUp(void) {
	reset_test_state(0u);
}

void tearDown(void) {
}

int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_timeline_schedules_and_routes_all_passengers);
	RUN_TEST(test_timeline_waits_for_passenger_at_scheduled_join);
	RUN_TEST(test_timeline_retries_same_passenger_when_gate_lane_is_full);
	RUN_TEST(test_timeline_waits_for_late_flight_ticks);
	RUN_TEST(test_timeline_close_wakes_empty_join_and_cancels_schedule);
	RUN_TEST(test_timeline_drains_closed_area_as_missed);
	return UNITY_END();
}
