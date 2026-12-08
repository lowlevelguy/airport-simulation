/* Includes ------------------------------------------------------------------*/
#include <stdio.h>

#include "gfx_backend.h"
#include "gui_draw.h"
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

#define CHECKIN_BAYS			4		// one per check-in group
#define CHECKIN_LANES_PER_BAY	3
#define CHECKIN_BAY_W			(GUI_BAY_TILES * GUI_TILE)
#define CHECKIN_QUEUE_ROWS		13		// rows 4..16
#define CHECKIN_TEXT			32
#define CHECKIN_BAR_PERIOD		((uint32_t)GUI_VIEW_TICKS_PER_S)	// busy pulse: 1 s at 80x
#define CHECKIN_DIM_ALPHA		128u	// closed bays: Ink veil over desks and floor


/* Private functions ---------------------------------------------------------*/
/**
 * @brief Left edge of a check-in lane (its desk and its queue column).
 *
 * @param bay: 0..3
 * @param ln: lane within the bay, 0..2
 *
 * @return canvas x
 */
STATIC int32_t checkin_lane_x(int32_t bay, int32_t ln) {
	return gui_bay_x(bay) + GUI_TILE + (ln * 2 * GUI_TILE);
}

/**
 * @brief Draws the fixed part of a bay: divider, header, livery pillar, desks with their service
 * bars, the veil over a closed bay, and the lane hit boxes.
 *
 * @param app: the state
 * @param bay: 0..3 (check-in group)
 */
STATIC void checkin_bay(gui_app_t* app, int32_t bay) {
	const gui_store_t* store = &app->store;
	int32_t x0 = gui_bay_x(bay);
	int32_t fi = gui_store_flight_of_group(store, (uint8_t)bay, app->now);
	uint8_t slot = GUI_SLOT_UNKNOWN;
	bool open = false;
	char text[CHECKIN_TEXT];
	gui_countdown_t cd = {0};

	if (bay < (CHECKIN_BAYS - 1)) {
		gui_view_tiles((bay * GUI_BAY_PITCH_TILES) + GUI_BAY_TILES, 1, 1, 18, GUI_SLATE_D);
	}

	if (fi >= 0) {
		const gui_flight_t* f = &store->flights[fi];
		const char* word = "CLOSED";
		char label[8];
		slot = f->gate;
		gui_flight_label(f->id, label);
		gui_flight_countdown(f->departure, app->now, &cd);
		switch (gui_flight_state(f->departure, app->now)) {
		case GUI_FLIGHT_SCHED:
			word = "OPENS";
			break;
		case GUI_FLIGHT_CHECKIN:
			word = "OPEN";
			open = true;
			break;
		case GUI_FLIGHT_GATE:
		case GUI_FLIGHT_BOARD:
		case GUI_FLIGHT_CLOSED:
		default:
			cd.kind = GUI_COUNTDOWN_NONE;
			break;
		}
		(void)snprintf(text, sizeof(text), "%s %s", label, word);
		gui_view_header(x0, gui_view_ty(1), CHECKIN_BAY_W, slot, text, &cd, app->now);
	} else {
		(void)snprintf(text, sizeof(text), "CHECK-IN %d IDLE", (int)(bay + 1));
		gui_view_header(x0, gui_view_ty(1), CHECKIN_BAY_W, GUI_SLOT_UNKNOWN, text, NULL,
			app->now);
	}

	// Livery pillar: the flight's tag pattern enlarged
	gui_view_tiles(bay * GUI_BAY_PITCH_TILES, 2, 1, 16, GUI_SLATE_M);
	if (fi >= 0) {
		gui_draw_bigtag(x0 + 1, gui_view_ty(2) + 2, slot, 3);
	}

	for (int32_t ln = 0; ln < CHECKIN_LANES_PER_BAY; ln++) {
		int32_t lane = (bay * CHECKIN_LANES_PER_BAY) + ln;
		int32_t lx = checkin_lane_x(bay, ln);
		int32_t ly = gui_view_ty(2);
		bool busy = gui_lane_serving(store, (uint8_t)GUI_STAGE_CHECKIN, (uint8_t)lane, app->now);

		gui_draw_desk(lx, ly);
		gui_draw_service_bar(lx + 2, ly + 12, 12, busy,
			gui_view_phase(app->now, CHECKIN_BAR_PERIOD, (uint32_t)lane * 37u));
		gui_hits_add(&app->hits, lx, ly, 2 * GUI_TILE, 15 * GUI_TILE, (uint8_t)GUI_HIT_LANE,
			(uint16_t)(((uint32_t)GUI_STAGE_CHECKIN << 8) | (uint32_t)lane));
	}

	if (open == false) {	// the veil covers the lanes and the whole pillar
		gfx_rect_alpha(x0, gui_view_ty(2), CHECKIN_BAY_W, 15 * GUI_TILE, GUI_INK,
			(uint8_t)CHECKIN_DIM_ALPHA);
		gfx_rect_alpha(x0, gui_view_ty(17), GUI_TILE, GUI_TILE, GUI_INK,
			(uint8_t)CHECKIN_DIM_ALPHA);
	}
}

/**
 * @brief Draws the passengers of a bay's three lanes: the head at its desk, the queue below.
 *
 * @param app: the state
 * @param bay: 0..3
 */
STATIC void checkin_bay_pax(gui_app_t* app, int32_t bay) {
	for (int32_t ln = 0; ln < CHECKIN_LANES_PER_BAY; ln++) {
		int32_t lane = (bay * CHECKIN_LANES_PER_BAY) + ln;
		int32_t lx = checkin_lane_x(bay, ln);
		int32_t ey = gui_view_ty(17);	// the hall entrance, under the lane
		const gui_lane_t* l = gui_store_lane(&app->store, (uint8_t)GUI_STAGE_CHECKIN,
			(uint8_t)lane);

		if ((l != NULL) && (l->count > 0u)) {
			gui_view_pax(app, (int32_t)l->pax[0], lx, gui_view_ty(3), lx, ey);
			gui_view_queue(app, l, 1, lx, gui_view_ty(4), CHECKIN_QUEUE_ROWS * GUI_TILE, lx,
				ey);
		}
		gui_view_lane_id(app, lx, gui_view_ty(17) + 3, 'C', lane + 1);
	}
}


/* Public functions ----------------------------------------------------------*/
void gui_view_checkin(gui_app_t* app) {
	gui_draw_floor(GUI_VIEW_X, GUI_VIEW_Y, 31, 19, GUI_FLOOR_WARM);
	gui_view_tiles(0, 0, 31, 1, GUI_SLATE_M);		// top wall (banner row)
	gui_view_tiles(0, 17, 31, 2, GUI_CONCRETE);		// concourse and entrance

	for (int32_t bay = 0; bay < CHECKIN_BAYS; bay++) {
		checkin_bay(app, bay);
	}
	for (int32_t bay = 0; bay < CHECKIN_BAYS; bay++) {
		checkin_bay_pax(app, bay);
	}
	for (int32_t bay = 0; bay < CHECKIN_BAYS; bay++) {
		int32_t fi = gui_store_flight_of_group(&app->store, (uint8_t)bay, app->now);
		if (fi >= 0) {
			gui_view_highlight_box(app, app->store.flights[fi].gate, gui_bay_x(bay) + 2,
				gui_view_ty(1), CHECKIN_BAY_W - 4, 16 * GUI_TILE);	// inset: bay 0 is at x 0
		}
	}

	gui_view_ghosts(app);
}
