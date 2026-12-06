#pragma once

#include <stdint.h>


/* Constants -------------------------------------------------------------------------------------*/
// Virtual canvas and tile grid (docs/gui/frontend-plan.md, section 4)
#define GUI_CANVAS_W			640
#define GUI_CANVAS_H			360
#define GUI_TILE				16

// Screen partition, in canvas pixels
#define GUI_TOPBAR_H			32
#define GUI_BOTTOM_H			24
#define GUI_SIDEBAR_W			144
#define GUI_VIEW_X				0
#define GUI_VIEW_Y				GUI_TOPBAR_H
#define GUI_VIEW_W				(GUI_CANVAS_W - GUI_SIDEBAR_W)
#define GUI_VIEW_H				(GUI_CANVAS_H - GUI_TOPBAR_H - GUI_BOTTOM_H)

// Queue sprites are drawn at a pitch between these two values (painter's order, head first)
#define GUI_QUEUE_PITCH_MAX		16
#define GUI_QUEUE_PITCH_MIN		11


/* Function prototypes----------------------------------------------------------------------------*/
/**
 * @brief Number of passengers of a queue that are drawn in a lane @p height pixels tall.
 *
 * @param count: passengers in the queue
 * @param height: height of the lane in pixels
 *
 * @return @p count, or the capacity of the lane at the minimum pitch when @p count is larger; the
 * remainder is shown as a "+N" pill by the caller
 */
int32_t gui_queue_visible(int32_t count, int32_t height);

/**
 * @brief Distance in pixels between the tops of consecutive sprites, so that @p visible sprites
 * fit in a lane @p height pixels tall.
 *
 * @param visible: sprites drawn, from gui_queue_visible()
 * @param height: height of the lane in pixels
 *
 * @return a pitch from GUI_QUEUE_PITCH_MIN to GUI_QUEUE_PITCH_MAX
 */
int32_t gui_queue_pitch(int32_t visible, int32_t height);
