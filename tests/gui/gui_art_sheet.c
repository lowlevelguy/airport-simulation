/*
 * Art sheet: draws every sprite, floor, furniture piece, pill and text pair of gui_draw.h on the
 * 640 x 360 canvas and saves it, so the art can be looked at and kept as a golden image. The top
 * left 336 x 190 pixels repeat render_sheet() of .agents/tools/gui_mockup.py at 1x, pixel for
 * pixel, so the passengers and the font can be compared with the mock-up.
 *
 * Usage: gui_art_sheet OUTPUT.png [--pax | --bench FRAMES]
 * --pax saves passengers 1..240 in every frame combination instead (for a pixel comparison with
 * the mock-up); --bench draws FRAMES frames of a full viewport of asphalt and floor and prints
 * the time per frame, without saving.
 */

/* Includes ------------------------------------------------------------------*/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "gfx_backend.h"
#include "gui_draw.h"
#include "gui_layout.h"
#include "gui_palette.h"
#include "gui_store.h"


/* Private functions ---------------------------------------------------------*/
/**
 * @brief Draws a passenger with the usual defaults.
 *
 * @param x: left edge
 * @param y: top edge
 * @param pax_id: passenger ID
 * @param slot: tag slot
 * @param missed: missed state
 * @param gait: gait frame
 * @param back: back-facing frame
 */
static void sheet_pax(int32_t x, int32_t y, uint16_t pax_id, uint8_t slot, bool missed,
	uint8_t gait, bool back) {
	gui_pax_look_t look = {0};

	look.pax_id = pax_id;
	look.slot = slot;
	look.missed = missed;
	look.gait = gait;
	look.back = back;
	look.alpha = 255u;
	gui_draw_passenger(x, y, &look);
}

/**
 * @brief The passenger sheet of the mock-up (render_sheet()), at 1x.
 */
static void sheet_mockup(void) {
	gfx_text(4, 3, "PASSENGER VARIANTS 16X16", GUI_CREAM);
	for (int32_t n = 0; n < 16; n++) {
		sheet_pax(4 + ((n % 8) * 40), 16 + ((n / 8) * 26), (uint16_t)(n + 1), (uint8_t)(n % 4),
			false, 0u, false);
	}

	gfx_text(4, 70, "PITCH 16", GUI_SLATE_L);
	gfx_text(100, 70, "PITCH 11", GUI_SLATE_L);
	for (int32_t n = 0; n < 6; n++) {
		sheet_pax(10, 80 + (n * 16), (uint16_t)(40 + n), (uint8_t)(n % 4), false, 0u, false);
		sheet_pax(106, 80 + (n * 11), (uint16_t)(40 + n), (uint8_t)(n % 4), false, 0u, false);
	}

	gfx_text(180, 70, "MISSED / FLIGHT TAGS", GUI_SLATE_L);
	sheet_pax(184, 80, 12u, 0u, true, 0u, false);
	for (int32_t k = 0; k < 4; k++) {
		sheet_pax(212 + (k * 20), 80, 12u, (uint8_t)k, false, 0u, false);
	}

	gfx_text(180, 108, "GAIT: STAND  A  B", GUI_SLATE_L);
	for (int32_t row = 0; row < 2; row++) {
		for (int32_t g = 0; g < 3; g++) {
			sheet_pax(184 + (g * 40), 118 + (row * 22), 23u, 1u, false, (uint8_t)g, row == 1);
		}
	}
	gfx_text(184 + (3 * 40), 126, "FRONT", GUI_SLATE_L);
	gfx_text(184 + (3 * 40), 148, "BACK", GUI_SLATE_L);
}

/**
 * @brief Tags, the unknown flight, and the extra passenger frames: flash, sway and a ghost.
 */
static void sheet_tags_and_frames(void) {
	gui_pax_look_t look = {0};

	gfx_text(344, 3, "TAGS  UNKNOWN  MISSED", GUI_SLATE_L);
	for (int32_t k = 0; k < 4; k++) {
		gui_draw_tag(344 + (k * 9), 14, (uint8_t)k, false);
		gui_draw_tag(434 + (k * 9), 14, (uint8_t)k, true);
		gui_draw_bigtag(344 + (k * 18), 24, (uint8_t)k, 3);
	}
	gui_draw_tag(392, 14, GUI_SLOT_UNKNOWN, false);
	gui_draw_bigtag(420, 24, GUI_SLOT_UNKNOWN, 3);

	gfx_text(344, 46, "UNK  FLASH  SWAY  GHOST", GUI_SLATE_L);
	look.alpha = 255u;
	look.pax_id = 5u;
	look.slot = GUI_SLOT_UNKNOWN;
	gui_draw_passenger(344, 58, &look);
	look.missed = true;
	gui_draw_passenger(364, 58, &look);

	look.pax_id = 12u;
	look.slot = 0u;
	look.flash = true;
	gui_draw_passenger(392, 58, &look);

	look.missed = false;
	look.flash = false;
	look.pax_id = 7u;
	look.slot = 2u;
	gui_draw_passenger(424, 58, &look);
	look.sway = true;
	gui_draw_passenger(442, 58, &look);

	// A ghost walking away on a floor, and an opaque twin for comparison
	gui_draw_floor(472, 56, 2, 2, GUI_FLOOR_COOL);
	look.sway = false;
	look.pax_id = 23u;
	look.slot = 1u;
	look.back = true;
	look.gait = 1u;
	look.alpha = 128u;
	gui_draw_passenger(480, 68, &look);
	gui_draw_check(484, 59, 128u);
	look.alpha = 255u;
	gui_draw_passenger(510, 68, &look);
	gui_draw_check(514, 59, 255u);
}

/**
 * @brief Pills and every allowed text pair (frontend-plan.md 3.2), and the character set.
 */
static void sheet_text(void) {
	int32_t x = 344;

	gfx_text(344, 90, "PILLS AND TEXT PAIRS", GUI_SLATE_L);
	x += gui_draw_pill(x, 102, "CHK-IN", GUI_OK, GUI_INK) + 4;
	x += gui_draw_pill(x, 102, "T-9M", GUI_WARN, GUI_INK) + 4;
	x += gui_draw_pill(x, 102, "M:2", GUI_ALERT_FILL, GUI_CREAM) + 4;
	x += gui_draw_pill(x, 102, "SCHED", GUI_SLATE_D, GUI_CREAM) + 4;
	(void)gui_draw_pill(x, 102, "+12", GUI_SLATE_M, GUI_CREAM);

	gfx_text(344, 116, "CREAM", GUI_CREAM);
	gfx_text(380, 116, "AMBER", GUI_WARN);
	gfx_text(416, 116, "GREEN", GUI_OK);
	gfx_text(452, 116, "SLATE", GUI_SLATE_L);
	gfx_rect(488, 114, 44, 11, GUI_SLATE_D);
	gfx_text(490, 116, "ON SLD", GUI_CREAM);

	gfx_text(344, 130, "ABCDEFGHIJKLMNOPQRSTUVWXYZ", GUI_CREAM);
	gfx_text(344, 140, "0123456789 :-+/!.%<> lower?", GUI_CREAM);

	// Selection brackets around a box and around a passenger
	gui_draw_box(352, 160, 24, 16, GUI_SLATE_D);
	gui_draw_selection(352, 160, 24, 16);
	sheet_pax(396, 160, 31u, 3u, false, 0u, false);
	gui_draw_selection(396, 160, 16, 16);

	// Status LEDs on a header band, and service bars
	gfx_rect(432, 156, 64, 16, GUI_SLATE_D);
	gui_draw_led(436, 160, 8, true);
	gui_draw_led(448, 160, 8, false);
	gui_draw_led(462, 162, 3, true);
	gui_draw_led(468, 162, 3, false);
	gfx_rect(474, 158, 20, 12, GUI_SLATE_M);
	gui_draw_led(478, 162, 3, true);
	gui_draw_led(486, 162, 3, false);
	for (int32_t k = 0; k < 4; k++) {
		gui_draw_service_bar(504 + (k * 32), 160, 28, k < 3, 0.25f * (float)k);
	}
	gui_draw_chevron(504, 168, GUI_CREAM);
	gfx_rect(520, 166, 16, 12, GUI_CORRIDOR);
	gui_draw_chevron(525, 168, GUI_CREAM);
}

/**
 * @brief Floors, asphalt and every furniture piece, on the floor of its view.
 */
static void sheet_floors_and_furniture(void) {
	// Floor strips (tile-aligned to the viewport) and the asphalt, labels under them
	gui_draw_floor(0, 192, 6, 2, GUI_FLOOR_WARM);
	gui_draw_floor(96, 192, 6, 2, GUI_FLOOR_COOL);
	gui_draw_floor(192, 192, 6, 2, GUI_FLOOR_DUSK);
	gui_draw_asphalt(288, 192, 208, 32);
	gfx_text(4, 226, "WARM", GUI_SLATE_L);
	gfx_text(100, 226, "COOL", GUI_SLATE_L);
	gfx_text(196, 226, "DUSK", GUI_SLATE_L);
	gfx_text(292, 226, "ASPHALT", GUI_SLATE_L);

	// Check-in: desk and conveyor with service bars on the desk face
	gui_draw_floor(0, 240, 6, 5, GUI_FLOOR_WARM);
	gui_draw_desk(4, 244);
	gui_draw_service_bar(6, 256, 12, true, 0.3f);
	gui_draw_desk(40, 244);
	gui_draw_service_bar(42, 256, 12, false, 0.0f);
	sheet_pax(4, 262, 101u, 0u, false, 0u, false);
	gui_draw_bigtag(77, 246, 0u, 3);

	// Passport, security and gate furniture on the cool floor
	gui_draw_floor(96, 240, 13, 5, GUI_FLOOR_COOL);
	gui_draw_booth(100, 242);
	gui_draw_service_bar(102, 267, 28, true, 0.6f);
	gui_draw_xray(136, 240);
	gui_draw_arch(172, 242, true);
	gui_draw_arch(190, 242, false);
	gui_draw_tray(208, 244);
	gui_draw_podium(244, 242, 48, 28);
	sheet_pax(260, 272, 102u, 1u, false, 0u, false);

	// Gate window on tarmac (jetway and nose), a map stand, and parked aircraft on asphalt
	gfx_rect(304, 240, 192, 38, GUI_TARMAC);
	gui_draw_jetway(306, 254, 32, 8);
	gui_draw_plane_nose(342, 242, 1u);
	gui_draw_jetway(408, 254, 16, 8);
	gui_draw_plane(424, 244, 3u);
	gui_draw_asphalt(304, 278, 192, 42);
	for (int32_t k = 0; k < 4; k++) {
		gui_draw_plane(304 + (k * 48), 284, (k < 3) ? (uint8_t)k : (uint8_t)GUI_SLOT_UNKNOWN);
	}

	gfx_text(4, 324, "DESK  BOOTH XRAY ARCH TRAY PODIUM  JETWAY NOSE  PLANES", GUI_SLATE_L);
	gfx_text(4, 340, "ART SHEET 1X  GENERATED IN CODE", GUI_SLATE_L);
}

/**
 * @brief Draws passengers 1..240 in a 20 x 12 grid, with every combination of slot 0..3, missed,
 * gait and facing, for a pixel comparison with the mock-up's Canvas.passenger().
 */
static void sheet_all_pax(void) {
	gfx_frame_begin(GUI_INK);
	for (int32_t id = 1; id <= 240; id++) {
		sheet_pax(((id - 1) % 20) * 32, ((id - 1) / 20) * 30, (uint16_t)id, (uint8_t)(id % 4),
			(id % 7) == 0, (uint8_t)(id % 3), (id % 5) == 0);
	}
	gfx_frame_end();
}

/**
 * @brief Draws the whole sheet as one frame.
 */
static void sheet_draw(void) {
	gfx_frame_begin(GUI_INK);
	sheet_mockup();
	sheet_tags_and_frames();
	sheet_text();
	sheet_floors_and_furniture();
	gfx_frame_end();
}

/**
 * @brief Milliseconds since an earlier time.
 *
 * @param t0: the earlier time
 *
 * @return elapsed milliseconds
 */
static double sheet_ms_since(const struct timespec* t0) {
	struct timespec t1;

	(void)clock_gettime(CLOCK_MONOTONIC, &t1);
	return ((double)(t1.tv_sec - t0->tv_sec) * 1e3) + ((double)(t1.tv_nsec - t0->tv_nsec) / 1e6);
}

/**
 * @brief Times a full viewport of asphalt and of floor: the draw calls alone, and the whole
 * frame (which includes the renderer's flush and the wait for 60 fps).
 *
 * @param frames: number of frames per fill
 */
static void sheet_bench(int32_t frames) {
	for (int32_t kind = 0; kind < 2; kind++) {
		double draw_ms = 0.0;
		struct timespec start;
		(void)clock_gettime(CLOCK_MONOTONIC, &start);
		for (int32_t f = 0; f < frames; f++) {
			struct timespec t0;
			gfx_frame_begin(GUI_INK);
			(void)clock_gettime(CLOCK_MONOTONIC, &t0);
			if (kind == 0) {
				gui_draw_asphalt(GUI_VIEW_X, GUI_VIEW_Y, GUI_VIEW_W, GUI_VIEW_H);
			} else {
				gui_draw_floor(GUI_VIEW_X, GUI_VIEW_Y, GUI_VIEW_W / GUI_TILE,
					GUI_VIEW_H / GUI_TILE, GUI_FLOOR_COOL);
			}
			draw_ms += sheet_ms_since(&t0);
			gfx_frame_end();
		}
		double total_ms = sheet_ms_since(&start);
		printf("%s: draw calls %.2f ms/frame, whole frame %.2f ms/frame (%d frames)\n",
			(kind == 0) ? "asphalt" : "floor", draw_ms / (double)frames,
			total_ms / (double)frames, (int)frames);
	}
}


/* Public functions ----------------------------------------------------------*/
int main(int argc, char** argv) {
	if (argc < 2) {
		fprintf(stderr, "usage: %s OUTPUT.png [--pax | --bench FRAMES]\n", argv[0]);
		return 2;
	}
	if (gfx_open("AI Smart Airport art sheet", 1) == false) {
		return 1;
	}

	int status = 0;
	if ((argc >= 4) && (strcmp(argv[2], "--bench") == 0)) {
		sheet_bench((int32_t)atoi(argv[3]));
	} else {
		if ((argc >= 3) && (strcmp(argv[2], "--pax") == 0)) {
			sheet_all_pax();
		} else {
			sheet_draw();
		}
		if (gfx_save_screenshot(argv[1]) == false) {
			status = 1;
		}
	}

	gfx_close();

	return status;
}
