#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <time.h>

#include "unity.h"

#include "clock.h"


/* Macros --------------------------------------------------------------------*/
#ifndef ALARM_COUNT
#define ALARM_COUNT					(64)	/* clock.c default; overridden per target */
#endif /* ALARM_COUNT */

#define ALARM_SLOTS					((unsigned)(ALARM_COUNT))
#define FILL_ALARM_TICKS			6u
#define FILL_SETTLE_TICKS			2u
#define WAIT_TIMEOUT_US				5000000L
#define PERIOD_US					6250L
#define IMMEDIATE_CALL_MAX_US		(3L * PERIOD_US)
#define INIT_CHECK_TICKS			3u
#define INIT_MIN_US					(2L * PERIOD_US)
#define INIT_MAX_US					(16L * PERIOD_US)
#define TICK_SLACK					2u		/* sweep alignment can shift a count by one */
#define REPEATS						3u


/* Types ---------------------------------------------------------------------*/
typedef struct {
	tick_t duration;
	tick_t observed;
	clock_status_e status;
} alarm_result_t;


/* Private variables ---------------------------------------------------------*/
/* Exported by clock.c under BUILD_TESTING only. */
extern _Atomic tick_t tick_count;

static alarm_result_t filler_results[ALARM_SLOTS];
static atomic_uint fillers_started;


/* Helper functions ----------------------------------------------------------*/
/**
 * @brief Reads CLOCK_MONOTONIC, in microseconds.
 *
 * @return monotonic time in microseconds
 */
static int64_t monotonic_us(void) {
	struct timespec now;

	clock_gettime(CLOCK_MONOTONIC, &now);

	return (int64_t)now.tv_sec * 1000000L + (int64_t)(now.tv_nsec / 1000L);
}

/**
 * @brief Spins until the clock has advanced by at least @p ticks, yielding between
 * polls.
 *
 * @param ticks number of tick transitions to wait for
 * @return true if the transitions were observed, false on timeout
 */
static bool wait_for_tick_transitions(tick_t ticks) {
	tick_t start = clock_get_tick_count();
	int64_t deadline = monotonic_us() + WAIT_TIMEOUT_US;

	while ((tick_t)(clock_get_tick_count() - start) < ticks) {
		if (monotonic_us() > deadline) {
			return false;
		}

		sched_yield();
	}

	return true;
}

/**
 * @brief Spins until @p expected filler threads have started, yielding between polls.
 *
 * @param expected number of filler threads to wait for
 * @return true if all of them started, false on timeout
 */
static bool wait_for_fillers_started(unsigned expected) {
	int64_t deadline = monotonic_us() + WAIT_TIMEOUT_US;

	while (atomic_load_explicit(&fillers_started, memory_order_relaxed) < expected) {
		if (monotonic_us() > deadline) {
			return false;
		}

		sched_yield();
	}

	return true;
}

/**
 * @brief Registers one alarm, recording its status and how many ticks it blocked for.
 *
 * @param arg pointer to the @ref alarm_result_t receiving the result
 * @return unused; NULL
 */
static void* request_alarm(void* arg) {
	alarm_result_t* result = (alarm_result_t*)arg;

	(void)atomic_fetch_add_explicit(&fillers_started, 1u, memory_order_relaxed);

	tick_t before = clock_get_tick_count();
	result->status = clock_set_alarm(result->duration);
	result->observed = (tick_t)(clock_get_tick_count() - before);

	return NULL;
}


/* Unit tests ----------------------------------------------------------------*/
/**
 * @brief clock_init() must leave a clock that advances on its own, one tick per period.
 *
 * The clock was initialised in main() microseconds before this test runs, so the
 * ticks observed here can only come from the thread that clock_init() started. The
 * effect is asserted instead of mocking pthread_create: this binary's one real clock
 * thread is shared by all tests, so mocking it here would stop the clock for all.
 */
static void test_init_starts_a_clock_that_ticks_periodically(void) {
	int64_t start_us = monotonic_us();

	TEST_ASSERT_TRUE(wait_for_tick_transitions(INIT_CHECK_TICKS));

	int64_t elapsed_us = monotonic_us() - start_us;

	TEST_ASSERT_GREATER_OR_EQUAL_INT64(INIT_MIN_US, elapsed_us);
	TEST_ASSERT_LESS_THAN_INT64(INIT_MAX_US, elapsed_us);
}

/**
 * @brief clock_get_tick_count() must return the current value of tick_count, unchanged.
 *
 * This runs before clock_init(), so the exported counter can be set to a known value
 * without the clock thread racing the comparison.
 */
static void test_get_tick_count_returns_the_tick_count_unchanged(void) {
	const tick_t written = 0xBEEFu;

	tick_count = written;

	TEST_ASSERT_EQUAL_UINT16(written, clock_get_tick_count());
}

/**
 * @brief A zero duration must return OK without waiting and without consuming a tick.
 *
 * The call is made just after a tick transition, so a full period is available for a
 * call that must not wait at all.
 */
static void test_set_alarm_with_zero_duration_returns_ok_without_waiting(void) {
	TEST_ASSERT_TRUE(wait_for_tick_transitions(1u));

	tick_t before = clock_get_tick_count();
	int64_t start_us = monotonic_us();

	clock_status_e status = clock_set_alarm(0);

	int64_t elapsed_us = monotonic_us() - start_us;
	tick_t after = clock_get_tick_count();

	TEST_ASSERT_EQUAL_INT(CLOCK_STATUS_OK, status);
	TEST_ASSERT_LESS_THAN_INT64(IMMEDIATE_CALL_MAX_US, elapsed_us);
	TEST_ASSERT_EQUAL_UINT16(before, after);
}

/**
 * @brief A non-zero duration must block for exactly that many ticks and return OK.
 *
 * A tick whose counter increment precedes the registration can deliver the alarm's
 * first decrement, so a single sample may be short by a tick; the shortest of a few
 * samples is therefore compared exactly, and an alarm that is systematically one tick
 * long or short still fails.
 */
static void test_set_alarm_returns_ok_after_waiting_the_requested_ticks(void) {
	const tick_t durations[] = { 1u, 3u };

	for (size_t i = 0; i < (sizeof(durations) / sizeof(durations[0])); i++) {
		tick_t shortest = (tick_t)-1;

		for (unsigned repeat = 0; repeat < REPEATS; repeat++) {
			tick_t before = clock_get_tick_count();

			clock_status_e status = clock_set_alarm(durations[i]);

			tick_t observed = (tick_t)(clock_get_tick_count() - before);

			TEST_ASSERT_EQUAL_INT(CLOCK_STATUS_OK, status);
			TEST_ASSERT_GREATER_OR_EQUAL_UINT16((tick_t)(durations[i] - 1u), observed);
			TEST_ASSERT_LESS_OR_EQUAL_UINT16((tick_t)(durations[i] + TICK_SLACK), observed);

			if (observed < shortest) {
				shortest = observed;
			}
		}

		TEST_ASSERT_EQUAL_UINT16(durations[i], shortest);
	}
}

/**
 * @brief With every slot occupied, a request must return ALARMS_FULL without waiting,
 * and the occupying requests must still complete normally.
 */
static void test_set_alarm_returns_alarms_full_immediately_when_all_slots_are_occupied(void) {
	pthread_t fillers[ALARM_SLOTS];

	atomic_store_explicit(&fillers_started, 0u, memory_order_relaxed);

	for (unsigned i = 0; i < ALARM_SLOTS; i++) {
		filler_results[i].duration = FILL_ALARM_TICKS;
		filler_results[i].observed = 0u;
		filler_results[i].status = CLOCK_STATUS_OK;

		TEST_ASSERT_EQUAL_INT(0, pthread_create(&fillers[i], NULL, request_alarm,
			&filler_results[i]));
	}

	TEST_ASSERT_TRUE(wait_for_fillers_started(ALARM_SLOTS));
	TEST_ASSERT_TRUE(wait_for_tick_transitions(FILL_SETTLE_TICKS));

	int64_t start_us = monotonic_us();

	clock_status_e status = clock_set_alarm(1u);

	int64_t elapsed_us = monotonic_us() - start_us;

	TEST_ASSERT_EQUAL_INT(CLOCK_STATUS_ALARMS_FULL, status);
	TEST_ASSERT_LESS_THAN_INT64(IMMEDIATE_CALL_MAX_US, elapsed_us);

	for (unsigned i = 0; i < ALARM_SLOTS; i++) {
		TEST_ASSERT_EQUAL_INT(0, pthread_join(fillers[i], NULL));
	}

	for (unsigned i = 0; i < ALARM_SLOTS; i++) {
		TEST_ASSERT_EQUAL_INT(CLOCK_STATUS_OK, filler_results[i].status);
		TEST_ASSERT_GREATER_OR_EQUAL_UINT16((tick_t)(FILL_ALARM_TICKS - 1u),
			filler_results[i].observed);
		TEST_ASSERT_LESS_OR_EQUAL_UINT16((tick_t)(FILL_ALARM_TICKS + TICK_SLACK),
			filler_results[i].observed);
	}
}


/* Unity harness -------------------------------------------------------------*/
void setUp(void) {
}

void tearDown(void) {
}

int main(void) {
	UNITY_BEGIN();

	/* The accessor needs an exact value; run it before the clock thread starts. */
	RUN_TEST(test_get_tick_count_returns_the_tick_count_unchanged);

	clock_init();
	RUN_TEST(test_init_starts_a_clock_that_ticks_periodically);
	RUN_TEST(test_set_alarm_with_zero_duration_returns_ok_without_waiting);
	RUN_TEST(test_set_alarm_returns_ok_after_waiting_the_requested_ticks);
	RUN_TEST(test_set_alarm_returns_alarms_full_immediately_when_all_slots_are_occupied);

	return UNITY_END();
}
