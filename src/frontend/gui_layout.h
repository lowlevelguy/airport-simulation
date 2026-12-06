#pragma once

#include <stdbool.h>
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

// Shared bay grid of the check-in, security and gate views: bay k starts at tile column 8k
#define GUI_BAY_TILES			7
#define GUI_BAY_PITCH_TILES		8

#define GUI_MAX_HITS			512


/* Types -----------------------------------------------------------------------------------------*/
/** How a queue of passengers fills a lane (docs/gui/frontend-plan.md, section 4.5). */
typedef struct {
	int32_t shown;				// sprites drawn: all, or capacity - 1 when the "+N" pill is due
	int32_t pitch;				// distance between consecutive sprite tops
	int32_t overflow;			// N of the "+N" pill, 0 when everyone is drawn
} gui_queue_layout_t;

typedef enum {
	GUI_HIT_NONE,
	GUI_HIT_TAB,				// id: gui_view_e
	GUI_HIT_BUILDING,			// id: gui_view_e it opens
	GUI_HIT_CARD,				// id: tag slot
	GUI_HIT_LANE,				// id: (stage << 8) | lane
	GUI_HIT_PAX,				// id: passenger_id
} gui_hit_kind_e;

typedef struct {
	int16_t x;
	int16_t y;
	int16_t w;
	int16_t h;
	uint8_t kind;				// gui_hit_kind_e
	uint16_t id;
} gui_hit_t;

/** Hit boxes registered while drawing a frame, in painter's order. */
typedef struct {
	gui_hit_t items[GUI_MAX_HITS];
	int32_t count;
} gui_hits_t;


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

/**
 * @brief How a queue fills a lane: everyone while they fit, otherwise capacity - 1 sprites and
 * a "+N" pill in the last slot (as lane_slots() in .agents/tools/gui_mockup.py).
 *
 * @param count: passengers in the queue
 * @param height: height of the lane in pixels
 * @param out: the layout
 */
void gui_queue_layout(int32_t count, int32_t height, gui_queue_layout_t* out);

/**
 * @brief Canvas x of a bay of the shared bay grid.
 *
 * @param bay: 0..3
 *
 * @return its left edge
 */
int32_t gui_bay_x(int32_t bay);

/**
 * @brief Cell of a slot of the boarding serpentine: slot 0 is the top of column 0, running
 * down; the queue continues up column 1 and down column 2 (rows at GUI_QUEUE_PITCH_MIN).
 *
 * @param slot: position in the queue
 * @param per_column: slots per column
 * @param col: column, 0 first
 * @param row: row from the top of the column
 */
void gui_serpentine_cell(int32_t slot, int32_t per_column, int32_t* col, int32_t* row);

/**
 * @brief Empties a hit list.
 *
 * @param hits: the list
 */
void gui_hits_reset(gui_hits_t* hits);

/**
 * @brief Registers a hit box; ignored when the list is full.
 *
 * @param hits: the list
 * @param x: left edge in canvas pixels
 * @param y: top edge
 * @param w: width
 * @param h: height
 * @param kind: a gui_hit_kind_e value
 * @param id: what was hit, by kind
 */
void gui_hits_add(gui_hits_t* hits, int32_t x, int32_t y, int32_t w, int32_t h, uint8_t kind,
	uint16_t id);

/**
 * @brief The front-most hit box under a point: the last one registered wins.
 *
 * @param hits: the list
 * @param x: canvas x
 * @param y: canvas y
 * @param out: the box found
 *
 * @return true when a box contains the point
 */
bool gui_hits_find(const gui_hits_t* hits, int32_t x, int32_t y, gui_hit_t* out);

/**
 * @brief Integer zoom of the canvas in a window: max(1, min(w / 640, h / 360)).
 *
 * @param win_w: window width
 * @param win_h: window height
 *
 * @return the zoom
 */
int32_t gui_window_scale(int32_t win_w, int32_t win_h);

/**
 * @brief Maps a window point to the canvas (centred at the integer zoom, letterboxed).
 *
 * @param win_w: window width
 * @param win_h: window height
 * @param wx: window x
 * @param wy: window y
 * @param cx: canvas x
 * @param cy: canvas y
 *
 * @return true when the point is on the canvas
 */
bool gui_window_to_canvas(int32_t win_w, int32_t win_h, int32_t wx, int32_t wy, int32_t* cx,
	int32_t* cy);
