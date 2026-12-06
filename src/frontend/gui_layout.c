/* Includes ------------------------------------------------------------------*/
#include "gui_layout.h"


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

// Skeleton stubs below: replaced by the layout module's implementation.
void gui_queue_layout(int32_t count, int32_t height, gui_queue_layout_t* out) {
	(void)count;
	(void)height;
	out->shown = 0;
	out->pitch = GUI_QUEUE_PITCH_MAX;
	out->overflow = 0;
}

int32_t gui_bay_x(int32_t bay) {
	return GUI_VIEW_X + (bay * GUI_BAY_PITCH_TILES * GUI_TILE);
}

void gui_serpentine_cell(int32_t slot, int32_t per_column, int32_t* col, int32_t* row) {
	(void)per_column;
	*col = 0;
	*row = slot;
}

void gui_hits_reset(gui_hits_t* hits) {
	hits->count = 0;
}

void gui_hits_add(gui_hits_t* hits, int32_t x, int32_t y, int32_t w, int32_t h, uint8_t kind,
	uint16_t id) {
	(void)hits;
	(void)x;
	(void)y;
	(void)w;
	(void)h;
	(void)kind;
	(void)id;
}

bool gui_hits_find(const gui_hits_t* hits, int32_t x, int32_t y, gui_hit_t* out) {
	(void)hits;
	(void)x;
	(void)y;
	(void)out;
	return false;
}

int32_t gui_window_scale(int32_t win_w, int32_t win_h) {
	(void)win_w;
	(void)win_h;
	return 1;
}

bool gui_window_to_canvas(int32_t win_w, int32_t win_h, int32_t wx, int32_t wy, int32_t* cx,
	int32_t* cy) {
	(void)win_w;
	(void)win_h;
	*cx = wx;
	*cy = wy;
	return false;
}
