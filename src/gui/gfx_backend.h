#pragma once

#include <stdbool.h>
#include <stdint.h>


/**
 * Everything the front end needs from the graphics library, and nothing more. Only gfx_raylib.c
 * includes <raylib.h>, so the rest of the front end builds and tests without it. Drawing happens
 * on a GUI_CANVAS_W x GUI_CANVAS_H canvas that is zoomed to the window by an integer factor.
 * Colours are 0xRRGGBB.
 */

/* Function prototypes----------------------------------------------------------------------------*/
/**
 * @brief Opens the window at @p scale times the canvas size, at 60 frames per second.
 *
 * @param title: window title
 * @param scale: initial integer scale of the canvas
 *
 * @return true on success
 */
bool gfx_open(const char* title, int32_t scale);

/**
 * @brief Closes the window.
 */
void gfx_close(void);

/**
 * @brief Whether the user asked to close the window.
 *
 * @return true when the window should close
 */
bool gfx_should_close(void);

/**
 * @brief Starts a frame: the canvas is cleared to @p colour, and subsequent drawing goes to it.
 *
 * @param colour: background colour
 */
void gfx_frame_begin(uint32_t colour);

/**
 * @brief Ends the frame and presents it. The canvas is drawn at the largest integer zoom that fits
 * the window, centred, with black bars around it.
 */
void gfx_frame_end(void);

/**
 * @brief Fills a rectangle of the canvas.
 *
 * @param x: left edge in canvas pixels
 * @param y: top edge in canvas pixels
 * @param w: width in pixels
 * @param h: height in pixels
 * @param colour: fill colour
 */
void gfx_rect(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t colour);

/**
 * @brief Saves what the last frame showed, as a PNG.
 *
 * @param path: output file
 *
 * @return true on success
 *
 * @note Call between gfx_frame_end() and the next gfx_frame_begin(). The image is the window, so it
 * is the canvas at its native size only when the window was opened with a scale of 1.
 */
bool gfx_save_screenshot(const char* path);
