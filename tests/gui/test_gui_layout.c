#include <stddef.h>
#include <stdint.h>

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

// The capacity table of section 4.5, through gui_queue_layout() (lane_slots() of the mock-up)
static void test_layout_capacity_table(void) {
	gui_queue_layout_t q = {0};

	gui_queue_layout(18, 13 * GUI_TILE, &q);
	TEST_ASSERT_EQUAL_INT32(18, q.shown);
	TEST_ASSERT_EQUAL_INT32(GUI_QUEUE_PITCH_MIN, q.pitch);
	TEST_ASSERT_EQUAL_INT32(0, q.overflow);

	gui_queue_layout(30, 13 * GUI_TILE, &q);
	TEST_ASSERT_EQUAL_INT32(17, q.shown);
	TEST_ASSERT_EQUAL_INT32(13, q.overflow);
	TEST_ASSERT_EQUAL_INT32(12, q.pitch);			// pitch_for(17, 208) in the mock-up

	gui_queue_layout(19, 13 * GUI_TILE, &q);		// one past the capacity: 17 and "+2"
	TEST_ASSERT_EQUAL_INT32(17, q.shown);
	TEST_ASSERT_EQUAL_INT32(2, q.overflow);

	gui_queue_layout(17, 12 * GUI_TILE, &q);		// passport
	TEST_ASSERT_EQUAL_INT32(17, q.shown);
	TEST_ASSERT_EQUAL_INT32(0, q.overflow);
	gui_queue_layout(15, 11 * GUI_TILE, &q);		// security
	TEST_ASSERT_EQUAL_INT32(15, q.shown);
	TEST_ASSERT_EQUAL_INT32(0, q.overflow);
	gui_queue_layout(16, 11 * GUI_TILE, &q);
	TEST_ASSERT_EQUAL_INT32(14, q.shown);
	TEST_ASSERT_EQUAL_INT32(2, q.overflow);

	// Gate floor: 12 rows per column, 17 slots per column at 11 px
	gui_queue_layout(17, 12 * GUI_TILE, &q);
	TEST_ASSERT_EQUAL_INT32(GUI_QUEUE_PITCH_MIN, q.pitch);
	TEST_ASSERT_EQUAL_INT32(51, 3 * gui_queue_visible(INT32_MAX, 12 * GUI_TILE));
	TEST_ASSERT_EQUAL_INT32(68, 4 * gui_queue_visible(INT32_MAX, 12 * GUI_TILE));
}

static void test_layout_short_queues(void) {
	gui_queue_layout_t q = {0};

	gui_queue_layout(0, 13 * GUI_TILE, &q);
	TEST_ASSERT_EQUAL_INT32(0, q.shown);
	TEST_ASSERT_EQUAL_INT32(GUI_QUEUE_PITCH_MAX, q.pitch);
	TEST_ASSERT_EQUAL_INT32(0, q.overflow);

	gui_queue_layout(1, 13 * GUI_TILE, &q);
	TEST_ASSERT_EQUAL_INT32(1, q.shown);
	TEST_ASSERT_EQUAL_INT32(GUI_QUEUE_PITCH_MAX, q.pitch);

	gui_queue_layout(13, 13 * GUI_TILE, &q);
	TEST_ASSERT_EQUAL_INT32(13, q.shown);
	TEST_ASSERT_EQUAL_INT32(GUI_QUEUE_PITCH_MAX, q.pitch);
}

// The "+N" pill accounts for everyone; drawn 10 px high at min(shown * pitch + 3, height - 10) as
// in the mock-up, it stays in the lane and below the head of the last sprite
static void test_layout_overflow_pill(void) {
	for (int32_t tiles = 11; tiles <= 13; tiles++) {
		int32_t h = tiles * GUI_TILE;
		int32_t cap = gui_queue_visible(INT32_MAX, h);
		for (int32_t n = 0; n <= 240; n++) {
			gui_queue_layout_t q = {0};
			gui_queue_layout(n, h, &q);
			TEST_ASSERT_EQUAL_INT32(n, q.shown + q.overflow);
			TEST_ASSERT_EQUAL_INT32((n > cap) ? (n - cap + 1) : 0, q.overflow);
			TEST_ASSERT_TRUE((q.overflow == 0) || (q.overflow >= 2));
			if (q.shown > 0) {
				TEST_ASSERT_TRUE(((q.shown - 1) * q.pitch) + GUI_TILE <= h);
			}
			if (q.overflow > 0) {
				int32_t pill_y = (q.shown * q.pitch) + 3;
				pill_y = (pill_y < (h - 10)) ? pill_y : (h - 10);
				TEST_ASSERT_TRUE(pill_y + 10 <= h);
				TEST_ASSERT_TRUE(pill_y > ((q.shown - 1) * q.pitch));
			}
		}
	}
}

static void test_serpentine_cells(void) {
	int32_t per = gui_queue_visible(INT32_MAX, 12 * GUI_TILE);
	int32_t col = -1;
	int32_t row = -1;
	const int32_t expect[][3] = {
		{0, 0, 0}, {16, 0, 16}, {17, 1, 16}, {33, 1, 0}, {34, 2, 0}, {50, 2, 16},
	};

	TEST_ASSERT_EQUAL_INT32(17, per);
	for (size_t i = 0; i < (sizeof(expect) / sizeof(expect[0])); i++) {
		gui_serpentine_cell(expect[i][0], per, &col, &row);
		TEST_ASSERT_EQUAL_INT32(expect[i][1], col);
		TEST_ASSERT_EQUAL_INT32(expect[i][2], row);
	}
}

static void test_bay_x(void) {
	TEST_ASSERT_EQUAL_INT32(0, gui_bay_x(0));
	TEST_ASSERT_EQUAL_INT32(128, gui_bay_x(1));
	TEST_ASSERT_EQUAL_INT32(256, gui_bay_x(2));
	TEST_ASSERT_EQUAL_INT32(384, gui_bay_x(3));
	TEST_ASSERT_TRUE(gui_bay_x(3) + (GUI_BAY_TILES * GUI_TILE) <= GUI_VIEW_X + GUI_VIEW_W);
}

static void test_hits_front_most_wins(void) {
	static gui_hits_t hits;
	gui_hit_t hit = {0};

	gui_hits_reset(&hits);
	gui_hits_add(&hits, 10, 10, 16, 16, (uint8_t)GUI_HIT_LANE, 1);
	gui_hits_add(&hits, 10, 21, 16, 16, (uint8_t)GUI_HIT_PAX, 2);	// overlaps the lower rows
	TEST_ASSERT_EQUAL_INT32(2, hits.count);

	TEST_ASSERT_TRUE(gui_hits_find(&hits, 12, 22, &hit));
	TEST_ASSERT_EQUAL_UINT16(2, hit.id);
	TEST_ASSERT_EQUAL_UINT8(GUI_HIT_PAX, hit.kind);
	TEST_ASSERT_TRUE(gui_hits_find(&hits, 12, 20, &hit));
	TEST_ASSERT_EQUAL_UINT16(1, hit.id);

	// Half-open boxes: the right and bottom edges are outside
	TEST_ASSERT_TRUE(gui_hits_find(&hits, 10, 10, &hit));
	TEST_ASSERT_FALSE(gui_hits_find(&hits, 26, 12, &hit));
	TEST_ASSERT_FALSE(gui_hits_find(&hits, 12, 37, &hit));
	TEST_ASSERT_FALSE(gui_hits_find(&hits, 9, 12, &hit));

	gui_hits_reset(&hits);
	TEST_ASSERT_FALSE(gui_hits_find(&hits, 12, 12, &hit));
}

static void test_hits_full_list(void) {
	static gui_hits_t hits;
	gui_hit_t hit = {0};

	gui_hits_reset(&hits);
	for (int32_t i = 0; i < GUI_MAX_HITS + 10; i++) {
		gui_hits_add(&hits, 0, 0, 8, 8, (uint8_t)GUI_HIT_CARD, (uint16_t)i);
	}
	TEST_ASSERT_EQUAL_INT32(GUI_MAX_HITS, hits.count);
	TEST_ASSERT_TRUE(gui_hits_find(&hits, 1, 1, &hit));
	TEST_ASSERT_EQUAL_UINT16(GUI_MAX_HITS - 1, hit.id);
}

static void test_window_scale(void) {
	TEST_ASSERT_EQUAL_INT32(2, gui_window_scale(1280, 720));
	TEST_ASSERT_EQUAL_INT32(2, gui_window_scale(1919, 1079));
	TEST_ASSERT_EQUAL_INT32(3, gui_window_scale(1920, 1080));
	TEST_ASSERT_EQUAL_INT32(1, gui_window_scale(600, 300));
	TEST_ASSERT_EQUAL_INT32(6, gui_window_scale(3840, 2160));
	TEST_ASSERT_EQUAL_INT32(2, gui_window_scale(2000, 720));	// the smaller ratio wins
}

static void test_window_to_canvas(void) {
	int32_t cx = -1;
	int32_t cy = -1;

	// 1280 x 720: exact 2x, no border; the corners and the centre
	TEST_ASSERT_TRUE(gui_window_to_canvas(1280, 720, 0, 0, &cx, &cy));
	TEST_ASSERT_EQUAL_INT32(0, cx);
	TEST_ASSERT_EQUAL_INT32(0, cy);
	TEST_ASSERT_TRUE(gui_window_to_canvas(1280, 720, 1279, 719, &cx, &cy));
	TEST_ASSERT_EQUAL_INT32(639, cx);
	TEST_ASSERT_EQUAL_INT32(359, cy);
	TEST_ASSERT_TRUE(gui_window_to_canvas(1280, 720, 640, 360, &cx, &cy));
	TEST_ASSERT_EQUAL_INT32(320, cx);
	TEST_ASSERT_EQUAL_INT32(180, cy);

	// 1400 x 800: 2x with a 60 px border left and right and 40 px top and bottom
	TEST_ASSERT_TRUE(gui_window_to_canvas(1400, 800, 700, 400, &cx, &cy));
	TEST_ASSERT_EQUAL_INT32(320, cx);
	TEST_ASSERT_EQUAL_INT32(180, cy);
	TEST_ASSERT_TRUE(gui_window_to_canvas(1400, 800, 60, 40, &cx, &cy));
	TEST_ASSERT_EQUAL_INT32(0, cx);
	TEST_ASSERT_EQUAL_INT32(0, cy);
	TEST_ASSERT_TRUE(gui_window_to_canvas(1400, 800, 1339, 759, &cx, &cy));
	TEST_ASSERT_EQUAL_INT32(639, cx);
	TEST_ASSERT_EQUAL_INT32(359, cy);

	// Letterbox: outside the canvas, including one pixel left of it (floor, not truncation)
	TEST_ASSERT_FALSE(gui_window_to_canvas(1400, 800, 59, 400, &cx, &cy));
	TEST_ASSERT_EQUAL_INT32(-1, cx);
	TEST_ASSERT_FALSE(gui_window_to_canvas(1400, 800, 700, 39, &cx, &cy));
	TEST_ASSERT_FALSE(gui_window_to_canvas(1400, 800, 1340, 400, &cx, &cy));
	TEST_ASSERT_FALSE(gui_window_to_canvas(1400, 800, 700, 760, &cx, &cy));
	TEST_ASSERT_FALSE(gui_window_to_canvas(1400, 800, 0, 0, &cx, &cy));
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
	RUN_TEST(test_layout_capacity_table);
	RUN_TEST(test_layout_short_queues);
	RUN_TEST(test_layout_overflow_pill);
	RUN_TEST(test_serpentine_cells);
	RUN_TEST(test_bay_x);
	RUN_TEST(test_hits_front_most_wins);
	RUN_TEST(test_hits_full_list);
	RUN_TEST(test_window_scale);
	RUN_TEST(test_window_to_canvas);
	return UNITY_END();
}
