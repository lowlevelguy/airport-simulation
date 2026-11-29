#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif /* _POSIX_C_SOURCE */

#include <inttypes.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "unity.h"
#include "clock.h"
#include "log.h"


#define WORKER_COUNT			4u
#define MSGS_PER_WORKER			100u
#define TOTAL_WORKER_MSGS		(WORKER_COUNT * MSGS_PER_WORKER)
#define TICKER_ITERATIONS		10000u


/* Types ---------------------------------------------------------------------*/
typedef struct {
	uint32_t worker_idx;
} worker_arg_t;


/* Private variables ---------------------------------------------------------*/
static _Atomic tick_t sim_tick = 0u;

static pthread_mutex_t failures_mtx = PTHREAD_MUTEX_INITIALIZER;
static uint32_t failures = 0u;

static uint64_t expected_global_seq;
static struct timespec prev_realtime;
static tick_t prev_sim_ticks;
static uint32_t expected_worker_seq[WORKER_COUNT];
static uint32_t observed_count;

static pthread_mutex_t causal_mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t causal_cv = PTHREAD_COND_INITIALIZER;
static bool causal_step_done;
static uint64_t causal_before_seq;
static uint64_t causal_after_seq;


/* External functions --------------------------------------------------------*/
/**
 * @brief Atomic tick stub: no clock thread runs in this binary.
 */
tick_t clock_get_tick_count(void) {
	return atomic_load_explicit(&sim_tick, memory_order_relaxed);
}


/* Helper functions ----------------------------------------------------------*/
/**
 * @brief Records a failure from a sink without calling Unity off the main thread.
 */
static void record_failure(void) {
	(void)pthread_mutex_lock(&failures_mtx);
	failures++;
	(void)pthread_mutex_unlock(&failures_mtx);
}

/**
 * @brief Checks total order, clock monotonicity, and per-worker FIFO order.
 */
static void ordered_sink(const log_record_t* record, const char* formatted,
	void* user_data) {
	uint32_t worker;
	uint32_t msg_seq;

	(void)formatted;
	(void)user_data;

	if (record->seq != expected_global_seq) {
		record_failure();
	}
	expected_global_seq++;

	if ((record->realtime.tv_sec < prev_realtime.tv_sec)
		|| ((record->realtime.tv_sec == prev_realtime.tv_sec)
			&& (record->realtime.tv_nsec < prev_realtime.tv_nsec))
		|| (record->sim_ticks < prev_sim_ticks)) {
		record_failure();
	}
	prev_realtime = record->realtime;
	prev_sim_ticks = record->sim_ticks;

	if (sscanf(record->message, "w%" SCNu32 "-%" SCNu32, &worker, &msg_seq) != 2) {
		record_failure();
		return;
	}

	if ((worker >= WORKER_COUNT) || (msg_seq != expected_worker_seq[worker])) {
		record_failure();
		return;
	}

	expected_worker_seq[worker]++;
	observed_count++;
}

/**
 * @brief Captures the sequence numbers of the two causal marker messages.
 */
static void causal_sink(const log_record_t* record, const char* formatted,
	void* user_data) {
	(void)formatted;
	(void)user_data;

	if (strcmp(record->message, "marker") == 0) {
		causal_before_seq = record->seq;
	} else if (strcmp(record->message, "after") == 0) {
		causal_after_seq = record->seq;
	}
}

/**
 * @brief Advances the simulation tick while workers log.
 */
static void* ticker_thread(void* arg) {
	(void)arg;

	/* A fixed count needs no stop flag, which Helgrind would report as a race. */
	for (uint32_t i = 0u; i < TICKER_ITERATIONS; i++) {
		(void)atomic_fetch_add_explicit(&sim_tick, 1u, memory_order_relaxed);
		sched_yield();
	}

	return NULL;
}

/**
 * @brief Emits one ordered batch of messages.
 */
static void* worker_thread(void* arg) {
	worker_arg_t* worker = (worker_arg_t*)arg;

	for (uint32_t i = 0u; i < MSGS_PER_WORKER; i++) {
		LOG_INFO("w%" PRIu32 "-%" PRIu32, worker->worker_idx, i);
		sched_yield();
	}

	return NULL;
}

/**
 * @brief Logs a marker, then releases the consumer.
 */
static void* producer_thread(void* arg) {
	(void)arg;

	LOG_ERROR("marker");
	(void)pthread_mutex_lock(&causal_mtx);
	causal_step_done = true;
	(void)pthread_cond_broadcast(&causal_cv);
	(void)pthread_mutex_unlock(&causal_mtx);

	return NULL;
}

/**
 * @brief Waits for the producer marker, then logs its own marker.
 */
static void* consumer_thread(void* arg) {
	(void)arg;

	(void)pthread_mutex_lock(&causal_mtx);
	while (causal_step_done == false) {
		(void)pthread_cond_wait(&causal_cv, &causal_mtx);
	}
	(void)pthread_mutex_unlock(&causal_mtx);

	LOG_ERROR("after");

	return NULL;
}

/**
 * @brief Toggles the level while other threads log.
 */
static void* toggler_thread(void* arg) {
	(void)arg;

	for (uint32_t i = 0u; i < 100u; i++) {
		(void)log_set_level((i % 2u) == 0u ? LOG_LEVEL_ERROR : LOG_LEVEL_DEBUG);
		sched_yield();
	}

	return NULL;
}

/**
 * @brief Starts a sink-only logger with @p sink.
 */
static void init_logger(log_sink_fn sink) {
	log_config_t cfg = {0};

	log_config_default(&cfg);
	cfg.level = LOG_LEVEL_DEBUG;
	cfg.stream = NULL;
	cfg.sink_cb = sink;

	TEST_ASSERT_EQUAL_INT(LOG_STATUS_OK, log_init(&cfg));
}


/* Unit tests ----------------------------------------------------------------*/
/**
 * @brief Concurrent loggers keep contiguous sequence numbers and per-thread order.
 */
static void test_concurrent_logging_preserves_total_and_per_thread_order(void) {
	pthread_t workers[WORKER_COUNT];
	pthread_t ticker;
	worker_arg_t args[WORKER_COUNT];

	init_logger(ordered_sink);

	TEST_ASSERT_EQUAL_INT(0, pthread_create(&ticker, NULL, ticker_thread, NULL));
	for (uint32_t i = 0u; i < WORKER_COUNT; i++) {
		args[i].worker_idx = i;
		TEST_ASSERT_EQUAL_INT(0,
			pthread_create(&workers[i], NULL, worker_thread, &args[i]));
	}

	for (uint32_t i = 0u; i < WORKER_COUNT; i++) {
		TEST_ASSERT_EQUAL_INT(0, pthread_join(workers[i], NULL));
	}
	TEST_ASSERT_EQUAL_INT(0, pthread_join(ticker, NULL));

	TEST_ASSERT_EQUAL_UINT32(0u, failures);
	TEST_ASSERT_EQUAL_UINT32(TOTAL_WORKER_MSGS, observed_count);
	TEST_ASSERT_EQUAL_UINT64(TOTAL_WORKER_MSGS, expected_global_seq);
	for (uint32_t i = 0u; i < WORKER_COUNT; i++) {
		TEST_ASSERT_EQUAL_UINT32(MSGS_PER_WORKER, expected_worker_seq[i]);
	}
}

/**
 * @brief Happens-before ordering survives concurrent level changes.
 */
static void test_causal_ordering_survives_concurrent_level_changes(void) {
	pthread_t producer;
	pthread_t consumer;
	pthread_t toggler;

	init_logger(causal_sink);

	TEST_ASSERT_EQUAL_INT(0, pthread_create(&toggler, NULL, toggler_thread, NULL));
	TEST_ASSERT_EQUAL_INT(0, pthread_create(&consumer, NULL, consumer_thread, NULL));
	TEST_ASSERT_EQUAL_INT(0, pthread_create(&producer, NULL, producer_thread, NULL));

	TEST_ASSERT_EQUAL_INT(0, pthread_join(producer, NULL));
	TEST_ASSERT_EQUAL_INT(0, pthread_join(consumer, NULL));
	TEST_ASSERT_EQUAL_INT(0, pthread_join(toggler, NULL));

	TEST_ASSERT_TRUE(causal_before_seq < causal_after_seq);
}


/* Unity harness -------------------------------------------------------------*/
void setUp(void) {
	atomic_store_explicit(&sim_tick, 0u, memory_order_relaxed);

	(void)pthread_mutex_lock(&failures_mtx);
	failures = 0u;
	(void)pthread_mutex_unlock(&failures_mtx);

	expected_global_seq = 0u;
	memset(&prev_realtime, 0, sizeof(prev_realtime));
	prev_sim_ticks = 0u;
	memset(expected_worker_seq, 0, sizeof(expected_worker_seq));
	observed_count = 0u;

	causal_step_done = false;
	causal_before_seq = UINT64_MAX;
	causal_after_seq = UINT64_MAX;
}

void tearDown(void) {
	(void)log_deinit();
}

int main(void) {
	UNITY_BEGIN();

	RUN_TEST(test_concurrent_logging_preserves_total_and_per_thread_order);
	RUN_TEST(test_causal_ordering_survives_concurrent_level_changes);

	return UNITY_END();
}
