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

#define SECURITY_BAY_W			(GUI_BAY_TILES * GUI_TILE)
#define SECURITY_QUEUE_ROWS		11		// rows 6..16
#define SECURITY_ARCH_X			49		// offsets in the bay (frontend-plan.md 4.4)
#define SECURITY_XRAY_X			8
#define SECURITY_TRAY_X			72
#define SECURITY_PAX_X			48		// the passenger column, under the arch


/* Private functions ---------------------------------------------------------*/
/**
 * @brief Draws the fixed part of a security lane: divider, header and LED, X-ray tunnel, arch
 * and tray table, and the lane hit box.
 *
 * @param app: the state
 * @param k: lane 0..3
 */
STATIC void security_lane(gui_app_t* app, int32_t k) {
	int32_t x0 = gui_bay_x(k);
	bool busy = gui_lane_serving(&app->store, (uint8_t)GUI_STAGE_SECURITY, (uint8_t)k, app->now);
	char sign[16];

	if (k < (GUI_SECURITY_LANES - 1)) {
		gui_view_tiles((k * GUI_BAY_PITCH_TILES) + GUI_BAY_TILES, 1, 1, 16, GUI_SLATE_D);
	}

	gui_draw_box(x0, gui_view_ty(1), SECURITY_BAY_W, GUI_TILE, GUI_SLATE_D);
	(void)snprintf(sign, sizeof(sign), "SEC %d", (int)(k + 1));
	gfx_text(x0 + 6, gui_view_ty(1) + 4, sign, GUI_CREAM);
	gui_draw_led(x0 + SECURITY_BAY_W - 14, gui_view_ty(1) + 4, 8, busy);

	gui_draw_xray(x0 + SECURITY_XRAY_X, gui_view_ty(2));
	gui_draw_arch(x0 + SECURITY_ARCH_X, gui_view_ty(2) + 4, busy);
	gui_draw_tray(x0 + SECURITY_TRAY_X, gui_view_ty(3));

	gui_hits_add(&app->hits, x0, gui_view_ty(1), SECURITY_BAY_W, 16 * GUI_TILE,
		(uint8_t)GUI_HIT_LANE, (uint16_t)(((uint32_t)GUI_STAGE_SECURITY << 8) | (uint32_t)k));
}


/* Public functions ----------------------------------------------------------*/
void gui_view_security(gui_app_t* app) {
	gui_draw_floor(GUI_VIEW_X, GUI_VIEW_Y, 31, 19, GUI_FLOOR_COOL);
	gui_view_tiles(0, 0, 31, 1, GUI_SLATE_M);		// top wall (banner row)
	gui_view_tiles(0, 17, 31, 2, GUI_CONCRETE);		// concourse

	for (int32_t k = 0; k < GUI_SECURITY_LANES; k++) {
		security_lane(app, k);
	}

	for (int32_t k = 0; k < GUI_SECURITY_LANES; k++) {
		int32_t qx = gui_bay_x(k) + SECURITY_PAX_X;
		int32_t ey = gui_view_ty(17);	// from the concourse, under the lane
		const gui_lane_t* l = gui_store_lane(&app->store, (uint8_t)GUI_STAGE_SECURITY,
			(uint8_t)k);

		if ((l != NULL) && (l->count > 0u)) {
			gui_view_pax(app, (int32_t)l->pax[0], qx, gui_view_ty(5), qx, ey);
			gui_view_queue(app, l, 1, qx, gui_view_ty(6), SECURITY_QUEUE_ROWS * GUI_TILE, qx,
				ey);
		}
		gui_view_lane_id(app, qx - 4, gui_view_ty(17) + 3, 'S', k + 1);
	}

	gui_view_ghosts(app);
}
