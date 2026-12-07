#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "unity.h"

#include "arrival_simulation.h"
#include "clock.h"
#include "event_log.h"

static _Atomic unsigned create_calls;
static _Atomic unsigned alarm_calls;
static _Atomic unsigned fail_alarm_call;
static _Atomic bool fail_runtime_create;
static _Atomic bool fail_clock_alarm;

int __real_pthread_create(pthread_t* thread, const pthread_attr_t* attributes,
		void* (*start_routine)(void*), void* argument);
clock_status_e __real_clock_set_alarm_until(tick_t deadline);

int __wrap_pthread_create(pthread_t* thread, const pthread_attr_t* attributes,
		void* (*start_routine)(void*), void* argument) {
	const unsigned call = atomic_fetch_add_explicit(&create_calls, 1u, memory_order_relaxed) + 1u;
	if (atomic_load_explicit(&fail_runtime_create, memory_order_relaxed) && (call == 2u))
		return EAGAIN;
	return __real_pthread_create(thread, attributes, start_routine, argument);
}

clock_status_e __wrap_clock_set_alarm_until(tick_t deadline) {
	const unsigned call = atomic_fetch_add_explicit(&alarm_calls, 1u, memory_order_relaxed) + 1u;
	if (atomic_load_explicit(&fail_clock_alarm, memory_order_relaxed)
			&& (call >= atomic_load_explicit(&fail_alarm_call, memory_order_relaxed)))
		return CLOCK_STATUS_ALARMS_FULL;
	return __real_clock_set_alarm_until(deadline);
}

static void failure_config(arrival_simulation_config_t* config) {
	arrival_simulation_config_default(config);
	config->flights.flight_count = 1u;
	config->flights.min_passengers = 2u;
	config->flights.max_passengers = 2u;
	config->flights.international_percent = 0u;
	config->flights.horizon_ticks = 120u;
	config->flights.touchdown_granularity_ticks = 120u;
	config->flights.bags_delay_ticks = 120u;
	config->release_delay_ticks = 10u;
	config->release_window_ticks = 1u;
	config->passport.lane_count = 1u;
	config->passport.capacity = 1u;
}

static void assert_conserved_failure_log(const char* path) {
	FILE* stream = fopen(path, "r");
	TEST_ASSERT_NOT_NULL(stream);
	char line[160];
	unsigned created = 0u, unfinished = 0u, finished = 0u;
	while (fgets(line, sizeof(line), stream) != NULL) {
		if (strstr(line, ",arrival_passenger_created,") != NULL) created++;
		if (strstr(line, ",arrival_passenger_unfinished,") != NULL) unfinished++;
		if (strstr(line, ",arrival_flight_finished,") != NULL) finished++;
	}
	(void)fclose(stream);
	TEST_ASSERT_EQUAL_UINT(2u, created);
	TEST_ASSERT_EQUAL_UINT(2u, unfinished);
	TEST_ASSERT_EQUAL_UINT(1u, finished);
}

void test_runtime_thread_failure_accounts_passengers_and_joins_lanes(void) {
	const char* path = "test_arrival_worker_failure.csv";
	arrival_simulation_config_t config;
	failure_config(&config);
	TEST_ASSERT_EQUAL_INT(EVENT_LOG_STATUS_OK, event_log_init(path));
	atomic_store(&create_calls, 0u); atomic_store(&alarm_calls, 0u);
	atomic_store(&fail_runtime_create, true); atomic_store(&fail_clock_alarm, false);
	TEST_ASSERT_EQUAL_INT(ARRIVAL_SIMULATION_THREAD_ERROR, arrival_simulation_run(&config));
	atomic_store(&fail_runtime_create, false);
	TEST_ASSERT_EQUAL_INT(EVENT_LOG_STATUS_OK, event_log_deinit());
	assert_conserved_failure_log(path);
}

void test_configuration_whose_passport_drain_overflows_ticks_is_rejected(void) {
	arrival_simulation_config_t config;
	failure_config(&config);
	config.flights.international_percent = 100u;
	config.passport.mean_service_seconds = UINT32_MAX;
	TEST_ASSERT_EQUAL_INT(ARRIVAL_SIMULATION_INVALID, arrival_simulation_run(&config));
}

void test_clock_alarm_failure_accounts_passengers_and_joins_workers(void) {
	const char* path = "test_arrival_clock_failure.csv";
	arrival_simulation_config_t config;
	failure_config(&config);
	config.flights.international_percent = 100u;
	config.flights.earliest_touchdown = 100u;
	TEST_ASSERT_EQUAL_INT(EVENT_LOG_STATUS_OK, event_log_init(path));
	atomic_store(&create_calls, 0u); atomic_store(&alarm_calls, 0u);
	atomic_store(&fail_alarm_call, 2u);
	atomic_store(&fail_runtime_create, false); atomic_store(&fail_clock_alarm, true);
	TEST_ASSERT_EQUAL_INT(ARRIVAL_SIMULATION_THREAD_ERROR, arrival_simulation_run(&config));
	atomic_store(&fail_clock_alarm, false);
	TEST_ASSERT_EQUAL_INT(EVENT_LOG_STATUS_OK, event_log_deinit());
	assert_conserved_failure_log(path);
}

void setUp(void) {}
void tearDown(void) {}

int main(void) {
	clock_init();
	UNITY_BEGIN();
	RUN_TEST(test_configuration_whose_passport_drain_overflows_ticks_is_rejected);
	RUN_TEST(test_runtime_thread_failure_accounts_passengers_and_joins_lanes);
	RUN_TEST(test_clock_alarm_failure_accounts_passengers_and_joins_workers);
	return UNITY_END();
}
