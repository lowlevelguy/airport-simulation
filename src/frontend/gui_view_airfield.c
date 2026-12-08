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

#define AIRFIELD_STAND_ROW		1		// stands span rows 1..5
#define AIRFIELD_STAND_ROWS		5
#define AIRFIELD_TAXI_ROW		7		// taxilane rows 7..8
#define AIRFIELD_CONNECTOR_TX	26		// connector columns 26..27, rows 9..11
#define AIRFIELD_RUNWAY_ROW		12		// runway rows 12..13
#define AIRFIELD_STRIP_ROW		15		// approach/hold strips, rows 15..16
#define AIRFIELD_PILL_ROW		17		// runway occupancy pill


/* Private functions ---------------------------------------------------------*/
/**
 * @brief Formats an aircraft label: FLnnn for departures, ARnnn in the arrival ID range.
 */
STATIC void airfield_label(const gui_app_t* app, uint8_t flight_id, char* out,
		size_t out_size) {
	// Departures have flight records; arrivals are aircraft records only.
	const bool departure = gui_store_find_flight(&app->store, flight_id) >= 0;

	(void)snprintf(out, out_size, "%s%03u", departure ? "FL" : "AR", (unsigned)flight_id);
}

/**
 * @brief Elapsed fraction of a phase: the drawn duration interpolates, code 0 is stepped
 * (drawn at the segment end, clamped at the phase start position by the next event).
 */
STATIC float airfield_fraction(const gui_aircraft_t* aircraft, tick_t now) {
	if (aircraft->duration_code == GUI_AIRCRAFT_DURATION_UNKNOWN) {
		return 1.0f;
	}
	const int32_t elapsed = gui_tick_diff(now, aircraft->phase_start);
	const int32_t total = (int32_t)aircraft->duration_code
		* (int32_t)GUI_AIRCRAFT_DURATION_TICKS_PER_CODE;

	if (elapsed <= 0) {
		return 0.0f;
	}
	if (elapsed >= total) {
		return 1.0f;
	}
	return (float)elapsed / (float)total;
}

STATIC int32_t airfield_lerp(int32_t from, int32_t to, float fraction) {
	return from + (int32_t)((float)(to - from) * fraction);
}

STATIC int32_t airfield_stand_x(int32_t gate) {
	return gui_view_tx(1 + (gate * GUI_BAY_PITCH_TILES)) + 32;
}

STATIC uint8_t airfield_slot(const gui_aircraft_t* aircraft) {
	return (aircraft->gate < GUI_GATES) ? aircraft->gate : 0u;
}

/**
 * @brief Draws one aircraft sprite (and its name plate) at the position its phase reports.
 */
STATIC void airfield_aircraft(const gui_app_t* app, const gui_aircraft_t* aircraft) {
	const float fraction = airfield_fraction(aircraft, app->now);
	const int32_t stand_x = airfield_stand_x((int32_t)airfield_slot(aircraft));
	const int32_t stand_y = gui_view_ty(AIRFIELD_STAND_ROW) + 20;
	const int32_t taxi_y = gui_view_ty(AIRFIELD_TAXI_ROW);
	const int32_t connector_x = gui_view_tx(AIRFIELD_CONNECTOR_TX);
	const int32_t runway_y = gui_view_ty(AIRFIELD_RUNWAY_ROW);
	const int32_t runway_west = gui_view_tx(1);
	int32_t x = stand_x;
	int32_t y = stand_y;
	char label[16];

	switch (aircraft->phase) {
	case GUI_AIRCRAFT_LANDING:
		x = airfield_lerp(runway_west, gui_view_tx(16), fraction);
		y = runway_y;
		break;
	case GUI_AIRCRAFT_TAXI_IN:
		x = airfield_lerp(connector_x, stand_x, fraction);
		y = taxi_y;
		break;
	case GUI_AIRCRAFT_PUSHBACK:
		y = airfield_lerp(stand_y, taxi_y, fraction);
		break;
	case GUI_AIRCRAFT_TAXI_OUT:
		x = airfield_lerp(stand_x, connector_x, fraction);
		y = taxi_y;
		break;
	case GUI_AIRCRAFT_HOLD:
		x = connector_x;
		y = gui_view_ty(AIRFIELD_RUNWAY_ROW - 1);
		break;
	case GUI_AIRCRAFT_TAKEOFF:
		x = airfield_lerp(runway_west, gui_view_tx(28), fraction);
		y = runway_y;
		break;
	case GUI_AIRCRAFT_AT_STAND:
	default:
		break;
	}

	gui_draw_plane(x, y, airfield_slot(aircraft));
	airfield_label(app, aircraft->flight_id, label, sizeof(label));
	(void)gui_draw_pill(x + 2, y + 34, label, GUI_INK, GUI_CREAM);
}

/**
 * @brief Draws one stand: gate label, jetway, its departure aircraft if parked/pushing, the
 * state word, and a hit box into the gate view.
 */
STATIC void airfield_stand(gui_app_t* app, int32_t gate) {
	const int32_t x0 = gui_view_tx(1 + (gate * GUI_BAY_PITCH_TILES));
	const int32_t y0 = gui_view_ty(AIRFIELD_STAND_ROW);
	const int32_t w = GUI_BAY_TILES * GUI_TILE;
	const int32_t fi = gui_store_flight_at_gate(&app->store, (uint8_t)gate);
	const char* word = "FREE";
	char text[16];

	gui_draw_box(x0, y0, w, AIRFIELD_STAND_ROWS * GUI_TILE, GUI_SLATE_M);
	(void)snprintf(text, sizeof(text), "G%d", (int)(gate + 1));
	gfx_text(x0 + 4, y0 + 4, text, GUI_CREAM);
	gui_draw_jetway(x0, y0 + 8, GUI_TILE, 8);

	if (fi >= 0) {
		word = "STAND";
		const gui_lane_t* boarding = gui_store_lane(&app->store,
			(uint8_t)GUI_STAGE_BOARDING, (uint8_t)gate);

		if ((boarding != NULL) && (boarding->count > 0u)) {
			word = "BOARD";
		}
		for (int32_t i = 0; i < GUI_STORE_AIRCRAFT; i++) {
			const gui_aircraft_t* aircraft = &app->store.aircraft[i];

			if ((aircraft->used == true)
					&& (aircraft->flight_id == app->store.flights[fi].id)
					&& (aircraft->phase == GUI_AIRCRAFT_PUSHBACK)) {
				word = "PUSH";
			}
		}
		airfield_label(app, app->store.flights[fi].id, text, sizeof(text));
		(void)gui_draw_pill(x0 + 2, y0 + 2, text, GUI_INK, GUI_CREAM);
	}
	(void)gui_draw_pill(x0 + 4, y0 + (AIRFIELD_STAND_ROWS * GUI_TILE) - 14, word,
		GUI_INK, GUI_CREAM);
	gui_hits_add(&app->hits, x0, y0, w, AIRFIELD_STAND_ROWS * GUI_TILE,
		(uint8_t)GUI_HIT_BUILDING, (uint16_t)GUI_VIEW_GATE);
}

/**
 * @brief Draws one strip of small aircraft pills (approach or hold), in store order.
 */
STATIC void airfield_strip(const gui_app_t* app, int32_t tx0, int32_t tw, const char* title,
		uint8_t phase) {
	const int32_t x0 = gui_view_tx(tx0);
	const int32_t y0 = gui_view_ty(AIRFIELD_STRIP_ROW);
	int32_t count = 0;
	int32_t x = x0 + 4;
	char text[24];

	for (int32_t i = 0; i < GUI_STORE_AIRCRAFT; i++) {
		if ((app->store.aircraft[i].used == true)
				&& (app->store.aircraft[i].phase == phase)) {
			count++;
		}
	}
	gui_draw_box(x0, y0, tw * GUI_TILE, 2 * GUI_TILE, GUI_SLATE_D);
	(void)snprintf(text, sizeof(text), "%s %d", title, (int)count);
	gfx_text(x0 + 4, y0 + 4, text, GUI_CREAM);

	for (int32_t i = 0; i < GUI_STORE_AIRCRAFT; i++) {
		const gui_aircraft_t* aircraft = &app->store.aircraft[i];

		if ((aircraft->used == true) && (aircraft->phase == phase)) {
			char label[16];

			airfield_label(app, aircraft->flight_id, label, sizeof(label));
			(void)gui_draw_pill(x, y0 + 18, label, GUI_INK, GUI_CREAM);
			x += 56;
			if (x > (x0 + (tw * GUI_TILE) - 52)) {
				x = x0 + 4;
			}
		}
	}
}


/* Public functions ----------------------------------------------------------*/
void gui_view_airfield(gui_app_t* app) {
	const gui_aircraft_t* occupant = NULL;

	gui_draw_asphalt(GUI_VIEW_X, GUI_VIEW_Y, GUI_VIEW_W, GUI_VIEW_H);

	for (int32_t gate = 0; gate < GUI_GATES; gate++) {
		airfield_stand(app, gate);
	}

	// Taxilane (rows 7..8) with dashed centre line, connector and runway (rows 12..13).
	gui_draw_box(GUI_VIEW_X, gui_view_ty(AIRFIELD_TAXI_ROW), GUI_VIEW_W, 2 * GUI_TILE,
		GUI_SLATE_D);
	for (int32_t x = GUI_VIEW_X + 8; x < (GUI_VIEW_X + GUI_VIEW_W); x += 32) {
		gfx_rect(x, gui_view_ty(AIRFIELD_TAXI_ROW) + 15, 16, 2, GUI_CREAM);
	}
	gui_draw_box(gui_view_tx(AIRFIELD_CONNECTOR_TX), gui_view_ty(9), 2 * GUI_TILE, 3 * GUI_TILE,
		GUI_SLATE_D);
	gui_draw_box(GUI_VIEW_X, gui_view_ty(AIRFIELD_RUNWAY_ROW), GUI_VIEW_W, 2 * GUI_TILE, GUI_INK);
	for (int32_t x = GUI_VIEW_X + 8; x < (GUI_VIEW_X + GUI_VIEW_W); x += 32) {
		gfx_rect(x, gui_view_ty(AIRFIELD_RUNWAY_ROW) + 15, 16, 2, GUI_CREAM);
	}
	for (int32_t i = 0; i < 3; i++) {
		gfx_rect(GUI_VIEW_X + 2 + (i * 4), gui_view_ty(AIRFIELD_RUNWAY_ROW), 2, 2 * GUI_TILE,
			GUI_CREAM);
	}

	for (int32_t i = 0; i < GUI_STORE_AIRCRAFT; i++) {
		const gui_aircraft_t* aircraft = &app->store.aircraft[i];

		if ((aircraft->used == false) || (aircraft->phase == GUI_AIRCRAFT_REMOVED)
				|| (aircraft->phase == GUI_AIRCRAFT_APPROACH)) {
			continue;
		}
		if ((aircraft->phase == GUI_AIRCRAFT_LANDING)
				|| (aircraft->phase == GUI_AIRCRAFT_TAKEOFF)) {
			occupant = aircraft;
		}
		airfield_aircraft(app, aircraft);
	}

	airfield_strip(app, 0, 15, "APPROACH", GUI_AIRCRAFT_APPROACH);
	airfield_strip(app, 16, 15, "HOLD", GUI_AIRCRAFT_HOLD);

	{
		const int32_t y = gui_view_ty(AIRFIELD_PILL_ROW);
		char text[40];
		char label[16];

		if (occupant != NULL) {
			airfield_label(app, occupant->flight_id, label, sizeof(label));
			gfx_rect(GUI_VIEW_X + 4, y + 4, 8, 8, GUI_CREAM);
			(void)snprintf(text, sizeof(text), "RWY BUSY %s %s", label,
				(occupant->phase == GUI_AIRCRAFT_LANDING) ? "LANDING" : "TAKEOFF");
		} else {
			gui_draw_frame(GUI_VIEW_X + 4, y + 4, 8, 8, GUI_CREAM);
			(void)snprintf(text, sizeof(text), "RWY FREE");
		}
		gfx_text(GUI_VIEW_X + 18, y + 4, text, GUI_CREAM);
	}
}
