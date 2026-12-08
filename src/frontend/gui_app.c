/* Includes ------------------------------------------------------------------*/
#include <stddef.h>
#include <string.h>

#include "gfx_backend.h"
#include "gui_hud.h"
#include "gui_palette.h"
#include "gui_views.h"
#include "gui_app.h"


/* Macros --------------------------------------------------------------------*/
#ifndef BUILD_TESTING
#define STATIC static
#else
#define STATIC
#endif

// Chevron scroll speed: proportional to the measured throughput, capped so the glyphs never
// alias at 60 frames per second (a period of 16 px is crossed in a quarter of a second at most)
#define APP_CHEVRON_PX_PER_EXIT	4.0f	// px/s per exit/s
#define APP_CHEVRON_MAX_PX_S	64.0f
#define APP_MS_PER_S			1000.0f

// Ticks in half a real second at the simulation speed: the half period of the 1 Hz flash
#define APP_FLASH_HALF_TICKS	((500u * (uint32_t)REALTIME_TO_SIMULATION_MULTIPLIER) \
								/ (uint32_t)SIMULATION_MS_PER_TICK)

_Static_assert(APP_FLASH_HALF_TICKS > 0u, "the flash needs a non-zero half period");
_Static_assert(GUI_FLIGHTS <= 8, "one highlight bit per tag slot");


/* Private functions ---------------------------------------------------------*/
/**
 * @brief Moves a clock back to a frozen tick: the displayed tick of a stalled or lost link is the
 * last received one, which can be behind the extrapolated tick shown a frame earlier, and the
 * clock must then read exactly that tick (gui_clock_observe() only moves forward).
 *
 * @param clock: the clock
 * @param tick: the frozen tick
 */
STATIC void app_clock_rewind(gui_clock_t* clock, tick_t tick) {
	if (clock->started == false) {
		return;
	}

	int32_t back = gui_tick_diff(clock->last, tick);
	if ((back > 0) && ((uint32_t)back <= clock->ticks)) {
		clock->ticks -= (uint32_t)back;
		clock->last = tick;
	}
}

/**
 * @brief Advances the chevron phases of the three concourses by the measured throughput; a
 * phase snaps to 0 while its concourse is idle.
 *
 * @param app: the state
 */
STATIC void app_chevrons(gui_app_t* app) {
	for (int32_t c = 0; c < GUI_FLOW_STAGES; c++) {
		float rate = gui_flow_rate(&app->flow, c);
		if (rate <= 0.0f) {
			app->chevron[c] = 0.0f;
			continue;
		}

		float speed = rate * APP_CHEVRON_PX_PER_EXIT;
		if (speed > APP_CHEVRON_MAX_PX_S) {
			speed = APP_CHEVRON_MAX_PX_S;
		}

		float phase = app->chevron[c] + ((speed * (float)app->dt_ms) / APP_MS_PER_S);
		while (phase >= (float)GUI_CHEVRON_PERIOD) {
			phase -= (float)GUI_CHEVRON_PERIOD;
		}
		app->chevron[c] = phase;
	}
}

/**
 * @brief Retires the shown banner if its time is up, queues the deadline banners crossed since
 * the high-water mark of the displayed tick, and drops the queued ones whose event has passed.
 *
 * @param app: the state
 *
 * @details Banners are derived only when the displayed tick moves past the high-water mark, which
 * then follows it: a tick moved back (the frozen tick of a stalled or lost link) and played
 * forward again crosses nothing twice. A step back of a minute or more is a resynchronisation
 * (a sender restart), not a rewind: the mark moves back to it. Banners are judged current at the
 * mark too, so that a rewind does not drop one that has just fired.
 */
STATIC void app_banners(gui_app_t* app) {
	gui_banner_event_t events[GUI_MAX_BANNERS];

	gui_banners_update(&app->banners, app->dt_ms);
	if (app->link.seen == false) {
		return;					// no displayed tick yet
	}

	if (app->have_banner_tick == false) {
		app->banner_tick = app->now;
		app->have_banner_tick = true;
	}

	int32_t step = gui_tick_diff(app->now, app->banner_tick);
	if (step > 0) {
		int32_t n = gui_derive_banners(&app->store, app->banner_tick, app->now, events,
			GUI_MAX_BANNERS);
		for (int32_t i = 0; i < n; i++) {
			gui_banners_push(&app->banners, &events[i]);
		}
		app->banner_tick = app->now;
	} else if (step <= -GUI_TICKS_PER_MIN) {
		app->banner_tick = app->now;
	} else {
		// a rewind, or the same tick: nothing new is crossed
	}

	(void)gui_banners_prune(&app->banners, &app->store, app->banner_tick);
}

/**
 * @brief Whether a selection is set: the pinned inspector or a flight highlight.
 *
 * @param app: the state
 *
 * @return true when either is set
 */
STATIC bool app_has_selection(const gui_app_t* app) {
	return (app->pin_valid == true) || (app->highlight != 0u);
}

/**
 * @brief Clears the selection: unpins the inspector and clears every flight highlight.
 *
 * @param app: the state
 */
STATIC void app_clear_selection(gui_app_t* app) {
	app->pin_valid = false;
	app->highlight = 0u;
}

/**
 * @brief Whether two hit boxes name the same item.
 *
 * @param a: a hit
 * @param b: a hit
 *
 * @return true when kind and id match
 */
STATIC bool app_same_item(const gui_hit_t* a, const gui_hit_t* b) {
	return (a->kind == b->kind) && (a->id == b->id);
}


/* Public functions ----------------------------------------------------------*/
void gui_app_init(gui_app_t* app) {
	(void)memset(app, 0, sizeof(*app));

	gui_store_init(&app->store);
	gui_link_init(&app->link);
	gui_clock_init(&app->clock);
	gui_flow_init(&app->flow);
	gui_banners_init(&app->banners);
	gui_anim_init(&app->anim);
	gui_hits_reset(&app->hits);

	app->link_state = GUI_LINK_LOST;
	app->view = GUI_VIEW_MAP;
}

bool gui_view_enabled(const gui_app_t* app, gui_view_e view) {
	switch (view) {
	case GUI_VIEW_AIRFIELD:
		return app->store.aircraft_capable;
	case GUI_VIEW_ARRIVALS:
		return app->store.arrivals_capable;
	case GUI_VIEW_MAP:
	case GUI_VIEW_CHECKIN:
	case GUI_VIEW_PASSPORT:
	case GUI_VIEW_SECURITY:
	case GUI_VIEW_GATE:
		return true;
	case GUI_VIEW_COUNT:
		return false;
	default:
		return false;
	}
}

void gui_app_set_view(gui_app_t* app, gui_view_e view) {
	if (((int32_t)view < 0) || ((int32_t)view >= (int32_t)GUI_VIEW_COUNT)
			|| (gui_view_enabled(app, view) == false)) {
		return;					// disabled by capability, or out of range
	}
	if (view == app->view) {
		return;
	}

	app->view = view;
	gui_anim_reset_view(&app->anim);
}

void gui_app_input(gui_app_t* app) {
	static const gfx_key_e view_keys[GUI_VIEW_COUNT] = {
		GFX_KEY_1, GFX_KEY_2, GFX_KEY_3, GFX_KEY_4, GFX_KEY_5, GFX_KEY_6, GFX_KEY_7,
	};
	static const gfx_key_e highlight_keys[GUI_FLIGHTS] = {
		GFX_KEY_F1, GFX_KEY_F2, GFX_KEY_F3, GFX_KEY_F4,
	};

	for (int32_t i = 0; i < (int32_t)GUI_VIEW_COUNT; i++) {
		if (gfx_key_pressed(view_keys[i]) == true) {
			gui_app_set_view(app, (gui_view_e)i);
		}
	}
	if (gfx_key_pressed(GFX_KEY_TAB) == true) {
		gui_app_tab(app);
	}
	if (gfx_key_pressed(GFX_KEY_ESCAPE) == true) {
		gui_app_escape(app);
	}
	for (int32_t i = 0; i < GUI_FLIGHTS; i++) {
		if (gfx_key_pressed(highlight_keys[i]) == true) {
			app->highlight ^= (uint8_t)(1u << (uint32_t)i);
		}
	}
	if (gfx_key_pressed(GFX_KEY_F11) == true) {
		gfx_toggle_fullscreen();
	}
	if (gfx_key_pressed(GFX_KEY_G) == true) {
		app->show_lane_ids = (app->show_lane_ids == false);
	}
	if (gfx_key_pressed(GFX_KEY_H) == true) {
		app->show_help = (app->show_help == false);
	}

	// gfx_mouse() already maps the window to the canvas (gui_window_to_canvas() rules)
	int32_t x = -1;
	int32_t y = -1;
	bool inside = gfx_mouse(&x, &y);
	gui_app_hover(app, x, y, inside);
	if ((inside == true) && (gfx_mouse_clicked() == true)) {
		gui_app_click(app, x, y);
	}
}

void gui_app_escape(gui_app_t* app) {
	// Close the help first, then clear the selection, then return to the map
	if (app->show_help == true) {
		app->show_help = false;
	} else if (app_has_selection(app) == true) {
		app_clear_selection(app);
	} else {
		gui_app_set_view(app, GUI_VIEW_MAP);
	}
}

void gui_app_tab(gui_app_t* app) {
	if (app_has_selection(app) == true) {
		app_clear_selection(app);
		return;
	}
	for (int32_t step = 1; step <= (int32_t)GUI_VIEW_COUNT; step++) {
		const gui_view_e next = (gui_view_e)(((int32_t)app->view + step)
			% (int32_t)GUI_VIEW_COUNT);

		if (gui_view_enabled(app, next) == true) {
			gui_app_set_view(app, next);
			return;
		}
	}
}

void gui_app_click(gui_app_t* app, int32_t x, int32_t y) {
	gui_hit_t hit = {0};

	if (gui_hits_find(&app->hits, x, y, &hit) == false) {
		app->pin_valid = false;		// clicking nothing unpins
		return;
	}

	switch ((gui_hit_kind_e)hit.kind) {
	case GUI_HIT_TAB:
	case GUI_HIT_BUILDING:
		if (hit.id < (uint16_t)GUI_VIEW_COUNT) {
			gui_app_set_view(app, (gui_view_e)hit.id);
		}
		break;
	case GUI_HIT_CARD:
		if (hit.id < (uint16_t)GUI_FLIGHTS) {
			app->highlight ^= (uint8_t)(1u << (uint32_t)hit.id);
		}
		break;
	case GUI_HIT_PAX:
	case GUI_HIT_LANE:
		if ((app->pin_valid == true) && (app_same_item(&app->pin, &hit) == true)) {
			app->pin_valid = false;
		} else {
			app->pin = hit;
			app->pin_valid = true;
		}
		break;
	case GUI_HIT_NONE:
	default:
		app->pin_valid = false;
		break;
	}
}

void gui_app_hover(gui_app_t* app, int32_t x, int32_t y, bool inside) {
	if (inside == false) {
		app->hover_valid = false;
		return;
	}

	app->hover_valid = gui_hits_find(&app->hits, x, y, &app->hover);
}

void gui_app_update(gui_app_t* app, uint32_t real_ms, uint32_t dt_ms) {
	app->real_ms = real_ms;
	app->dt_ms = dt_ms;
	app->link_state = gui_link_state(&app->link, real_ms);

	// A stalled or lost link freezes at exactly the last received tick, so the frame no longer
	// depends on when the sender stopped; only a live link is extrapolated
	if (app->link_state == GUI_LINK_LIVE) {
		app->now = gui_link_tick(&app->link, real_ms);
	} else {
		app->now = app->link.last_tick;
	}
	if (app->link.seen == true) {
		if (app->link_state != GUI_LINK_LIVE) {
			app_clock_rewind(&app->clock, app->now);
		}
		gui_clock_observe(&app->clock, app->now);
	}

	gui_derive_update(&app->store, app->now);

	gui_flow_sample(&app->flow, app->store.exits, real_ms);
	app_chevrons(app);

	app_banners(app);

	gui_anim_frame(&app->anim, &app->store, dt_ms);

	app->prev_now = app->now;
	app->have_prev = true;
}

void gui_app_draw(gui_app_t* app) {
	gui_hits_reset(&app->hits);

	gfx_frame_begin(GUI_INK);
	gui_view_draw(app);
	gui_hud_draw(app);
	gfx_frame_end();
}

bool gui_app_flash_on(const gui_app_t* app) {
	return ((app->clock.ticks / APP_FLASH_HALF_TICKS) % 2u) == 0u;
}
