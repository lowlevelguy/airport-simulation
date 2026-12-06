/* Includes ------------------------------------------------------------------*/
#include <stddef.h>
#include <string.h>

#include "gui_anim.h"


/* Macros --------------------------------------------------------------------*/
#ifndef BUILD_TESTING
#define STATIC static
#else
#define STATIC
#endif

#define ANIM_GAIT_PHASE			37u		// per passenger_id, so passengers do not step in unison
#define ANIM_GHOST_RISE			16.0f	// one tile, over the ghost's life
#define ANIM_SQRT_STEPS			24		// Newton iterations, ample for any canvas distance

_Static_assert(GUI_LOCATION_REMOVED == GUI_LOC_OUTSIDE, "removal and outside share one value");


/* Private functions ---------------------------------------------------------*/
/**
 * @brief Rank of a location in the stage graph.
 *
 * @param loc: a wire location, GUI_LOC_UNROUTED or GUI_LOC_OUTSIDE
 *
 * @return -1 outside the airport (unrouted, removed, unknown), otherwise its stage
 */
STATIC int32_t anim_rank(uint8_t loc) {
	if ((loc == GUI_LOC_UNROUTED) || (loc == GUI_LOC_OUTSIDE)) {
		return -1;
	}

	return (int32_t)GUI_LOCATION_STAGE(loc);
}

/**
 * @brief Rounds to the nearest integer, halves away from zero (the one rounding of a frame).
 *
 * @param v: a canvas coordinate
 *
 * @return the rounded value
 */
STATIC int32_t anim_round(float v) {
	if (v < 0.0f) {
		return (int32_t)(v - 0.5f);
	}

	return (int32_t)(v + 0.5f);
}

/**
 * @brief Square root by Newton's method (the test targets do not link libm).
 *
 * @param v: a non-negative value
 *
 * @return its square root, 0 for v <= 0
 */
STATIC float anim_sqrt(float v) {
	if (v > 0.0f) {
		float x = (v > 1.0f) ? v : 1.0f;
		for (int32_t i = 0; i < ANIM_SQRT_STEPS; i++) {
			x = 0.5f * (x + (v / x));
		}
		return x;
	}

	return 0.0f;
}

/**
 * @brief Duration of a walk over a distance: 4 ms per pixel, from 140 to 250 ms.
 *
 * @param dx: horizontal distance in pixels
 * @param dy: vertical distance in pixels
 *
 * @return the duration in ms
 */
STATIC uint32_t anim_walk_ms(float dx, float dy) {
	float ms = anim_sqrt((dx * dx) + (dy * dy)) * (float)GUI_ANIM_WALK_MS_PER_PX;

	if (ms < (float)GUI_ANIM_WALK_MIN_MS) {
		return GUI_ANIM_WALK_MIN_MS;
	}
	if (ms > (float)GUI_ANIM_WALK_MAX_MS) {
		return GUI_ANIM_WALK_MAX_MS;
	}

	return (uint32_t)ms;
}

/**
 * @brief Puts a record at its target at once.
 *
 * @param rec: the record
 * @param tx: target x
 * @param ty: target y
 */
STATIC void anim_snap(gui_anim_rec_t* rec, int32_t tx, int32_t ty) {
	rec->x = (float)tx;
	rec->y = (float)ty;
	rec->from_x = rec->x;
	rec->from_y = rec->y;
	rec->to_x = rec->x;
	rec->to_y = rec->y;
	rec->elapsed_ms = 0;
	rec->dur_ms = 0;
	rec->step_ms = 0;
	rec->back = false;
	rec->walk = false;
}

/**
 * @brief Starts a move of a record from a point to its target.
 *
 * @param rec: the record
 * @param fx: start x
 * @param fy: start y
 * @param tx: target x
 * @param ty: target y
 * @param walk: true for a linear walk timed by distance, false for a 140 ms ease-out slot shift
 *
 * @note The gait phase (step_ms) carries over, so a retargeted walk keeps its stride.
 */
STATIC void anim_start(gui_anim_rec_t* rec, float fx, float fy, int32_t tx, int32_t ty,
	bool walk) {
	rec->x = fx;
	rec->y = fy;
	rec->from_x = fx;
	rec->from_y = fy;
	rec->to_x = (float)tx;
	rec->to_y = (float)ty;
	rec->elapsed_ms = 0;
	rec->walk = walk;
	rec->back = rec->to_y < rec->from_y;
	if (walk == true) {
		rec->dur_ms = anim_walk_ms(rec->to_x - fx, rec->to_y - fy);
	} else {
		rec->dur_ms = GUI_ANIM_SLOT_MS;
	}
}

/**
 * @brief Advances a moving record by one frame.
 *
 * @param rec: the record
 * @param dt_ms: frame time
 */
STATIC void anim_advance(gui_anim_rec_t* rec, uint32_t dt_ms) {
	if (rec->dur_ms == 0u) {
		return;
	}

	rec->elapsed_ms += dt_ms;
	rec->step_ms += dt_ms;
	if (rec->elapsed_ms >= rec->dur_ms) {
		anim_snap(rec, anim_round(rec->to_x), anim_round(rec->to_y));
		return;
	}

	float t = (float)rec->elapsed_ms / (float)rec->dur_ms;
	float e = (rec->walk == true) ? t : gui_anim_ease_out(t);
	rec->x = rec->from_x + ((rec->to_x - rec->from_x) * e);
	rec->y = rec->from_y + ((rec->to_y - rec->from_y) * e);
}

/**
 * @brief Drops a record, leaving an exit ghost when its passenger left the head of its lane by
 * one hop.
 *
 * @param anim: the animation state
 * @param store: the store
 * @param rec: a used record
 */
STATIC void anim_retire(gui_anim_t* anim, const gui_store_t* store, gui_anim_rec_t* rec) {
	int32_t index = gui_store_find_pax(store, rec->pax_id);
	uint8_t now = (index < 0) ? GUI_LOCATION_REMOVED : store->pax[index].location;

	if ((gui_anim_hops(rec->loc, now) == 1) && (rec->pos == 0)) {
		for (int32_t g = 0; g < GUI_MAX_GHOSTS; g++) {
			gui_ghost_t* ghost = &anim->ghosts[g];
			if (ghost->used == false) {
				ghost->used = true;
				ghost->pax_id = rec->pax_id;
				ghost->slot = rec->slot;
				ghost->missed = rec->missed;
				ghost->x = rec->x;
				ghost->y = rec->y;
				ghost->age_ms = 0;
				break;
			}
		}
	}

	(void)memset(rec, 0, sizeof(*rec));
}


/* Public functions ----------------------------------------------------------*/
int32_t gui_anim_hops(uint8_t from, uint8_t to) {
	if (from == to) {
		return 0;
	}
	if (to == GUI_LOC_OUTSIDE) {
		return 1;
	}

	int32_t a = anim_rank(from);
	int32_t b = anim_rank(to);
	if (a == b) {
		return (a < 0) ? 0 : 1;		// outside and unrouted are one node; else a lane change
	}
	if (b < a) {
		return 1;
	}

	return b - a;
}

float gui_anim_ease_out(float t) {
	if (t < 0.0f) {
		return 0.0f;
	}
	if (t > 1.0f) {
		return 1.0f;
	}

	float u = 1.0f - t;
	return 1.0f - (u * u);
}

void gui_anim_init(gui_anim_t* anim) {
	(void)memset(anim, 0, sizeof(*anim));
}

void gui_anim_reset_view(gui_anim_t* anim) {
	(void)memset(anim->rec, 0, sizeof(anim->rec));
	(void)memset(anim->ghosts, 0, sizeof(anim->ghosts));
	for (int32_t i = 0; i < GUI_MAX_PAX; i++) {
		anim->track[i].prev_loc = anim->track[i].loc;
	}
	anim->snap_next = true;
}

void gui_anim_frame(gui_anim_t* anim, const gui_store_t* store, uint32_t dt_ms) {
	anim->dt_ms = dt_ms;

	for (int32_t g = 0; g < GUI_MAX_GHOSTS; g++) {
		gui_ghost_t* ghost = &anim->ghosts[g];
		if (ghost->used == true) {
			ghost->age_ms += dt_ms;
			if (ghost->age_ms >= GUI_ANIM_GHOST_MS) {
				ghost->used = false;
			}
		}
	}

	for (int32_t i = 0; i < GUI_MAX_PAX; i++) {
		const gui_pax_t* pax = &store->pax[i];
		gui_anim_track_t* track = &anim->track[i];

		if (pax->used == false) {
			(void)memset(track, 0, sizeof(*track));
		} else if ((track->used == false) || (track->pax_id != pax->id)) {
			track->used = true;
			track->pax_id = pax->id;
			track->prev_loc = GUI_LOC_OUTSIDE;
			if ((pax->from_snapshot == true) || (anim->snap_next == true)) {
				track->prev_loc = pax->location;	// not seen arriving: snaps into place
			}
			track->loc = pax->location;
			track->missed = pax->missed;	// already missed when first seen: no flash
			track->flash_ms = 0;
		} else {
			track->prev_loc = (anim->snap_next == true) ? pax->location : track->loc;
			track->loc = pax->location;
			track->flash_ms = (track->flash_ms > dt_ms) ? (track->flash_ms - dt_ms) : 0u;
			if ((pax->missed == true) && (track->missed == false)) {
				track->flash_ms = GUI_ANIM_FLASH_MS;
			}
			track->missed = pax->missed;
		}
	}

	for (int32_t i = 0; i < GUI_MAX_PAX; i++) {
		anim->rec[i].placed = false;
	}
	anim->snap_next = false;
}

void gui_anim_place(gui_anim_t* anim, const gui_store_t* store, int32_t pax_index, int32_t tx,
	int32_t ty, int32_t ex, int32_t ey, gui_anim_sprite_t* out) {
	out->x = tx;
	out->y = ty;
	out->gait = 0;
	out->back = false;
	out->flash = false;
	if ((pax_index < 0) || (pax_index >= GUI_MAX_PAX) || (store->pax[pax_index].used == false)) {
		return;
	}

	const gui_pax_t* pax = &store->pax[pax_index];
	const gui_anim_track_t* track = &anim->track[pax_index];
	gui_anim_rec_t* rec = &anim->rec[pax_index];
	bool tracked = (track->used == true) && (track->pax_id == pax->id);
	int32_t pos = gui_store_pax_position(store, pax_index);

	if ((rec->used == true) && (rec->pax_id != pax->id)) {
		anim_retire(anim, store, rec);	// the store slot was reused this frame
	}

	bool advance = (rec->placed == false);
	if (rec->used == false) {
		rec->used = true;
		rec->pax_id = pax->id;
		anim_snap(rec, tx, ty);
		if ((tracked == true) && (gui_anim_hops(track->prev_loc, track->loc) == 1)) {
			anim_start(rec, (float)ex, (float)ey, tx, ty, true);
		}
	} else {
		bool moved = (pax->location != rec->loc);
		int32_t size = (int32_t)pos - (int32_t)rec->pos;
		if (moved == true) {
			size = gui_anim_hops(rec->loc, pax->location);
		} else if (size < 0) {
			size = -size;
		}

		if (size > 1) {
			anim_snap(rec, tx, ty);
		} else if ((anim_round(rec->to_x) != tx) || (anim_round(rec->to_y) != ty)) {
			// a walk retargeted by a queue shift stays a walk, at walking speed
			bool walk = (moved == true) || ((rec->walk == true) && (rec->dur_ms > 0u));
			anim_start(rec, rec->x, rec->y, tx, ty, walk);
		}
	}

	rec->placed = true;
	rec->loc = pax->location;
	rec->pos = (int16_t)pos;
	rec->slot = pax->slot;
	rec->missed = pax->missed;
	if (advance == true) {
		anim_advance(rec, anim->dt_ms);
	}

	out->x = anim_round(rec->x);
	out->y = anim_round(rec->y);
	if (rec->dur_ms > 0u) {
		uint32_t phase = (rec->step_ms + ((uint32_t)pax->id * ANIM_GAIT_PHASE)) / GUI_ANIM_GAIT_MS;
		out->gait = (uint8_t)(1u + (phase % 2u));
		out->back = rec->back;
	}
	out->flash = (tracked == true) && (track->flash_ms > 0u);
}

void gui_anim_finish(gui_anim_t* anim, const gui_store_t* store) {
	for (int32_t i = 0; i < GUI_MAX_PAX; i++) {
		gui_anim_rec_t* rec = &anim->rec[i];
		if ((rec->used == true) && (rec->placed == false)) {
			anim_retire(anim, store, rec);
		}
	}
}

void gui_anim_ghost_pose(const gui_ghost_t* ghost, int32_t* x, int32_t* y, uint8_t* alpha,
	uint8_t* gait) {
	uint32_t age = (ghost->age_ms < GUI_ANIM_GHOST_MS) ? ghost->age_ms : GUI_ANIM_GHOST_MS;
	float life = (float)age / (float)GUI_ANIM_GHOST_MS;
	uint32_t phase = (age + ((uint32_t)ghost->pax_id * ANIM_GAIT_PHASE)) / GUI_ANIM_GAIT_MS;

	*x = anim_round(ghost->x);
	*y = anim_round(ghost->y - (ANIM_GHOST_RISE * life));
	*alpha = (uint8_t)anim_round(255.0f * (1.0f - life));
	*gait = (uint8_t)(1u + (phase % 2u));
}
