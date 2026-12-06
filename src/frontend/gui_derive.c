/* Includes ------------------------------------------------------------------*/
#include <stddef.h>

#include "gui_derive.h"


/* Public functions ----------------------------------------------------------*/
// Skeleton stub: replaced by the module's implementation.
int32_t gui_tick_diff(tick_t a, tick_t b) {
	(void)a;
	(void)b;
	return (int32_t)0;
}

void gui_clock_init(gui_clock_t* clock) {
	(void)clock;
}

void gui_clock_observe(gui_clock_t* clock, tick_t tick) {
	(void)clock;
	(void)tick;
}

void gui_format_clock(uint32_t ticks, bool seconds, char* out) {
	(void)ticks;
	(void)seconds;
	(void)out;
}

gui_flight_state_e gui_flight_state(tick_t departure, tick_t now) {
	(void)departure;
	(void)now;
	return (gui_flight_state_e)0;
}

void gui_flight_countdown(tick_t departure, tick_t now, gui_countdown_t* out) {
	(void)departure;
	(void)now;
	(void)out;
}

void gui_flight_label(uint8_t flight_id, char* out) {
	(void)flight_id;
	(void)out;
}

void gui_derive_update(gui_store_t* store, tick_t now) {
	(void)store;
	(void)now;
}

bool gui_flight_stats(const gui_store_t* store, uint8_t slot, gui_flight_stats_t* out) {
	(void)store;
	(void)slot;
	(void)out;
	return false;
}

void gui_bar_split(const uint16_t* counts, int32_t n, int32_t total, int32_t width, int32_t* out_widths) {
	(void)counts;
	(void)n;
	(void)total;
	(void)width;
	(void)out_widths;
}

bool gui_lane_serving(const gui_store_t* store, uint8_t stage, uint8_t lane, tick_t now) {
	(void)store;
	(void)stage;
	(void)lane;
	(void)now;
	return false;
}

bool gui_building_alert(const gui_store_t* store, uint8_t stage, tick_t now) {
	(void)store;
	(void)stage;
	(void)now;
	return false;
}

int32_t gui_derive_banners(const gui_store_t* store, tick_t prev, tick_t now, gui_banner_event_t* out, int32_t max) {
	(void)store;
	(void)prev;
	(void)now;
	(void)out;
	(void)max;
	return (int32_t)0;
}

void gui_banners_init(gui_banners_t* banners) {
	(void)banners;
}

void gui_banners_push(gui_banners_t* banners, const gui_banner_event_t* event) {
	(void)banners;
	(void)event;
}

void gui_banners_update(gui_banners_t* banners, uint32_t dt_ms) {
	(void)banners;
	(void)dt_ms;
}

const gui_banner_event_t* gui_banners_current(const gui_banners_t* banners) {
	(void)banners;
	return NULL;
}

void gui_flow_init(gui_flow_t* flow) {
	(void)flow;
}

void gui_flow_sample(gui_flow_t* flow, const uint32_t* exits, uint32_t now_ms) {
	(void)flow;
	(void)exits;
	(void)now_ms;
}

float gui_flow_rate(const gui_flow_t* flow, int32_t concourse) {
	(void)flow;
	(void)concourse;
	return (float)0;
}
