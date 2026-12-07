/* Includes ------------------------------------------------------------------*/
#include "gui_layout.h"


/* Macros --------------------------------------------------------------------*/
#ifndef BUILD_TESTING
#define STATIC static
#else
#define STATIC
#endif


/* Private functions ---------------------------------------------------------*/
/**
 * @brief Integer division rounding toward minus infinity.
 *
 * @param a: dividend
 * @param b: divisor, positive
 *
 * @return floor(a / b)
 */
STATIC int32_t layout_floor_div(int32_t a, int32_t b) {
	int32_t q = a / b;

	if (((a % b) != 0) && (a < 0)) {
		q--;
	}

	return q;
}


/* Public functions ----------------------------------------------------------*/
int32_t gui_queue_visible(int32_t count, int32_t height) {
	int32_t capacity = ((height - GUI_TILE) / GUI_QUEUE_PITCH_MIN) + 1;

	if (count < capacity) {
		return count;
	}

	return capacity;
}

int32_t gui_queue_pitch(int32_t visible, int32_t height) {
	if (visible <= 1) {
		return GUI_QUEUE_PITCH_MAX;
	}

	int32_t pitch = (height - GUI_TILE) / (visible - 1);

	if (pitch > GUI_QUEUE_PITCH_MAX) {
		return GUI_QUEUE_PITCH_MAX;
	}
	if (pitch < GUI_QUEUE_PITCH_MIN) {
		return GUI_QUEUE_PITCH_MIN;
	}

	return pitch;
}

void gui_queue_layout(int32_t count, int32_t height, gui_queue_layout_t* out) {
	int32_t n = (count > 0) ? count : 0;
	int32_t cap = gui_queue_visible(INT32_MAX, height);
	int32_t shown = (n <= cap) ? n : (cap - 1);

	if (shown < 0) {
		shown = 0;
	}

	out->shown = shown;
	out->pitch = gui_queue_pitch((shown > 1) ? shown : 1, height);
	out->overflow = (n > cap) ? (n - shown) : 0;
}

int32_t gui_bay_x(int32_t bay) {
	return GUI_VIEW_X + (bay * GUI_BAY_PITCH_TILES * GUI_TILE);
}

void gui_serpentine_cell(int32_t slot, int32_t per_column, int32_t* col, int32_t* row) {
	if (per_column <= 0) {
		*col = 0;
		*row = slot;
		return;
	}

	int32_t c = slot / per_column;
	int32_t r = slot % per_column;

	*col = c;
	*row = ((c % 2) == 0) ? r : (per_column - 1 - r);
}

void gui_hits_reset(gui_hits_t* hits) {
	hits->count = 0;
}

void gui_hits_add(gui_hits_t* hits, int32_t x, int32_t y, int32_t w, int32_t h, uint8_t kind,
	uint16_t id) {
	if ((hits->count < 0) || (hits->count >= GUI_MAX_HITS)) {
		return;
	}

	gui_hit_t* hit = &hits->items[hits->count];
	hit->x = (int16_t)x;
	hit->y = (int16_t)y;
	hit->w = (int16_t)w;
	hit->h = (int16_t)h;
	hit->kind = kind;
	hit->id = id;
	hits->count++;
}

bool gui_hits_find(const gui_hits_t* hits, int32_t x, int32_t y, gui_hit_t* out) {
	int32_t count = (hits->count < GUI_MAX_HITS) ? hits->count : GUI_MAX_HITS;

	for (int32_t i = count - 1; i >= 0; i--) {
		const gui_hit_t* hit = &hits->items[i];
		int32_t hx = (int32_t)hit->x;
		int32_t hy = (int32_t)hit->y;
		if ((x >= hx) && (x < (hx + (int32_t)hit->w)) && (y >= hy)
			&& (y < (hy + (int32_t)hit->h))) {
			*out = *hit;
			return true;
		}
	}

	return false;
}

int32_t gui_window_scale(int32_t win_w, int32_t win_h) {
	int32_t sx = win_w / GUI_CANVAS_W;
	int32_t sy = win_h / GUI_CANVAS_H;
	int32_t s = (sx < sy) ? sx : sy;

	return (s > 1) ? s : 1;
}

bool gui_window_to_canvas(int32_t win_w, int32_t win_h, int32_t wx, int32_t wy, int32_t* cx,
	int32_t* cy) {
	int32_t s = gui_window_scale(win_w, win_h);
	int32_t ox = (win_w - (GUI_CANVAS_W * s)) / 2;
	int32_t oy = (win_h - (GUI_CANVAS_H * s)) / 2;

	*cx = layout_floor_div(wx - ox, s);
	*cy = layout_floor_div(wy - oy, s);

	return (*cx >= 0) && (*cx < GUI_CANVAS_W) && (*cy >= 0) && (*cy < GUI_CANVAS_H);
}
