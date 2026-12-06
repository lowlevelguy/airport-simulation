#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "clock.h"
#include "gui_app.h"
#include "gui_derive.h"
#include "gui_store.h"


/**
 * Helpers shared by the drawn views (gui_view_*.c): tile geometry of the viewport, passengers
 * placed through the animation and registered as hit boxes, queues with their "+N" pill, exit
 * ghosts, one-line flight headers, lane-ID plates, the highlight and pin marks, and the cosmetic
 * cycles. Every cycle is keyed to the displayed simulation tick, never to the wall clock, so a
 * frame is a pure function of the model and the animation state.
 */

/* Constants -------------------------------------------------------------------------------------*/
// Simulation ticks in one real second at the nominal speed (80x): 160
#define GUI_VIEW_TICKS_PER_S	\
	((1000 * REALTIME_TO_SIMULATION_MULTIPLIER) / SIMULATION_MS_PER_TICK)


/* Function prototypes----------------------------------------------------------------------------*/
/**
 * @brief Canvas x of a viewport tile column.
 *
 * @param tile: column 0..30
 *
 * @return its left edge
 */
int32_t gui_view_tx(int32_t tile);

/**
 * @brief Canvas y of a viewport tile row.
 *
 * @param tile: row 0..18
 *
 * @return its top edge
 */
int32_t gui_view_ty(int32_t tile);

/**
 * @brief Fills a rectangle of viewport tiles.
 *
 * @param tx: first column
 * @param ty: first row
 * @param tw: width in tiles
 * @param th: height in tiles
 * @param colour: fill colour
 */
void gui_view_tiles(int32_t tx, int32_t ty, int32_t tw, int32_t th, uint32_t colour);

/**
 * @brief Whether a 1 Hz flash (at the nominal speed) is in its lit half.
 *
 * @param now: displayed simulation tick
 *
 * @return true in the lit half of the period
 */
bool gui_view_blink(tick_t now);

/**
 * @brief Phase of a cosmetic cycle, from the displayed tick.
 *
 * @param now: displayed simulation tick
 * @param period: period in ticks (at least 1)
 * @param offset: phase offset in ticks (per lane, so lanes do not move in unison)
 *
 * @return the phase in 0..1
 */
float gui_view_phase(tick_t now, uint32_t period, uint32_t offset);

/**
 * @brief Places, draws and registers one passenger: through gui_anim_place(), with the highlight
 * mark above it when its flight is highlighted, and a GUI_HIT_PAX box over the drawn sprite.
 *
 * @param app: the state
 * @param pax_index: index in gui_store_t.pax
 * @param tx: target x (its slot)
 * @param ty: target y
 * @param ex: entrance x of the view (where it walks in from)
 * @param ey: entrance y
 */
void gui_view_pax(gui_app_t* app, int32_t pax_index, int32_t tx, int32_t ty, int32_t ex,
	int32_t ey);

/**
 * @brief Draws a lane's queue from one of its positions on, head at the top, in painter's order,
 * with the "+N" pill clamped inside the lane when it overflows (draw_queue() of the mock-up).
 *
 * @param app: the state
 * @param lane: the lane
 * @param first: first lane position drawn (1 when the head is drawn at its server)
 * @param x: left edge of the queue column
 * @param y: top edge
 * @param height: height of the queue area in pixels
 * @param ex: entrance x of the view
 * @param ey: entrance y
 */
void gui_view_queue(gui_app_t* app, const gui_lane_t* lane, int32_t first, int32_t x, int32_t y,
	int32_t height, int32_t ex, int32_t ey);

/**
 * @brief Draws every live exit ghost: back-facing, walking up one tile while it fades, with a
 * green check above it. Ghosts belong to the current view (a view switch resets them).
 *
 * @param app: the state
 */
void gui_view_ghosts(const gui_app_t* app);

/**
 * @brief Draws a one-line header on Slate Dark: the flight tag, the label, a state word and a
 * countdown (an amber pill under 10 minutes, a red pill flashing at 1 Hz under 3). The countdown
 * is dropped when the line would not fit.
 *
 * @param x: left edge
 * @param y: top edge
 * @param w: width (the header is 16 px tall)
 * @param slot: tag slot, or GUI_SLOT_UNKNOWN for no tag
 * @param text: label and state word
 * @param cd: the countdown, or NULL for none
 * @param now: displayed simulation tick (for the flash)
 */
void gui_view_header(int32_t x, int32_t y, int32_t w, uint8_t slot, const char* text,
	const gui_countdown_t* cd, tick_t now);

/**
 * @brief The assigned flight of a check-in group.
 *
 * @param store: the store
 * @param group: check-in group 0..3
 *
 * @return its index in gui_store_t.flights, or -1
 */
int32_t gui_view_flight_of_group(const gui_store_t* store, uint8_t group);

/**
 * @brief Draws a lane-ID plate (key G): Cream text on an Ink pill.
 *
 * @param app: the state
 * @param x: left edge
 * @param y: top edge
 * @param letter: stage letter (C, P, S, L, Q)
 * @param number: lane number, 1-based
 */
void gui_view_lane_id(const gui_app_t* app, int32_t x, int32_t y, char letter, int32_t number);

/**
 * @brief Draws the selection brackets around a box when a tag slot is highlighted.
 *
 * @param app: the state
 * @param slot: tag slot
 * @param x: left edge
 * @param y: top edge
 * @param w: width
 * @param h: height
 */
void gui_view_highlight_box(const gui_app_t* app, uint8_t slot, int32_t x, int32_t y, int32_t w,
	int32_t h);

/**
 * @brief Draws the selection brackets around the pinned item, found among the hit boxes this
 * frame registered (the front-most one).
 *
 * @param app: the state
 */
void gui_view_pin(const gui_app_t* app);
