/* Includes ------------------------------------------------------------------*/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx_backend.h"
#include "gui_layout.h"
#include "gui_palette.h"


/* Private functions ---------------------------------------------------------*/
/**
 * @brief Draws the screen partition and one sample queue, to prove the pipeline end to end.
 *
 * @note Placeholder until the views exist.
 */
static void module_draw(void) {
	gfx_frame_begin(GUI_INK);

	gfx_rect(0, 0, GUI_CANVAS_W, GUI_TOPBAR_H, GUI_SLATE_D);
	gfx_rect(GUI_VIEW_X, GUI_VIEW_Y, GUI_VIEW_W, GUI_VIEW_H, GUI_SLATE_M);
	gfx_rect(GUI_VIEW_W, GUI_VIEW_Y, GUI_SIDEBAR_W, GUI_VIEW_H, GUI_INK);
	gfx_rect(0, GUI_CANVAS_H - GUI_BOTTOM_H, GUI_CANVAS_W, GUI_BOTTOM_H, GUI_SLATE_D);

	// A queue of 30 passengers in a 13-tile lane: 18 are drawn, at the minimum pitch
	int32_t height = 13 * GUI_TILE;
	int32_t visible = gui_queue_visible(30, height);
	int32_t pitch = gui_queue_pitch(visible, height);
	for (int32_t i = 0; i < visible; i++) {
		gfx_rect(2 * GUI_TILE, GUI_VIEW_Y + (4 * GUI_TILE) + (i * pitch), GUI_TILE, GUI_TILE,
			(i % 2) == 0 ? GUI_CREAM : GUI_SLATE_L);
	}

	gfx_frame_end();
}


/* Public functions ----------------------------------------------------------*/
/**
 * @brief Front end entry point.
 *
 * @param argc: argument count
 * @param argv: arguments; "--frames N" exits after N frames, "--screenshot FILE" then saves the
 * last frame to FILE, at scale 1 (both are for headless checks)
 *
 * @return 0 on success, 1 on failure
 */
int main(int argc, char** argv) {
	long frames = -1;
	const char* screenshot = NULL;

	for (int i = 1; i < (argc - 1); i++) {
		if (strcmp(argv[i], "--frames") == 0) {
			frames = strtol(argv[i + 1], NULL, 10);
		} else if (strcmp(argv[i], "--screenshot") == 0) {
			screenshot = argv[i + 1];
		}
	}

	if (gfx_open("AI Smart Airport", (screenshot != NULL) ? 1 : 2) == false) {
		fprintf(stderr, "airport_gui: cannot open the window\n");
		return 1;
	}

	while ((gfx_should_close() == false) && (frames != 0)) {
		module_draw();
		frames--;
	}

	int status = 0;
	if ((screenshot != NULL) && (gfx_save_screenshot(screenshot) == false)) {
		fprintf(stderr, "airport_gui: cannot save %s\n", screenshot);
		status = 1;
	}

	gfx_close();
	return status;
}
