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
#define WAIT_TIMEOUT_US				5000000L
#define PERIOD_US					6250L
#define TICK_SLACK					2u		/* sweep alignment can shift a count by one */

#define GROUP_SIZE					4u		/* no larger than ALARM_SLOTS */
#define GROUP_ALARM_TICKS			6u
#define GROUP_MIN_TICKS				2u

_Static_assert(GROUP_SIZE <= ALARM_SLOTS, "a group cannot hold more alarms than slots");

#define FILL_ALARM_TICKS			8u
#define FILL_STAGGER				4u		/* one slot frees per tick after 8 ticks */
#define FILL_SETTLE_TICKS			2u
#define EXTRA_ALARM_TICKS			4u


/* Types ---------------------------------------------------------------------*/
typedef struct {
	tick_t duration;
	tick_t observed;
	clock_status_e status;
} alarm_result_t;

typedef struct {
	clock_status_e first_status;
	clock_status_e reclaim_status;
	clock_status_e measured_status;
	tick_t observed;
} extra_result_t;


/* Private variables ---------------------------------------------------------*/
static alarm_result_t results[ALARM_SLOTS];
static extra_result_t extra_result;
static atomic_uint threads_started;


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
 * @brief Spins until @p expected threads have started, yielding between polls.
 *
 * @param expected number of threads to wait for
 * @return true if all of them started, false on timeout
 */
static bool wait_for_threads_started(unsigned expected) {
	int64_t deadline = monotonic_us() + WAIT_TIMEOUT_US;

	while (atomic_load_explicit(&threads_started, memory_order_relaxed) < expected) {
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

	(void)atomic_fetch_add_explicit(&threads_started, 1u, memory_order_relaxed);

	tick_t before = clock_get_tick_count();
	result->status = clock_set_alarm(result->duration);
	result->observed = (tick_t)(clock_get_tick_count() - before);

	return NULL;
}

/**
 * @brief Requests an alarm while every slot is occupied, waits until a slot is freed,
 * then requests the measured alarm.
 *
 * @param arg pointer to the @ref extra_result_t receiving the result
 * @return unused; NULL
 */
static void* extra_request_alarm(void* arg) {
	extra_result_t* result = (extra_result_t*)arg;

	result->first_status = clock_set_alarm(EXTRA_ALARM_TICKS);

	/* Each attempt made while a slot is free occupies it for one tick. A refusal does
	 * not block, so yield: under valgrind a thread that never blocks starves the clock. */
	result->reclaim_status = CLOCK_STATUS_ALARMS_FULL;

	while (result->reclaim_status != CLOCK_STATUS_OK) {
		result->reclaim_status = clock_set_alarm(1u);
		sched_yield();
	}

	tick_t before = clock_get_tick_count();
	result->measured_status = clock_set_alarm(EXTRA_ALARM_TICKS);
	result->observed = (tick_t)(clock_get_tick_count() - before);

	return NULL;
}

/**
 * @brief Starts @p count workers, one per entry of @p durations, and joins them.
 *
 * @param count number of workers to start
 * @param durations alarm duration requested by each worker
 * @return true if every worker was started and joined
 */
static bool run_alarm_group(unsigned count, const tick_t* durations) {
	pthread_t workers[ALARM_SLOTS];

	atomic_store_explicit(&threads_started, 0u, memory_order_relaxed);

	for (unsigned i = 0; i < count; i++) {
		results[i].duration = durations[i];
		results[i].observed = 0u;
		results[i].status = CLOCK_STATUS_OK;

		if (pthread_create(&workers[i], NULL, request_alarm, &results[i]) != 0) {
			return false;
		}
	}

	for (unsigned i = 0; i < count; i++) {
		if (pthread_join(workers[i], NULL) != 0) {
			return false;
		}
	}

	return true;
}


/* Unit tests ----------------------------------------------------------------*/
/**
 * @brief Alarms registered together with the same duration must each block for that
 * many ticks, up to one tick of sweep alignment.
 */
static void
test_alarms_with_identical_durations_registered_together_all_wait_the_requested_ticks(void) {
	const tick_t durations[GROUP_SIZE] = {
		GROUP_ALARM_TICKS, GROUP_ALARM_TICKS, GROUP_ALARM_TICKS, GROUP_ALARM_TICKS,
	};

	TEST_ASSERT_TRUE(run_alarm_group(GROUP_SIZE, durations));

	for (unsigned i = 0; i < GROUP_SIZE; i++) {
		TEST_ASSERT_EQUAL_INT(CLOCK_STATUS_OK, results[i].status);
		TEST_ASSERT_GREATER_OR_EQUAL_UINT16((tick_t)(durations[i] - 1u), results[i].observed);
		TEST_ASSERT_LESS_OR_EQUAL_UINT16((tick_t)(durations[i] + TICK_SLACK),
			results[i].observed);
	}
}

/**
 * @brief Alarms registered together with different durations must each block for its
 * own duration, independently of the others.
 */
static void
test_alarms_with_different_durations_registered_together_each_wait_their_own_ticks(void) {
	const tick_t durations[GROUP_SIZE] = {
		GROUP_MIN_TICKS, GROUP_MIN_TICKS + 1u, GROUP_MIN_TICKS + 2u, GROUP_MIN_TICKS + 3u,
	};

	TEST_ASSERT_TRUE(run_alarm_group(GROUP_SIZE, durations));

	for (unsigned i = 0; i < GROUP_SIZE; i++) {
		TEST_ASSERT_EQUAL_INT(CLOCK_STATUS_OK, results[i].status);
		TEST_ASSERT_GREATER_OR_EQUAL_UINT16((tick_t)(durations[i] - 1u), results[i].observed);
		TEST_ASSERT_LESS_OR_EQUAL_UINT16((tick_t)(durations[i] + TICK_SLACK),
			results[i].observed);
	}
}

/**
 * @brief A thread that finds every slot occupied must be told so at once, then wait its
 * requested ticks once a slot is freed.
 */
static void
test_a_thread_that_finds_every_slot_occupied_is_rejected_then_waits_after_one_is_freed(void) {
	pthread_t fillers[ALARM_SLOTS];
	pthread_t extra;
	tick_t durations[ALARM_SLOTS];

	for (unsigned i = 0; i < ALARM_SLOTS; i++) {
		durations[i] = (tick_t)(FILL_ALARM_TICKS + (i % FILL_STAGGER));
	}

	atomic_store_explicit(&threads_started, 0u, memory_order_relaxed);

	for (unsigned i = 0; i < ALARM_SLOTS; i++) {
		results[i].duration = durations[i];
		results[i].observed = 0u;
		results[i].status = CLOCK_STATUS_OK;

		TEST_ASSERT_EQUAL_INT(0, pthread_create(&fillers[i], NULL, request_alarm,
			&results[i]));
	}

	TEST_ASSERT_TRUE(wait_for_threads_started(ALARM_SLOTS));
	TEST_ASSERT_TRUE(wait_for_tick_transitions(FILL_SETTLE_TICKS));

	TEST_ASSERT_EQUAL_INT(0, pthread_create(&extra, NULL, extra_request_alarm, &extra_result));

	TEST_ASSERT_EQUAL_INT(0, pthread_join(extra, NULL));

	for (unsigned i = 0; i < ALARM_SLOTS; i++) {
		TEST_ASSERT_EQUAL_INT(0, pthread_join(fillers[i], NULL));
	}

	TEST_ASSERT_EQUAL_INT(CLOCK_STATUS_ALARMS_FULL, extra_result.first_status);
	TEST_ASSERT_EQUAL_INT(CLOCK_STATUS_OK, extra_result.reclaim_status);
	TEST_ASSERT_EQUAL_INT(CLOCK_STATUS_OK, extra_result.measured_status);
	TEST_ASSERT_GREATER_OR_EQUAL_UINT16((tick_t)(EXTRA_ALARM_TICKS - 1u),
		extra_result.observed);
	TEST_ASSERT_LESS_OR_EQUAL_UINT16((tick_t)(EXTRA_ALARM_TICKS + TICK_SLACK),
		extra_result.observed);

	for (unsigned i = 0; i < ALARM_SLOTS; i++) {
		TEST_ASSERT_EQUAL_INT(CLOCK_STATUS_OK, results[i].status);
		TEST_ASSERT_GREATER_OR_EQUAL_UINT16((tick_t)(durations[i] - 1u), results[i].observed);
		TEST_ASSERT_LESS_OR_EQUAL_UINT16((tick_t)(durations[i] + TICK_SLACK),
			results[i].observed);
	}
}


/* Unity harness -------------------------------------------------------------*/
void setUp(void) {
}

void tearDown(void) {
}

int main(void) {
	clock_init();

	UNITY_BEGIN();

	RUN_TEST(test_alarms_with_identical_durations_registered_together_all_wait_the_requested_ticks);
	RUN_TEST(test_alarms_with_different_durations_registered_together_each_wait_their_own_ticks);
	RUN_TEST(test_a_thread_that_finds_every_slot_occupied_is_rejected_then_waits_after_one_is_freed);

	return UNITY_END();
}
