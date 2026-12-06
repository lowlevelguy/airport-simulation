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

#define GATE_BAY_W				(GUI_BAY_TILES * GUI_TILE)
#define GATE_QUEUE_COLS			3		// boarding serpentine, columns 0..2 of the bay
#define GATE_LOUNGE_COLS		4		// waiting area, columns 3..6
#define GATE_FLOOR_ROWS			12		// rows 6..17
#define GATE_TEXT				24
#define GATE_DIM_ALPHA			128u	// a gate with no flight: Ink veil


/* Private functions ---------------------------------------------------------*/
/**
 * @brief Writes the header line and countdown of a gate's flight.
 *
 * @param app: the state
 * @param fi: index of the flight in gui_store_t.flights
 * @param text: the line, GATE_TEXT bytes
 * @param cd: the countdown (kind NONE when there is none)
 */
STATIC void gate_header_text(const gui_app_t* app, int32_t fi, char* text, gui_countdown_t* cd) {
	const gui_flight_t* f = &app->store.flights[fi];
	const char* word = "CLOSED";
	char label[8];

	gui_flight_label(f->id, label);
	gui_flight_countdown(f->departure, app->now, cd);
	switch (gui_flight_state(f->departure, app->now)) {
	case GUI_FLIGHT_SCHED:
		word = "SCHED";
		cd->kind = GUI_COUNTDOWN_NONE;
		break;
	case GUI_FLIGHT_CHECKIN:
		word = "CHK-IN";
		cd->kind = GUI_COUNTDOWN_NONE;
		break;
	case GUI_FLIGHT_GATE: {
		// Boarding opens next: minutes to T-40, rounded up, no time pressure colour
		int32_t left = gui_tick_diff(f->departure, app->now) - GUI_T_BOARD_OPEN;
		word = "OPENS";
		cd->kind = GUI_COUNTDOWN_OPENS;
		cd->minutes = (left + GUI_TICKS_PER_MIN - 1) / GUI_TICKS_PER_MIN;
		cd->amber = false;
		cd->red = false;
		break;
	}
	case GUI_FLIGHT_BOARD:
		word = "BOARD";
		break;
	case GUI_FLIGHT_CLOSED:
	default:
		cd->kind = GUI_COUNTDOWN_NONE;
		break;
	}

	(void)snprintf(text, GATE_TEXT, "%s %s", label, word);
}

/**
 * @brief Draws the fixed part of a gate bay: divider, apron window (jetway, gate label, and the
 * aircraft nose while boarding), header, podium with its scan LED, the darker queue floor, the
 * rope, and the lane hit boxes.
 *
 * @param app: the state
 * @param k: gate 0..3 (also the tag slot)
 */
STATIC void gate_bay(gui_app_t* app, int32_t k) {
	const gui_store_t* store = &app->store;
	int32_t x0 = gui_bay_x(k);
	int32_t fi = gui_store_flight_at_gate(store, (uint8_t)k);
	bool serving = gui_lane_serving(store, (uint8_t)GUI_STAGE_BOARDING, (uint8_t)k, app->now);
	char text[GATE_TEXT];
	gui_countdown_t cd = {0};

	if (k < (GUI_GATES - 1)) {
		gui_view_tiles((k * GUI_BAY_PITCH_TILES) + GUI_BAY_TILES, 0, 1, 19, GUI_SLATE_D);
	}

	// Apron window: scenery, except the nose, shown while the flight is boarding
	if ((fi >= 0) && (gui_flight_state(store->flights[fi].departure, app->now)
		== GUI_FLIGHT_BOARD)) {
		gui_draw_plane_nose(x0 + 40, gui_view_ty(0) + 8, (uint8_t)k);
	}
	gui_draw_jetway(x0 + 4, gui_view_ty(0) + 20, 32, 8);
	(void)snprintf(text, sizeof(text), "G%d", (int)(k + 1));
	(void)gui_draw_pill(x0 + 4, gui_view_ty(0) + 32, text, GUI_INK, GUI_CREAM);

	if (fi >= 0) {
		gate_header_text(app, fi, text, &cd);
		gui_view_header(x0, gui_view_ty(3), GATE_BAY_W, (uint8_t)k, text, &cd, app->now);
	} else {
		(void)snprintf(text, sizeof(text), "GATE %d IDLE", (int)(k + 1));
		gui_view_header(x0, gui_view_ty(3), GATE_BAY_W, GUI_SLOT_UNKNOWN, text, NULL, app->now);
	}

	// Podium above the head of the queue; its LED is lit while a passenger is being scanned
	gui_draw_podium(x0, gui_view_ty(4), GATE_QUEUE_COLS * GUI_TILE, (2 * GUI_TILE) - 4);
	gui_draw_led(x0 + 4, gui_view_ty(4) + 18, 8, serving);

	gui_draw_floor(x0, gui_view_ty(6), GATE_QUEUE_COLS, GATE_FLOOR_ROWS, GUI_FLOOR_DUSK);
	gfx_rect(x0 + (GATE_QUEUE_COLS * GUI_TILE) - 1, gui_view_ty(6), 2,
		GATE_FLOOR_ROWS * GUI_TILE, GUI_OUTLINE);	// rope between queue and waiting area

	if (fi < 0) {
		gfx_rect_alpha(x0, gui_view_ty(4), GATE_BAY_W, 14 * GUI_TILE, GUI_INK,
			(uint8_t)GATE_DIM_ALPHA);
	}

	gui_hits_add(&app->hits, x0, gui_view_ty(4), GATE_QUEUE_COLS * GUI_TILE, 14 * GUI_TILE,
		(uint8_t)GUI_HIT_LANE, (uint16_t)(((uint32_t)GUI_STAGE_BOARDING << 8) | (uint32_t)k));
	gui_hits_add(&app->hits, x0 + (GATE_QUEUE_COLS * GUI_TILE), gui_view_ty(6),
		GATE_LOUNGE_COLS * GUI_TILE, GATE_FLOOR_ROWS * GUI_TILE, (uint8_t)GUI_HIT_LANE,
		(uint16_t)(((uint32_t)GUI_STAGE_LOUNGE << 8) | (uint32_t)k));
}

/**
 * @brief Number of passengers drawn in an area of @p cells cells, and the "+N" remainder.
 *
 * @param count: passengers
 * @param cells: cells of the area
 * @param overflow: the remainder shown as a pill
 *
 * @return passengers drawn (all, or cells - 1 when the pill takes the last cell)
 */
STATIC int32_t gate_shown(int32_t count, int32_t cells, int32_t* overflow) {
	int32_t shown = (count <= cells) ? count : (cells - 1);

	*overflow = count - shown;
	return shown;
}

/**
 * @brief Draws a gate's boarding serpentine (slot 0 at the top of column 0, under the podium) in
 * painter's order by screen row, and its waiting area.
 *
 * @param app: the state
 * @param k: gate 0..3
 */
STATIC void gate_bay_pax(gui_app_t* app, int32_t k) {
	int32_t x0 = gui_bay_x(k);
	int32_t y0 = gui_view_ty(6);
	int32_t ey = gui_view_ty(18);	// the entrance corridor
	int32_t per = gui_queue_visible(INT32_MAX, GATE_FLOOR_ROWS * GUI_TILE);
	int32_t overflow = 0;
	char text[8];
	const gui_lane_t* q = gui_store_lane(&app->store, (uint8_t)GUI_STAGE_BOARDING, (uint8_t)k);
	const gui_lane_t* l = gui_store_lane(&app->store, (uint8_t)GUI_STAGE_LOUNGE, (uint8_t)k);

	if ((q != NULL) && (q->count > 0u)) {
		int32_t shown = gate_shown((int32_t)q->count, GATE_QUEUE_COLS * per, &overflow);
		for (int32_t r = 0; r < per; r++) {
			for (int32_t c = 0; c < GATE_QUEUE_COLS; c++) {
				int32_t s = (c * per) + (((c % 2) == 0) ? r : (per - 1 - r));
				if (s < shown) {
					gui_view_pax(app, (int32_t)q->pax[s], x0 + (c * GUI_TILE),
						y0 + (r * GUI_QUEUE_PITCH_MIN), x0, ey);
				}
			}
		}
		if (overflow > 0) {
			(void)snprintf(text, sizeof(text), "+%d", (int)overflow);
			(void)gui_draw_pill(x0 + (2 * GUI_TILE) - 6, y0 + (GATE_FLOOR_ROWS * GUI_TILE) - 12,
				text, GUI_SLATE_D, GUI_CREAM);
		}
	}

	if ((l != NULL) && (l->count > 0u)) {
		int32_t lx = x0 + (GATE_QUEUE_COLS * GUI_TILE);
		int32_t shown = gate_shown((int32_t)l->count, GATE_LOUNGE_COLS * per, &overflow);
		for (int32_t i = 0; i < shown; i++) {
			int32_t px = lx + ((i % GATE_LOUNGE_COLS) * GUI_TILE);
			gui_view_pax(app, (int32_t)l->pax[i], px,
				y0 + ((i / GATE_LOUNGE_COLS) * GUI_QUEUE_PITCH_MIN), px, ey);
		}
		if (overflow > 0) {
			(void)snprintf(text, sizeof(text), "+%d", (int)overflow);
			(void)gui_draw_pill(lx + ((GATE_LOUNGE_COLS - 1) * GUI_TILE) - 4,
				y0 + (GATE_FLOOR_ROWS * GUI_TILE) - 12, text, GUI_SLATE_D, GUI_CREAM);
		}
	}

	gui_view_lane_id(app, x0 + 2, gui_view_ty(18) + 3, 'Q', k + 1);
	gui_view_lane_id(app, x0 + (GATE_QUEUE_COLS * GUI_TILE) + 2, gui_view_ty(18) + 3, 'L', k + 1);
}


/* Public functions ----------------------------------------------------------*/
void gui_view_gate(gui_app_t* app) {
	gui_draw_floor(GUI_VIEW_X, GUI_VIEW_Y, 31, 19, GUI_FLOOR_COOL);
	gui_view_tiles(0, 0, 31, 3, GUI_TARMAC);		// apron window, rows 0..2
	gui_view_tiles(0, 18, 31, 1, GUI_CONCRETE);		// entrance corridor

	for (int32_t k = 0; k < GUI_GATES; k++) {
		gate_bay(app, k);
	}
	for (int32_t k = 0; k < GUI_GATES; k++) {
		gate_bay_pax(app, k);
	}
	for (int32_t k = 0; k < GUI_GATES; k++) {
		if (gui_store_flight_at_gate(&app->store, (uint8_t)k) >= 0) {
			gui_view_highlight_box(app, (uint8_t)k, gui_bay_x(k) + 2, gui_view_ty(3),
				GATE_BAY_W - 4, 15 * GUI_TILE);	// inset: bay 0 is at x 0
		}
	}

	gui_view_ghosts(app);
}
