#include <assert.h>
#include <pthread.h>
#include <stdint.h>

#include "unity.h"
#include "clock.h"
#include "flight.h"
#include "passenger.h"
#include "stage.h"


#define TEST_DEPARTURE_TIME	STAGE_MINUTES_TO_TICKS(240u)
#define TEST_LANE_CAPACITY	((uint8_t)1u)
#define TEST_ALARM_CAPACITY	((uint8_t)2u)


/* Private variables -----------------------------------------------------------------------------*/
static flight_t flight;
static passenger_t passenger;
static lane_t lane;
static passenger_t* lane_buffer[TEST_LANE_CAPACITY];
static tick_t fake_tick_count;
static tick_t alarm_overshoot_ticks;
static tick_t alarm_durations[TEST_ALARM_CAPACITY];
static uint8_t alarm_count;
static float sampled_mean_ms;
static float sampled_cap_ms;
static uint8_t random_sample_count;


/* External functions -----------------------------------------------------------------------------*/
/**
 * @brief Advances the fake clock immediately and records the requested duration.
 *
 * @param duration duration to wait in simulated ticks
 * @return CLOCK_STATUS_OK
 */
clock_status_e clock_set_alarm(tick_t duration) {
	if (alarm_count < TEST_ALARM_CAPACITY) {
		alarm_durations[alarm_count] = duration;
	}
	alarm_count++;
	fake_tick_count = (tick_t)(fake_tick_count + duration + alarm_overshoot_ticks);
	alarm_overshoot_ticks = 0u;
	return CLOCK_STATUS_OK;
}

/**
 * @brief Returns the fake clock's current tick.
 *
 * @return fake current tick
 */
tick_t clock_get_tick_count(void) {
	return fake_tick_count;
}

/**
 * @brief Returns the supplied mean to make service duration deterministic.
 *
 * @param mean mean duration requested by the server, in milliseconds
 * @param cap maximum duration requested by the server, in milliseconds
 * @return @p mean
 */
float random_exp(float mean, float cap) {
	sampled_mean_ms = mean;
	sampled_cap_ms = cap;
	random_sample_count++;
	return mean;
}

/**
 * @brief Seeds the flight random state for this test, which does not draw from it.
 */
void random_generator_init(random_generator_t* generator, uint32_t seed) {
	assert(generator != NULL);
	generator->state = (seed == 0u) ? 0xDEADBEEFu : seed;
}

/**
 * @brief Supplies a deterministic valid index for gate-area code linked into this test.
 */
uint32_t random_generator_bounded(random_generator_t* generator, uint32_t upper_bound) {
	assert(generator != NULL);
	assert(upper_bound > 0u);
	return 0u;
}


/* Test helpers ----------------------------------------------------------------------------------*/
/**
 * @brief Sets up a stopped gate lane containing one passenger.
 *
 * @param now current simulated tick
 */
static void gate_lane_setup(tick_t now) {
	passenger_t* passenger_pointer = &passenger;

	flight_init(&flight, 1u, 1u, TEST_DEPARTURE_TIME, 1u);
	passenger.id = 1u;
	passenger.flight = &flight;

	queue_init(&lane.queue, lane_buffer, sizeof(passenger_t*), TEST_LANE_CAPACITY);
	pthread_mutex_init(&lane.mutex, NULL);
	pthread_cond_init(&lane.passenger_available, NULL);
	lane.mean_serving_time = STAGE_GATE_MEAN_SERVICE_SECONDS * 1000.0f;
	lane.last_served_tick = 0u;
	lane.stop_requested = true;
	lane.server_started = false;

	fake_tick_count = now;
	alarm_overshoot_ticks = 0u;
	alarm_count = 0u;
	sampled_mean_ms = 0.0f;
	sampled_cap_ms = 0.0f;
	random_sample_count = 0u;

	TEST_ASSERT_EQUAL_INT(QUEUE_STATUS_OK,
			queue_push(&lane.queue, &passenger_pointer, sizeof(passenger_t*)));
}

/**
 * @brief Releases the gate lane and flight resources initialized for a test.
 */
static void gate_lane_teardown(void) {
	queue_deinit(&lane.queue);
	pthread_cond_destroy(&lane.passenger_available);
	pthread_mutex_destroy(&lane.mutex);
	flight_deinit(&flight);
}


/* Private server declaration --------------------------------------------------------------------*/
extern void* gate_server(void* params);


/* Unit tests -------------------------------------------------------------------------------------*/
/**
 * @brief Delays a T-50 passenger until T-40 and samples the configured 10-second mean.
 */
void test_gate_server_waits_for_open_and_uses_ten_second_mean(void) {
	const tick_t arrival_tick = (tick_t)(TEST_DEPARTURE_TIME -
			STAGE_BOARDING_ARRIVALS_OPEN_T_MINUS_TICKS);
	const tick_t expected_wait = (tick_t)(STAGE_BOARDING_ARRIVALS_OPEN_T_MINUS_TICKS -
			STAGE_BOARDING_OPENS_T_MINUS_TICKS);
	const tick_t expected_service_ticks = SIMULATION_MS_TO_TICKS(10000u);

	gate_lane_setup(arrival_tick);
	(void)gate_server(&lane);

	TEST_ASSERT_EQUAL_UINT8(2u, alarm_count);
	TEST_ASSERT_EQUAL_UINT16(expected_wait, alarm_durations[0]);
	TEST_ASSERT_EQUAL_UINT16(expected_service_ticks, alarm_durations[1]);
	TEST_ASSERT_EQUAL_UINT8(1u, random_sample_count);
	TEST_ASSERT_EQUAL_FLOAT(10000.0f, sampled_mean_ms);
	TEST_ASSERT_EQUAL_FLOAT(50000.0f, sampled_cap_ms);
	TEST_ASSERT_EQUAL_UINT8(1u,
			atomic_load_explicit(&flight.boarded_count, memory_order_relaxed));
	TEST_ASSERT_EQUAL_UINT8(0u,
			atomic_load_explicit(&flight.missed_at_gate_count, memory_order_relaxed));
	TEST_ASSERT_EQUAL_UINT16((tick_t)(arrival_tick + expected_wait + expected_service_ticks),
			fake_tick_count);

	gate_lane_teardown();
}

/**
 * @brief Does not start a new boarding service at the exact T-15 closing boundary.
 */
void test_gate_server_skips_passenger_at_gate_close(void) {
	const tick_t close_tick = (tick_t)(TEST_DEPARTURE_TIME -
			STAGE_GATE_CLOSES_T_MINUS_TICKS);

	gate_lane_setup(close_tick);
	(void)gate_server(&lane);

	TEST_ASSERT_EQUAL_UINT8(0u, alarm_count);
	TEST_ASSERT_EQUAL_UINT8(0u, random_sample_count);
	TEST_ASSERT_EQUAL_UINT8(0u, QUEUE_SIZE(&lane.queue));
	TEST_ASSERT_EQUAL_UINT8(0u,
			atomic_load_explicit(&flight.boarded_count, memory_order_relaxed));
	TEST_ASSERT_EQUAL_UINT8(1u,
			atomic_load_explicit(&flight.missed_at_gate_count, memory_order_relaxed));

	gate_lane_teardown();
}

/**
 * @brief Does not start service if waking for T-40 is delayed until after T-15.
 */
void test_gate_server_rechecks_close_after_waiting_for_open(void) {
	const tick_t arrival_tick = (tick_t)(TEST_DEPARTURE_TIME -
			STAGE_BOARDING_ARRIVALS_OPEN_T_MINUS_TICKS);
	const tick_t expected_wait = (tick_t)(STAGE_BOARDING_ARRIVALS_OPEN_T_MINUS_TICKS -
			STAGE_BOARDING_OPENS_T_MINUS_TICKS);
	const tick_t overshoot = (tick_t)(STAGE_BOARDING_OPENS_T_MINUS_TICKS -
			STAGE_GATE_CLOSES_T_MINUS_TICKS + (tick_t)1u);

	gate_lane_setup(arrival_tick);
	alarm_overshoot_ticks = overshoot;
	(void)gate_server(&lane);

	TEST_ASSERT_EQUAL_UINT8(1u, alarm_count);
	TEST_ASSERT_EQUAL_UINT16(expected_wait, alarm_durations[0]);
	TEST_ASSERT_EQUAL_UINT8(0u, random_sample_count);
	TEST_ASSERT_EQUAL_UINT8(1u,
			atomic_load_explicit(&flight.missed_at_gate_count, memory_order_relaxed));

	gate_lane_teardown();
}

/**
 * @brief Lets service started before T-15 finish after the gate closes.
 */
void test_gate_server_finishes_service_started_before_gate_close(void) {
	const tick_t start_tick = (tick_t)(TEST_DEPARTURE_TIME -
			STAGE_GATE_CLOSES_T_MINUS_TICKS - (tick_t)1u);
	const tick_t expected_service_ticks = SIMULATION_MS_TO_TICKS(10000u);
	const tick_t close_tick = (tick_t)(TEST_DEPARTURE_TIME -
			STAGE_GATE_CLOSES_T_MINUS_TICKS);

	gate_lane_setup(start_tick);
	(void)gate_server(&lane);

	TEST_ASSERT_EQUAL_UINT8(1u, alarm_count);
	TEST_ASSERT_EQUAL_UINT16(expected_service_ticks, alarm_durations[0]);
	TEST_ASSERT_EQUAL_UINT8(1u, random_sample_count);
	TEST_ASSERT_TRUE(fake_tick_count > close_tick);
	TEST_ASSERT_EQUAL_UINT8(1u,
			atomic_load_explicit(&flight.boarded_count, memory_order_relaxed));
	TEST_ASSERT_EQUAL_UINT8(0u,
			atomic_load_explicit(&flight.missed_at_gate_count, memory_order_relaxed));

	gate_lane_teardown();
}


/* Unity harness ----------------------------------------------------------------------------------*/
void setUp(void) {
}

void tearDown(void) {
}

int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_gate_server_waits_for_open_and_uses_ten_second_mean);
	RUN_TEST(test_gate_server_skips_passenger_at_gate_close);
	RUN_TEST(test_gate_server_rechecks_close_after_waiting_for_open);
	RUN_TEST(test_gate_server_finishes_service_started_before_gate_close);
	return UNITY_END();
}
