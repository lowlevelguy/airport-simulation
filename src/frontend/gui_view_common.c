/* Includes ------------------------------------------------------------------*/
#include <stdio.h>

#include "gfx_backend.h"
#include "gui_draw.h"
#include "gui_font.h"
#include "gui_layout.h"
#include "gui_palette.h"
#include "gui_view_common.h"


/* Macros --------------------------------------------------------------------*/
#ifndef BUILD_TESTING
#define STATIC static
#else
#define STATIC
#endif

#define VIEW_SWAY_TICKS			((uint32_t)GUI_VIEW_TICKS_PER_S)	// idle sway frame: 1 s at 80x
#define VIEW_HEADER_TEXT		32	// bytes of a header line
#define VIEW_PILL_H				10


/* Private functions ---------------------------------------------------------*/
/**
 * @brief Draws the highlight mark over a passenger: a small Cream wedge pointing down at the
 * head, in the rows above the sprite.
 *
 * @param x: left edge of the sprite
 * @param y: top edge of the sprite
 */
STATIC void view_mark(int32_t x, int32_t y) {
	gfx_rect(x + 5, y - 4, 6, 1, GUI_CREAM);
	gfx_rect(x + 6, y - 3, 4, 1, GUI_CREAM);
	gfx_rect(x + 7, y - 2, 2, 1, GUI_CREAM);
}

/**
 * @brief Whether a tag slot is highlighted.
 *
 * @param app: the state
 * @param slot: tag slot
 *
 * @return true when its bit is set
 */
STATIC bool view_highlighted(const gui_app_t* app, uint8_t slot) {
	if (slot >= 8u) {
		return false;
	}

	return (((uint32_t)app->highlight >> slot) & 1u) != 0u;
}


/* Public functions ----------------------------------------------------------*/
int32_t gui_view_tx(int32_t tile) {
	return GUI_VIEW_X + (tile * GUI_TILE);
}

int32_t gui_view_ty(int32_t tile) {
	return GUI_VIEW_Y + (tile * GUI_TILE);
}

void gui_view_tiles(int32_t tx, int32_t ty, int32_t tw, int32_t th, uint32_t colour) {
	gfx_rect(gui_view_tx(tx), gui_view_ty(ty), tw * GUI_TILE, th * GUI_TILE, colour);
}

bool gui_view_blink(tick_t now) {
	uint32_t half = (uint32_t)GUI_VIEW_TICKS_PER_S / 2u;

	return (((uint32_t)now / half) % 2u) == 0u;
}

float gui_view_phase(tick_t now, uint32_t period, uint32_t offset) {
	uint32_t p = (period > 0u) ? period : 1u;

	return (float)(((uint32_t)now + offset) % p) / (float)p;
}

void gui_view_pax(gui_app_t* app, int32_t pax_index, int32_t tx, int32_t ty, int32_t ex,
	int32_t ey) {
	gui_anim_sprite_t sprite = {0};
	gui_pax_look_t look = {0};

	if ((pax_index < 0) || (pax_index >= GUI_MAX_PAX)) {
		return;
	}

	const gui_pax_t* pax = &app->store.pax[pax_index];
	if (pax->used == false) {
		return;
	}

	gui_anim_place(&app->anim, &app->store, pax_index, tx, ty, ex, ey, &sprite);

	look.pax_id = pax->id;
	look.slot = pax->slot;
	look.missed = pax->missed;
	look.flash = sprite.flash;
	look.gait = sprite.gait;
	look.back = sprite.back;
	look.alpha = 255u;
	if (sprite.gait == 0u) {	// scenery: a calm idle sway, offset per passenger
		uint32_t step = ((uint32_t)app->now / VIEW_SWAY_TICKS) + (uint32_t)pax->id;
		look.sway = (step % 2u) == 1u;
	}

	gui_draw_passenger(sprite.x, sprite.y, &look);
	if (view_highlighted(app, pax->slot) == true) {
		view_mark(sprite.x, sprite.y);
	}
	gui_hits_add(&app->hits, sprite.x, sprite.y, GUI_TILE, GUI_TILE, (uint8_t)GUI_HIT_PAX,
		pax->id);
}

void gui_view_queue(gui_app_t* app, const gui_lane_t* lane, int32_t first, int32_t x, int32_t y,
	int32_t height, int32_t ex, int32_t ey) {
	gui_queue_layout_t layout = {0};
	int32_t count = (int32_t)lane->count - first;

	if (count <= 0) {
		return;
	}

	gui_queue_layout(count, height, &layout);

	// Painter's order: head first, tail last, so every head stays visible
	for (int32_t i = 0; i < layout.shown; i++) {
		gui_view_pax(app, (int32_t)lane->pax[first + i], x, y + (i * layout.pitch), ex, ey);
	}

	if (layout.overflow > 0) {
		char text[8];
		int32_t py = y + (layout.shown * layout.pitch) + 3;
		int32_t max_y = y + height - VIEW_PILL_H;
		(void)snprintf(text, sizeof(text), "+%d", (int)layout.overflow);
		(void)gui_draw_pill(x - 4, (py < max_y) ? py : max_y, text, GUI_SLATE_D, GUI_CREAM);
	}
}

void gui_view_ghosts(const gui_app_t* app) {
	gui_pax_look_t look = {0};

	for (int32_t g = 0; g < GUI_MAX_GHOSTS; g++) {
		const gui_ghost_t* ghost = &app->anim.ghosts[g];
		if (ghost->used == false) {
			continue;
		}

		int32_t x = 0;
		int32_t y = 0;
		uint8_t alpha = 0u;
		uint8_t gait = 0u;
		gui_anim_ghost_pose(ghost, &x, &y, &alpha, &gait);
		if (alpha == 0u) {
			continue;
		}

		look.pax_id = ghost->pax_id;
		look.slot = ghost->slot;
		look.missed = ghost->missed;
		look.gait = gait;
		look.back = true;
		look.alpha = alpha;
		gui_draw_passenger(x, y, &look);
		gui_draw_check(x + 4, y - 9, alpha);
	}
}

void gui_view_header(int32_t x, int32_t y, int32_t w, uint8_t slot, const char* text,
	const gui_countdown_t* cd, tick_t now) {
	char count[12] = {0};
	int32_t tx = x + 10;

	gui_draw_box(x, y, w, GUI_TILE, GUI_SLATE_D);
	if (slot != GUI_SLOT_UNKNOWN) {
		gui_draw_tag(x + 2, y + 5, slot, false);
	}

	int32_t used = gui_text_width(text);
	gfx_text(tx, y + 4, text, GUI_CREAM);
	if ((cd == NULL) || (cd->kind == GUI_COUNTDOWN_NONE)) {
		return;
	}

	(void)snprintf(count, sizeof(count), "T-%dM", (int)cd->minutes);
	bool pill = (cd->amber == true) || (cd->red == true);
	int32_t cx = tx + used + GUI_FONT_CELL_W;	// one space after the state word
	int32_t need = gui_text_width(count) + ((pill == true) ? 2 : 0);
	if ((cx + need) > (x + w)) {
		return;	// does not fit: the state word alone
	}

	// Amber and red are fills: Ink on Amber, Cream on the alert fill (never coloured text)
	if ((cd->red == true) && (gui_view_blink(now) == true)) {
		(void)gui_draw_pill(cx - 2, y + 3, count, GUI_ALERT_FILL, GUI_CREAM);
	} else if ((cd->amber == true) && (cd->red == false)) {
		(void)gui_draw_pill(cx - 2, y + 3, count, GUI_WARN, GUI_INK);
	} else {
		gfx_text(cx, y + 4, count, GUI_CREAM);
	}
}

int32_t gui_view_flight_of_group(const gui_store_t* store, uint8_t group) {
	for (int32_t i = 0; i < GUI_STORE_FLIGHTS; i++) {
		const gui_flight_t* f = &store->flights[i];
		if ((f->used == true) && (f->assigned == true) && (f->group == group)) {
			return i;
		}
	}

	return -1;
}

void gui_view_lane_id(const gui_app_t* app, int32_t x, int32_t y, char letter, int32_t number) {
	char text[8];

	if (app->show_lane_ids == false) {
		return;
	}

	(void)snprintf(text, sizeof(text), "%c%d", letter, (int)number);
	(void)gui_draw_pill(x, y, text, GUI_INK, GUI_CREAM);
}

void gui_view_highlight_box(const gui_app_t* app, uint8_t slot, int32_t x, int32_t y, int32_t w,
	int32_t h) {
	if (view_highlighted(app, slot) == true) {
		gui_draw_selection(x, y, w, h);
	}
}

void gui_view_pin(const gui_app_t* app) {
	if (app->pin_valid == false) {
		return;
	}

	int32_t count = (app->hits.count < GUI_MAX_HITS) ? app->hits.count : GUI_MAX_HITS;
	for (int32_t i = count - 1; i >= 0; i--) {
		const gui_hit_t* hit = &app->hits.items[i];
		bool viewed = (hit->kind == (uint8_t)GUI_HIT_PAX) || (hit->kind == (uint8_t)GUI_HIT_LANE)
			|| (hit->kind == (uint8_t)GUI_HIT_BUILDING);
		if ((viewed == true) && (hit->kind == app->pin.kind) && (hit->id == app->pin.id)) {
			gui_draw_selection((int32_t)hit->x, (int32_t)hit->y, (int32_t)hit->w,
				(int32_t)hit->h);
			return;
		}
	}
}
