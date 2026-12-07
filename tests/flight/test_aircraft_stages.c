#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "unity.h"

#include "aircraft.h"
#include "stages/stages.h"


/* Private variables -----------------------------------------------------------------------------*/
static _Atomic tick_t fake_tick_count;
static flight_t flights[3];
static const char* test_path = "test_aircraft_stages.csv";

typedef struct {
	tick_t tick;
	char type[16];
	uint8_t flight_id;
} csv_row_t;

static csv_row_t rows[32];
static uint8_t row_count;

#define TAXI_IN_CAP_TICKS \
	((tick_t)(STAGE_TAXI_IN_SERVICE_CAP_SECONDS * 1000.0f / (float)SIMULATION_MS_PER_TICK))


/* External functions ---------------------------------------------------------------------------*/
/**
 * @brief Test clock stub: alarms complete immediately, advancing the shared fake tick.
 */
clock_status_e clock_set_alarm(tick_t duration) {
	if (duration > 0u) {
		atomic_fetch_add_explicit(&fake_tick_count, duration, memory_order_relaxed);
	}
	return CLOCK_STATUS_OK;
}

/**
 * @brief Test clock stub: jumps the fake tick to @p deadline when it is ahead.
 */
clock_status_e clock_set_alarm_until(tick_t deadline) {
	tick_t now = atomic_load_explicit(&fake_tick_count, memory_order_relaxed);

	if (deadline > now) {
		atomic_fetch_add_explicit(&fake_tick_count, (tick_t)(deadline - now),
			memory_order_relaxed);
	}
	return CLOCK_STATUS_OK;
}

tick_t clock_get_tick_count(void) {
	return atomic_load_explicit(&fake_tick_count, memory_order_relaxed);
}


/* Helper functions ------------------------------------------------------------------------------*/
static void reset_fake_clock(void) {
	atomic_store_explicit(&fake_tick_count, 0u, memory_order_relaxed);
}

static void drain_on_block_queue(void) {
	on_block_event_t event = {0};

	for (uint8_t i = 0u; i < AIRCRAFT_ON_BLOCK_CAPACITY; i++) {
		(void)aircraft_on_block_next(&event);
	}
}

static void init_flights(const uint8_t* ids) {
	for (uint8_t i = 0u; i < 3u; i++) {
		flight_init(&flights[i], ids[i], i, 30u, 0u);
	}
}

static void read_csv_rows(void) {
	FILE* stream = fopen(test_path, "r");
	char line[128];

	TEST_ASSERT_NOT_NULL(stream);
	row_count = 0u;
	while (fgets(line, sizeof(line), stream) != NULL) {
		if (strncmp(line, "timestamp", 9u) == 0) {
			continue;
		}
		const char* first_comma = strchr(line, ',');
		const char* second_comma = strchr(first_comma + 1, ',');
		const char* third_comma = strchr(second_comma + 1, ',');

		TEST_ASSERT_NOT_NULL(third_comma);
		rows[row_count].tick = (tick_t)atoi(line);
		const size_t type_length = (size_t)(second_comma - first_comma - 1);
		TEST_ASSERT_TRUE(type_length < sizeof(rows[row_count].type));
		(void)memcpy(rows[row_count].type, first_comma + 1, type_length);
		rows[row_count].type[type_length] = '\0';
		rows[row_count].flight_id = (uint8_t)atoi(third_comma + 1);
		row_count++;
	}
	(void)fclose(stream);
}

static int find_row(const char* type, uint8_t flight_id) {
	for (uint8_t i = 0u; i < row_count; i++) {
		if ((strcmp(rows[i].type, type) == 0) && (rows[i].flight_id == flight_id)) {
			return (int)i;
		}
	}
	return -1;
}

static tick_t row_tick(const char* type, uint8_t flight_id) {
	const int index = find_row(type, flight_id);

	TEST_ASSERT_TRUE(index >= 0);
	return rows[index].tick;
}


/* Unit tests -----------------------------------------------------------------------------------*/
/**
 * @brief Arrivals flow landing runway → taxi-in → on-block in push order; landing grants are
 * at least the separation apart, taxi-in durations stay within cap, and the published on-block
 * ticks match the CSV. Flights are still queued when deinit drains the chain.
 */
void test_arrival_chain_fifo_separation_and_drain(void) {
	const uint8_t ids[3] = {128u, 129u, 130u};

	reset_fake_clock();
	TEST_ASSERT_EQUAL_INT(EVENT_LOG_STATUS_OK, event_log_init(test_path));
	aircraft_init();
	drain_on_block_queue();
	init_flights(ids);

	aircraft_stages_init();
	for (uint8_t i = 0u; i < 3u; i++) {
		lane_forward_flight(&runway_landing_stage.lanes[0], &flights[i]);
	}
	aircraft_stages_deinit();
	TEST_ASSERT_EQUAL_INT(EVENT_LOG_STATUS_OK, event_log_deinit());

	read_csv_rows();
	tick_t previous_landing = 0u;
	for (uint8_t i = 0u; i < 3u; i++) {
		const int landing = find_row("landing", ids[i]);
		const int taxi_in = find_row("taxi_in", ids[i]);
		const int on_block = find_row("on_block", ids[i]);

		TEST_ASSERT_TRUE(landing >= 0);
		TEST_ASSERT_TRUE(taxi_in > landing);
		TEST_ASSERT_TRUE(on_block > taxi_in);

		const tick_t landing_tick = rows[landing].tick;
		if (i > 0u) {
			TEST_ASSERT_TRUE((tick_t)(landing_tick - previous_landing)
				>= STAGE_RUNWAY_LANDING_SEPARATION_TICKS);
		}
		previous_landing = landing_tick;

		const tick_t taxi_duration = (tick_t)(rows[on_block].tick - rows[taxi_in].tick);
		TEST_ASSERT_TRUE(taxi_duration <= TAXI_IN_CAP_TICKS);
	}

	on_block_event_t event = {0};
	for (uint8_t i = 0u; i < 3u; i++) {
		TEST_ASSERT_TRUE(aircraft_on_block_next(&event));
		TEST_ASSERT_EQUAL_UINT8(ids[i], event.flight_id);
		TEST_ASSERT_EQUAL_UINT8(i, event.lane_group);
		TEST_ASSERT_EQUAL_UINT16(row_tick("on_block", ids[i]), event.tick);
	}
	TEST_ASSERT_FALSE(aircraft_on_block_next(&event));
}

/**
 * @brief Departures flow taxi-out → takeoff runway in push order with grant spacing honoured;
 * each takeoff row follows its taxi-out row.
 */
void test_departure_chain_fifo_and_takeoff_separation(void) {
	const uint8_t ids[3] = {10u, 11u, 12u};

	reset_fake_clock();
	TEST_ASSERT_EQUAL_INT(EVENT_LOG_STATUS_OK, event_log_init(test_path));
	aircraft_init();
	drain_on_block_queue();
	init_flights(ids);

	aircraft_stages_init();
	for (uint8_t i = 0u; i < 3u; i++) {
		lane_forward_flight(&taxi_out_stage.lanes[0], &flights[i]);
	}
	aircraft_stages_deinit();
	TEST_ASSERT_EQUAL_INT(EVENT_LOG_STATUS_OK, event_log_deinit());

	read_csv_rows();
	tick_t previous_takeoff = 0u;
	for (uint8_t i = 0u; i < 3u; i++) {
		const int taxi_out = find_row("taxi_out", ids[i]);
		const int takeoff = find_row("takeoff", ids[i]);

		TEST_ASSERT_TRUE(taxi_out >= 0);
		TEST_ASSERT_TRUE(takeoff > taxi_out);

		const tick_t takeoff_tick = rows[takeoff].tick;
		if (i > 0u) {
			TEST_ASSERT_TRUE((tick_t)(takeoff_tick - previous_takeoff)
				>= STAGE_RUNWAY_TAKEOFF_SEPARATION_TICKS);
		}
		previous_takeoff = takeoff_tick;
	}
}


/* Unity harness ----------------------------------------------------------------------------------*/
void setUp(void) {
}

void tearDown(void) {
}

int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_arrival_chain_fifo_separation_and_drain);
	RUN_TEST(test_departure_chain_fifo_and_takeoff_separation);
	return UNITY_END();
}
