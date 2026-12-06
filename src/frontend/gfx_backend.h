#pragma once

#include <stdbool.h>
#include <stdint.h>


/**
 * Everything the front end needs from the graphics library, and nothing more. Only gfx_raylib.c
 * includes <raylib.h>, so the rest of the front end builds and tests without it. Drawing happens
 * on a GUI_CANVAS_W x GUI_CANVAS_H canvas that is zoomed to the window by an integer factor.
 * Colours are 0xRRGGBB.
 */

/* Types -----------------------------------------------------------------------------------------*/
typedef enum {
	GFX_KEY_1,
	GFX_KEY_2,
	GFX_KEY_3,
	GFX_KEY_4,
	GFX_KEY_5,
	GFX_KEY_6,
	GFX_KEY_7,
	GFX_KEY_ESCAPE,
	GFX_KEY_TAB,
	GFX_KEY_F1,
	GFX_KEY_F2,
	GFX_KEY_F3,
	GFX_KEY_F4,
	GFX_KEY_F11,
	GFX_KEY_G,
	GFX_KEY_H,
	GFX_KEY_COUNT,
} gfx_key_e;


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
 * @brief Fills a rectangle of the canvas, blended over what is there.
 *
 * @param x: left edge in canvas pixels
 * @param y: top edge in canvas pixels
 * @param w: width in pixels
 * @param h: height in pixels
 * @param colour: fill colour
 * @param alpha: opacity, 0 (invisible) to 255 (as gfx_rect())
 */
void gfx_rect_alpha(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t colour, uint8_t alpha);

/**
 * @brief Draws text in the 6 x 8 cell bitmap font of gui_font.h, without anti-aliasing.
 *
 * @param x: left edge of the first cell
 * @param y: top edge
 * @param text: characters of the font's set (others draw as a space)
 * @param colour: text colour
 */
void gfx_text(int32_t x, int32_t y, const char* text, uint32_t colour);

/**
 * @brief Whether a key went down since the previous frame.
 *
 * @param key: the key
 *
 * @return true on the frame it was pressed
 */
bool gfx_key_pressed(gfx_key_e key);

/**
 * @brief The mouse position on the canvas.
 *
 * @param x: canvas x
 * @param y: canvas y
 *
 * @return true when the pointer is over the canvas (false in the letterbox or headless)
 */
bool gfx_mouse(int32_t* x, int32_t* y);

/**
 * @brief Whether the left mouse button went down since the previous frame.
 *
 * @return true on the frame it was pressed
 */
bool gfx_mouse_clicked(void);

/**
 * @brief Switches between borderless fullscreen and a window at 2x.
 */
void gfx_toggle_fullscreen(void);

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
