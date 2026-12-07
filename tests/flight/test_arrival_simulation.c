#include <stdbool.h>
#include <pthread.h>
#include <stdio.h>
#include <time.h>
#include <stdatomic.h>
#include <sched.h>

#include "unity.h"

#include "arrival_simulation.h"
#include "clock.h"
#include "event_log.h"

#define TEST_ARRIVAL_EVENTS "test_arrival_simulation_events.csv"
static char first_output[8192];
static char second_output[8192];
typedef struct {
	void* (*start_routine)(void*);
	void* argument;
	uint8_t yield_count;
	long delay_ns;
} test_thread_start_t;
static test_thread_start_t thread_starts[16];
static _Atomic uint32_t thread_create_count;

int __real_pthread_create(pthread_t* thread, const pthread_attr_t* attributes,
		void* (*start_routine)(void*), void* argument);

static void* delayed_thread_start(void* context) {
	test_thread_start_t* start = context;
	for (uint8_t i = 0u; i < start->yield_count; i++) (void)sched_yield();
	if (start->delay_ns > 0L) {
		const struct timespec delay = { .tv_sec = 0, .tv_nsec = start->delay_ns };
		(void)nanosleep(&delay, NULL);
	}
	return start->start_routine(start->argument);
}

int __wrap_pthread_create(pthread_t* thread, const pthread_attr_t* attributes,
		void* (*start_routine)(void*), void* argument) {
	const uint32_t index = atomic_fetch_add_explicit(&thread_create_count, 1u,
		memory_order_relaxed);
	if (index >= (uint32_t)(sizeof(thread_starts) / sizeof(thread_starts[0])))
		return __real_pthread_create(thread, attributes, start_routine, argument);
	thread_starts[index] = (test_thread_start_t){
		.start_routine = start_routine,
		.argument = argument,
		.yield_count = (uint8_t)(index % 4u),
		.delay_ns = (long)((index % 3u) * 1000000u),
	};
	return __real_pthread_create(thread, attributes, delayed_thread_start,
		&thread_starts[index]);
}

static bool read_event_file(char* output, size_t capacity) {
	FILE* stream = fopen(TEST_ARRIVAL_EVENTS, "r");
	if (stream == NULL) return false;
	const size_t length = fread(output, 1u, capacity - 1u, stream);
	const bool complete = (ferror(stream) == 0) && (feof(stream) != 0);
	(void)fclose(stream);
	if (!complete) return false;
	output[length] = '\0';
	return true;
}

void test_concurrent_domestic_and_international_flights_balance_and_gate_on_bags(void) {
	arrival_simulation_config_t config;
	arrival_simulation_config_default(&config);
	config.flights.seed = 42u;
	config.flights.flight_count = 4u;
	config.flights.min_passengers = 1u;
	config.flights.max_passengers = 1u;
	config.flights.international_percent = 50u;
	config.flights.horizon_ticks = 120u;
	config.flights.bags_delay_ticks = 120u;
	config.flights.touchdown_granularity_ticks = 120u;
	config.release_delay_ticks = 120u;
	config.release_window_ticks = 120u;
	config.passport.lane_count = 1u;
	config.passport.capacity = 1u;
	config.passport.mean_service_seconds = 1u;
	clock_init();
	TEST_ASSERT_EQUAL_INT(EVENT_LOG_STATUS_OK, event_log_init(TEST_ARRIVAL_EVENTS));
	TEST_ASSERT_EQUAL_INT(ARRIVAL_SIMULATION_OK, arrival_simulation_run(&config));
	TEST_ASSERT_EQUAL_INT(EVENT_LOG_STATUS_OK, event_log_deinit());

	bool has_passport[ARRIVAL_SIMULATION_MAX_FLIGHTS] = {false};
	bool has_exit[ARRIVAL_SIMULATION_MAX_FLIGHTS] = {false};
	bool bags_ready[ARRIVAL_SIMULATION_MAX_FLIGHTS] = {false};
	uint8_t created[ARRIVAL_SIMULATION_MAX_FLIGHTS] = {0u};
	uint8_t exited[ARRIVAL_SIMULATION_MAX_FLIGHTS] = {0u};
	FILE* stream = fopen(TEST_ARRIVAL_EVENTS, "r");
	TEST_ASSERT_NOT_NULL(stream);
	char line[160];
	while (fgets(line, sizeof(line), stream) != NULL) {
		unsigned flight_id = 0u;
		unsigned passenger_id = 0u;
		if (sscanf(line, "%*u,arrival_passenger_created,%u,%u", &passenger_id,
				&flight_id) == 2) {
			(void)passenger_id;
			created[flight_id]++;
		} else if (sscanf(line, "%*u,arrival_passport_entry,%u,%u", &passenger_id,
				&flight_id) == 2) {
			(void)passenger_id;
			has_passport[flight_id] = true;
		} else if (sscanf(line, "%*u,arrival_bags_ready,,%u", &flight_id) == 1) {
			bags_ready[flight_id] = true;
		} else if (sscanf(line, "%*u,arrival_passenger_exited,%u,%u", &passenger_id,
				&flight_id) == 2) {
			(void)passenger_id;
			has_exit[flight_id] = bags_ready[flight_id];
			exited[flight_id]++;
		}
	}
	(void)fclose(stream);
	for (uint8_t i = 0u; i < config.flights.flight_count; i++) {
		TEST_ASSERT_EQUAL_UINT8(1u, created[i]);
		TEST_ASSERT_EQUAL_UINT8(1u, exited[i]);
		TEST_ASSERT_TRUE(has_exit[i]);
	}
	TEST_ASSERT_FALSE(has_passport[0]);
	TEST_ASSERT_TRUE(has_passport[1]);
	TEST_ASSERT_TRUE(read_event_file(first_output, sizeof(first_output)));
	TEST_ASSERT_EQUAL_INT(EVENT_LOG_STATUS_OK, event_log_init(TEST_ARRIVAL_EVENTS));
	TEST_ASSERT_EQUAL_INT(ARRIVAL_SIMULATION_OK, arrival_simulation_run(&config));
	TEST_ASSERT_EQUAL_INT(EVENT_LOG_STATUS_OK, event_log_deinit());
	TEST_ASSERT_TRUE(read_event_file(second_output, sizeof(second_output)));
	TEST_ASSERT_EQUAL_STRING(first_output, second_output);
}

void test_on_block_events_drive_arrival_flight_ids_and_passenger_counts(void) {
	arrival_simulation_config_t config;
	arrival_simulation_config_default(&config);
	config.flights.flight_count = 1u;
	config.flights.min_passengers = 1u;
	config.flights.max_passengers = 1u;
	config.flights.international_percent = 100u;
	config.flights.horizon_ticks = 120u;
	config.flights.bags_delay_ticks = 10u;
	config.flights.touchdown_granularity_ticks = 120u;
	config.release_delay_ticks = 10u;
	config.release_window_ticks = 10u;
	config.passport.lane_count = 1u;
	config.passport.capacity = 4u;
	config.passport.mean_service_seconds = 1u;
	const on_block_event_t events[] = {
		{ .flight_id = 128u, .lane_group = 0u, .passenger_count = 2u, .tick = 1000u },
		{ .flight_id = 129u, .lane_group = 1u, .passenger_count = 3u, .tick = 1100u },
	};

	TEST_ASSERT_EQUAL_INT(EVENT_LOG_STATUS_OK, event_log_init(TEST_ARRIVAL_EVENTS));
	TEST_ASSERT_EQUAL_INT(ARRIVAL_SIMULATION_OK,
		arrival_simulation_run_on_blocks(&config, events, 2u));
	TEST_ASSERT_EQUAL_INT(EVENT_LOG_STATUS_OK, event_log_deinit());

	uint8_t created[2] = {0u, 0u};
	bool has_on_block_time[2] = {false, false};
	FILE* stream = fopen(TEST_ARRIVAL_EVENTS, "r");
	TEST_ASSERT_NOT_NULL(stream);
	char line[160];
	while (fgets(line, sizeof(line), stream) != NULL) {
		unsigned tick = 0u;
		unsigned passenger_id = 0u;
		unsigned flight_id = 0u;
		if (sscanf(line, "%u,arrival_passenger_created,%u,%u", &tick,
				&passenger_id, &flight_id) == 3) {
			(void)passenger_id;
			if ((flight_id == 128u) || (flight_id == 129u)) created[flight_id - 128u]++;
		} else if (sscanf(line, "%u,arrival_flight_created,,%u", &tick, &flight_id) == 2) {
			if ((flight_id == 128u) && (tick == 1000u)) has_on_block_time[0] = true;
			if ((flight_id == 129u) && (tick == 1100u)) has_on_block_time[1] = true;
		}
	}
	(void)fclose(stream);
	TEST_ASSERT_EQUAL_UINT8(2u, created[0]);
	TEST_ASSERT_EQUAL_UINT8(3u, created[1]);
	TEST_ASSERT_TRUE(has_on_block_time[0]);
	TEST_ASSERT_TRUE(has_on_block_time[1]);
}

void setUp(void) {}
void tearDown(void) {}

int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_concurrent_domestic_and_international_flights_balance_and_gate_on_bags);
	RUN_TEST(test_on_block_events_drive_arrival_flight_ids_and_passenger_counts);
	return UNITY_END();
}
