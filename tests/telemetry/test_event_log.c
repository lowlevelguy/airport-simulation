#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "unity.h"
#include "event_log.h"


/* Private variables -----------------------------------------------------------------------------*/
static const char* test_path = "test_event_log.csv";

void setUp(void) {
}

void tearDown(void) {
}


/* Tests -----------------------------------------------------------------------------------------*/
void test_event_log_writes_timestamped_csv_rows(void) {
	FILE* stream;
	char line[128];
	const event_log_record_t record = {
		.tick = 123u,
		.type = EVENT_LOG_STAGE_ENTRY,
		.passenger_id = 42u,
		.flight_id = 7u,
		.stage = GUI_STAGE_SECURITY,
		.lane = 2u,
		.has_passenger = true,
	};

	(void)remove(test_path);
	TEST_ASSERT_EQUAL(EVENT_LOG_STATUS_OK, event_log_init(test_path));
	TEST_ASSERT_EQUAL(EVENT_LOG_STATUS_OK, event_log_write(&record));
	TEST_ASSERT_EQUAL(EVENT_LOG_STATUS_OK, event_log_deinit());

	stream = fopen(test_path, "r");
	TEST_ASSERT_NOT_NULL(stream);
	TEST_ASSERT_NOT_NULL(fgets(line, sizeof(line), stream));
	TEST_ASSERT_EQUAL_STRING("timestamp,event_type,passenger_id,flight_id,queue\n", line);
	TEST_ASSERT_NOT_NULL(fgets(line, sizeof(line), stream));
	TEST_ASSERT_EQUAL_STRING("123,stage_entry,42,7,security_2\n", line);
	TEST_ASSERT_NULL(fgets(line, sizeof(line), stream));
	TEST_ASSERT_EQUAL_INT(0, fclose(stream));
	TEST_ASSERT_EQUAL_INT(0, remove(test_path));
}

void test_event_log_reports_uninitialised_and_invalid_events(void) {
	const event_log_record_t record = {
		.tick = 1u, .type = EVENT_LOG_FLIGHT_CREATED, .flight_id = 1u,
		.stage = GUI_STAGE_NONE,
	};

	(void)remove(test_path);
	TEST_ASSERT_EQUAL(EVENT_LOG_STATUS_NOT_INITIALISED, event_log_write(&record));
	TEST_ASSERT_EQUAL(EVENT_LOG_STATUS_INVALID, event_log_write(NULL));
	TEST_ASSERT_EQUAL(EVENT_LOG_STATUS_INVALID, event_log_init(NULL));
}

int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_event_log_writes_timestamped_csv_rows);
	RUN_TEST(test_event_log_reports_uninitialised_and_invalid_events);
	return UNITY_END();
}
