/* Includes ------------------------------------------------------------------*/
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx_backend.h"
#include "gui_app.h"
#include "gui_net.h"
#include "sim_scenario.h"


/* Macros --------------------------------------------------------------------*/
#ifndef BUILD_TESTING
#define STATIC static
#else
#define STATIC
#endif

#define MAIN_FRAME_MS			20u		// fixed frame time of the scene and of headless runs
#define MAIN_LOST_EXIT_MS		1000u	// --exit-when-lost: how long the link stays lost first
#define MAIN_DRAW_LEAD_MS		1000u	// --scene --at: only this last stretch is drawn
#define MAIN_DUMP_CAP			16384	// bytes of the state dump (240 passengers fit easily)
#define MAIN_WINDOW_SCALE		2		// interactive window: 1280 x 720

// Headless runs animate at the fixed frame time; a window animates at the real one
#ifdef SIM_GUI_MEMORY
#define MAIN_FIXED_DT			true
#else
#define MAIN_FIXED_DT			false
#endif /* SIM_GUI_MEMORY */


/* Types ---------------------------------------------------------------------*/
/** Command-line options. */
typedef struct {
	const char* socket_path;	// live mode
	bool scene;					// in-process synthetic scenario instead of the socket
	bool have_at;
	uint32_t at_ms;				// scene: stop at this scenario time
	long frames;				// -1: until the window closes
	int32_t view;				// initial view, 0-based
	const char* screenshot;
	const char* dump;
	bool have_click;
	int32_t click_x;
	int32_t click_y;
	bool exit_when_lost;
} main_options_t;


/* Private variables ---------------------------------------------------------*/
STATIC gui_app_t main_app;					// the whole front end, far too big for the stack
STATIC sim_scenario_t main_scene;			// a few kilobytes: not on the stack either
STATIC uint8_t main_packet[SIM_PACKET_MAX];
STATIC char main_dump[MAIN_DUMP_CAP];
STATIC gui_net_t main_net = {-1, {0}};


/* Private functions ---------------------------------------------------------*/
/**
 * @brief Parses a non-negative decimal integer.
 *
 * @param text: the text
 * @param out: the value
 *
 * @return true when the whole text is a number in 0..LONG_MAX
 */
STATIC bool main_parse_long(const char* text, long* out) {
	char* end = NULL;
	long v = strtol(text, &end, 10);

	if ((end == text) || (*end != '\0') || (v < 0)) {
		return false;
	}
	*out = v;

	return true;
}

/**
 * @brief Parses the command line.
 *
 * @param argc: argument count
 * @param argv: arguments
 * @param opt: the options
 *
 * @return true when the arguments are valid
 */
STATIC bool main_parse(int argc, char** argv, main_options_t* opt) {
	long v = 0;

	*opt = (main_options_t){0};
	opt->socket_path = GUI_SOCKET_PATH;
	opt->frames = -1;

	for (int i = 1; i < argc; i++) {
		const char* a = argv[i];
		bool has_value = (i + 1) < argc;
		if (strcmp(a, "--scene") == 0) {
			opt->scene = true;
		} else if (strcmp(a, "--exit-when-lost") == 0) {
			opt->exit_when_lost = true;
		} else if (has_value == false) {
			return false;		// every other option takes a value
		} else if (strcmp(a, "--socket") == 0) {
			i++;
			opt->socket_path = argv[i];
		} else if (strcmp(a, "--at") == 0) {
			i++;
			if ((main_parse_long(argv[i], &v) == false) || (v > (long)UINT32_MAX)) {
				return false;
			}
			opt->have_at = true;
			opt->at_ms = (uint32_t)v;
		} else if (strcmp(a, "--frames") == 0) {
			i++;
			if (main_parse_long(argv[i], &opt->frames) == false) {
				return false;
			}
		} else if (strcmp(a, "--view") == 0) {
			i++;
			if ((main_parse_long(argv[i], &v) == false) || (v < 1) ||
				(v > (long)GUI_VIEWS_ENABLED)) {
				return false;
			}
			opt->view = (int32_t)(v - 1);
		} else if (strcmp(a, "--screenshot") == 0) {
			i++;
			opt->screenshot = argv[i];
		} else if (strcmp(a, "--dump-state") == 0) {
			i++;
			opt->dump = argv[i];
		} else if (strcmp(a, "--click") == 0) {
			int cx = -1;
			int cy = -1;
			char tail = '\0';
			i++;
			if ((sscanf(argv[i], "%d,%d%c", &cx, &cy, &tail) != 2) || (cx < 0) || (cy < 0) ||
				(cx >= GUI_CANVAS_W) || (cy >= GUI_CANVAS_H)) {
				return false;
			}
			opt->have_click = true;
			opt->click_x = (int32_t)cx;
			opt->click_y = (int32_t)cy;
		} else {
			return false;
		}
	}

	return true;
}

/**
 * @brief Applies every datagram of the scenario due by a scenario time, as gui_net_poll() does
 * for the socket.
 *
 * @param t_ms: scenario time
 */
STATIC void main_scene_step(uint32_t t_ms) {
	size_t len = sim_scenario_next(&main_scene, t_ms, main_packet, sizeof(main_packet));

	while (len > 0u) {
		gui_header_t header = {0};
		if (gui_derive_apply(&main_app.store, main_packet, len, &header) == GUI_PROTOCOL_OK) {
			gui_link_packet(&main_app.link, header.tick, true, t_ms);
		}
		len = sim_scenario_next(&main_scene, t_ms, main_packet, sizeof(main_packet));
	}
}

/**
 * @brief Writes the state dump of the store to a file.
 *
 * @param path: the file
 *
 * @return true on success
 */
STATIC bool main_write_dump(const char* path) {
	size_t len = gui_store_dump(&main_app.store, main_dump, sizeof(main_dump));
	FILE* f = fopen(path, "w");

	if (f == NULL) {
		return false;
	}

	bool ok = fwrite(main_dump, 1u, len, f) == len;
	if (fclose(f) != 0) {
		ok = false;
	}

	return ok;
}


/* Public functions ----------------------------------------------------------*/
/**
 * @brief Front end entry point:
 * `airport_gui [--socket PATH | --scene [--at MS]] [--frames N] [--view N] [--screenshot FILE]
 * [--dump-state FILE] [--click X,Y] [--exit-when-lost]`.
 *
 * @param argc: argument count
 * @param argv: arguments
 *
 * @return 0 on success, 1 on bad arguments or failure (window, socket, screenshot or dump)
 *
 * @details Live mode (the default) binds the socket and polls it once per frame at real time.
 * --scene plays the synthetic scenario in process, with no socket, at a fixed 20 ms per frame,
 * through the same store and link calls as the socket, so its frames are deterministic (golden
 * images); after the scenario is done it keeps stepping frames with no packets. --at stops the
 * scene when its time reaches MS (only its last MAIN_DRAW_LEAD_MS are drawn); --frames stops
 * after N frames. --click applies a click at a
 * canvas point just before the last frame is drawn (the previous frame's hit boxes are used).
 * --exit-when-lost stops 1000 ms (of the run's own time base) after the link was lost following
 * at least one packet. --screenshot saves the last frame at scale 1, --dump-state writes the
 * store's text dump at exit. Headless (Memory platform) live runs use a fixed 20 ms frame time
 * for the animations, while the link and the socket keep real time.
 */
int main(int argc, char** argv) {
	main_options_t opt;

	if (main_parse(argc, argv, &opt) == false) {
		(void)fprintf(stderr, "usage: airport_gui [--socket PATH | --scene [--at MS]] "
			"[--frames N] [--view 1-5] [--screenshot FILE] [--dump-state FILE] [--click X,Y] "
			"[--exit-when-lost]\n");
		return 1;
	}

	gui_app_init(&main_app);
	gui_app_set_view(&main_app, (gui_view_e)opt.view);

	if (opt.scene == true) {
		sim_scenario_init(&main_scene);
	} else if (gui_net_open(&main_net, opt.socket_path) == false) {
		(void)fprintf(stderr, "airport_gui: cannot open the socket %s\n", opt.socket_path);
		return 1;
	} else {
		// live mode: the socket is open
	}

	if (gfx_open("AI Smart Airport", (opt.screenshot != NULL) ? 1 : MAIN_WINDOW_SCALE) == false) {
		(void)fprintf(stderr, "airport_gui: cannot open the window\n");
		gui_net_close(&main_net);
		return 1;
	}

	uint32_t t_ms = 0;					// the run's time base: scenario time, or real time
	uint32_t prev_ms = (opt.scene == true) ? 0u : gui_net_now_ms();
	bool drawn = false;
	bool lost = false;
	uint32_t lost_ms = 0;
	bool last = false;

	while ((last == false) && (gfx_should_close() == false) && (opt.frames != 0)) {
		uint32_t dt_ms = MAIN_FRAME_MS;

		if (opt.scene == true) {
			t_ms += MAIN_FRAME_MS;
			main_scene_step(t_ms);
		} else {
			t_ms = gui_net_now_ms();
			(void)gui_net_poll(&main_net, &main_app.store, &main_app.link, t_ms);
			uint32_t real_dt = t_ms - prev_ms;
			prev_ms = t_ms;
			if (MAIN_FIXED_DT == false) {
				dt_ms = real_dt;
			}
		}

		gui_app_update(&main_app, t_ms, dt_ms);
		gui_app_input(&main_app);

		// Is this the last frame?
		if (opt.frames > 0) {
			opt.frames--;
		}
		last = (opt.frames == 0);
		if ((opt.scene == true) && (opt.have_at == true) && (t_ms >= opt.at_ms)) {
			last = true;
		}
		if ((opt.exit_when_lost == true) && (main_app.link.seen == true) &&
			(main_app.link_state == GUI_LINK_LOST)) {
			if (lost == false) {
				lost = true;
				lost_ms = t_ms;
			} else if ((t_ms - lost_ms) >= MAIN_LOST_EXIT_MS) {
				last = true;
			} else {
				// still waiting
			}
		} else {
			lost = false;
		}

		// A scripted click needs the hit boxes of a drawn frame
		if ((last == true) && (opt.have_click == true) && (drawn == true)) {
			gui_app_click(&main_app, opt.click_x, opt.click_y);
		}

		// A scene run to --at is drawn only for its last second: every walk, slot shift and ghost
		// is shorter, so the image is the one a viewer watching from the start would see, at a
		// fraction of the cost (a passenger not drawn before is placed as after a view switch)
		bool skip = (opt.scene == true) && (opt.have_at == true)
			&& ((t_ms + MAIN_DRAW_LEAD_MS) < opt.at_ms);
		if (skip == false) {
			gui_app_draw(&main_app);
			drawn = true;
		}
	}

	int status = 0;
	if ((opt.screenshot != NULL) && (gfx_save_screenshot(opt.screenshot) == false)) {
		(void)fprintf(stderr, "airport_gui: cannot save %s\n", opt.screenshot);
		status = 1;
	}
	if ((opt.dump != NULL) && (main_write_dump(opt.dump) == false)) {
		(void)fprintf(stderr, "airport_gui: cannot write %s\n", opt.dump);
		status = 1;
	}

	gfx_close();
	gui_net_close(&main_net);

	return status;
}
