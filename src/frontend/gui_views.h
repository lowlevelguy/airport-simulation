#pragma once

#include "gui_app.h"


/**
 * The main viewport (0, 32, 496, 304): the global map and the four departure interior views
 * (docs/gui/frontend-plan.md, sections 4.3 and 4.4). Each view draws only inside the viewport,
 * places its visible passengers through gui_anim_place(), draws the exit ghosts, and registers
 * its building, lane and passenger hit boxes. One file per view.
 */

/* Function prototypes----------------------------------------------------------------------------*/
/**
 * @brief Draws the active view (views 6 and 7 are never active) and finishes the animation
 * frame (gui_anim_finish()).
 *
 * @param app: the state
 */
void gui_view_draw(gui_app_t* app);

/**
 * @brief View 1: the global airport map.
 *
 * @param app: the state
 */
void gui_view_map(gui_app_t* app);

/**
 * @brief View 2: the check-in hall (4 bays of 3 counters).
 *
 * @param app: the state
 */
void gui_view_checkin(gui_app_t* app);

/**
 * @brief View 3: passport control (6 booths, one line each).
 *
 * @param app: the state
 */
void gui_view_passport(gui_app_t* app);

/**
 * @brief View 4: the security checkpoint (4 lanes).
 *
 * @param app: the state
 */
void gui_view_security(gui_app_t* app);

/**
 * @brief View 5: the gate lounges and boarding queues (4 gate bays).
 *
 * @param app: the state
 */
void gui_view_gate(gui_app_t* app);

/**
 * @brief View 6: the airfield (stands, taxilane, runway, approach/hold strips).
 *
 * @param app: the state
 */
void gui_view_airfield(gui_app_t* app);

/**
 * @brief View 7: arriving passengers (deplaning queues, passport booths mirrored, exit).
 *
 * @param app: the state
 */
void gui_view_arrivals(gui_app_t* app);
