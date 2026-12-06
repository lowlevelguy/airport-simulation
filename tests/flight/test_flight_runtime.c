#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>

#include "unity.h"

#include "flight_runtime.h"
#include "stage.h"


#define TEST_FLIGHT_COUNT	((uint8_t)4u)
#define TEST_PASSENGER_COUNT	((uint8_t)48u)
#define TEST_DEPARTURE_TIME	STAGE_MINUTES_TO_TICKS(240u)


/* Private variables -----------------------------------------------------------------------------*/
static flight_runtime_t runtimes[TEST_FLIGHT_COUNT];
static _Atomic tick_t fake_tick_count;
static uint8_t pthread_create_call_count;
static uint8_t fail_pthread_create_on_call;


/* External functions ---------------------------------------------------------------------------*/
/**
 * @brief Advances the fake clock immediately.
 */
clock_status_e clock_set_alarm(tick_t duration) {
	(void)atomic_fetch_add_explicit(&fake_tick_count, duration, memory_order_relaxed);
	return CLOCK_STATUS_OK;
}

/**
 * @brief Returns the fake clock tick count.
 */
tick_t clock_get_tick_count(void) {
	return atomic_load_explicit(&fake_tick_count, memory_order_relaxed);
}

/**
 * @brief Real pthread_create entry point used by the controlled failure wrapper.
 */
int __real_pthread_create(pthread_t* thread, const pthread_attr_t* attributes,
		void* (*start_routine)(void*), void* params);

/**
 * @brief Allows runtime worker creation failures to be tested deterministically.
 */
int __wrap_pthread_create(pthread_t* thread, const pthread_attr_t* attributes,
		void* (*start_routine)(void*), void* params) {
	pthread_create_call_count++;
	if ((fail_pthread_create_on_call != 0u)
			&& (pthread_create_call_count == fail_pthread_create_on_call)) {
		return EAGAIN;
	}
	return __real_pthread_create(thread, attributes, start_routine, params);
}


/* Unit tests ------------------------------------------------------------------------------------*/
/**
 * @brief Initializes each flight slot with its own check-in group and schedules.
 */
void test_runtime_initializes_flight_resources_for_each_slot(void) {
	for (uint8_t i = 0u; i < TEST_FLIGHT_COUNT; i++) {
		TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK,
				flight_runtime_init(&runtimes[i], i, TEST_PASSENGER_COUNT,
						TEST_DEPARTURE_TIME, (uint32_t)i + 1u, i));
		TEST_ASSERT_TRUE(runtimes[i].initialized);
		TEST_ASSERT_EQUAL_UINT8(i, runtimes[i].flight.gate_slot);
		TEST_ASSERT_EQUAL_UINT8(TEST_PASSENGER_COUNT,
				runtimes[i].passenger_generator.passenger_count);
		TEST_ASSERT_EQUAL_UINT8(TEST_PASSENGER_COUNT,
				runtimes[i].boarding_timeline.join_count);
		TEST_ASSERT_EQUAL_PTR(&runtimes[i].flight,
				runtimes[i].passenger_generator.flight);
		TEST_ASSERT_EQUAL_PTR(&runtimes[i].flight,
				runtimes[i].boarding_timeline.flight);
		TEST_ASSERT_EQUAL_PTR(runtimes[i].passengers,
				runtimes[i].passenger_generator.passengers);
	}

	for (uint8_t i = 0u; i < TEST_FLIGHT_COUNT; i++) {
		TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK,
				flight_runtime_deinit(&runtimes[i]));
		TEST_ASSERT_FALSE(runtimes[i].initialized);
	}
}

/**
 * @brief Rejects an already-reserved slot without leaving the failed runtime initialized.
 */
void test_runtime_releases_resources_when_slot_is_unavailable(void) {
	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK,
			flight_runtime_init(&runtimes[0], 1u, 1u, TEST_DEPARTURE_TIME, 1u, 0u));
	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_SLOT_UNAVAILABLE,
			flight_runtime_init(&runtimes[1], 2u, 1u, TEST_DEPARTURE_TIME, 2u, 0u));
	TEST_ASSERT_FALSE(runtimes[1].initialized);
	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK, flight_runtime_deinit(&runtimes[0]));
}

/**
 * @brief Rejects invalid setup arguments before reserving a flight slot.
 */
void test_runtime_rejects_invalid_flight_parameters(void) {
	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_INVALID,
			flight_runtime_init(&runtimes[0], 1u,
					(uint8_t)(GATE_WAITING_AREA_CAPACITY + 1u),
					TEST_DEPARTURE_TIME, 1u, 0u));
	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_INVALID,
			flight_runtime_init(&runtimes[0], 1u, 1u,
					TEST_DEPARTURE_TIME, 1u,
					FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT));
	TEST_ASSERT_FALSE(runtimes[0].initialized);
}

/**
 * @brief Releases a reserved slot when schedule initialization fails.
 */
void test_runtime_releases_slot_after_schedule_initialization_failure(void) {
	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_PASSENGER_GENERATOR_ERROR,
			flight_runtime_init(&runtimes[0], 1u, 1u,
					(tick_t)(STAGE_CHECK_IN_OPENS_T_MINUS_TICKS - 1u),
					1u, 0u));
	TEST_ASSERT_FALSE(runtimes[0].initialized);

	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK,
			flight_runtime_init(&runtimes[1], 2u, 1u, TEST_DEPARTURE_TIME, 2u, 0u));
	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK, flight_runtime_deinit(&runtimes[1]));
}

/**
 * @brief Starts and finishes both workers before runtime deinitialization.
 */
void test_runtime_starts_workers_once_and_deinitializes_after_join(void) {
	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK,
			flight_runtime_init(&runtimes[0], 1u, 0u, TEST_DEPARTURE_TIME, 1u, 0u));
	stages_init();
	pthread_create_call_count = 0u;

	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK, flight_runtime_start(&runtimes[0]));
	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_INVALID, flight_runtime_start(&runtimes[0]));
	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_INVALID,
			flight_runtime_deinit(&runtimes[0]));
	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK, flight_runtime_finish(&runtimes[0]));
	TEST_ASSERT_TRUE(runtimes[0].finished);
	TEST_ASSERT_TRUE(runtimes[0].flight.gate_waiting_area.closed);
	TEST_ASSERT_EQUAL_UINT16(TEST_DEPARTURE_TIME - STAGE_GATE_CLOSES_T_MINUS_TICKS,
			atomic_load_explicit(&fake_tick_count, memory_order_relaxed));
	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK,
			flight_runtime_deinit(&runtimes[0]));

	stages_deinit();
}

/**
 * @brief Runs one passenger through the runtime and waits for final flight accounting.
 */
void test_runtime_finishes_after_registered_passenger_is_accounted(void) {
	const uint8_t registration_count = 1u;
	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK,
			flight_runtime_init(&runtimes[0], 1u, registration_count,
					TEST_DEPARTURE_TIME, 42u, 0u));
	atomic_store_explicit(&fake_tick_count,
			(tick_t)(TEST_DEPARTURE_TIME - STAGE_CHECK_IN_OPENS_T_MINUS_TICKS),
			memory_order_relaxed);
	stages_init();
	pthread_create_call_count = 0u;

	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK, flight_runtime_start(&runtimes[0]));
	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK, flight_runtime_finish(&runtimes[0]));

	const uint16_t check_in_resolved = (uint16_t)atomic_load_explicit(
			&runtimes[0].flight.checked_in_count, memory_order_relaxed)
		+ (uint16_t)atomic_load_explicit(&runtimes[0].flight.missed_at_check_in_count,
				memory_order_relaxed);
	const uint16_t gate_resolved = (uint16_t)atomic_load_explicit(
			&runtimes[0].flight.boarded_count, memory_order_relaxed)
		+ (uint16_t)atomic_load_explicit(&runtimes[0].flight.missed_at_gate_count,
				memory_order_relaxed);
	const uint8_t checked_in_count = atomic_load_explicit(
			&runtimes[0].flight.checked_in_count, memory_order_relaxed);

	TEST_ASSERT_EQUAL_UINT16(registration_count, check_in_resolved);
	TEST_ASSERT_EQUAL_UINT16(checked_in_count, gate_resolved);
	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK,
			flight_runtime_deinit(&runtimes[0]));
	stages_deinit();
}

/**
 * @brief Returns a clean runtime when its first worker cannot be created.
 */
void test_runtime_reports_timeline_start_failure(void) {
	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK,
			flight_runtime_init(&runtimes[0], 1u, 1u, TEST_DEPARTURE_TIME, 1u, 0u));
	stages_init();
	pthread_create_call_count = 0u;
	fail_pthread_create_on_call = 1u;

	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_BOARDING_THREAD_ERROR,
			flight_runtime_start(&runtimes[0]));
	TEST_ASSERT_FALSE(runtimes[0].boarding_timeline.started);
	TEST_ASSERT_FALSE(runtimes[0].passenger_generator.started);
	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK,
			flight_runtime_deinit(&runtimes[0]));

	fail_pthread_create_on_call = 0u;
	stages_deinit();
}

/**
 * @brief Closes and joins the timeline if passenger-generator thread creation fails.
 */
void test_runtime_rolls_back_timeline_when_generator_start_fails(void) {
	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK,
			flight_runtime_init(&runtimes[0], 1u, 1u, TEST_DEPARTURE_TIME, 1u, 0u));
	stages_init();
	pthread_create_call_count = 0u;
	fail_pthread_create_on_call = 2u;

	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_PASSENGER_THREAD_ERROR,
			flight_runtime_start(&runtimes[0]));
	TEST_ASSERT_FALSE(runtimes[0].boarding_timeline.started);
	TEST_ASSERT_FALSE(runtimes[0].passenger_generator.started);
	TEST_ASSERT_TRUE(runtimes[0].flight.gate_waiting_area.closed);
	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK,
			flight_runtime_deinit(&runtimes[0]));

	fail_pthread_create_on_call = 0u;
	stages_deinit();
}


/* Unity harness ---------------------------------------------------------------------------------*/
void setUp(void) {
	atomic_store_explicit(&fake_tick_count, 0u, memory_order_relaxed);
	pthread_create_call_count = 0u;
	fail_pthread_create_on_call = 0u;
}

void tearDown(void) {
}

int main(void) {
	UNITY_BEGIN();

	RUN_TEST(test_runtime_initializes_flight_resources_for_each_slot);
	RUN_TEST(test_runtime_releases_resources_when_slot_is_unavailable);
	RUN_TEST(test_runtime_rejects_invalid_flight_parameters);
	RUN_TEST(test_runtime_releases_slot_after_schedule_initialization_failure);
	RUN_TEST(test_runtime_starts_workers_once_and_deinitializes_after_join);
	RUN_TEST(test_runtime_finishes_after_registered_passenger_is_accounted);
	RUN_TEST(test_runtime_reports_timeline_start_failure);
	RUN_TEST(test_runtime_rolls_back_timeline_when_generator_start_fails);

	return UNITY_END();
}
