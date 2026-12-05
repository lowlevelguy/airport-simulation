#include "unity.h"
#include "gui_layout.h"


void setUp(void) {
}

void tearDown(void) {
}


/* Tests ---------------------------------------------------------------------*/
// Lane heights of the check-in, passport and security views: 13, 12 and 11 tiles
static void test_capacity_matches_the_plan(void) {
	TEST_ASSERT_EQUAL_INT32(18, gui_queue_visible(1000, 13 * GUI_TILE));
	TEST_ASSERT_EQUAL_INT32(17, gui_queue_visible(1000, 12 * GUI_TILE));
	TEST_ASSERT_EQUAL_INT32(15, gui_queue_visible(1000, 11 * GUI_TILE));
}

static void test_short_queue_is_fully_visible(void) {
	TEST_ASSERT_EQUAL_INT32(0, gui_queue_visible(0, 13 * GUI_TILE));
	TEST_ASSERT_EQUAL_INT32(5, gui_queue_visible(5, 13 * GUI_TILE));
}

static void test_pitch_is_full_until_the_lane_fills(void) {
	TEST_ASSERT_EQUAL_INT32(GUI_QUEUE_PITCH_MAX, gui_queue_pitch(1, 13 * GUI_TILE));
	TEST_ASSERT_EQUAL_INT32(GUI_QUEUE_PITCH_MAX, gui_queue_pitch(13, 13 * GUI_TILE));
}

static void test_pitch_shrinks_to_the_minimum(void) {
	TEST_ASSERT_EQUAL_INT32(14, gui_queue_pitch(14, 13 * GUI_TILE));
	TEST_ASSERT_EQUAL_INT32(GUI_QUEUE_PITCH_MIN, gui_queue_pitch(18, 13 * GUI_TILE));
}

// Rule 11 of the plan: legs are visible only at a pitch of 14 or more, so up to 14, 13 and 12
// sprites per lane at check-in, passport and security
static void test_gait_visible_limits(void) {
	TEST_ASSERT_TRUE(gui_queue_pitch(14, 13 * GUI_TILE) >= 14);
	TEST_ASSERT_TRUE(gui_queue_pitch(15, 13 * GUI_TILE) < 14);
	TEST_ASSERT_TRUE(gui_queue_pitch(13, 12 * GUI_TILE) >= 14);
	TEST_ASSERT_TRUE(gui_queue_pitch(14, 12 * GUI_TILE) < 14);
	TEST_ASSERT_TRUE(gui_queue_pitch(12, 11 * GUI_TILE) >= 14);
	TEST_ASSERT_TRUE(gui_queue_pitch(13, 11 * GUI_TILE) < 14);
}

static void test_sprites_never_leave_the_lane(void) {
	for (int32_t tiles = 11; tiles <= 13; tiles++) {
		int32_t h = tiles * GUI_TILE;
		for (int32_t n = 1; n <= 240; n++) {
			int32_t v = gui_queue_visible(n, h);
			TEST_ASSERT_TRUE(((v - 1) * gui_queue_pitch(v, h)) + GUI_TILE <= h);
		}
	}
}

static void test_partition_fills_the_canvas(void) {
	TEST_ASSERT_EQUAL_INT32(GUI_CANVAS_H, GUI_TOPBAR_H + GUI_VIEW_H + GUI_BOTTOM_H);
	TEST_ASSERT_EQUAL_INT32(GUI_CANVAS_W, GUI_VIEW_W + GUI_SIDEBAR_W);
	TEST_ASSERT_EQUAL_INT32(31, GUI_VIEW_W / GUI_TILE);
	TEST_ASSERT_EQUAL_INT32(19, GUI_VIEW_H / GUI_TILE);
}


int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_capacity_matches_the_plan);
	RUN_TEST(test_short_queue_is_fully_visible);
	RUN_TEST(test_pitch_is_full_until_the_lane_fills);
	RUN_TEST(test_pitch_shrinks_to_the_minimum);
	RUN_TEST(test_gait_visible_limits);
	RUN_TEST(test_sprites_never_leave_the_lane);
	RUN_TEST(test_partition_fills_the_canvas);
	return UNITY_END();
}
