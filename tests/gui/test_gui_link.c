#include <stdbool.h>
#include <stdint.h>

#include "unity.h"
#include "gui_link.h"


/* Test fixtures -------------------------------------------------------------*/
static gui_link_t link;

void setUp(void) {
	gui_link_init(&link);
}

void tearDown(void) {
}


/* Tests ---------------------------------------------------------------------*/
static void test_lost_before_any_packet(void) {
	TEST_ASSERT_FALSE(link.seen);
	TEST_ASSERT_EQUAL(GUI_LINK_LOST, gui_link_state(&link, 0));
	TEST_ASSERT_EQUAL(GUI_LINK_LOST, gui_link_state(&link, 123456));
	TEST_ASSERT_EQUAL_UINT16(0, gui_link_tick(&link, 123456));
}

static void test_live_after_one_packet(void) {
	gui_link_packet(&link, 500, false, 1000);

	TEST_ASSERT_EQUAL(GUI_LINK_LIVE, gui_link_state(&link, 1000));
	TEST_ASSERT_EQUAL(GUI_LINK_LIVE, gui_link_state(&link, 1000 + GUI_LOST_MS - 1));
	TEST_ASSERT_EQUAL_UINT16(500, gui_link_tick(&link, 1000));
}

static void test_lost_after_silence(void) {
	gui_link_packet(&link, 500, false, 1000);

	TEST_ASSERT_EQUAL(GUI_LINK_LOST, gui_link_state(&link, 1000 + GUI_LOST_MS));
	TEST_ASSERT_EQUAL(GUI_LINK_LOST, gui_link_state(&link, 1000 + 10 * GUI_LOST_MS));

	// Any packet brings it back
	gui_link_packet(&link, 600, false, 5000);
	TEST_ASSERT_EQUAL(GUI_LINK_LIVE, gui_link_state(&link, 5000));
}

static void test_stalled_when_the_tick_does_not_change(void) {
	// Heartbeats keep coming but carry the same tick
	for (uint32_t t = 1000; t <= 1000 + GUI_STALL_MS; t += GUI_HEARTBEAT_MS) {
		gui_link_packet(&link, 700, false, t);
		if (t - 1000 < GUI_STALL_MS) {
			TEST_ASSERT_EQUAL(GUI_LINK_LIVE, gui_link_state(&link, t));
		}
	}

	TEST_ASSERT_EQUAL(GUI_LINK_STALLED, gui_link_state(&link, 1000 + GUI_STALL_MS));

	// The tick moves again
	gui_link_packet(&link, 701, false, 1000 + GUI_STALL_MS + 50);
	TEST_ASSERT_EQUAL(GUI_LINK_LIVE, gui_link_state(&link, 1000 + GUI_STALL_MS + 50));
}

static void test_lost_wins_over_stalled(void) {
	gui_link_packet(&link, 700, false, 1000);

	TEST_ASSERT_EQUAL(GUI_LINK_LOST, gui_link_state(&link, 1000 + GUI_LOST_MS + GUI_STALL_MS));
}

static void test_tick_extrapolated_at_simulation_speed_and_capped(void) {
	gui_link_packet(&link, 1000, false, 2000);

	// 80 x: 0.16 tick per real millisecond
	TEST_ASSERT_EQUAL_UINT16(1000, gui_link_tick(&link, 2000));
	TEST_ASSERT_EQUAL_UINT16(1008, gui_link_tick(&link, 2050));
	TEST_ASSERT_EQUAL_UINT16(1016, gui_link_tick(&link, 2000 + GUI_EXTRAPOLATE_MS));

	// Frozen beyond the cap, so a stalled or lost back end does not run ahead
	TEST_ASSERT_EQUAL_UINT16(1016, gui_link_tick(&link, 2000 + GUI_EXTRAPOLATE_MS + 1));
	TEST_ASSERT_EQUAL_UINT16(1016, gui_link_tick(&link, 2000 + 60000));
}

static void test_extrapolation_starts_when_the_tick_last_changed(void) {
	gui_link_packet(&link, 1000, false, 2000);
	gui_link_packet(&link, 1000, false, 2050);	// a heartbeat with the same tick

	// Counted from 2000 (the change), not from 2050 (the last packet)
	TEST_ASSERT_EQUAL_UINT16(1012, gui_link_tick(&link, 2075));
	TEST_ASSERT_EQUAL_UINT16(1016, gui_link_tick(&link, 2150));
}

static void test_tick_wraps(void) {
	gui_link_packet(&link, 0xFFFA, false, 2000);

	TEST_ASSERT_EQUAL_UINT16(0x000A, gui_link_tick(&link, 2000 + GUI_EXTRAPOLATE_MS));

	// A wrapped tick is a change, so the link stays live
	gui_link_packet(&link, 0x0002, false, 2000 + GUI_STALL_MS - 10);
	TEST_ASSERT_EQUAL(GUI_LINK_LIVE, gui_link_state(&link, 2000 + GUI_STALL_MS + 10));
}

static void test_millisecond_counter_wraps(void) {
	uint32_t before = 0xFFFFFFFFu - 20u;

	gui_link_packet(&link, 300, false, before);

	TEST_ASSERT_EQUAL(GUI_LINK_LIVE, gui_link_state(&link, 30));		// 51 ms later
	TEST_ASSERT_EQUAL_UINT16(308, gui_link_tick(&link, 29));			// 50 ms later
	TEST_ASSERT_EQUAL(GUI_LINK_LOST, gui_link_state(&link, GUI_LOST_MS));
	TEST_ASSERT_EQUAL_UINT16(316, gui_link_tick(&link, GUI_LOST_MS));
}

static void test_packet_stamped_after_the_query_counts_as_now(void) {
	gui_link_packet(&link, 300, false, 5000);

	TEST_ASSERT_EQUAL(GUI_LINK_LIVE, gui_link_state(&link, 4990));
	TEST_ASSERT_EQUAL_UINT16(300, gui_link_tick(&link, 4990));
}

static void test_sim_flag_follows_the_last_packet(void) {
	gui_link_packet(&link, 1, true, 100);
	TEST_ASSERT_TRUE(link.sim);

	gui_link_packet(&link, 2, false, 150);
	TEST_ASSERT_FALSE(link.sim);

	gui_link_packet(&link, 3, true, 200);
	TEST_ASSERT_TRUE(link.sim);
}


int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_lost_before_any_packet);
	RUN_TEST(test_live_after_one_packet);
	RUN_TEST(test_lost_after_silence);
	RUN_TEST(test_stalled_when_the_tick_does_not_change);
	RUN_TEST(test_lost_wins_over_stalled);
	RUN_TEST(test_tick_extrapolated_at_simulation_speed_and_capped);
	RUN_TEST(test_extrapolation_starts_when_the_tick_last_changed);
	RUN_TEST(test_tick_wraps);
	RUN_TEST(test_millisecond_counter_wraps);
	RUN_TEST(test_packet_stamped_after_the_query_counts_as_now);
	RUN_TEST(test_sim_flag_follows_the_last_packet);
	return UNITY_END();
}
