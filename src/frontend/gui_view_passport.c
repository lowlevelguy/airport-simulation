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

#define PASSPORT_BOOTH_TILES	4		// one booth lane; lanes start at tile 1 + 5k
#define PASSPORT_PITCH_TILES	5
#define PASSPORT_QUEUE_ROWS		12		// rows 5..16
#define PASSPORT_BAR_PERIOD		((uint32_t)GUI_VIEW_TICKS_PER_S)	// busy pulse: 1 s at 80x


/* Private functions ---------------------------------------------------------*/
/**
 * @brief Left edge of a booth lane.
 *
 * @param k: booth 0..5
 *
 * @return canvas x
 */
STATIC int32_t passport_x(int32_t k) {
	return gui_view_tx(1 + (k * PASSPORT_PITCH_TILES));
}

/**
 * @brief Draws the fixed part of a booth lane: divider, sign and LED, booth with its service
 * bar, and the lane hit box.
 *
 * @param app: the state
 * @param k: booth 0..5
 */
STATIC void passport_booth(gui_app_t* app, int32_t k) {
	int32_t x0 = passport_x(k);
	bool busy = gui_lane_serving(&app->store, (uint8_t)GUI_STAGE_PASSPORT, (uint8_t)k, app->now);
	char sign[16];

	if (k < (GUI_PASSPORT_LANES - 1)) {
		gui_view_tiles(1 + (k * PASSPORT_PITCH_TILES) + PASSPORT_BOOTH_TILES, 1, 1, 16,
			GUI_SLATE_D);
	}

	gui_draw_box(x0, gui_view_ty(1), PASSPORT_BOOTH_TILES * GUI_TILE, GUI_TILE, GUI_SLATE_D);
	(void)snprintf(sign, sizeof(sign), "P%d", (int)(k + 1));
	gfx_text(x0 + 4, gui_view_ty(1) + 4, sign, GUI_CREAM);
	gui_draw_led(x0 + 52, gui_view_ty(1) + 4, 8, busy);

	gui_draw_booth(x0 + 16, gui_view_ty(2));
	gui_draw_service_bar(x0 + 18, gui_view_ty(2) + 25, 28, busy,
		gui_view_phase(app->now, PASSPORT_BAR_PERIOD, (uint32_t)k * 53u));

	gui_hits_add(&app->hits, x0, gui_view_ty(1), PASSPORT_BOOTH_TILES * GUI_TILE, 16 * GUI_TILE,
		(uint8_t)GUI_HIT_LANE, (uint16_t)(((uint32_t)GUI_STAGE_PASSPORT << 8) | (uint32_t)k));
}


/* Public functions ----------------------------------------------------------*/
void gui_view_passport(gui_app_t* app) {
	gui_draw_floor(GUI_VIEW_X, GUI_VIEW_Y, 31, 19, GUI_FLOOR_COOL);
	gui_view_tiles(0, 0, 31, 1, GUI_SLATE_M);		// top wall (banner row)
	gui_view_tiles(0, 17, 31, 2, GUI_CONCRETE);		// concourse

	for (int32_t k = 0; k < GUI_PASSPORT_LANES; k++) {
		passport_booth(app, k);
	}

	for (int32_t k = 0; k < GUI_PASSPORT_LANES; k++) {
		int32_t qx = passport_x(k) + 24;
		int32_t ey = gui_view_ty(17);	// from the concourse, under the lane
		const gui_lane_t* l = gui_store_lane(&app->store, (uint8_t)GUI_STAGE_PASSPORT,
			(uint8_t)k);

		if ((l != NULL) && (l->count > 0u)) {
			gui_view_pax(app, (int32_t)l->pax[0], qx, gui_view_ty(4), qx, ey);
			gui_view_queue(app, l, 1, qx, gui_view_ty(5), PASSPORT_QUEUE_ROWS * GUI_TILE, qx,
				ey);
		}
		gui_view_lane_id(app, qx - 4, gui_view_ty(17) + 3, 'P', k + 1);
	}

	gui_view_ghosts(app);
}
