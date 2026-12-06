#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "gui_store.h"


/**
 * Animation of passengers toward the model (docs/gui/frontend-plan.md, sections 4.5 and 5.3).
 * The model is authoritative: a change applies to it at once, and the screen eases toward it.
 * Pure C, no graphics.
 *
 * Two layers:
 * - tracking, view-independent: for every stored passenger, its location this frame and the
 *   previous one, and the missed flash;
 * - records, per view: where each passenger visible in the current view is drawn. A view places
 *   every visible passenger each frame with its target pixel; the record eases toward it.
 *
 * Animate only single steps (rule 2): a passenger animates when its location changed by at most
 * one hop (gui_anim_hops()) and, within the same location, its queue position by at most one,
 * measured from what it is walking toward (so a move mid-walk retargets from where it is drawn);
 * a bigger change snaps. A passenger new to the view walks in from the view's entrance when its
 * location changed by one hop this frame, and snaps otherwise (a view switch snaps everyone, even
 * one that moved in the same frame). A passenger first learnt from a snapshot (rather than from
 * a PASSENGER_CREATED) was not seen arriving: it snaps into place on its first frame.
 * A passenger that leaves the view from the head of its lane by one hop becomes an exit ghost.
 */

/* Constants -------------------------------------------------------------------------------------*/
#define GUI_ANIM_SLOT_MS		140		// slot easing, ease-out (two gait frames)
#define GUI_ANIM_WALK_MIN_MS	140		// entry and lane-change walks: by distance, in this range
#define GUI_ANIM_WALK_MAX_MS	250
#define GUI_ANIM_WALK_MS_PER_PX	4
#define GUI_ANIM_GHOST_MS		180		// exit ghost: walks up one tile while fading
#define GUI_ANIM_FLASH_MS		600		// red flash on becoming missed
#define GUI_ANIM_GAIT_MS		70		// per step frame
#define GUI_MAX_GHOSTS			128
#define GUI_LOC_OUTSIDE			0xFFu	// not in the airport: removed, unrouted or unknown


/* Types -----------------------------------------------------------------------------------------*/
/** How to draw one placed passenger this frame. */
typedef struct {
	int32_t x;					// canvas pixels, rounded once
	int32_t y;
	uint8_t gait;				// 0 standing, 1 left step, 2 right step
	bool back;					// back-facing: moving up
	bool flash;					// in the red flash after becoming missed
} gui_anim_sprite_t;

typedef struct {
	bool used;
	uint16_t pax_id;
	uint8_t slot;				// tag slot when it left
	bool missed;
	float x;					// where the exit walk started
	float y;
	uint32_t age_ms;
} gui_ghost_t;

/** View-independent tracking, indexed like gui_store_t.pax. */
typedef struct {
	bool used;
	uint16_t pax_id;
	uint8_t prev_loc;			// location at the previous frame: GUI_LOC_OUTSIDE if new, or
								// `loc` when it is to snap (snapshot-learnt, view switch)
	uint8_t loc;				// location this frame
	bool missed;
	uint32_t flash_ms;			// remaining red flash
} gui_anim_track_t;

/** Per-view drawn state, indexed like gui_store_t.pax. */
typedef struct {
	bool used;
	bool placed;				// placed this frame
	uint16_t pax_id;
	uint8_t loc;				// the location it is drawn toward
	int16_t pos;				// the queue position it is drawn toward
	float x;					// drawn position
	float y;
	float from_x;
	float from_y;
	float to_x;
	float to_y;
	uint32_t elapsed_ms;
	uint32_t dur_ms;			// 0 when settled
	uint32_t step_ms;			// time spent moving, for the gait phase
	bool back;
	bool walk;					// linear walk timed by distance; false: ease-out slot shift
	uint8_t slot;				// last known tag slot and missed flag, for its exit ghost
	bool missed;
} gui_anim_rec_t;

typedef struct {
	gui_anim_track_t track[GUI_MAX_PAX];
	gui_anim_rec_t rec[GUI_MAX_PAX];
	gui_ghost_t ghosts[GUI_MAX_GHOSTS];
	uint32_t dt_ms;				// of the current frame
	bool snap_next;				// the view was reset: the next frame counts no one as moved
} gui_anim_t;


/* Function prototypes----------------------------------------------------------------------------*/
/**
 * @brief Size of a location change in the stage graph.
 *
 * @param from: a wire location, GUI_LOC_UNROUTED or GUI_LOC_OUTSIDE
 * @param to: a wire location, GUI_LOC_UNROUTED, GUI_LOCATION_REMOVED or GUI_LOC_OUTSIDE
 *
 * @return 0 when equal; 1 for a lane change within a stage, for any removal (leaving, or a
 * send-back) and for any move backwards; otherwise the number of stages moved forward, counting
 * outside (unrouted) as the stage before check-in
 */
int32_t gui_anim_hops(uint8_t from, uint8_t to);

/**
 * @brief Ease-out curve.
 *
 * @param t: progress in 0..1 (clamped)
 *
 * @return eased progress in 0..1
 */
float gui_anim_ease_out(float t);

/**
 * @brief Starts with nothing tracked or drawn.
 *
 * @param anim: the animation state
 */
void gui_anim_init(gui_anim_t* anim);

/**
 * @brief Forgets the per-view records and ghosts, so the next frame snaps everyone; call on a
 * view switch.
 *
 * @param anim: the animation state
 *
 * @details Every tracked passenger counts as not having moved, both now and in the next
 * gui_anim_frame() (which would otherwise see a move made since the last frame as one hop and
 * walk the passenger in from the new view's entrance).
 */
void gui_anim_reset_view(gui_anim_t* anim);

/**
 * @brief Starts a frame, after the store has been updated and before any placing: ages ghosts
 * and flashes, updates the tracking from the store, and marks every record unplaced.
 *
 * @param anim: the animation state
 * @param store: the store
 * @param dt_ms: real time since the previous frame
 */
void gui_anim_frame(gui_anim_t* anim, const gui_store_t* store, uint32_t dt_ms);

/**
 * @brief Places one visible passenger and returns how to draw it.
 *
 * @param anim: the animation state
 * @param store: the store
 * @param pax_index: index in gui_store_t.pax
 * @param tx: target x in canvas pixels (its slot)
 * @param ty: target y
 * @param ex: entrance x: where it starts when it walks into this view
 * @param ey: entrance y
 * @param out: how to draw it
 */
void gui_anim_place(gui_anim_t* anim, const gui_store_t* store, int32_t pax_index, int32_t tx,
	int32_t ty, int32_t ex, int32_t ey, gui_anim_sprite_t* out);

/**
 * @brief Ends the placing of a frame: every record not placed is dropped, and becomes an exit
 * ghost when its passenger left the head of its lane by one hop.
 *
 * @param anim: the animation state
 * @param store: the store
 */
void gui_anim_finish(gui_anim_t* anim, const gui_store_t* store);

/**
 * @brief Where and how to draw a live ghost.
 *
 * @param ghost: a ghost with `used` set
 * @param x: drawn x
 * @param y: drawn y (one tile above the start at the end of its life)
 * @param alpha: opacity, 255 down to 0
 * @param gait: step frame (ghosts walk, back-facing)
 */
void gui_anim_ghost_pose(const gui_ghost_t* ghost, int32_t* x, int32_t* y, uint8_t* alpha,
	uint8_t* gait);
