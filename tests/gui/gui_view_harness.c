/*
 * View harness: plays the in-process scenario (sim_scenario.h) up to a moment, drawing one view
 * every frame like the real front end will, and saves the last frame. A development tool for the
 * drawn views (gui_views.h): it fills the application state itself, because the views need no
 * more than the model, the displayed tick, the animation state and the UI flags.
 *
 * Usage: gui_view_harness OUTPUT.png VIEW AT_MS [--lanes] [--highlight MASK] [--pin KIND ID]
 *   VIEW      1 map, 2 check-in, 3 passport, 4 security, 5 gates
 *   AT_MS     scenario time of the saved frame (SIM_SCENE_BUSY_MS = 12000 is busy everywhere)
 *   --lanes   show the lane IDs (key G)
 *   --highlight MASK   highlight tag slots (bit k: slot k, as F1-F4)
 *   --pin KIND ID      pin a hit box (gui_hit_kind_e and its id), as a click would
 * It prints the hit boxes the last frame registered, by kind.
 */

/* Includes ------------------------------------------------------------------*/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx_backend.h"
#include "gui_app.h"
#include "gui_derive.h"
#include "gui_layout.h"
#include "gui_link.h"
#include "gui_palette.h"
#include "gui_store.h"
#include "gui_views.h"
#include "sim_scenario.h"


/* Macros --------------------------------------------------------------------*/
#define HARNESS_STEP_MS			20u		// one frame
#define HARNESS_DRAW_MS			1000u	// frames drawn before the saved one (animation steady)
#define HARNESS_CHEVRON_PX		4.0f	// chevron scroll per passenger per second (harness only)
#define HARNESS_CHEVRON_WRAP	1100.0f	// a multiple of the map's 11 px chevron travel


/* Private variables ---------------------------------------------------------*/
static gui_app_t harness_app;
static sim_scenario_t harness_scenario;
static uint8_t harness_packet[SIM_PACKET_MAX];


/* Private functions ---------------------------------------------------------*/
/**
 * @brief Applies every datagram the scenario has due by a time.
 *
 * @param t_ms: scenario time, used as the real time of the packets
 */
static void harness_feed(uint32_t t_ms) {
	bool more = true;

	while (more == true) {
		size_t len = sim_scenario_next(&harness_scenario, t_ms, harness_packet,
			sizeof(harness_packet));
		if (len == 0u) {
			more = false;
		} else {
			gui_header_t header = {0};
			if (gui_derive_apply(&harness_app.store, harness_packet, len, &header)
				== GUI_PROTOCOL_OK) {
				gui_link_packet(&harness_app.link, header.tick, true, t_ms);
			}
		}
	}
}

/**
 * @brief Derives one frame from the model, as gui_app_update() will: displayed tick, link
 * state, missed flags, flow meters and chevron phases, and the animation frame.
 *
 * @param t_ms: real time of the frame
 * @param dt_ms: real time since the previous frame
 */
static void harness_update(uint32_t t_ms, uint32_t dt_ms) {
	gui_app_t* app = &harness_app;

	app->real_ms = t_ms;
	app->dt_ms = dt_ms;
	app->now = gui_link_tick(&app->link, t_ms);
	app->link_state = gui_link_state(&app->link, t_ms);
	gui_derive_update(&app->store, app->now);

	gui_flow_sample(&app->flow, app->store.exits, t_ms);
	for (int32_t i = 0; i < GUI_FLOW_STAGES; i++) {
		float rate = gui_flow_rate(&app->flow, i);
		app->chevron[i] += rate * HARNESS_CHEVRON_PX * ((float)dt_ms / 1000.0f);
		if (app->chevron[i] >= HARNESS_CHEVRON_WRAP) {
			app->chevron[i] -= HARNESS_CHEVRON_WRAP;
		}
	}

	gui_anim_frame(&app->anim, &app->store, dt_ms);
}

/**
 * @brief Draws plain placeholders for the top bar, the sidebar and the bottom strip (the HUD is
 * not part of the views).
 */
static void harness_chrome(void) {
	gfx_rect(0, 0, GUI_CANVAS_W, GUI_TOPBAR_H - 1, GUI_INK);
	gfx_rect(0, GUI_TOPBAR_H - 1, GUI_CANVAS_W, 1, GUI_SLATE_D);
	gfx_text(6, 12, "VIEW HARNESS", GUI_SLATE_L);
	gfx_rect(GUI_VIEW_W, GUI_VIEW_Y, GUI_SIDEBAR_W, GUI_VIEW_H, GUI_INK);
	gfx_rect(GUI_VIEW_W, GUI_VIEW_Y, 1, GUI_VIEW_H, GUI_SLATE_D);
	gfx_rect(0, GUI_CANVAS_H - GUI_BOTTOM_H, GUI_CANVAS_W, GUI_BOTTOM_H, GUI_INK);
	gfx_rect(0, GUI_CANVAS_H - GUI_BOTTOM_H, GUI_CANVAS_W, 1, GUI_SLATE_D);
}

/**
 * @brief Prints the hit boxes of the last frame, counted by kind.
 */
static void harness_print_hits(void) {
	int32_t kinds[GUI_HIT_PAX + 1] = {0};

	for (int32_t i = 0; i < harness_app.hits.count; i++) {
		uint8_t kind = harness_app.hits.items[i].kind;
		if (kind <= (uint8_t)GUI_HIT_PAX) {
			kinds[kind]++;
		}
	}
	printf("hits: %d (building %d, lane %d, pax %d)\n", (int)harness_app.hits.count,
		(int)kinds[GUI_HIT_BUILDING], (int)kinds[GUI_HIT_LANE], (int)kinds[GUI_HIT_PAX]);
}

/**
 * @brief Reads the options after the three positional arguments.
 *
 * @param argc: argument count
 * @param argv: arguments
 *
 * @return true when every option was understood
 */
static bool harness_options(int argc, char** argv) {
	for (int i = 4; i < argc; i++) {
		if (strcmp(argv[i], "--lanes") == 0) {
			harness_app.show_lane_ids = true;
		} else if ((strcmp(argv[i], "--highlight") == 0) && ((i + 1) < argc)) {
			harness_app.highlight = (uint8_t)strtoul(argv[i + 1], NULL, 0);
			i++;
		} else if ((strcmp(argv[i], "--pin") == 0) && ((i + 2) < argc)) {
			harness_app.pin_valid = true;
			harness_app.pin.kind = (uint8_t)strtoul(argv[i + 1], NULL, 0);
			harness_app.pin.id = (uint16_t)strtoul(argv[i + 2], NULL, 0);
			i += 2;
		} else {
			return false;
		}
	}

	return true;
}


/* Public functions ----------------------------------------------------------*/
int main(int argc, char** argv) {
	if (argc < 4) {
		fprintf(stderr, "usage: %s OUTPUT.png VIEW(1-5) AT_MS [--lanes] [--highlight MASK]"
			" [--pin KIND ID]\n", argv[0]);
		return 2;
	}

	unsigned long view = strtoul(argv[2], NULL, 10);
	uint32_t at_ms = (uint32_t)strtoul(argv[3], NULL, 10);
	if ((view < 1u) || (view > (unsigned long)GUI_VIEWS_ENABLED)) {
		fprintf(stderr, "gui_view_harness: VIEW must be 1 to %d\n", GUI_VIEWS_ENABLED);
		return 2;
	}

	(void)memset(&harness_app, 0, sizeof(harness_app));
	gui_store_init(&harness_app.store);
	gui_link_init(&harness_app.link);
	gui_flow_init(&harness_app.flow);
	gui_anim_init(&harness_app.anim);
	gui_hits_reset(&harness_app.hits);
	harness_app.view = (gui_view_e)(view - 1u);
	sim_scenario_init(&harness_scenario);
	if (harness_options(argc, argv) == false) {
		fprintf(stderr, "gui_view_harness: unknown option\n");
		return 2;
	}

	if (gfx_open("AI Smart Airport view harness", 1) == false) {
		fprintf(stderr, "gui_view_harness: cannot open the window\n");
		return 1;
	}

	for (uint32_t t = 0u; t <= at_ms; t += HARNESS_STEP_MS) {
		harness_feed(t);
		harness_update(t, (t == 0u) ? 0u : HARNESS_STEP_MS);
		if ((t + HARNESS_DRAW_MS) >= at_ms) {
			gfx_frame_begin(GUI_INK);
			gui_hits_reset(&harness_app.hits);
			gui_view_draw(&harness_app);
			harness_chrome();
			gfx_frame_end();
		}
	}

	int status = 0;
	if (gfx_save_screenshot(argv[1]) == false) {
		fprintf(stderr, "gui_view_harness: cannot save %s\n", argv[1]);
		status = 1;
	}
	harness_print_hits();

	gfx_close();
	return status;
}
