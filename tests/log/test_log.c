#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "unity.h"
#include "mock_clock.h"
#include "log.h"


#define CAPTURE_MAX_RECORDS		8u
#define TEST_FILE_PATH			"/tmp/airport_simu_test_log.txt"


/* Types ---------------------------------------------------------------------*/
typedef struct {
	uint64_t seq;
	struct timespec realtime;
	tick_t sim_ticks;
	LogLevel_e level;
	const char* file;
	const char* func;
	uint32_t line;
	char message[LOG_LINE_MAX_BYTES];
	char formatted[LOG_LINE_MAX_BYTES];
} captured_entry_t;


/* Private variables ---------------------------------------------------------*/
static captured_entry_t entries[CAPTURE_MAX_RECORDS];
static size_t entry_count;
static char huge_msg[700u];


/* Helper functions ----------------------------------------------------------*/
/**
 * @brief Sink callback copying the record and formatted line for assertions.
 */
static void capture_sink(const log_record_t* record, const char* formatted,
	void* user_data) {
	captured_entry_t* dst;

	(void)user_data;

	if (entry_count >= CAPTURE_MAX_RECORDS) {
		return;
	}

	dst = &entries[entry_count];
	dst->seq = record->seq;
	dst->realtime = record->realtime;
	dst->sim_ticks = record->sim_ticks;
	dst->level = record->level;
	dst->file = record->file;
	dst->func = record->func;
	dst->line = record->line;
	(void)snprintf(dst->message, sizeof(dst->message), "%s", record->message);
	(void)snprintf(dst->formatted, sizeof(dst->formatted), "%s", formatted);
	entry_count++;
}

/**
 * @brief Initialises a capture-only logger at @p level.
 */
static void init_capture(LogLevel_e level) {
	log_config_t cfg = {0};

	log_config_default(&cfg);
	cfg.level = level;
	cfg.stream = NULL;
	cfg.sink_cb = capture_sink;

	TEST_ASSERT_EQUAL_INT(LOG_STATUS_OK, log_init(&cfg));
}


/* Unit tests ----------------------------------------------------------------*/
/**
 * @brief Defaults are sane, and a second init resets the sequence counter.
 */
static void test_defaults_and_reinit_reset_state(void) {
	log_config_t cfg = {0};

	log_config_default(&cfg);
	TEST_ASSERT_EQUAL_INT(LOG_LEVEL_DEBUG, cfg.level);
	TEST_ASSERT_EQUAL_PTR(stderr, cfg.stream);
	TEST_ASSERT_NULL(cfg.file_path);
	TEST_ASSERT_FALSE(cfg.append_file);
	TEST_ASSERT_NULL(cfg.sink_cb);

	init_capture(LOG_LEVEL_DEBUG);
	clock_get_tick_count_ExpectAndReturn(11u);
	LOG_INFO("first");
	TEST_ASSERT_EQUAL_size_t(1u, entry_count);
	TEST_ASSERT_EQUAL_UINT64(0u, entries[0].seq);
	TEST_ASSERT_EQUAL_UINT16(11u, entries[0].sim_ticks);
	TEST_ASSERT_EQUAL_INT(LOG_LEVEL_INFO, entries[0].level);
	TEST_ASSERT_EQUAL_STRING("first", entries[0].message);
	TEST_ASSERT_NOT_NULL(strstr(entries[0].formatted, "t=11"));

	init_capture(LOG_LEVEL_DEBUG);
	entry_count = 0u;
	clock_get_tick_count_ExpectAndReturn(12u);
	LOG_INFO("second");
	TEST_ASSERT_EQUAL_size_t(1u, entry_count);
	TEST_ASSERT_EQUAL_UINT64(0u, entries[0].seq);
	TEST_ASSERT_EQUAL_STRING("second", entries[0].message);
}

/**
 * @brief Runtime levels filter exactly, and each level emits once when enabled.
 */
static void test_levels_filter_and_each_level_emits(void) {
	init_capture(LOG_LEVEL_ERROR);

	LOG_DEBUG("hidden");
	LOG_INFO("hidden");
	TEST_ASSERT_EQUAL_size_t(0u, entry_count);

	clock_get_tick_count_ExpectAndReturn(1u);
	LOG_ERROR("kept");
	TEST_ASSERT_EQUAL_size_t(1u, entry_count);
	TEST_ASSERT_EQUAL_INT(LOG_LEVEL_ERROR, entries[0].level);

	TEST_ASSERT_EQUAL_INT(LOG_STATUS_OK, log_set_level(LOG_LEVEL_INFO));
	clock_get_tick_count_ExpectAndReturn(2u);
	LOG_INFO("i");
	TEST_ASSERT_EQUAL_INT(LOG_STATUS_FILTERED,
		log_write(LOG_LEVEL_DEBUG, "f", "fn", 1u, "hidden"));

	TEST_ASSERT_EQUAL_INT(LOG_STATUS_OK, log_set_level(LOG_LEVEL_DEBUG));
	clock_get_tick_count_ExpectAndReturn(3u);
	LOG_DEBUG("d");

	TEST_ASSERT_EQUAL_size_t(3u, entry_count);
	TEST_ASSERT_EQUAL_INT(LOG_LEVEL_ERROR, entries[0].level);
	TEST_ASSERT_EQUAL_INT(LOG_LEVEL_INFO, entries[1].level);
	TEST_ASSERT_EQUAL_INT(LOG_LEVEL_DEBUG, entries[2].level);
}

/**
 * @brief The three macros emit their own level with the caller's message.
 */
static void test_three_macros_emit_their_levels(void) {
	init_capture(LOG_LEVEL_DEBUG);

	clock_get_tick_count_ExpectAndReturn(20u);
	LOG_ERROR("e=%d", 1);
	clock_get_tick_count_ExpectAndReturn(21u);
	LOG_INFO("i=%d", 2);
	clock_get_tick_count_ExpectAndReturn(22u);
	LOG_DEBUG("d=%d", 3);

	TEST_ASSERT_EQUAL_size_t(3u, entry_count);
	TEST_ASSERT_EQUAL_INT(LOG_LEVEL_ERROR, entries[0].level);
	TEST_ASSERT_EQUAL_INT(LOG_LEVEL_INFO, entries[1].level);
	TEST_ASSERT_EQUAL_INT(LOG_LEVEL_DEBUG, entries[2].level);
	TEST_ASSERT_EQUAL_STRING("e=1", entries[0].message);
	TEST_ASSERT_EQUAL_STRING("i=2", entries[1].message);
	TEST_ASSERT_EQUAL_STRING("d=3", entries[2].message);
}

/**
 * @brief Entries carry both clocks and the source location of the macro call.
 */
static void test_entries_carry_clocks_and_source_location(void) {
	init_capture(LOG_LEVEL_DEBUG);

	clock_get_tick_count_ExpectAndReturn(42u);
	LOG_ERROR("value=%d", 7);

	TEST_ASSERT_EQUAL_size_t(1u, entry_count);
	TEST_ASSERT_TRUE(entries[0].realtime.tv_nsec >= 0);
	TEST_ASSERT_TRUE(entries[0].realtime.tv_nsec < 1000000000L);
	TEST_ASSERT_EQUAL_UINT16(42u, entries[0].sim_ticks);
	TEST_ASSERT_NOT_NULL(strstr(entries[0].file, "test_log.c"));
	TEST_ASSERT_EQUAL_STRING(__func__, entries[0].func);
	TEST_ASSERT_TRUE(entries[0].line > 0u);
	TEST_ASSERT_EQUAL_STRING("value=7", entries[0].message);
	TEST_ASSERT_NOT_NULL(strstr(entries[0].formatted, "ERR"));
	TEST_ASSERT_NOT_NULL(strstr(entries[0].formatted, __func__));
}

/**
 * @brief Stream and file sinks both receive output; long lines are truncated safely.
 */
static void test_stream_file_sinks_and_truncation(void) {
	FILE* stream = tmpfile();
	FILE* fp;
	log_config_t cfg = {0};
	char line[LOG_LINE_MAX_BYTES];

	TEST_ASSERT_NOT_NULL(stream);
	log_config_default(&cfg);
	cfg.stream = stream;
	cfg.file_path = TEST_FILE_PATH;

	TEST_ASSERT_EQUAL_INT(LOG_STATUS_OK, log_init(&cfg));
	clock_get_tick_count_ExpectAndReturn(5u);
	LOG_ERROR("hello %s", "world");
	TEST_ASSERT_EQUAL_INT(LOG_STATUS_OK, log_deinit());

	fp = fopen(TEST_FILE_PATH, "r");
	TEST_ASSERT_NOT_NULL(fp);
	TEST_ASSERT_NOT_NULL(fgets(line, sizeof(line), fp));
	TEST_ASSERT_NOT_NULL(strstr(line, "hello world"));
	(void)fclose(fp);

	(void)fflush(stream);
	rewind(stream);
	TEST_ASSERT_NOT_NULL(fgets(line, sizeof(line), stream));
	TEST_ASSERT_NOT_NULL(strstr(line, "hello world"));
	(void)fclose(stream);

	memset(huge_msg, 'x', sizeof(huge_msg) - 1u);
	huge_msg[sizeof(huge_msg) - 1u] = '\0';

	init_capture(LOG_LEVEL_DEBUG);
	clock_get_tick_count_ExpectAndReturn(6u);
	LOG_INFO("%s", huge_msg);
	TEST_ASSERT_EQUAL_size_t(1u, entry_count);
	TEST_ASSERT_TRUE(strlen(entries[0].formatted) < LOG_LINE_MAX_BYTES);
}

/**
 * @brief Bad arguments and an unopenable file report errors without emitting.
 */
static void test_invalid_arguments_report_errors(void) {
	log_config_t cfg = {0};

	TEST_ASSERT_EQUAL_INT(LOG_STATUS_ERR_INVALID_ARG,
		log_write((LogLevel_e)99, "f", "fn", 1u, "x"));
	TEST_ASSERT_EQUAL_INT(LOG_STATUS_ERR_INVALID_ARG,
		log_write(LOG_LEVEL_INFO, "f", "fn", 1u, NULL));
	TEST_ASSERT_EQUAL_INT(LOG_STATUS_ERR_INVALID_ARG, log_set_level((LogLevel_e)99));

	log_config_default(&cfg);
	cfg.stream = NULL;
	cfg.file_path = "/no/such/dir/log.txt";
	TEST_ASSERT_EQUAL_INT(LOG_STATUS_ERR_FILE_OPEN, log_init(&cfg));
	TEST_ASSERT_EQUAL_size_t(0u, entry_count);
}


/* Unity harness -------------------------------------------------------------*/
void setUp(void) {
	memset(entries, 0, sizeof(entries));
	entry_count = 0u;
	(void)remove(TEST_FILE_PATH);
}

void tearDown(void) {
	(void)log_deinit();
	(void)remove(TEST_FILE_PATH);
}

int main(void) {
	UNITY_BEGIN();

	RUN_TEST(test_defaults_and_reinit_reset_state);
	RUN_TEST(test_levels_filter_and_each_level_emits);
	RUN_TEST(test_three_macros_emit_their_levels);
	RUN_TEST(test_entries_carry_clocks_and_source_location);
	RUN_TEST(test_stream_file_sinks_and_truncation);
	RUN_TEST(test_invalid_arguments_report_errors);

	return UNITY_END();
}
