#include <errno.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "unity.h"
#include "aircraft.h"
#include "clock.h"
#include "flight.h"
#include "flight_generator.h"
#include "flight_runtime.h"
#include "passenger_generator.h"
#include "simulation.h"
#include "stages/check_in.h"
#include "stages/stage.h"
#include "stages/stages.h"
#include "telemetry.h"


/* Macros ----------------------------------------------------------------------------------------*/
#define TEST_EVENT_LOG				"test_simulation_events.csv"
#define TEST_SOCKET_PATH			"/tmp/airport-simulation-test.sock"
#define TEST_FLIGHT_COUNT			(8u)


/* Private variables -----------------------------------------------------------------------------*/
/* Exported by simulation.c under BUILD_TESTING only. */
extern flight_t simulation_flights[SIMULATION_MAX_FLIGHTS];
extern flight_runtime_t simulation_runtimes[SIMULATION_MAX_FLIGHTS];
extern flight_t simulation_arrivals[SIMULATION_MAX_FLIGHTS];
extern uint8_t simulation_arrival_count;
extern void* simulation_arrival_feeder(void* params);
extern void* simulation_departure_feeder(void* params);
extern bool simulation_ran;

// The fake clock is shared by every worker of the run, so it is guarded by a mutex.
static pthread_mutex_t fake_clock_mutex = PTHREAD_MUTEX_INITIALIZER;
static tick_t fake_tick;
static uint8_t pthread_create_calls;
static uint8_t fail_pthread_create_on;
static bool fail_driver_alarm;
static bool fail_generator_alarm;
static bool fail_feeder_alarm;
static bool fail_feeder_create;
static bool track_feeder_alarm;
static pthread_t feeder_thread;
static bool fail_generator_init;
static bool track_worker_alarm;
static bool record_activations;
static pthread_t generator_thread;
// Distinct worker entry points seen in the run, in creation order, to recognise the generator.
static void* (*worker_routines[2])(void*);
static uint8_t worker_routine_count;
static pthread_t main_thread;
static tick_t driver_deadlines[SIMULATION_MAX_FLIGHTS];
static uint8_t driver_deadline_count;
static flight_generator_config_t config;


/* External functions ---------------------------------------------------------------------------*/
void clock_set_tick_limit_enabled(bool enabled) {
	(void)enabled;	// the fake tick never arms the real tick-limit shutdown
}

clock_status_e clock_set_alarm(tick_t duration) {
	(void)pthread_mutex_lock(&fake_clock_mutex);
	if ((fail_generator_alarm == true)
			&& (pthread_equal(pthread_self(), generator_thread) != 0)) {
		fail_generator_alarm = false;
		(void)pthread_mutex_unlock(&fake_clock_mutex);
		return CLOCK_STATUS_ALARMS_FULL;
	}
	// Duration alarms do not advance the fake tick: every waiter also waits by absolute
	// deadline (alarm_until jumps the tick there), and adding durations on top inflated the
	// tick past the 16-bit range mid-run, wrapping it and tripping tick guards in workers
	// (the arriving-passenger consumer first). Service still completes instantly.
	(void)duration;
	(void)pthread_mutex_unlock(&fake_clock_mutex);
	return CLOCK_STATUS_OK;
}

clock_status_e clock_set_alarm_until(tick_t deadline) {
	(void)pthread_mutex_lock(&fake_clock_mutex);
	if ((fail_feeder_alarm == true) && (pthread_equal(pthread_self(), feeder_thread) != 0)) {
		fail_feeder_alarm = false;
		(void)pthread_mutex_unlock(&fake_clock_mutex);
		return CLOCK_STATUS_ALARMS_FULL;
	}
	// Only the driver waits for the clock from the main thread, so this fails the driver alone.
	if ((fail_driver_alarm == true) && (pthread_equal(pthread_self(), main_thread) != 0)) {
		(void)pthread_mutex_unlock(&fake_clock_mutex);
		return CLOCK_STATUS_ALARMS_FULL;
	}
	if (deadline > fake_tick) {
		fake_tick = deadline;
	}
	(void)pthread_mutex_unlock(&fake_clock_mutex);
	return CLOCK_STATUS_OK;
}

tick_t clock_get_tick_count(void) {
	(void)pthread_mutex_lock(&fake_clock_mutex);
	// A frozen view below every arrival forces the generator (or the tracked feeder) to ask
	// the clock for an alarm. The main thread gets the same frozen view while its alarm
	// failure is armed, so the driver's wait always reaches alarm_until even if a feeder has
	// already jumped the tick past the activation it is waiting for.
	const tick_t now = (((fail_generator_alarm == true)
			&& (pthread_equal(pthread_self(), generator_thread) != 0))
		|| ((fail_feeder_alarm == true)
			&& (pthread_equal(pthread_self(), feeder_thread) != 0))
		|| ((fail_driver_alarm == true)
			&& (pthread_equal(pthread_self(), main_thread) != 0))) ? 0u : fake_tick;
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
	if ((start_routine == simulation_arrival_feeder)
			|| (start_routine == simulation_departure_feeder)) {
		// Feeders are not flight workers: passing them through uncounted keeps the per-flight
		// create pattern (timeline, generator, gate feeder) and the failure indices below
		// intact. The mutex stays held across the tracked feeder's creation, as with the
		// generator capture below, so it cannot observe an unfrozen tick.
		if ((fail_feeder_create == true) && (start_routine == simulation_arrival_feeder)) {
			return EAGAIN;
		}
		if (track_feeder_alarm == true) {
			(void)pthread_mutex_lock(&fake_clock_mutex);
			const int status = __real_pthread_create(thread, attributes, start_routine,
				params);
			if ((status == 0) && (start_routine == simulation_arrival_feeder)) {
				feeder_thread = *thread;
				fail_feeder_alarm = true;
			}
			(void)pthread_mutex_unlock(&fake_clock_mutex);
			return status;
		}
		return __real_pthread_create(thread, attributes, start_routine, params);
	}
	(void)pthread_mutex_lock(&fake_clock_mutex);
	const uint8_t call = (uint8_t)(pthread_create_calls + 1u);
	pthread_create_calls = call;
	if ((record_activations == true) && ((call % 3u) == 1u)
			&& (driver_deadline_count < SIMULATION_MAX_FLIGHTS)) {
		// Each flight creates a timeline, a passenger generator and a gate feeder, in that order.
		driver_deadlines[driver_deadline_count] = fake_tick;
		driver_deadline_count++;
	}
	// The generator is the second distinct worker routine created in a run: a gate feeder is
	// always created after one. The clock mutex stays held until its thread is recorded, so the
	// new thread cannot observe an unfrozen tick.
	bool capture_generator = false;
	if (track_worker_alarm == true) {
		uint8_t index = 0u;
		while ((index < worker_routine_count) && (worker_routines[index] != start_routine)) {
			index++;
		}
		if ((index == worker_routine_count) && (worker_routine_count < 2u)) {
			worker_routines[worker_routine_count] = start_routine;
			worker_routine_count++;
		}
		capture_generator = (index == 1u);
	}
	if (capture_generator == false) {
		(void)pthread_mutex_unlock(&fake_clock_mutex);
	}

	if ((fail_pthread_create_on != 0u) && (call == fail_pthread_create_on)) {
		if (capture_generator == true) {
			(void)pthread_mutex_unlock(&fake_clock_mutex);
		}
		return EAGAIN;
	}
	const int status = __real_pthread_create(thread, attributes, start_routine, params);
	if (capture_generator == true) {
		if (status == 0) {
			generator_thread = *thread;
			fail_generator_alarm = true;
		}
		(void)pthread_mutex_unlock(&fake_clock_mutex);
	}
	return status;
}

/**
 * @brief Real passenger generator initialiser used by the controlled failure wrapper.
 */
passenger_generator_status_e __real_passenger_generator_init(passenger_generator_t* generator,
		flight_t* flight, passenger_t* passengers, stage_t* check_in_target);

/**
 * @brief Allows the runtime's initialisation failure to be injected.
 */
passenger_generator_status_e __wrap_passenger_generator_init(passenger_generator_t* generator,
		flight_t* flight, passenger_t* passengers, stage_t* check_in_target) {
	if (fail_generator_init == true) {
		return PASSENGER_GENERATOR_STATUS_INVALID;
	}
	return __real_passenger_generator_init(generator, flight, passengers, check_in_target);
}


/* Private functions -----------------------------------------------------------------------------*/
/**
 * @brief Sets the injected failure flags while holding the fake clock mutex.
 *
 * @param driver: whether the driver's alarm must fail
 * @param init: whether the passenger generator's initialisation must fail
 * @param trace: whether flight worker start ticks are recorded
 */
static void set_injections(bool driver, bool init, bool trace) {
	(void)pthread_mutex_lock(&fake_clock_mutex);
	fail_driver_alarm = driver;
	fail_generator_init = init;
	record_activations = trace;
	(void)pthread_mutex_unlock(&fake_clock_mutex);
}

/**
 * @brief Sets the worker-creation call that must fail, zero for none.
 *
 * @param call: one-based worker-creation call to fail
 */
static void set_create_failure(uint8_t call) {
	(void)pthread_mutex_lock(&fake_clock_mutex);
	fail_pthread_create_on = call;
	(void)pthread_mutex_unlock(&fake_clock_mutex);
}

/**
 * @brief Resets the worker-creation count after the stage servers are up.
 */
static void reset_pthread_create_calls(void) {
	(void)pthread_mutex_lock(&fake_clock_mutex);
	pthread_create_calls = 0u;
	worker_routine_count = 0u;
	(void)pthread_mutex_unlock(&fake_clock_mutex);
}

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

/**
 * @brief Empties the on-block queue left over from an earlier run in this binary.
 */
static void drain_on_block_queue(void) {
	on_block_event_t event = {0};

	while (aircraft_on_block_next(&event) == true) {
	}
}

/**
 * @brief Finds the first row of @p path containing @p needle.
 *
 * @param path: event log path
 * @param needle: substring to look for
 *
 * @return the one-based row number, or -1 if there is no match or the log cannot be read
 */
static int find_log_line(const char* path, const char* needle) {
	FILE* file = fopen(path, "r");
	if (file == NULL) {
		return -1;
	}

	char line[256];
	int line_number = 0;

	while (fgets(line, (int)sizeof(line), file) != NULL) {
		line_number++;
		if (strstr(line, needle) != NULL) {
			(void)fclose(file);
			return line_number;
		}
	}

	(void)fclose(file);
	return -1;
}

/**
 * @brief Finds a flight-level event row, which has no passenger identifier.
 *
 * @param path: event log path
 * @param event_type: event type to find
 * @param flight_id: flight identifier to find
 *
 * @return the one-based row number, or -1 if there is no match
 */
static int find_flight_event_line(const char* path, const char* event_type, uint8_t flight_id) {
	char needle[64];

	(void)snprintf(needle, sizeof(needle), ",%s,,%u,", event_type, (unsigned)flight_id);
	return find_log_line(path, needle);
}

/**
 * @brief Finds a passenger-level event row.
 *
 * @param path: event log path
 * @param event_type: event type to find
 * @param passenger_id: passenger identifier to find
 *
 * @return the one-based row number, or -1 if there is no match
 */
static int find_passenger_event_line(const char* path, const char* event_type,
		uint16_t passenger_id) {
	char needle[64];

	(void)snprintf(needle, sizeof(needle), ",%s,%u,", event_type, (unsigned)passenger_id);
	return find_log_line(path, needle);
}

/**
 * @brief Finds a passenger with a terminal event, and that event's type.
 *
 * @param path: event log path
 * @param passenger_id: destination for the passenger identifier
 * @param event_type: destination for the terminal event's type
 *
 * @return @c true if such a passenger was found, @c false otherwise
 */
static bool find_terminal_passenger(const char* path, uint16_t* passenger_id,
		const char** event_type) {
	FILE* file = fopen(path, "r");
	if (file == NULL) {
		return false;
	}

	char line[256];

	while (fgets(line, (int)sizeof(line), file) != NULL) {
		unsigned tick = 0u;
		unsigned id = 0u;
		unsigned flight = 0u;
		char type[32];

		if (sscanf(line, "%u,%31[^,],%u,%u,", &tick, type, &id, &flight) != 4) {
			continue;
		}
		if (strcmp(type, "boarded") == 0) {
			*event_type = "boarded";
		} else if (strcmp(type, "missed_at_gate") == 0) {
			*event_type = "missed_at_gate";
		} else if (strcmp(type, "missed_at_check_in") == 0) {
			*event_type = "missed_at_check_in";
		} else {
			continue;
		}
		*passenger_id = (uint16_t)id;
		(void)fclose(file);
		return true;
	}

	(void)fclose(file);
	return false;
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
	aircraft_init();
	aircraft_stages_init();
	drain_on_block_queue();
	reset_pthread_create_calls();
	set_injections(false, false, true);
	TEST_ASSERT_EQUAL_INT(SIMULATION_STATUS_OK, simulation_run(&config));
	// The stage servers may still hold pointers into the run's storage: no second run.
	TEST_ASSERT_EQUAL_INT(SIMULATION_STATUS_INVALID, simulation_run(&config));
	set_injections(false, false, false);
	aircraft_stages_deinit();
	stages_deinit();
	TEST_ASSERT_EQUAL_INT(TELEMETRY_STATUS_OK, telemetry_deinit());

	for (uint8_t i = 0u; i < config.flight_count; i++) {
		TEST_ASSERT_TRUE(simulation_runtimes[i].finished);
		TEST_ASSERT_EQUAL_INT(FLIGHT_RUNTIME_STATUS_OK, simulation_runtimes[i].result);
	}

	// Exact needles: "flight_created" alone would also match arrival_flight_created rows.
	TEST_ASSERT_EQUAL_INT((int)TEST_FLIGHT_COUNT,
		count_log_events(TEST_EVENT_LOG, ",flight_created,"));
	TEST_ASSERT_EQUAL_INT((int)TEST_FLIGHT_COUNT,
		count_log_events(TEST_EVENT_LOG, ",flight_finished,"));

	// Aircraft paths: every departure taxis out and then takes off; every arrival lands,
	// taxis in and publishes on-block in that order. (The taxi-out-at-T timing itself is
	// checked on the real clock in test_realtime_gui's run and the step-6 app run: the fake
	// tick wraps during a full run, so it cannot carry tick comparisons here.)
	TEST_ASSERT_EQUAL_INT((int)simulation_arrival_count,
		count_log_events(TEST_EVENT_LOG, "landing"));
	TEST_ASSERT_EQUAL_INT((int)simulation_arrival_count,
		count_log_events(TEST_EVENT_LOG, "taxi_in"));
	TEST_ASSERT_EQUAL_INT((int)simulation_arrival_count,
		count_log_events(TEST_EVENT_LOG, "on_block"));
	TEST_ASSERT_EQUAL_INT((int)config.flight_count,
		count_log_events(TEST_EVENT_LOG, "taxi_out"));
	TEST_ASSERT_EQUAL_INT((int)config.flight_count,
		count_log_events(TEST_EVENT_LOG, "takeoff"));

	// Row order, not tick comparison: the accumulated fake tick wraps during a full run.
	for (uint8_t i = 0u; i < config.flight_count; i++) {
		const int taxi_out_line = find_flight_event_line(TEST_EVENT_LOG, "taxi_out",
			simulation_flights[i].id);
		const int takeoff_line = find_flight_event_line(TEST_EVENT_LOG, "takeoff",
			simulation_flights[i].id);

		TEST_ASSERT_TRUE(taxi_out_line > 0);
		TEST_ASSERT_TRUE(takeoff_line > taxi_out_line);
	}

	for (uint8_t j = 0u; j < simulation_arrival_count; j++) {
		const int landing_line = find_flight_event_line(TEST_EVENT_LOG, "landing",
			simulation_arrivals[j].id);
		const int taxi_in_line = find_flight_event_line(TEST_EVENT_LOG, "taxi_in",
			simulation_arrivals[j].id);
		const int on_block_line = find_flight_event_line(TEST_EVENT_LOG, "on_block",
			simulation_arrivals[j].id);

		TEST_ASSERT_TRUE(landing_line > 0);
		TEST_ASSERT_TRUE(taxi_in_line > landing_line);
		TEST_ASSERT_TRUE(on_block_line > taxi_in_line);
	}

	// The consumer drained the on-block FIFO and ran every arrival to its exit: one created
	// and finished row per arrival flight, one exited row per arriving passenger.
	{
		uint32_t arriving_passengers = 0u;
		on_block_event_t leftover = {0};

		for (uint8_t j = 0u; j < simulation_arrival_count; j++) {
			arriving_passengers += simulation_arrivals[j].registrations_count;
		}
		TEST_ASSERT_FALSE(aircraft_on_block_next(&leftover));
		TEST_ASSERT_EQUAL_INT((int)simulation_arrival_count,
			count_log_events(TEST_EVENT_LOG, "arrival_flight_created"));
		TEST_ASSERT_EQUAL_INT((int)simulation_arrival_count,
			count_log_events(TEST_EVENT_LOG, "arrival_flight_finished"));
		TEST_ASSERT_EQUAL_INT((int)arriving_passengers,
			count_log_events(TEST_EVENT_LOG, "arrival_passenger_exited"));
	}

	// One timeline creation per flight, recorded as the driver reached it. (The tick value at
	// creation cannot be compared with the activation any more: the aircraft feeders jump the
	// shared fake tick to their own deadlines, so it says nothing about when the driver waited
	// — the finished-before-created ordering below carries that assertion instead.)
	TEST_ASSERT_EQUAL_INT((int)TEST_FLIGHT_COUNT, (int)driver_deadline_count);

	for (uint8_t i = 0u; i < config.flight_count; i++) {
		for (uint8_t j = 0u; j < i; j++) {
			if (simulation_flights[i].lane_group_idx != simulation_flights[j].lane_group_idx) {
				continue;
			}
			const int previous_end = find_flight_event_line(TEST_EVENT_LOG, "flight_finished",
				simulation_flights[j].id);
			const int next_start = find_flight_event_line(TEST_EVENT_LOG, "flight_created",
				simulation_flights[i].id);
			TEST_ASSERT_TRUE(previous_end > 0);
			TEST_ASSERT_TRUE(next_start > 0);
			TEST_ASSERT_TRUE(previous_end < next_start);
		}
	}

	uint16_t passenger_id = 0u;
	const char* terminal = NULL;
	TEST_ASSERT_TRUE(find_terminal_passenger(TEST_EVENT_LOG, &passenger_id, &terminal));
	const int created = find_passenger_event_line(TEST_EVENT_LOG, "passenger_created",
		passenger_id);
	const int entered = find_passenger_event_line(TEST_EVENT_LOG, "stage_entry", passenger_id);
	const int finished = find_passenger_event_line(TEST_EVENT_LOG, terminal, passenger_id);
	TEST_ASSERT_TRUE(created > 0);
	TEST_ASSERT_TRUE(finished > created);
	if (strcmp(terminal, "missed_at_check_in") != 0) {
		TEST_ASSERT_TRUE(entered > created);
		TEST_ASSERT_TRUE(finished > entered);
	}

	TEST_ASSERT_EQUAL_INT(0, remove(TEST_EVENT_LOG));
}

/**
 * @brief A flight whose worker cannot be created is reported as a thread error.
 */
void test_run_reports_a_thread_error(void) {
	config.flight_count = 2u;

	stages_init();
	aircraft_stages_init();
	reset_pthread_create_calls();
	set_create_failure(1u);	// the first worker after the stages are up: the flight timeline
	if (TEST_PROTECT()) {
		TEST_ASSERT_EQUAL_INT(SIMULATION_STATUS_THREAD_ERROR, simulation_run(&config));
	}
	set_create_failure(0u);
	aircraft_stages_deinit();
	stages_deinit();
}

/**
 * @brief A failure after a flight has started still joins that flight before returning.
 */
void test_run_joins_a_started_flight_on_error(void) {
	config.flight_count = 2u;

	stages_init();
	aircraft_stages_init();
	reset_pthread_create_calls();
	set_create_failure(4u);	// 1-3 belong to the first flight, 4 is the second timeline
	if (TEST_PROTECT()) {
		TEST_ASSERT_EQUAL_INT(SIMULATION_STATUS_THREAD_ERROR, simulation_run(&config));
		TEST_ASSERT_TRUE(simulation_runtimes[0].started == false);
		TEST_ASSERT_TRUE(simulation_runtimes[0].finished == true);
	}
	set_create_failure(0u);
	aircraft_stages_deinit();
	stages_deinit();
}

/**
 * @brief A clock that refuses the driver's alarm is reported as a clock error.
 */
void test_run_reports_a_clock_error(void) {
	config.flight_count = 4u;

	set_injections(true, false, false);
	stages_init();
	aircraft_stages_init();
	if (TEST_PROTECT()) {
		TEST_ASSERT_EQUAL_INT(SIMULATION_STATUS_CLOCK_ERROR, simulation_run(&config));
	}
	aircraft_stages_deinit();
	stages_deinit();
	set_injections(false, false, false);
}

/**
 * @brief A clock that refuses a flight worker's alarm is reported as a clock error.
 */
void test_run_reports_a_worker_clock_error(void) {
	config.flight_count = 2u;

	stages_init();
	aircraft_stages_init();
	reset_pthread_create_calls();
	track_worker_alarm = true;
	if (TEST_PROTECT()) {
		TEST_ASSERT_EQUAL_INT(SIMULATION_STATUS_CLOCK_ERROR, simulation_run(&config));
	}
	track_worker_alarm = false;
	(void)pthread_mutex_lock(&fake_clock_mutex);
	fail_generator_alarm = false;
	(void)pthread_mutex_unlock(&fake_clock_mutex);
	aircraft_stages_deinit();
	stages_deinit();
}

/**
 * @brief A flight whose runtime cannot be initialised is reported as invalid.
 */
void test_run_reports_an_init_error(void) {
	config.flight_count = 2u;

	stages_init();
	aircraft_stages_init();
	set_injections(false, true, false);
	if (TEST_PROTECT()) {
		TEST_ASSERT_EQUAL_INT(SIMULATION_STATUS_INVALID, simulation_run(&config));
	}
	set_injections(false, false, false);
	aircraft_stages_deinit();
	stages_deinit();
}

/**
 * @brief A clock that refuses an aircraft feeder's alarm is reported as a clock error.
 */
void test_run_reports_a_feeder_clock_error(void) {
	config.flight_count = 2u;

	stages_init();
	aircraft_stages_init();
	drain_on_block_queue();
	reset_pthread_create_calls();
	track_feeder_alarm = true;
	if (TEST_PROTECT()) {
		TEST_ASSERT_EQUAL_INT(SIMULATION_STATUS_CLOCK_ERROR, simulation_run(&config));
	}
	track_feeder_alarm = false;
	(void)pthread_mutex_lock(&fake_clock_mutex);
	fail_feeder_alarm = false;
	(void)pthread_mutex_unlock(&fake_clock_mutex);
	aircraft_stages_deinit();
	stages_deinit();
}

/**
 * @brief A feeder that cannot be created is reported as a thread error before any flight runs.
 */
void test_run_reports_a_feeder_thread_error(void) {
	config.flight_count = 2u;

	stages_init();
	aircraft_stages_init();
	reset_pthread_create_calls();
	fail_feeder_create = true;
	if (TEST_PROTECT()) {
		TEST_ASSERT_EQUAL_INT(SIMULATION_STATUS_THREAD_ERROR, simulation_run(&config));
		TEST_ASSERT_FALSE(simulation_runtimes[0].started);
	}
	fail_feeder_create = false;
	aircraft_stages_deinit();
	stages_deinit();
}


/* Unity harness ---------------------------------------------------------------------------------*/
void setUp(void) {
	(void)pthread_mutex_lock(&fake_clock_mutex);
	fake_tick = 0u;
	pthread_create_calls = 0u;
	driver_deadline_count = 0u;
	fail_pthread_create_on = 0u;
	track_worker_alarm = false;
	fail_generator_alarm = false;
	fail_feeder_alarm = false;
	fail_feeder_create = false;
	track_feeder_alarm = false;
	(void)pthread_mutex_unlock(&fake_clock_mutex);
	set_injections(false, false, false);
	main_thread = pthread_self();
	// Each test gets its own run; production only ever runs the simulation once.
	flight_runtime_reset_arena();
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
	RUN_TEST(test_run_joins_a_started_flight_on_error);
	RUN_TEST(test_run_reports_a_clock_error);
	RUN_TEST(test_run_reports_a_worker_clock_error);
	RUN_TEST(test_run_reports_an_init_error);
	RUN_TEST(test_run_reports_a_feeder_clock_error);
	RUN_TEST(test_run_reports_a_feeder_thread_error);

	return UNITY_END();
}
