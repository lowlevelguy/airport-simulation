#pragma once

#include <stdbool.h>
#include <stdint.h>


/**
 * The art of the front end, drawn in code through gfx_backend.h (docs/gui/frontend-plan.md,
 * section 3): text plates and pills, flight tags, passengers built from parts, floors, and the
 * airport furniture. Every sprite is generated here from the rules of the plan and of
 * .agents/tools/gui_mockup.py, with the 1 px Outline and the locked palette, so there are no
 * asset files (see assets/ASSETS.md). All coordinates are canvas pixels, top-left corners.
 */

/* Types -----------------------------------------------------------------------------------------*/
typedef enum {
	GUI_FLOOR_WARM,				// check-in hall
	GUI_FLOOR_COOL,				// passport, security, gate lounge
	GUI_FLOOR_DUSK,				// gate boarding-queue columns
} gui_floor_e;

/** One passenger sprite (16 x 16). */
typedef struct {
	uint16_t pax_id;			// chooses the appearance (deterministic hash)
	uint8_t slot;				// tag slot 0..3, or GUI_SLOT_UNKNOWN (bottom bar, Slate Light)
	bool missed;				// grey tag and the red "!" mark
	bool flash;					// the 600 ms red flash after becoming missed
	uint8_t gait;				// 0 standing, 1 left step, 2 right step
	bool back;					// back-facing frame
	bool sway;					// second idle-sway frame (standing only)
	uint8_t alpha;				// 255 opaque; ghosts fade
} gui_pax_look_t;


/* Function prototypes----------------------------------------------------------------------------*/
/**
 * @brief Draws a pill: text on a 10 px high fill with a 1 px Outline border.
 *
 * @param x: left edge
 * @param y: top edge
 * @param text: the label
 * @param fill: fill colour
 * @param fg: text colour (an allowed text pair with @p fill)
 *
 * @return the pill's width: 6 per character plus 4
 */
int32_t gui_draw_pill(int32_t x, int32_t y, const char* text, uint32_t fill, uint32_t fg);

/**
 * @brief Fills a rectangle with a 1 px Outline border.
 *
 * @param x: left edge
 * @param y: top edge
 * @param w: width
 * @param h: height
 * @param fill: fill colour
 */
void gui_draw_box(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t fill);

/**
 * @brief Draws a 1 px border only.
 *
 * @param x: left edge
 * @param y: top edge
 * @param w: width
 * @param h: height
 * @param colour: border colour
 */
void gui_draw_frame(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t colour);

/**
 * @brief Draws the Cream selection outline with corner brackets around a box.
 *
 * @param x: left edge of the box
 * @param y: top edge
 * @param w: width
 * @param h: height
 */
void gui_draw_selection(int32_t x, int32_t y, int32_t w, int32_t h);

/**
 * @brief Draws a 6 x 6 flight tag: Outline border and the 4 x 4 pattern of the slot.
 *
 * @param x: left edge
 * @param y: top edge
 * @param slot: 0..3 (solid, ring, checker, top bar), or GUI_SLOT_UNKNOWN (bottom bar)
 * @param grey: draw the pattern in Slate Light (missed)
 */
void gui_draw_tag(int32_t x, int32_t y, uint8_t slot, bool grey);

/**
 * @brief Draws a tag pattern enlarged, for the check-in livery pillars.
 *
 * @param x: left edge
 * @param y: top edge
 * @param slot: 0..3
 * @param scale: pixels per pattern cell (the sign is 4 * scale + 2 wide)
 */
void gui_draw_bigtag(int32_t x, int32_t y, uint8_t slot, int32_t scale);

/**
 * @brief Livery colour of a slot.
 *
 * @param slot: tag slot (colour is slot mod 4), or GUI_SLOT_UNKNOWN (Slate Light)
 *
 * @return 0xRRGGBB
 */
uint32_t gui_livery(uint8_t slot);

/**
 * @brief Draws a 16 x 16 passenger: head, hair, face, top, tag and missed mark in the top 11
 * rows; legs, shoes and suitcase below (frontend-plan.md 3.3, group 9).
 *
 * @param x: left edge
 * @param y: top edge
 * @param look: what to draw
 */
void gui_draw_passenger(int32_t x, int32_t y, const gui_pax_look_t* look);

/**
 * @brief Draws a detailed floor: checker of two close tones, 1 px grout, 3 deterministic flecks
 * per tile (positions from the tile coordinates, so nothing flickers).
 *
 * @param x: left edge, tile-aligned to the viewport
 * @param y: top edge
 * @param tiles_w: width in tiles
 * @param tiles_h: height in tiles
 * @param kind: the floor
 */
void gui_draw_floor(int32_t x, int32_t y, int32_t tiles_w, int32_t tiles_h, gui_floor_e kind);

/**
 * @brief Draws a continuous asphalt surface with static per-pixel grain (no tile grid).
 *
 * @param x: left edge
 * @param y: top edge
 * @param w: width
 * @param h: height
 */
void gui_draw_asphalt(int32_t x, int32_t y, int32_t w, int32_t h);

/**
 * @brief Draws a status square: filled green when on, hollow Slate when off (shape and colour).
 *
 * @param x: left edge
 * @param y: top edge
 * @param size: 3 for the map LEDs, 8 for the view headers
 * @param on: serving
 */
void gui_draw_led(int32_t x, int32_t y, int32_t size, bool on);

/**
 * @brief Draws a service bar track with an indeterminate busy pulse (no duration is reported,
 * so the fill never pretends to show progress).
 *
 * @param x: left edge
 * @param y: top edge
 * @param w: width of the track
 * @param busy: a passenger is being served
 * @param phase: animation phase in 0..1 (from the simulation tick, so it is deterministic)
 */
void gui_draw_service_bar(int32_t x, int32_t y, int32_t w, bool busy, float phase);

/**
 * @brief Draws a small green check, shown over an exit ghost.
 *
 * @param x: left edge
 * @param y: top edge
 * @param alpha: opacity
 */
void gui_draw_check(int32_t x, int32_t y, uint8_t alpha);

/**
 * @brief Draws a flow chevron ">" (or "<") glyph on a concourse.
 *
 * @param x: left edge
 * @param y: top edge
 * @param colour: glyph colour
 */
void gui_draw_chevron(int32_t x, int32_t y, uint32_t colour);

/**
 * @brief Draws a check-in desk (16 x 16, Tan) with its baggage conveyor to the right (16 x 16).
 *
 * @param x: left edge of the desk
 * @param y: top edge
 */
void gui_draw_desk(int32_t x, int32_t y);

/**
 * @brief Draws a passport booth (32 x 32): counter, glass partition and officer.
 *
 * @param x: left edge
 * @param y: top edge
 */
void gui_draw_booth(int32_t x, int32_t y);

/**
 * @brief Draws a security lane's X-ray tunnel (32 x 48).
 *
 * @param x: left edge
 * @param y: top edge
 */
void gui_draw_xray(int32_t x, int32_t y);

/**
 * @brief Draws a walk-through metal detector arch (14 x 44) with its lamp on the lintel.
 *
 * @param x: left edge
 * @param y: top edge
 * @param on: the lane is serving (green lamp, otherwise unlit Slate)
 */
void gui_draw_arch(int32_t x, int32_t y, bool on);

/**
 * @brief Draws a tray table (32 x 16).
 *
 * @param x: left edge
 * @param y: top edge
 */
void gui_draw_tray(int32_t x, int32_t y);

/**
 * @brief Draws a boarding podium with its agent.
 *
 * @param x: left edge
 * @param y: top edge
 * @param w: width (48)
 * @param h: height (28)
 */
void gui_draw_podium(int32_t x, int32_t y, int32_t w, int32_t h);

/**
 * @brief Draws a jetway (corrugated steel tube with a glass end collar).
 *
 * @param x: left edge
 * @param y: top edge
 * @param w: width
 * @param h: height
 */
void gui_draw_jetway(int32_t x, int32_t y, int32_t w, int32_t h);

/**
 * @brief Draws a parked aircraft seen from above, facing east (48 x 32), with the livery of a
 * slot on the tail. Scenery: drawn while the slot's flight exists.
 *
 * @param x: left edge
 * @param y: top edge
 * @param slot: 0..3
 */
void gui_draw_plane(int32_t x, int32_t y, uint8_t slot);

/**
 * @brief Draws the nose of an aircraft seen through the gate window (64 x 32).
 *
 * @param x: left edge
 * @param y: top edge
 * @param slot: 0..3, for the livery stripe
 */
void gui_draw_plane_nose(int32_t x, int32_t y, uint8_t slot);
