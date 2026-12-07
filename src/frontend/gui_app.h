#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "gui_anim.h"
#include "gui_derive.h"
#include "gui_layout.h"
#include "gui_link.h"
#include "gui_store.h"


/**
 * The whole front end's state, one static instance owned by main.c: the model (store and link),
 * what is derived from it each frame, the animation state, and the UI state (view, selection,
 * hover). Views (gui_views.h) and the HUD (gui_hud.h) draw from it. Everything runs on the main
 * thread, so nothing here is locked.
 */

/* Constants -------------------------------------------------------------------------------------*/
#define GUI_CHEVRON_PERIOD		16		// chevron phases wrap at this many pixels (one tile)


/* Types -----------------------------------------------------------------------------------------*/
typedef enum {
	GUI_VIEW_MAP,
	GUI_VIEW_CHECKIN,
	GUI_VIEW_PASSPORT,
	GUI_VIEW_SECURITY,
	GUI_VIEW_GATE,
	GUI_VIEW_AIRFIELD,			// enabled when the store reports the aircraft capability
	GUI_VIEW_ARRIVALS,			// enabled when the store reports the arrivals capability
	GUI_VIEW_COUNT,
} gui_view_e;

typedef struct {
	// The model, written by gui_net_poll() (or the in-process scenario)
	gui_store_t store;
	gui_link_t link;

	// Derived each frame by gui_app_update()
	uint32_t real_ms;			// real time of this frame
	uint32_t dt_ms;				// real time since the previous frame
	tick_t now;					// displayed simulation tick (gui_link_tick())
	bool have_prev;
	tick_t prev_now;			// displayed tick of the previous frame
	gui_link_state_e link_state;
	gui_clock_t clock;			// unwrapped displayed tick, for "SIM HH:MM"
	gui_flow_t flow;
	float chevron[GUI_FLOW_STAGES];	// scroll phase of each concourse, in pixels (0 when idle)
	gui_banners_t banners;
	gui_anim_t anim;

	// Hit boxes registered by the last drawn frame; input is tested against them
	gui_hits_t hits;

	// UI state
	gui_view_e view;
	uint8_t highlight;			// one bit per tag slot (F1-F4 or a card click)
	bool hover_valid;
	gui_hit_t hover;
	bool pin_valid;				// a click pinned the inspector
	gui_hit_t pin;
	bool show_lane_ids;			// G
	bool show_help;				// H

	// Banners are derived only forward of the latest displayed tick, so that a displayed tick
	// moved back (a stalled or lost link freezes at the last received tick) cannot fire one twice
	bool have_banner_tick;
	tick_t banner_tick;			// high-water mark of the displayed tick
} gui_app_t;


/* Function prototypes----------------------------------------------------------------------------*/
/**
 * @brief Starts the front end with an empty model on the map view.
 *
 * @param app: the state
 */
void gui_app_init(gui_app_t* app);

/**
 * @brief Whether a view can be shown: the five departure views always; AIRFIELD needs the
 * aircraft capability and ARRIVALS the arrivals capability from the last snapshot.
 *
 * @param app: the state
 * @param view: a view
 *
 * @return true when the view is enabled
 */
bool gui_view_enabled(const gui_app_t* app, gui_view_e view);

/**
 * @brief Switches view; the per-view animation records are reset, so everyone snaps.
 *
 * @param app: the state
 * @param view: a view; disabled views are refused
 */
void gui_app_set_view(gui_app_t* app, gui_view_e view);

/**
 * @brief Reads keys and the mouse (gfx_backend.h) against the hit boxes of the previous frame:
 * view keys and tabs, building clicks, F1-F4 and card highlight, hover and pin, Esc, Tab, F11,
 * G and H (docs/gui/frontend-plan.md, section 5.1).
 *
 * @param app: the state
 */
void gui_app_input(gui_app_t* app);

/**
 * @brief The Esc key: closes the help; else clears the selection (the pinned inspector and the
 * flight highlight); else returns to the Global Map (docs/gui/frontend-plan.md, section 5.1).
 *
 * @param app: the state
 */
void gui_app_escape(gui_app_t* app);

/**
 * @brief The Tab key: clears the selection (the pinned inspector and the flight highlight) when
 * there is one; else cycles views 1-5 (docs/gui/frontend-plan.md, section 5.1).
 *
 * @param app: the state
 */
void gui_app_tab(gui_app_t* app);

/**
 * @brief Acts on a click at a canvas point, against the hit boxes of the last drawn frame: a tab
 * or a building opens its view, a card toggles its flight's highlight, a passenger or a lane pins
 * the inspector (clicking the pinned item again, or nothing, unpins it).
 *
 * @param app: the state
 * @param x: canvas x
 * @param y: canvas y
 *
 * @note gui_app_input() calls it for mouse clicks; headless runs call it directly (--click).
 */
void gui_app_click(gui_app_t* app, int32_t x, int32_t y);

/**
 * @brief Sets the hovered item from a canvas point (or clears it).
 *
 * @param app: the state
 * @param x: canvas x
 * @param y: canvas y
 * @param inside: false when the pointer is not over the canvas
 */
void gui_app_hover(gui_app_t* app, int32_t x, int32_t y, bool inside);

/**
 * @brief Derives this frame from the model, after the packets of the frame were applied:
 * displayed tick, link state, clock, missed flags, flow meters and chevrons, banners, and the
 * animation frame.
 *
 * @param app: the state
 * @param real_ms: real time of this frame
 * @param dt_ms: real time since the previous frame
 */
void gui_app_update(gui_app_t* app, uint32_t real_ms, uint32_t dt_ms);

/**
 * @brief Draws one frame (view, then HUD) and rebuilds the hit boxes.
 *
 * @param app: the state
 */
void gui_app_draw(gui_app_t* app);

/**
 * @brief Phase of the 1 Hz flash (alert badges, red countdowns), keyed off the displayed
 * simulation tick so that a frame depends only on the model: half a real second at the
 * simulation speed on, half off. A frozen clock (stalled or lost link) freezes it.
 *
 * @param app: the state
 *
 * @return true in the "on" half
 */
bool gui_app_flash_on(const gui_app_t* app);
