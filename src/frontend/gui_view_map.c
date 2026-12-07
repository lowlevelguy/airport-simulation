/* Includes ------------------------------------------------------------------*/
#include <stdio.h>

#include "gfx_backend.h"
#include "gui_draw.h"
#include "gui_font.h"
#include "gui_layout.h"
#include "gui_palette.h"
#include "gui_view_common.h"
#include "gui_views.h"


/* Macros --------------------------------------------------------------------*/
#ifndef BUILD_TESTING
#define STATIC static
#else
#define STATIC
#endif

#define MAP_BUILDINGS			4
#define MAP_BUILDING_ROW		2		// buildings span rows 2..16
#define MAP_BUILDING_ROWS		15
#define MAP_BAR_H				172		// 2 px per passenger: 86 passengers
#define MAP_BAR_PX_PER_PAX		2
#define MAP_BAR_TICK			20		// a tick every 10 passengers
#define MAP_SEGMENTS			5		// tag slots 0..3, then the unknown flight
#define MAP_CONCOURSES			3
#define MAP_CHEVRONS			3		// per concourse
#define MAP_CHEVRON_TRAVEL		11		// px a chevron scrolls before it wraps
#define MAP_APRON_COL			27
#define MAP_STAND_TILES			4


/* Private types -------------------------------------------------------------*/
typedef struct {
	const char* name;
	int32_t tx;					// first tile column
	int32_t tw;					// width in tiles
	gui_view_e view;			// interior view it opens
	uint8_t alert_stage;		// stage of its alert badge (GUI_STAGE_COUNT: none)
	int32_t bars;				// lane bars
	int32_t bar_w;
	int32_t gap;
	int32_t group;				// bars per group, separated by 4 px (0: no groups)
} map_building_t;


/* Private variables ---------------------------------------------------------*/
// Geometry of view_map() in .agents/tools/gui_mockup.py
STATIC const map_building_t map_buildings[MAP_BUILDINGS] = {
	{"1 CHECK-IN", 2, 6, GUI_VIEW_CHECKIN, (uint8_t)GUI_STAGE_CHECKIN, 12, 5, 1, 3},
	{"2 PASSPORT", 9, 5, GUI_VIEW_PASSPORT, (uint8_t)GUI_STAGE_PASSPORT, 6, 8, 4, 0},
	{"3 SECURITY", 15, 5, GUI_VIEW_SECURITY, (uint8_t)GUI_STAGE_SECURITY, 4, 8, 4, 0},
	{"4 GATES", 21, 6, GUI_VIEW_GATE, (uint8_t)GUI_STAGE_COUNT, 8, 5, 3, 2},
};

STATIC const int32_t map_concourse_tx[MAP_CONCOURSES] = {8, 14, 20};


/* Private functions ---------------------------------------------------------*/
/**
 * @brief The lane a bar of a building shows.
 *
 * @param b: building 0..3
 * @param bar: bar index
 * @param stage: its stage
 * @param lane: its lane
 */
STATIC void map_bar_lane(int32_t b, int32_t bar, uint8_t* stage, uint8_t* lane) {
	switch (b) {
	case 0:
		*stage = (uint8_t)GUI_STAGE_CHECKIN;
		*lane = (uint8_t)bar;
		break;
	case 1:
		*stage = (uint8_t)GUI_STAGE_PASSPORT;
		*lane = (uint8_t)bar;
		break;
	case 2:
		*stage = (uint8_t)GUI_STAGE_SECURITY;
		*lane = (uint8_t)bar;
		break;
	default:	// gates: per gate, its boarding queue then its waiting area
		*stage = ((bar % 2) == 0) ? (uint8_t)GUI_STAGE_BOARDING : (uint8_t)GUI_STAGE_LOUNGE;
		*lane = (uint8_t)(bar / 2);
		break;
	}
}

/**
 * @brief Draws one lane as a vertical bar stacked by flight (slot order, the unknown flight
 * last), 2 px per passenger with a tick every 10, a cap when it is full, and its server LED.
 *
 * @param app: the state
 * @param lx: left edge of the bar interior
 * @param y0: top edge of the building
 * @param bw: bar width
 * @param stage: the lane's stage
 * @param lane: the lane
 *
 * @return passengers in the lane
 */
STATIC int32_t map_bar(const gui_app_t* app, int32_t lx, int32_t y0, int32_t bw, uint8_t stage,
	uint8_t lane) {
	const gui_store_t* store = &app->store;
	const gui_lane_t* l = gui_store_lane(store, stage, lane);
	int32_t counts[MAP_SEGMENTS] = {0};
	int32_t base = y0 + (MAP_BUILDING_ROWS * GUI_TILE) - 24;
	int32_t n = (l != NULL) ? (int32_t)l->count : 0;

	if (stage != (uint8_t)GUI_STAGE_LOUNGE) {	// the waiting area has no server
		gui_draw_led(lx + (bw / 2) - 1, y0 + GUI_TILE + 8, 3,
			gui_lane_serving(store, stage, lane, app->now));
	}

	gui_draw_box(lx - 1, base - MAP_BAR_H - 1, bw + 2, MAP_BAR_H + 2, GUI_INK);
	for (int32_t t = MAP_BAR_TICK; t < MAP_BAR_H; t += MAP_BAR_TICK) {
		gfx_rect(lx - 1, base - t, 2, 1, GUI_SLATE_L);
	}

	for (int32_t i = 0; i < n; i++) {
		uint8_t slot = store->pax[l->pax[i]].slot;
		counts[(slot < 4u) ? slot : 4u]++;
	}

	int32_t cy = base;
	for (int32_t s = 0; s < MAP_SEGMENTS; s++) {
		int32_t h = counts[s] * MAP_BAR_PX_PER_PAX;
		int32_t room = cy - (base - MAP_BAR_H);
		if (h > room) {
			h = room;
		}
		if (h > 0) {
			gfx_rect(lx, cy - h, bw, h, gui_livery((s < 4) ? (uint8_t)s : GUI_SLOT_UNKNOWN));
			cy -= h;
		}
	}

	if ((n * MAP_BAR_PX_PER_PAX) > MAP_BAR_H) {	// full: a Cream cap at the top
		int32_t cx = lx + (bw / 2);
		int32_t top = base - MAP_BAR_H;
		gfx_rect(cx, top, 1, 1, GUI_CREAM);
		gfx_rect(cx - 1, top + 1, 3, 1, GUI_CREAM);
		gfx_rect(cx - 2, top + 2, 5, 1, GUI_CREAM);
	}

	return n;
}

/**
 * @brief Draws a building: roof, header band, lane bars with their LEDs, the pending total, the
 * alert badge, and its hit box.
 *
 * @param app: the state
 * @param b: building 0..3
 */
STATIC void map_building(gui_app_t* app, int32_t b) {
	const map_building_t* spec = &map_buildings[b];
	int32_t x0 = gui_view_tx(spec->tx);
	int32_t y0 = gui_view_ty(MAP_BUILDING_ROW);
	int32_t w = spec->tw * GUI_TILE;
	int32_t total = 0;
	char text[12];

	gui_draw_box(x0, y0, w, MAP_BUILDING_ROWS * GUI_TILE, GUI_SLATE_M);
	gfx_rect(x0 + 2, y0 + 2, w - 4, GUI_TILE, GUI_SLATE_D);
	gfx_text(x0 + 6, y0 + 6, spec->name, GUI_CREAM);

	for (int32_t bar = 0; bar < spec->bars; bar++) {
		uint8_t stage = 0u;
		uint8_t lane = 0u;
		int32_t lx = x0 + 8 + (bar * (spec->bar_w + spec->gap));
		if (spec->group > 0) {
			lx += (bar / spec->group) * 4;
		}
		map_bar_lane(b, bar, &stage, &lane);
		total += map_bar(app, lx, y0, spec->bar_w, stage, lane);
	}

	// Pending total on a Slate Dark plate (Cream on Slate Mid is not a text pair)
	(void)snprintf(text, sizeof(text), "Q %d", (int)total);
	int32_t ty = y0 + (MAP_BUILDING_ROWS * GUI_TILE) - 16;
	gfx_rect(x0 + 4, ty - 2, gui_text_width(text) + 3, 11, GUI_SLATE_D);
	gfx_text(x0 + 6, ty, text, GUI_CREAM);

	if ((spec->alert_stage < (uint8_t)GUI_STAGE_COUNT)
		&& (gui_building_alert(&app->store, spec->alert_stage, app->now) == true)
		&& (gui_view_blink(app->now) == true)) {
		(void)gui_draw_pill(x0 + w - 14, y0 - 12, "!", GUI_ALERT_FILL, GUI_CREAM);
	}

	gui_hits_add(&app->hits, x0, y0, w, MAP_BUILDING_ROWS * GUI_TILE, (uint8_t)GUI_HIT_BUILDING,
		(uint16_t)spec->view);
}

/**
 * @brief Draws a concourse with its flow chevrons, scrolled by the measured throughput.
 *
 * @param app: the state
 * @param c: concourse 0..2
 */
STATIC void map_concourse(const gui_app_t* app, int32_t c) {
	int32_t x0 = gui_view_tx(map_concourse_tx[c]);
	int32_t y0 = gui_view_ty(8);
	float phase = app->chevron[c];
	int32_t shift = 0;

	// The phase runs over GUI_CHEVRON_PERIOD px; scaled onto the travel so the wrap is seamless
	if (phase > 0.0f) {
		shift = ((int32_t)phase * MAP_CHEVRON_TRAVEL) / GUI_CHEVRON_PERIOD;
	}

	gfx_rect(x0, y0, GUI_TILE, 3 * GUI_TILE, GUI_CORRIDOR);
	for (int32_t i = 0; i < MAP_CHEVRONS; i++) {	// idle (phase 0): at x0 + 5, standing still
		gui_draw_chevron(x0 + ((5 + shift) % MAP_CHEVRON_TRAVEL), y0 + 6 + (i * GUI_TILE),
			GUI_CREAM);
	}
}

/**
 * @brief Draws the four stands of the apron. Scenery (frontend-plan.md 5.2): no aircraft is on
 * the wire, so a plane is parked while its gate's slot holds a flight, and nothing about it is
 * claimed.
 *
 * @param app: the state
 */
STATIC void map_apron(const gui_app_t* app) {
	char label[8];

	for (int32_t k = 0; k < GUI_GATES; k++) {
		int32_t x0 = gui_view_tx(MAP_APRON_COL);
		int32_t y0 = gui_view_ty(MAP_BUILDING_ROW + (k * MAP_STAND_TILES));
		int32_t fi = gui_store_flight_at_gate(&app->store, (uint8_t)k);

		gui_draw_jetway(x0, y0 + 8, GUI_TILE, 8);
		if (fi >= 0) {
			gui_draw_plane(x0 + GUI_TILE, y0 + 4, (uint8_t)k);
			gui_flight_label(app->store.flights[fi].id, label);
			(void)gui_draw_pill(x0 + 2, y0 + 39, label, GUI_INK, GUI_CREAM);
			gui_view_highlight_box(app, (uint8_t)k, x0 + 2, y0 + 2, 60, 50);
		}
	}
}


/* Public functions ----------------------------------------------------------*/
void gui_view_map(gui_app_t* app) {
	gui_draw_asphalt(GUI_VIEW_X, GUI_VIEW_Y, GUI_VIEW_W, GUI_VIEW_H);
	gui_view_tiles(0, 0, 2, 19, GUI_CORRIDOR);	// curbside road

	for (int32_t b = 0; b < MAP_BUILDINGS; b++) {
		map_building(app, b);
	}
	for (int32_t c = 0; c < MAP_CONCOURSES; c++) {
		map_concourse(app, c);
	}
	map_apron(app);
}
