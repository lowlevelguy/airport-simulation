#include <errno.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "unity.h"
#include "clock.h"
#include "flight.h"
#include "flight_generator.h"
#include "flight_runtime.h"
#include "simulation.h"
#include "stages/stages.h"
#include "telemetry.h"


/* Macros ----------------------------------------------------------------------------------------*/
#define TEST_EVENT_LOG				"test_simulation_events.csv"
#define TEST_SOCKET_PATH			"/tmp/airport-simulation-test.sock"
#define TEST_FLIGHT_COUNT			(8u)


/* Private variables -----------------------------------------------------------------------------*/
/* Exported by simulation.c under BUILD_TESTING only. */
extern flight_runtime_t simulation_runtimes[SIMULATION_MAX_FLIGHTS];
extern bool simulation_ran;

// The fake clock is shared by every worker of the run, so it is guarded by a mutex.
static pthread_mutex_t fake_clock_mutex = PTHREAD_MUTEX_INITIALIZER;
static tick_t fake_tick;
static uint8_t pthread_create_calls;
static bool fail_pthread_create_on;
static bool fail_driver_alarm;
static pthread_t main_thread;
static flight_generator_config_t config;


/* External functions ---------------------------------------------------------------------------*/
clock_status_e clock_set_alarm(tick_t duration) {
	(void)pthread_mutex_lock(&fake_clock_mutex);
	fake_tick = (tick_t)(fake_tick + duration);
	(void)pthread_mutex_unlock(&fake_clock_mutex);
	return CLOCK_STATUS_OK;
}

clock_status_e clock_set_alarm_until(tick_t deadline) {
	// Only the driver waits for the clock from the main thread, so this fails the driver alone.
	if ((fail_driver_alarm == true) && (pthread_equal(pthread_self(), main_thread) != 0)) {
		return CLOCK_STATUS_ALARMS_FULL;
	}

	(void)pthread_mutex_lock(&fake_clock_mutex);
	if (deadline > fake_tick) {
		fake_tick = deadline;
	}
	(void)pthread_mutex_unlock(&fake_clock_mutex);
	return CLOCK_STATUS_OK;
}

tick_t clock_get_tick_count(void) {
	(void)pthread_mutex_lock(&fake_clock_mutex);
	const tick_t now = fake_tick;
	(void)pthread_mutex_unlock(&fake_clock_mutex);
	return now;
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
	(void)pthread_mutex_lock(&fake_clock_mutex);
	const uint8_t call = (uint8_t)(pthread_create_calls + 1u);
	pthread_create_calls = call;
	(void)pthread_mutex_unlock(&fake_clock_mutex);

	if ((fail_pthread_create_on != 0u) && (call == fail_pthread_create_on)) {
		return EAGAIN;
	}
	return __real_pthread_create(thread, attributes, start_routine, params);
}


/* Private functions -----------------------------------------------------------------------------*/
/**
 * @brief Counts the rows of @p path whose event type is @p event_type.
 *
 * @param path: event log path
 * @param event_type: event type to count
 *
 * @return the number of matching rows, or -1 if the log could not be read
 */
static int count_log_events(const char* path, const char* event_type) {
	FILE* file = fopen(path, "r");
	if (file == NULL) {
		return -1;
	}

	char line[256];
	int count = 0;

	while (fgets(line, (int)sizeof(line), file) != NULL) {
		if (strstr(line, event_type) != NULL) {
			count++;
		}
	}

	(void)fclose(file);
	return count;
}


/* Unit tests -----------------------------------------------------------------------------------*/
/**
 * @brief A null config or an impossible flight count is rejected.
 */
void test_run_rejects_invalid_config(void) {
	TEST_ASSERT_EQUAL_INT(SIMULATION_STATUS_INVALID, simulation_run(NULL));

	config.flight_count = 0u;
	TEST_ASSERT_EQUAL_INT(SIMULATION_STATUS_INVALID, simulation_run(&config));

	config.flight_count = (uint8_t)(SIMULATION_MAX_FLIGHTS + 1u);
	TEST_ASSERT_EQUAL_INT(SIMULATION_STATUS_INVALID, simulation_run(&config));

	config.min_registrations = 60u;
	config.max_registrations = 30u;
	TEST_ASSERT_EQUAL_INT(SIMULATION_STATUS_INVALID, simulation_run(&config));
}

/**
 * @brief A schedule that cannot fit the horizon is a schedule error, not an invalid config.
 */
void test_run_rejects_an_impossible_schedule(void) {
	// Four flights saturate a horizon shorter than their active window; the fifth cannot fit.
	config.flight_count = 5u;
	config.horizon_ticks = 100u;
	TEST_ASSERT_EQUAL_INT(SIMULATION_STATUS_SCHEDULE_ERROR, simulation_run(&config));
}

/**
 * @brief The whole schedule runs, every lane group is reused, and every flight is reported.
 */
void test_run_runs_the_schedule_and_reports_every_flight(void) {
	telemetry_config_t telemetry = {
		.socket_path = TEST_SOCKET_PATH,
		.event_log_path = TEST_EVENT_LOG,
		.snapshot_period_ms = 1000u,
		.heartbeat_period_ms = 100u,
	};

	config.flight_count = TEST_FLIGHT_COUNT;

	(void)remove(TEST_EVENT_LOG);
	TEST_ASSERT_EQUAL_INT(TELEMETRY_STATUS_OK, telemetry_init(&telemetry));

	stages_init();
	if (TEST_PROTECT()) {
		TEST_ASSERT_EQUAL_INT(SIMULATION_STATUS_OK, simulation_run(&config));
		// The stage servers may still hold pointers into the run's storage: no second run.
		TEST_ASSERT_EQUAL_INT(SIMULATION_STATUS_INVALID, simulation_run(&config));
	}
	stages_deinit();
	TEST_ASSERT_EQUAL_INT(TELEMETRY_STATUS_OK, telemetry_deinit());

	for (uint8_t i = 0u; i < config.flight_count; i++) {
		TEST_ASSERT_TRUE(simulation_runtimes[i].finished);
		TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK, simulation_runtimes[i].result);
	}

	TEST_ASSERT_EQUAL_INT((int)TEST_FLIGHT_COUNT,
		count_log_events(TEST_EVENT_LOG, "flight_created"));
	TEST_ASSERT_EQUAL_INT((int)TEST_FLIGHT_COUNT,
		count_log_events(TEST_EVENT_LOG, "flight_finished"));
	TEST_ASSERT_EQUAL_INT(0, remove(TEST_EVENT_LOG));
}

/**
 * @brief A flight whose worker cannot be created is reported as a thread error.
 */
void test_run_reports_a_thread_error(void) {
	config.flight_count = 2u;

	stages_init();
	(void)pthread_mutex_lock(&fake_clock_mutex);
	pthread_create_calls = 0u;
	(void)pthread_mutex_unlock(&fake_clock_mutex);
	fail_pthread_create_on = 1u;	// the first worker after the stages are up: the flight timeline
	if (TEST_PROTECT()) {
		TEST_ASSERT_EQUAL_INT(SIMULATION_STATUS_THREAD_ERROR, simulation_run(&config));
	}
	fail_pthread_create_on = 0u;
	stages_deinit();
}

/**
 * @brief A clock that refuses the driver's alarm is reported as a clock error.
 */
void test_run_reports_a_clock_error(void) {
	config.flight_count = 4u;

	fail_driver_alarm = true;
	stages_init();
	if (TEST_PROTECT()) {
		TEST_ASSERT_EQUAL_INT(SIMULATION_STATUS_CLOCK_ERROR, simulation_run(&config));
	}
	stages_deinit();
	fail_driver_alarm = false;
}


/* Unity harness ---------------------------------------------------------------------------------*/
void setUp(void) {
	(void)pthread_mutex_lock(&fake_clock_mutex);
	fake_tick = 0u;
	pthread_create_calls = 0u;
	(void)pthread_mutex_unlock(&fake_clock_mutex);
	fail_pthread_create_on = 0u;
	fail_driver_alarm = false;
	main_thread = pthread_self();
	// Each test gets its own run; production only ever runs the simulation once.
	simulation_ran = false;
	memset(simulation_runtimes, 0, sizeof(simulation_runtimes));
	flight_generator_config_default(&config);
}

void tearDown(void) {
}

int main(void) {
	UNITY_BEGIN();

	RUN_TEST(test_run_rejects_invalid_config);
	RUN_TEST(test_run_rejects_an_impossible_schedule);
	RUN_TEST(test_run_runs_the_schedule_and_reports_every_flight);
	RUN_TEST(test_run_reports_a_thread_error);
	RUN_TEST(test_run_reports_a_clock_error);

	return UNITY_END();
}
