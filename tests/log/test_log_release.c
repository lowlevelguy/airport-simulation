#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "mock_clock.h"
#include "log.h"


#define CAPTURE_MAX_RECORDS		8u


/* Types ---------------------------------------------------------------------*/
typedef struct {
	LogLevel_e levels[CAPTURE_MAX_RECORDS];
	size_t count;
} release_capture_t;


/* Private variables ---------------------------------------------------------*/
static release_capture_t capture;


/* Helper functions ----------------------------------------------------------*/
/**
 * @brief Sink callback collecting emitted entry levels.
 */
static void release_sink(const log_record_t* record, const char* formatted,
	void* user_data) {
	release_capture_t* buf = (release_capture_t*)user_data;

	(void)formatted;

	if ((buf == NULL) || (buf->count >= CAPTURE_MAX_RECORDS)) {
		return;
	}

	buf->levels[buf->count] = record->level;
	buf->count++;
}


/* Unit tests ----------------------------------------------------------------*/
/**
 * @brief Release builds strip DEBUG without side effects and keep operational levels.
 */
static void test_release_build_strips_debug_and_keeps_operational_levels(void) {
	log_config_t cfg = {0};
	int side_effects = 0;

	log_config_default(&cfg);
	cfg.stream = NULL;
	cfg.sink_cb = release_sink;
	cfg.sink_user_data = &capture;
	TEST_ASSERT_EQUAL_INT(LOG_STATUS_OK, log_init(&cfg));

	LOG_DEBUG("stripped: %d", side_effects++);
	TEST_ASSERT_EQUAL_INT(0, side_effects);
	TEST_ASSERT_EQUAL_size_t(0u, capture.count);

	clock_get_tick_count_ExpectAndReturn(1u);
	LOG_ERROR("error kept");
	clock_get_tick_count_ExpectAndReturn(2u);
	LOG_INFO("info kept");

	TEST_ASSERT_EQUAL_size_t(2u, capture.count);
	TEST_ASSERT_EQUAL_INT(LOG_LEVEL_ERROR, capture.levels[0]);
	TEST_ASSERT_EQUAL_INT(LOG_LEVEL_INFO, capture.levels[1]);
}


/* Unity harness -------------------------------------------------------------*/
void setUp(void) {
	memset(&capture, 0, sizeof(capture));
}

void tearDown(void) {
	(void)log_deinit();
}

int main(void) {
	UNITY_BEGIN();

	RUN_TEST(test_release_build_strips_debug_and_keeps_operational_levels);

	return UNITY_END();
}
