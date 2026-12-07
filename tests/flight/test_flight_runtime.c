#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "clock.h"
#include "flight.h"
#include "flight_runtime.h"
#include "stages/stages.h"


#define TEST_DEPARTURE_TIME	STAGE_MINUTES_TO_TICKS(240u)


/* Private variables -----------------------------------------------------------------------------*/
static _Atomic tick_t fake_tick;
static _Atomic uint8_t pthread_create_calls;
static uint8_t fail_pthread_create_on;
static flight_t flight;
static flight_runtime_t runtime;
static flight_t next_flight;
static flight_runtime_t reuse_runtime;
// One runtime per arena chunk, plus one to prove the arena is exhausted.
static flight_runtime_t pool_runtimes[FLIGHT_RUNTIME_PASSENGER_CHUNKS + 1u];


/* External functions ---------------------------------------------------------------------------*/
clock_status_e clock_set_alarm(tick_t duration) {
	atomic_fetch_add_explicit(&fake_tick, duration, memory_order_relaxed);
	return CLOCK_STATUS_OK;
}

clock_status_e clock_set_alarm_until(tick_t deadline) {
	const tick_t now = atomic_load_explicit(&fake_tick, memory_order_relaxed);

	if (deadline > now) {
		atomic_fetch_add_explicit(&fake_tick, (tick_t)(deadline - now),
			memory_order_relaxed);
	}
	return CLOCK_STATUS_OK;
}

tick_t clock_get_tick_count(void) {
	return atomic_load_explicit(&fake_tick, memory_order_relaxed);
}

/**
 * @brief Real pthread_create entry point used by the controlled failure wrapper.
 */
int __real_pthread_create(pthread_t* thread, const pthread_attr_t* attributes,
		void* (*start_routine)(void*), void* params);

/**
 * @brief Allows a worker-creation failure to be injected deterministically.
 */
int __wrap_pthread_create(pthread_t* thread, const pthread_attr_t* attributes,
		void* (*start_routine)(void*), void* params) {
	const uint8_t call = (uint8_t)(atomic_fetch_add_explicit(&pthread_create_calls, 1u,
		memory_order_relaxed) + 1u);

	if ((fail_pthread_create_on != 0u) && (call == fail_pthread_create_on)) {
		return EAGAIN;
	}
	return __real_pthread_create(thread, attributes, start_routine, params);
}


/* Unit tests -----------------------------------------------------------------------------------*/
/**
 * @brief Null arguments and a flight without a full check-in window are rejected.
 */
void test_init_rejects_invalid_arguments(void) {
	flight_init(&flight, 1u, 0u, 0u, TEST_DEPARTURE_TIME);

	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_INVALID, flight_runtime_init(NULL, &flight));
	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_INVALID, flight_runtime_init(&runtime, NULL));
	TEST_ASSERT_FALSE(runtime.initialized);

	flight.departure_time = (tick_t)(STAGE_CHECK_IN_OPENS_T_MINUS_TICKS - 1u);
	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_INVALID, flight_runtime_init(&runtime, &flight));
	TEST_ASSERT_FALSE(runtime.initialized);
}

/**
 * @brief An already-initialised runtime cannot be initialised again.
 */
void test_init_rejects_second_init(void) {
	flight_init(&flight, 1u, 0u, 0u, TEST_DEPARTURE_TIME);
	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK, flight_runtime_init(&runtime, &flight));
	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_INVALID, flight_runtime_init(&runtime, &flight));

	// Run it out so its arena chunk is returned to the other tests.
	stages_init();
	if (TEST_PROTECT()) {
		TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK, flight_runtime_start(&runtime));
		TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK, flight_runtime_join(&runtime));
	}
	stages_deinit();
}

/**
 * @brief The init/start/join lifecycle is ordered and one-shot per runtime.
 */
void test_lifecycle_guards(void) {
	flight_init(&flight, 1u, 0u, 1u, TEST_DEPARTURE_TIME);

	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_INVALID, flight_runtime_join(&runtime));
	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_INVALID, flight_runtime_start(&runtime));

	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK, flight_runtime_init(&runtime, &flight));
	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_INVALID, flight_runtime_join(&runtime));

	stages_init();
	if (TEST_PROTECT()) {
		TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK, flight_runtime_start(&runtime));
		TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_INVALID, flight_runtime_start(&runtime));
		TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK, flight_runtime_join(&runtime));
		TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_INVALID, flight_runtime_join(&runtime));
		TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_INVALID, flight_runtime_start(&runtime));
	}
	stages_deinit();
}

/**
 * @brief A flight runs its generator and gate feeder to completion.
 */
void test_runs_flight_lifecycle(void) {
	flight_init(&flight, 1u, 0u, 1u, TEST_DEPARTURE_TIME);
	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK, flight_runtime_init(&runtime, &flight));
	TEST_ASSERT_EQUAL_UINT8(1u, runtime.generator.passenger_count);

	stages_init();
	if (TEST_PROTECT()) {
		TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK, flight_runtime_start(&runtime));
		TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK, flight_runtime_join(&runtime));
		TEST_ASSERT_TRUE(runtime.finished);
	}
	stages_deinit();
}

/**
 * @brief A gate feeder that cannot be created surfaces THREAD_ERROR.
 */
void test_feeder_start_failure_is_reported(void) {
	flight_init(&flight, 1u, 0u, 1u, TEST_DEPARTURE_TIME);
	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK, flight_runtime_init(&runtime, &flight));

	stages_init();
	atomic_store_explicit(&pthread_create_calls, 0u, memory_order_relaxed);
	fail_pthread_create_on = 3u;	// 1 = timeline, 2 = generator, 3 = feeder
	if (TEST_PROTECT()) {
		TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK, flight_runtime_start(&runtime));
		TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_THREAD_ERROR,
			flight_runtime_join(&runtime));
	}
	fail_pthread_create_on = 0u;
	stages_deinit();
}

/**
 * @brief Joining a flight releases its lane group so a later flight can reuse it.
 */
void test_join_releases_lane_group_for_reuse(void) {
	flight_init(&flight, 1u, 0u, 0u, TEST_DEPARTURE_TIME);
	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK, flight_runtime_init(&runtime, &flight));

	stages_init();
	if (TEST_PROTECT()) {
		TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK, flight_runtime_start(&runtime));
		TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK, flight_runtime_join(&runtime));

		flight_init(&next_flight, 2u, 0u, 0u,
			(tick_t)(TEST_DEPARTURE_TIME + STAGE_MINUTES_TO_TICKS(120u)));
		TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK,
			flight_runtime_init(&reuse_runtime, &next_flight));
		TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK, flight_runtime_start(&reuse_runtime));
		TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK, flight_runtime_join(&reuse_runtime));
	}
	stages_deinit();
}


/**
 * @brief The passenger arena hands out one chunk per runtime and keeps it after join.
 */
void test_passenger_arena_exhausts_and_is_reset_for_tests(void) {
	flight_init(&flight, 1u, 0u, 0u, TEST_DEPARTURE_TIME);

	for (uint8_t i = 0u; i < FLIGHT_RUNTIME_PASSENGER_CHUNKS; i++) {
		TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK,
			flight_runtime_init(&pool_runtimes[i], &flight));
	}
	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_INVALID,
		flight_runtime_init(&pool_runtimes[FLIGHT_RUNTIME_PASSENGER_CHUNKS], &flight));

	// A joined flight keeps its chunk: stage servers may still reference its passengers.
	stages_init();
	if (TEST_PROTECT()) {
		TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK,
			flight_runtime_start(&pool_runtimes[0]));
		TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK, flight_runtime_join(&pool_runtimes[0]));
	}
	stages_deinit();
	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_INVALID,
		flight_runtime_init(&pool_runtimes[FLIGHT_RUNTIME_PASSENGER_CHUNKS], &flight));

	// Only the test-only reset makes the chunks available again.
	flight_runtime_reset_arena();
	TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK,
		flight_runtime_init(&pool_runtimes[FLIGHT_RUNTIME_PASSENGER_CHUNKS], &flight));
}


/* Unity harness ---------------------------------------------------------------------------------*/
void setUp(void) {
	atomic_store_explicit(&fake_tick, 0u, memory_order_relaxed);
	atomic_store_explicit(&pthread_create_calls, 0u, memory_order_relaxed);
	fail_pthread_create_on = 0u;
	memset(&runtime, 0, sizeof(runtime));
	memset(&reuse_runtime, 0, sizeof(reuse_runtime));
	flight_runtime_reset_arena();
}

void tearDown(void) {
}

int main(void) {
	UNITY_BEGIN();

	RUN_TEST(test_init_rejects_invalid_arguments);
	RUN_TEST(test_init_rejects_second_init);
	RUN_TEST(test_lifecycle_guards);
	RUN_TEST(test_runs_flight_lifecycle);
	RUN_TEST(test_feeder_start_failure_is_reported);
	RUN_TEST(test_join_releases_lane_group_for_reuse);
	RUN_TEST(test_passenger_arena_exhausts_and_is_reset_for_tests);

	return UNITY_END();
}
