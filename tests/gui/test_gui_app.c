#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "gfx_backend.h"
#include "gui_hud.h"
#include "gui_views.h"
#include "gui_app.h"


/* Fakes ---------------------------------------------------------------------*/
// gui_app.c reads keys and the mouse and frames the drawing; these stand in for raylib
static bool fake_keys[GFX_KEY_COUNT];
static int32_t fake_fullscreen_toggles;
static int32_t fake_frames;
static int32_t fake_view_draws;
static int32_t fake_hud_draws;

bool gfx_key_pressed(gfx_key_e key) {
	return fake_keys[key];
}

bool gfx_mouse(int32_t* x, int32_t* y) {
	*x = -1;
	*y = -1;
	return false;
}

bool gfx_mouse_clicked(void) {
	return false;
}

void gfx_toggle_fullscreen(void) {
	fake_fullscreen_toggles++;
}

void gfx_frame_begin(uint32_t colour) {
	(void)colour;
	fake_frames++;
}

void gfx_frame_end(void) {
}

void gui_view_draw(gui_app_t* app) {
	(void)app;
	fake_view_draws++;
}

void gui_hud_draw(gui_app_t* app) {
	(void)app;
	fake_hud_draws++;
}


/* Test fixtures -------------------------------------------------------------*/
static gui_app_t app;		// large: not on the stack

void setUp(void) {
	(void)memset(fake_keys, 0, sizeof(fake_keys));
	fake_fullscreen_toggles = 0;
	fake_frames = 0;
	fake_view_draws = 0;
	fake_hud_draws = 0;
	gui_app_init(&app);
}

void tearDown(void) {
}

/**
 * @brief Presses one key for one call of gui_app_input().
 *
 * @param key: the key
 */
static void press(gfx_key_e key) {
	fake_keys[key] = true;
	gui_app_input(&app);
	fake_keys[key] = false;
}


/* Tests ---------------------------------------------------------------------*/
static void test_init_is_empty_map_and_lost(void) {
	TEST_ASSERT_EQUAL(GUI_VIEW_MAP, app.view);
	TEST_ASSERT_EQUAL(GUI_LINK_LOST, app.link_state);
	TEST_ASSERT_FALSE(app.link.seen);
	TEST_ASSERT_FALSE(app.pin_valid);
	TEST_ASSERT_FALSE(app.hover_valid);
	TEST_ASSERT_EQUAL_UINT8(0, app.highlight);
	TEST_ASSERT_EQUAL_INT32(0, app.hits.count);
}

static void test_set_view_refuses_disabled_views(void) {
	gui_app_set_view(&app, GUI_VIEW_GATE);
	TEST_ASSERT_EQUAL(GUI_VIEW_GATE, app.view);

	gui_app_set_view(&app, GUI_VIEW_AIRFIELD);
	TEST_ASSERT_EQUAL(GUI_VIEW_GATE, app.view);
	gui_app_set_view(&app, GUI_VIEW_ARRIVALS);
	TEST_ASSERT_EQUAL(GUI_VIEW_GATE, app.view);
	gui_app_set_view(&app, GUI_VIEW_COUNT);
	TEST_ASSERT_EQUAL(GUI_VIEW_GATE, app.view);

	// Capabilities from the last snapshot enable their views.
	app.store.aircraft_capable = true;
	gui_app_set_view(&app, GUI_VIEW_AIRFIELD);
	TEST_ASSERT_EQUAL(GUI_VIEW_AIRFIELD, app.view);
	gui_app_set_view(&app, GUI_VIEW_ARRIVALS);
	TEST_ASSERT_EQUAL(GUI_VIEW_AIRFIELD, app.view);

	app.store.arrivals_capable = true;
	gui_app_set_view(&app, GUI_VIEW_ARRIVALS);
	TEST_ASSERT_EQUAL(GUI_VIEW_ARRIVALS, app.view);
}

static void test_view_keys_and_tab(void) {
	press(GFX_KEY_3);
	TEST_ASSERT_EQUAL(GUI_VIEW_PASSPORT, app.view);

	// 6 and 7 are disabled
	press(GFX_KEY_6);
	TEST_ASSERT_EQUAL(GUI_VIEW_PASSPORT, app.view);
	press(GFX_KEY_7);
	TEST_ASSERT_EQUAL(GUI_VIEW_PASSPORT, app.view);

	// Tab cycles views 1-5 and wraps from the gate view to the map
	press(GFX_KEY_TAB);
	TEST_ASSERT_EQUAL(GUI_VIEW_SECURITY, app.view);
	press(GFX_KEY_TAB);
	TEST_ASSERT_EQUAL(GUI_VIEW_GATE, app.view);
	press(GFX_KEY_TAB);
	TEST_ASSERT_EQUAL(GUI_VIEW_MAP, app.view);
}

static void test_function_keys_toggle_highlight_and_flags(void) {
	press(GFX_KEY_F2);
	TEST_ASSERT_EQUAL_UINT8(0x02, app.highlight);
	press(GFX_KEY_F4);
	TEST_ASSERT_EQUAL_UINT8(0x0A, app.highlight);
	press(GFX_KEY_F2);
	TEST_ASSERT_EQUAL_UINT8(0x08, app.highlight);

	press(GFX_KEY_G);
	TEST_ASSERT_TRUE(app.show_lane_ids);
	press(GFX_KEY_H);
	TEST_ASSERT_TRUE(app.show_help);
	press(GFX_KEY_F11);
	TEST_ASSERT_EQUAL_INT32(1, fake_fullscreen_toggles);
}

static void test_escape_closes_help_then_unpins_then_returns_to_map(void) {
	gui_app_set_view(&app, GUI_VIEW_SECURITY);
	app.show_help = true;
	app.pin_valid = true;

	press(GFX_KEY_ESCAPE);
	TEST_ASSERT_FALSE(app.show_help);
	TEST_ASSERT_TRUE(app.pin_valid);

	press(GFX_KEY_ESCAPE);
	TEST_ASSERT_FALSE(app.pin_valid);
	TEST_ASSERT_EQUAL(GUI_VIEW_SECURITY, app.view);

	press(GFX_KEY_ESCAPE);
	TEST_ASSERT_EQUAL(GUI_VIEW_MAP, app.view);
}

static void test_escape_clears_the_highlight_with_the_pin(void) {
	gui_app_set_view(&app, GUI_VIEW_GATE);
	app.highlight = 0x05;

	// A highlight alone is a selection: cleared before the view changes
	press(GFX_KEY_ESCAPE);
	TEST_ASSERT_EQUAL_UINT8(0x00, app.highlight);
	TEST_ASSERT_EQUAL(GUI_VIEW_GATE, app.view);

	// Pin and highlight go together
	app.pin_valid = true;
	app.highlight = 0x02;
	gui_app_escape(&app);
	TEST_ASSERT_FALSE(app.pin_valid);
	TEST_ASSERT_EQUAL_UINT8(0x00, app.highlight);
	TEST_ASSERT_EQUAL(GUI_VIEW_GATE, app.view);

	gui_app_escape(&app);
	TEST_ASSERT_EQUAL(GUI_VIEW_MAP, app.view);
}

static void test_tab_clears_the_selection_first(void) {
	gui_app_set_view(&app, GUI_VIEW_PASSPORT);
	app.pin_valid = true;
	app.highlight = 0x08;

	press(GFX_KEY_TAB);
	TEST_ASSERT_FALSE(app.pin_valid);
	TEST_ASSERT_EQUAL_UINT8(0x00, app.highlight);
	TEST_ASSERT_EQUAL(GUI_VIEW_PASSPORT, app.view);

	press(GFX_KEY_TAB);
	TEST_ASSERT_EQUAL(GUI_VIEW_SECURITY, app.view);

	// A pin alone, then a highlight alone
	app.pin_valid = true;
	gui_app_tab(&app);
	TEST_ASSERT_FALSE(app.pin_valid);
	TEST_ASSERT_EQUAL(GUI_VIEW_SECURITY, app.view);
	app.highlight = 0x01;
	gui_app_tab(&app);
	TEST_ASSERT_EQUAL_UINT8(0x00, app.highlight);
	TEST_ASSERT_EQUAL(GUI_VIEW_SECURITY, app.view);
	gui_app_tab(&app);
	TEST_ASSERT_EQUAL(GUI_VIEW_GATE, app.view);
}

/**
 * @brief Shows a displayed tick: a packet of that tick and a frame at the same real time.
 *
 * @param tick: the tick
 * @param ms: real time
 */
static void frame_at(tick_t tick, uint32_t ms) {
	gui_link_packet(&app.link, tick, false, ms);
	gui_app_update(&app, ms, 0);		// no real time passes: the banner is never retired
}

static void test_banner_fires_once_when_the_tick_moves_back(void) {
	// Flight 7 (gate 2) closes check-in at tick 140
	gui_flight_t* f = &app.store.flights[0];
	f->used = true;
	f->id = 7;
	f->departure = (tick_t)(140 + GUI_T_CHECKIN_CLOSE);
	f->assigned = true;
	f->group = 1;
	f->gate = 2;

	frame_at(100, 0);
	TEST_ASSERT_EQUAL_INT32(0, app.banners.count);

	frame_at(150, 10);					// crosses the deadline
	TEST_ASSERT_EQUAL_INT32(1, app.banners.count);
	TEST_ASSERT_EQUAL_STRING("FL007 CHECK-IN CLOSED", gui_banners_current(&app.banners)->text);

	frame_at(120, 20);					// moved back: still shown, not dropped
	TEST_ASSERT_EQUAL_UINT16(120, app.now);
	TEST_ASSERT_EQUAL_INT32(1, app.banners.count);

	frame_at(160, 30);					// forward again across the deadline: not fired twice
	TEST_ASSERT_EQUAL_UINT16(160, app.now);
	TEST_ASSERT_EQUAL_INT32(1, app.banners.count);
	TEST_ASSERT_EQUAL_STRING("FL007 CHECK-IN CLOSED", gui_banners_current(&app.banners)->text);
}

static void test_banner_dropped_once_its_event_has_passed(void) {
	// Flight 7 (gate 2) closes check-in at tick 140 and opens boarding 20 minutes later
	gui_flight_t* f = &app.store.flights[0];
	f->used = true;
	f->id = 7;
	f->departure = (tick_t)(140 + GUI_T_CHECKIN_CLOSE);
	f->assigned = true;
	f->gate = 2;

	frame_at(130, 0);
	frame_at(150, 10);
	TEST_ASSERT_EQUAL_INT32(1, app.banners.count);

	// Boarding has opened: "CHECK-IN CLOSED" has passed and goes, before its time is up
	frame_at((tick_t)(140 + GUI_T_CHECKIN_CLOSE - GUI_T_BOARD_OPEN), 20);
	TEST_ASSERT_EQUAL_INT32(0, app.banners.count);
	TEST_ASSERT_NULL(gui_banners_current(&app.banners));
}

static void test_click_tab_and_building_open_views(void) {
	gui_hits_add(&app.hits, 130, 5, 40, 22, GUI_HIT_TAB, GUI_VIEW_CHECKIN);
	gui_hits_add(&app.hits, 240, 64, 80, 240, GUI_HIT_BUILDING, GUI_VIEW_SECURITY);

	gui_app_click(&app, 131, 6);
	TEST_ASSERT_EQUAL(GUI_VIEW_CHECKIN, app.view);
	gui_app_click(&app, 300, 100);
	TEST_ASSERT_EQUAL(GUI_VIEW_SECURITY, app.view);
}

static void test_click_card_toggles_its_highlight_bit(void) {
	gui_hits_add(&app.hits, 498, 110, 140, 72, GUI_HIT_CARD, 1);

	gui_app_click(&app, 500, 120);
	TEST_ASSERT_EQUAL_UINT8(0x02, app.highlight);
	gui_app_click(&app, 500, 120);
	TEST_ASSERT_EQUAL_UINT8(0x00, app.highlight);
}

static void test_click_pins_and_unpins(void) {
	gui_hits_add(&app.hits, 10, 100, 16, 16, GUI_HIT_LANE, (2u << 8) | 1u);
	gui_hits_add(&app.hits, 10, 100, 16, 16, GUI_HIT_PAX, 42);	// front-most
	gui_hits_add(&app.hits, 60, 100, 16, 64, GUI_HIT_LANE, (2u << 8) | 3u);

	// A passenger pins the inspector
	gui_app_click(&app, 12, 104);
	TEST_ASSERT_TRUE(app.pin_valid);
	TEST_ASSERT_EQUAL_UINT8(GUI_HIT_PAX, app.pin.kind);
	TEST_ASSERT_EQUAL_UINT16(42, app.pin.id);

	// Another item moves the pin
	gui_app_click(&app, 62, 140);
	TEST_ASSERT_TRUE(app.pin_valid);
	TEST_ASSERT_EQUAL_UINT8(GUI_HIT_LANE, app.pin.kind);
	TEST_ASSERT_EQUAL_UINT16((2u << 8) | 3u, app.pin.id);

	// The pinned item again unpins it
	gui_app_click(&app, 62, 150);
	TEST_ASSERT_FALSE(app.pin_valid);

	// So does clicking nothing
	gui_app_click(&app, 12, 104);
	TEST_ASSERT_TRUE(app.pin_valid);
	gui_app_click(&app, 400, 300);
	TEST_ASSERT_FALSE(app.pin_valid);
}

static void test_hover(void) {
	gui_hits_add(&app.hits, 10, 100, 16, 16, GUI_HIT_PAX, 7);

	gui_app_hover(&app, 12, 104, true);
	TEST_ASSERT_TRUE(app.hover_valid);
	TEST_ASSERT_EQUAL_UINT16(7, app.hover.id);

	gui_app_hover(&app, 200, 104, true);
	TEST_ASSERT_FALSE(app.hover_valid);

	gui_app_hover(&app, 12, 104, false);
	TEST_ASSERT_FALSE(app.hover_valid);
}

static void test_lost_link_freezes_at_the_last_received_tick(void) {
	gui_link_packet(&app.link, 1000, true, 0);

	gui_app_update(&app, 0, 20);
	TEST_ASSERT_EQUAL(GUI_LINK_LIVE, app.link_state);
	TEST_ASSERT_EQUAL_UINT16(1000, app.now);

	// Live: extrapolated (0.16 tick per ms at 80x)
	gui_app_update(&app, 90, 20);
	TEST_ASSERT_EQUAL(GUI_LINK_LIVE, app.link_state);
	TEST_ASSERT_EQUAL_UINT16(1014, app.now);
	TEST_ASSERT_EQUAL_UINT32(1014, app.clock.ticks);

	// Lost: exactly the last received tick, and the clock reads it too
	gui_app_update(&app, GUI_LOST_MS, 20);
	TEST_ASSERT_EQUAL(GUI_LINK_LOST, app.link_state);
	TEST_ASSERT_EQUAL_UINT16(1000, app.now);
	TEST_ASSERT_EQUAL_UINT32(1000, app.clock.ticks);

	gui_app_update(&app, 100000, 20);
	TEST_ASSERT_EQUAL_UINT16(1000, app.now);
	TEST_ASSERT_EQUAL_UINT32(1000, app.clock.ticks);

	// A new packet brings it back
	gui_link_packet(&app.link, 1100, true, 100010);
	gui_app_update(&app, 100010, 20);
	TEST_ASSERT_EQUAL(GUI_LINK_LIVE, app.link_state);
	TEST_ASSERT_EQUAL_UINT16(1100, app.now);
	TEST_ASSERT_EQUAL_UINT32(1100, app.clock.ticks);
}

static void test_stalled_link_freezes_at_the_last_received_tick(void) {
	for (uint32_t t = 0; t <= GUI_STALL_MS; t += GUI_HEARTBEAT_MS) {
		gui_link_packet(&app.link, 500, false, t);
		gui_app_update(&app, t, 20);
	}

	TEST_ASSERT_EQUAL(GUI_LINK_STALLED, app.link_state);
	TEST_ASSERT_EQUAL_UINT16(500, app.now);
	TEST_ASSERT_EQUAL_UINT32(500, app.clock.ticks);
}

static void test_no_clock_before_any_packet(void) {
	gui_app_update(&app, 5000, 20);

	TEST_ASSERT_EQUAL(GUI_LINK_LOST, app.link_state);
	TEST_ASSERT_FALSE(app.clock.started);
	TEST_ASSERT_EQUAL_UINT16(0, app.now);
}

static void test_flash_follows_the_displayed_tick(void) {
	// 1 Hz at 80x: 80 ticks on, 80 ticks off
	app.clock.ticks = 0;
	TEST_ASSERT_TRUE(gui_app_flash_on(&app));
	app.clock.ticks = 79;
	TEST_ASSERT_TRUE(gui_app_flash_on(&app));
	app.clock.ticks = 80;
	TEST_ASSERT_FALSE(gui_app_flash_on(&app));
	app.clock.ticks = 160;
	TEST_ASSERT_TRUE(gui_app_flash_on(&app));
}

static void test_chevrons_stand_still_when_idle(void) {
	app.chevron[0] = 5.0f;
	gui_app_update(&app, 0, 20);

	for (int32_t c = 0; c < GUI_FLOW_STAGES; c++) {
		TEST_ASSERT_EQUAL_FLOAT(0.0f, app.chevron[c]);
	}
}

static void test_chevrons_scroll_with_the_flow_and_wrap(void) {
	// Ten exits per second out of check-in, sampled over one second
	for (uint32_t t = 0; t <= 2000; t += 20) {
		app.store.exits[GUI_STAGE_CHECKIN] = t / 100u;
		gui_app_update(&app, t, 20);
		TEST_ASSERT_TRUE(app.chevron[0] >= 0.0f);
		TEST_ASSERT_TRUE(app.chevron[0] < (float)GUI_CHEVRON_PERIOD);
	}

	TEST_ASSERT_TRUE(gui_flow_rate(&app.flow, 0) > 0.0f);
	TEST_ASSERT_EQUAL_FLOAT(0.0f, app.chevron[1]);
	TEST_ASSERT_EQUAL_FLOAT(0.0f, app.chevron[2]);
}

static void test_draw_rebuilds_the_hit_list(void) {
	gui_hits_add(&app.hits, 0, 0, 10, 10, GUI_HIT_TAB, 0);

	gui_app_draw(&app);

	TEST_ASSERT_EQUAL_INT32(0, app.hits.count);		// the fakes register nothing
	TEST_ASSERT_EQUAL_INT32(1, fake_frames);
	TEST_ASSERT_EQUAL_INT32(1, fake_view_draws);
	TEST_ASSERT_EQUAL_INT32(1, fake_hud_draws);
}


int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_init_is_empty_map_and_lost);
	RUN_TEST(test_set_view_refuses_disabled_views);
	RUN_TEST(test_view_keys_and_tab);
	RUN_TEST(test_function_keys_toggle_highlight_and_flags);
	RUN_TEST(test_escape_closes_help_then_unpins_then_returns_to_map);
	RUN_TEST(test_escape_clears_the_highlight_with_the_pin);
	RUN_TEST(test_tab_clears_the_selection_first);
	RUN_TEST(test_banner_fires_once_when_the_tick_moves_back);
	RUN_TEST(test_banner_dropped_once_its_event_has_passed);
	RUN_TEST(test_click_tab_and_building_open_views);
	RUN_TEST(test_click_card_toggles_its_highlight_bit);
	RUN_TEST(test_click_pins_and_unpins);
	RUN_TEST(test_hover);
	RUN_TEST(test_lost_link_freezes_at_the_last_received_tick);
	RUN_TEST(test_stalled_link_freezes_at_the_last_received_tick);
	RUN_TEST(test_no_clock_before_any_packet);
	RUN_TEST(test_flash_follows_the_displayed_tick);
	RUN_TEST(test_chevrons_stand_still_when_idle);
	RUN_TEST(test_chevrons_scroll_with_the_flow_and_wrap);
	RUN_TEST(test_draw_rebuilds_the_hit_list);
	return UNITY_END();
}
