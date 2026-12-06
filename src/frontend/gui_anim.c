/* Includes ------------------------------------------------------------------*/
#include <stddef.h>

#include "gui_anim.h"


/* Public functions ----------------------------------------------------------*/
// Skeleton stub: replaced by the module's implementation.
int32_t gui_anim_hops(uint8_t from, uint8_t to) {
	(void)from;
	(void)to;
	return (int32_t)0;
}

float gui_anim_ease_out(float t) {
	(void)t;
	return (float)0;
}

void gui_anim_init(gui_anim_t* anim) {
	(void)anim;
}

void gui_anim_reset_view(gui_anim_t* anim) {
	(void)anim;
}

void gui_anim_frame(gui_anim_t* anim, const gui_store_t* store, uint32_t dt_ms) {
	(void)anim;
	(void)store;
	(void)dt_ms;
}

void gui_anim_place(gui_anim_t* anim, const gui_store_t* store, int32_t pax_index, int32_t tx, int32_t ty, int32_t ex, int32_t ey, gui_anim_sprite_t* out) {
	(void)anim;
	(void)store;
	(void)pax_index;
	(void)tx;
	(void)ty;
	(void)ex;
	(void)ey;
	(void)out;
}

void gui_anim_finish(gui_anim_t* anim, const gui_store_t* store) {
	(void)anim;
	(void)store;
}

void gui_anim_ghost_pose(const gui_ghost_t* ghost, int32_t* x, int32_t* y, uint8_t* alpha, uint8_t* gait) {
	(void)ghost;
	(void)x;
	(void)y;
	(void)alpha;
	(void)gait;
}
