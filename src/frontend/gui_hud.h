#pragma once

#include "gui_app.h"


/**
 * The chrome drawn over every view (docs/gui/frontend-plan.md, sections 4.2 and 4.6): top bar
 * (clock, speed and source tag, connection pill, tabs, counters), the four flight cards of the
 * sidebar, the bottom strip (hover or pinned inspector, dropped-packet counter, tag legend), the
 * banner and the H help overlay.
 */

/* Function prototypes----------------------------------------------------------------------------*/
/**
 * @brief Draws the HUD and registers the tab and card hit boxes.
 *
 * @param app: the state
 */
void gui_hud_draw(gui_app_t* app);
