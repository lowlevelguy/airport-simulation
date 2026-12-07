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

#define ARRIVALS_BOOTH_TILES	4		// one booth lane; lanes start at tile 1 + 5k
#define ARRIVALS_PITCH_TILES	5
#define ARRIVALS_QUEUE_PITCH	12		// px per passenger stacked upward from the booths
#define ARRIVALS_MAX_DRAWN		24		// per queue; the rest is the "+N" pill


/* Private functions ---------------------------------------------------------*/
/**
 * @brief Left edge of a booth lane (the passport view's geometry, mirrored).
 *
 * @param k: booth 0..5
 *
 * @return canvas x
 */
STATIC int32_t arrivals_x(int32_t k) {
	return gui_view_tx(1 + (k * ARRIVALS_PITCH_TILES));
}

/**
 * @brief Formats an arrival flight label.
 */
STATIC void arrivals_label(uint8_t flight_id, char* out, size_t out_size) {
	(void)snprintf(out, out_size, "AR%03u", (unsigned)flight_id);
}

/**
 * @brief Draws one gate header: the deplaning flight there and how many are still coming down,
 * or the bare gate number when nobody is deplaning.
 */
STATIC void arrivals_gate_header(const gui_app_t* app, int32_t gate) {
	const int32_t x0 = gui_view_tx(1 + (gate * GUI_BAY_PITCH_TILES));
	const gui_lane_t* lane = gui_store_lane(&app->store, (uint8_t)GUI_STAGE_DEPLANE,
		(uint8_t)gate);
	char text[24];

	if ((lane != NULL) && (lane->count > 0u)) {
		char label[16];
		int32_t shown = 0;

		arrivals_label(app->store.pax[lane->pax[0]].flight_id, label, sizeof(label));
		for (int32_t i = 0; i < (int32_t)lane->count; i++) {
			if (app->store.pax[lane->pax[i]].arriving == true) {
				shown++;
			}
		}
		(void)snprintf(text, sizeof(text), "%s DEPL %d", label, (int)shown);
	} else {
		(void)snprintf(text, sizeof(text), "GATE %d -", (int)(gate + 1));
	}
	gui_draw_box(x0, gui_view_ty(1), GUI_BAY_TILES * GUI_TILE, GUI_TILE, GUI_SLATE_D);
	gfx_text(x0 + 4, gui_view_ty(1) + 4, text, GUI_CREAM);
}

/**
 * @brief Draws the deplaning queue under one gate header, head at the top.
 */
STATIC void arrivals_deplane_queue(gui_app_t* app, int32_t gate) {
	const int32_t qx = gui_view_tx(1 + (gate * GUI_BAY_PITCH_TILES)) + 48;
	const gui_lane_t* lane = gui_store_lane(&app->store, (uint8_t)GUI_STAGE_DEPLANE,
		(uint8_t)gate);
	int32_t drawn = 0;

	if (lane == NULL) {
		return;
	}
	for (int32_t i = 0; i < (int32_t)lane->count; i++) {
		const gui_pax_t* pax = &app->store.pax[lane->pax[i]];

		if (pax->arriving == false) {
			continue;
		}
		if (drawn >= ARRIVALS_MAX_DRAWN) {
			break;
		}
		gui_view_pax(app, (int32_t)lane->pax[i], qx, gui_view_ty(2) + (drawn * ARRIVALS_QUEUE_PITCH),
			qx, gui_view_ty(1));
		drawn++;
	}
	if ((int32_t)lane->count > drawn) {
		char text[16];

		(void)snprintf(text, sizeof(text), "+%d", (int)((int32_t)lane->count - drawn));
		(void)gui_draw_pill(qx - 8, gui_view_ty(2) + (drawn * ARRIVALS_QUEUE_PITCH), text,
			GUI_INK, GUI_CREAM);
	}
}

/**
 * @brief Draws one passport booth at the bottom with its arriving queue stacked upward.
 */
STATIC void arrivals_booth(gui_app_t* app, int32_t k) {
	const int32_t x0 = arrivals_x(k);
	const bool busy = gui_lane_serving(&app->store, (uint8_t)GUI_STAGE_PASSPORT,
		(uint8_t)k, app->now);
	char sign[16];

	if (k < (GUI_PASSPORT_LANES - 1)) {
		gui_view_tiles(1 + (k * ARRIVALS_PITCH_TILES) + ARRIVALS_BOOTH_TILES, 3, 1, 13,
			GUI_SLATE_D);
	}

	gui_draw_booth(x0 + 16, gui_view_ty(15));
	gui_draw_led(x0 + 52, gui_view_ty(16) + 4, 8, busy);
	(void)snprintf(sign, sizeof(sign), "P%d", (int)(k + 1));
	gui_draw_box(x0, gui_view_ty(16), ARRIVALS_BOOTH_TILES * GUI_TILE, GUI_TILE, GUI_SLATE_D);
	gfx_text(x0 + 4, gui_view_ty(16) + 4, sign, GUI_CREAM);
	gui_hits_add(&app->hits, x0, gui_view_ty(3), ARRIVALS_BOOTH_TILES * GUI_TILE, 13 * GUI_TILE,
		(uint8_t)GUI_HIT_LANE, (uint16_t)(((uint32_t)GUI_STAGE_PASSPORT << 8) | (uint32_t)k));

	{
		const int32_t qx = x0 + 24;
		const gui_lane_t* lane = gui_store_lane(&app->store, (uint8_t)GUI_STAGE_PASSPORT,
			(uint8_t)k);
		int32_t drawn = 0;
		int32_t total = 0;

		if (lane != NULL) {
			for (int32_t i = 0; i < (int32_t)lane->count; i++) {
				const gui_pax_t* pax = &app->store.pax[lane->pax[i]];

				if (pax->arriving == false) {
					continue;
				}
				total++;
				if (drawn >= ARRIVALS_MAX_DRAWN) {
					continue;
				}
				gui_view_pax(app, (int32_t)lane->pax[i], qx,
					gui_view_ty(15) - ((drawn + 1) * ARRIVALS_QUEUE_PITCH), qx, gui_view_ty(1));
				drawn++;
			}
			if (total > drawn) {
				char text[16];

				(void)snprintf(text, sizeof(text), "+%d", (int)(total - drawn));
				(void)gui_draw_pill(qx - 8,
					gui_view_ty(15) - ((drawn + 1) * ARRIVALS_QUEUE_PITCH), text,
					GUI_INK, GUI_CREAM);
			}
		}
		gui_view_lane_id(app, qx - 4, gui_view_ty(16) + 20, 'P', k + 1);
	}
}


/* Public functions ----------------------------------------------------------*/
void gui_view_arrivals(gui_app_t* app) {
	gui_draw_floor(GUI_VIEW_X, GUI_VIEW_Y, 31, 19, GUI_FLOOR_COOL);
	gui_view_tiles(0, 0, 31, 1, GUI_SLATE_M);		// top wall (banner row)
	gui_view_tiles(0, 18, 31, 1, GUI_CONCRETE);	// exit to curb
	gfx_text(GUI_VIEW_X + 4, gui_view_ty(18) + 4, "EXIT TO CURB", GUI_INK);

	for (int32_t gate = 0; gate < GUI_GATES; gate++) {
		arrivals_gate_header(app, gate);
		arrivals_deplane_queue(app, gate);
	}
	for (int32_t k = 0; k < GUI_PASSPORT_LANES; k++) {
		arrivals_booth(app, k);
	}

	gui_view_ghosts(app);
}
