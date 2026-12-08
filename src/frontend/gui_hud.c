/* Includes ------------------------------------------------------------------*/
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "gfx_backend.h"
#include "gui_draw.h"
#include "gui_font.h"
#include "gui_palette.h"
#include "gui_hud.h"


/* Macros --------------------------------------------------------------------*/
#ifndef BUILD_TESTING
#define STATIC static
#else
#define STATIC
#endif

// Top bar (as hud() in .agents/tools/gui_mockup.py)
#define HUD_TEXT_X				6		// clock and speed tag
#define HUD_ROW_1				6
#define HUD_ROW_2				18
#define HUD_PILL_X				78		// connection pill
#define HUD_FEED_Y				17		// SIM FEED pill, in place of the speed tag
#define HUD_TABS_X				130
#define HUD_TAB_Y				5
#define HUD_TAB_H				22
#define HUD_TAB_PAD				10		// tab width: 6 per character plus this
#define HUD_TAB_GAP				4
#define HUD_TAB_TEXT_DX			5
#define HUD_TAB_TEXT_DY			7
#define HUD_COUNTERS_DX			14		// departure counters, after the last tab

// Sidebar and its four flight cards
#define HUD_SIDE_X				GUI_VIEW_W
#define HUD_CARD_X				(HUD_SIDE_X + 2)
#define HUD_CARD_Y				34
#define HUD_CARD_PITCH			76
#define HUD_CARD_W				140
#define HUD_CARD_H				72
#define HUD_CARD_IN				(HUD_SIDE_X + 6)	// left edge of the card's content
#define HUD_CARD_LABEL_X		(HUD_SIDE_X + 15)
#define HUD_CARD_DEP_X			(HUD_SIDE_X + 49)
#define HUD_CARD_PILL_X			(HUD_SIDE_X + 90)
#define HUD_CARD_M_X			(HUD_SIDE_X + 78)
#define HUD_LINE_1				3		// tag, label, departure, state pill
#define HUD_LINE_2				17		// countdown
#define HUD_LINE_BAR			31		// stacked bar
#define HUD_LINE_3				42		// N, B, M
#define HUD_LINE_4				54		// distribution over the stages
#define HUD_BAR_W				130
#define HUD_BAR_H				7
#define HUD_BAR_INNER			128
#define HUD_BAR_SEGMENTS		3		// boarded, in system, missed (N is not on the wire)

// Bottom strip
#define HUD_BOTTOM_Y			(GUI_CANVAS_H - GUI_BOTTOM_H)
#define HUD_STRIP_TEXT_Y		(HUD_BOTTOM_Y + 8)
#define HUD_LEGEND_X			380
#define HUD_LEGEND_PITCH		24
#define HUD_DROP_RIGHT			(HUD_LEGEND_X - 8)	// the DROP counter ends here
#define HUD_INSPECT_MAX			64		// bytes of the inspector line

// Banner: viewport row 0, centred on the viewport (frontend-plan.md 4.2)
#define HUD_BANNER_X			64
#define HUD_BANNER_Y			GUI_VIEW_Y
#define HUD_BANNER_W			368
#define HUD_BANNER_H			16

// Help overlay, centred on the viewport
#define HUD_HELP_W				200
#define HUD_HELP_LINES			8
#define HUD_HELP_PITCH			12
#define HUD_HELP_H				(8 + HUD_HELP_PITCH + (HUD_HELP_LINES * HUD_HELP_PITCH) + 8)
#define HUD_HELP_KEY_W			48

#define HUD_TEXT_BUF			48


/* Types ---------------------------------------------------------------------*/
/** One line of the help overlay. */
typedef struct {
	const char* key;
	const char* action;
} hud_help_line_t;


/* Private variables ---------------------------------------------------------*/
STATIC const char* const hud_tabs[GUI_VIEW_COUNT] = {
	"1:MAP", "2:CHK", "3:PAS", "4:SEC", "5:GATE", "6:AIR", "7:ARR",
};

STATIC const char* const hud_stage_names[GUI_STAGE_COUNT] = {
	"CHECK-IN", "PASSPORT", "SECURITY", "LOUNGE", "BOARDING", "DEPLANE",
};

STATIC const char hud_legend_letters[GUI_FLIGHTS] = {'A', 'B', 'C', 'D'};

STATIC const hud_help_line_t hud_help[HUD_HELP_LINES] = {
	{"1-5", "OPEN VIEW"},
	{"TAB", "NEXT VIEW"},
	{"CLICK", "OPEN / PIN / MARK"},
	{"F1-F4", "HIGHLIGHT FLIGHT"},
	{"ESC", "HELP / CLEAR / MAP"},
	{"G", "LANE IDS"},
	{"F11", "FULLSCREEN"},
	{"H", "THIS HELP"},
};


/* Private functions ---------------------------------------------------------*/
/**
 * @brief Appends a field to a line if the whole field fits, separated by two spaces.
 *
 * @param line: the line, terminated
 * @param max_chars: characters the line may hold
 * @param field: the field
 *
 * @return true when the field was appended
 */
STATIC bool hud_append(char* line, size_t max_chars, const char* field) {
	size_t len = strlen(line);
	size_t sep = (len > 0u) ? 2u : 0u;
	size_t add = strlen(field);

	if ((len + sep + add) > max_chars) {
		return false;
	}
	if (sep > 0u) {
		line[len] = ' ';
		line[len + 1u] = ' ';
	}
	(void)memcpy(&line[len + sep], field, add + 1u);

	return true;
}

/**
 * @brief The displayed tick as clock ticks of the day (unwrapped like the clock).
 *
 * @param app: the state
 * @param tick: a wire tick near the displayed one
 *
 * @return ticks to format with gui_format_clock()
 */
STATIC uint32_t hud_clock_ticks(const gui_app_t* app, tick_t tick) {
	if (app->clock.started == false) {
		return (uint32_t)tick;
	}

	int64_t t = (int64_t)app->clock.ticks + (int64_t)gui_tick_diff(tick, app->clock.last);
	if (t < 0) {
		t += 0x10000;
	}

	return (uint32_t)t;
}

/**
 * @brief Draws the top bar: clock, speed or SIM FEED tag, connection pill, tabs and counters.
 *
 * @param app: the state
 */
STATIC void hud_top_bar(gui_app_t* app) {
	char text[HUD_TEXT_BUF];
	char hhmm[12];

	gfx_rect(0, 0, GUI_CANVAS_W, GUI_TOPBAR_H - 1, GUI_INK);
	gfx_rect(0, GUI_TOPBAR_H - 1, GUI_CANVAS_W, 1, GUI_SLATE_D);

	// Seconds only at 4x or slower (frontend-plan.md 4.6); nothing before the first packet
	if (app->clock.started == true) {
		gui_format_clock(app->clock.ticks, REALTIME_TO_SIMULATION_MULTIPLIER <= 4, hhmm);
		(void)snprintf(text, sizeof(text), "SIM %s", hhmm);
	} else {
		(void)snprintf(text, sizeof(text), "SIM --:--");
	}
	gfx_text(HUD_TEXT_X, HUD_ROW_1, text, GUI_CREAM);

	// The synthetic feed's pace is not the back end's speed: its tag replaces the speed tag
	if (app->link.sim == true) {
		(void)gui_draw_pill(HUD_TEXT_X, HUD_FEED_Y, "SIM FEED", GUI_SLATE_D, GUI_CREAM);
	} else {
		(void)snprintf(text, sizeof(text), "%dX", (int)REALTIME_TO_SIMULATION_MULTIPLIER);
		gfx_text(HUD_TEXT_X, HUD_ROW_2, text, GUI_SLATE_L);
	}

	switch (app->link_state) {
	case GUI_LINK_LIVE:
		(void)gui_draw_pill(HUD_PILL_X, HUD_ROW_1, "LIVE", GUI_OK, GUI_INK);
		break;
	case GUI_LINK_STALLED:
		(void)gui_draw_pill(HUD_PILL_X, HUD_ROW_1, "STALLED", GUI_WARN, GUI_INK);
		break;
	case GUI_LINK_LOST:
	default:
		(void)gui_draw_pill(HUD_PILL_X, HUD_ROW_1, "LOST", GUI_ALERT_FILL, GUI_CREAM);
		break;
	}

	// Tabs: 6 and 7 are enabled only by their snapshot capabilities: dimmed, no hit box, otherwise
	int32_t x = HUD_TABS_X;
	for (int32_t i = 0; i < (int32_t)GUI_VIEW_COUNT; i++) {
		int32_t w = gui_text_width(hud_tabs[i]) + HUD_TAB_PAD;
		bool enabled = gui_view_enabled(app, (gui_view_e)i);
		bool active = (int32_t)app->view == i;
		uint32_t fill = (active == true) ? GUI_SLATE_D : GUI_INK;
		uint32_t frame = (active == true) ? GUI_CREAM : GUI_SLATE_D;
		uint32_t fg = GUI_SLATE_L;
		if (active == true) {
			fg = GUI_CREAM;
		} else if (enabled == false) {
			fg = GUI_SLATE_M;
		} else {
			// inactive, enabled
		}

		gfx_rect(x, HUD_TAB_Y, w, HUD_TAB_H, fill);
		gui_draw_frame(x, HUD_TAB_Y, w, HUD_TAB_H, frame);
		gfx_text(x + HUD_TAB_TEXT_DX, HUD_TAB_Y + HUD_TAB_TEXT_DY, hud_tabs[i], fg);
		if (enabled == true) {
			gui_hits_add(&app->hits, x, HUD_TAB_Y, w, HUD_TAB_H, (uint8_t)GUI_HIT_TAB,
				(uint16_t)i);
		}
		x += w + HUD_TAB_GAP;
	}

	// Departure counters (arrivals counters are drawn by the views themselves)
	uint32_t pax = 0;
	uint32_t boarded = 0;
	uint32_t missed = 0;
	for (int32_t i = 0; i < GUI_MAX_PAX; i++) {
		if (app->store.pax[i].used == true) {
			pax++;
			if (app->store.pax[i].missed == true) {
				missed++;
			}
		}
	}
	for (int32_t i = 0; i < GUI_STORE_FLIGHTS; i++) {
		if (app->store.flights[i].used == true) {
			boarded += app->store.flights[i].boarded;
			missed += app->store.flights[i].missed_gone;
		}
	}

	x += HUD_COUNTERS_DX;
	(void)snprintf(text, sizeof(text), "PAX %u", (unsigned int)pax);
	gfx_text(x, HUD_ROW_1, text, GUI_CREAM);
	(void)snprintf(text, sizeof(text), "BRD %u  MIS %u", (unsigned int)boarded,
		(unsigned int)missed);
	gfx_text(x, HUD_ROW_2, text, GUI_CREAM);
}

/**
 * @brief Draws a flight card's state pill.
 *
 * @param x: left edge
 * @param y: top edge
 * @param state: the flight state
 */
STATIC void hud_state_pill(int32_t x, int32_t y, gui_flight_state_e state) {
	switch (state) {
	case GUI_FLIGHT_SCHED:
		(void)gui_draw_pill(x, y, "SCHED", GUI_SLATE_D, GUI_CREAM);
		break;
	case GUI_FLIGHT_CHECKIN:
		(void)gui_draw_pill(x, y, "CHK-IN", GUI_OK, GUI_INK);
		break;
	case GUI_FLIGHT_GATE:
		(void)gui_draw_pill(x, y, "GATE", GUI_SLATE_D, GUI_CREAM);
		break;
	case GUI_FLIGHT_BOARD:
		(void)gui_draw_pill(x, y, "BOARD", GUI_OK, GUI_INK);
		break;
	case GUI_FLIGHT_CLOSED:
	default:
		(void)gui_draw_pill(x, y, "CLOSED", GUI_INK, GUI_SLATE_L);
		break;
	}
}

/**
 * @brief Draws a flight card's countdown line: Cream, amber under 10 minutes, and a red pill
 * flashing at 1 Hz under 3 minutes.
 *
 * @param app: the state
 * @param y: top edge of the card
 * @param departure: the flight's departure tick
 */
STATIC void hud_countdown(const gui_app_t* app, int32_t y, tick_t departure) {
	gui_countdown_t cd = {0};
	char text[HUD_TEXT_BUF];

	gui_flight_countdown(departure, app->now, &cd);
	switch (cd.kind) {
	case GUI_COUNTDOWN_OPENS:
		(void)snprintf(text, sizeof(text), "OPENS T-%dM", (int)cd.minutes);
		break;
	case GUI_COUNTDOWN_CHK:
		(void)snprintf(text, sizeof(text), "CHK T-%dM", (int)cd.minutes);
		break;
	case GUI_COUNTDOWN_GATE:
		(void)snprintf(text, sizeof(text), "GATE T-%dM", (int)cd.minutes);
		break;
	case GUI_COUNTDOWN_NONE:
	default:
		return;
	}

	if ((cd.red == true) && (gui_app_flash_on(app) == true)) {
		(void)gui_draw_pill(HUD_CARD_IN - 2, y + HUD_LINE_2 - 1, text, GUI_ALERT_FILL, GUI_CREAM);
	} else if ((cd.amber == true) || (cd.red == true)) {
		gfx_text(HUD_CARD_IN, y + HUD_LINE_2, text, GUI_WARN);
	} else {
		gfx_text(HUD_CARD_IN, y + HUD_LINE_2, text, GUI_CREAM);
	}
}

/**
 * @brief Draws one flight card (frontend-plan.md 4.6, protocol-gaps.md 2: N is not on the wire,
 * so the card reads N:-- and the bar is scaled to the passengers seen) and registers its hit box.
 *
 * @param app: the state
 * @param slot: tag slot 0..3
 */
STATIC void hud_card(gui_app_t* app, uint8_t slot) {
	int32_t y = HUD_CARD_Y + ((int32_t)slot * HUD_CARD_PITCH);
	char text[HUD_TEXT_BUF];
	char hhmm[12];
	gui_flight_stats_t st = {0};

	gfx_rect(HUD_CARD_X, y, HUD_CARD_W, HUD_CARD_H, GUI_INK);
	gui_draw_frame(HUD_CARD_X, y, HUD_CARD_W, HUD_CARD_H, GUI_SLATE_D);
	gui_hits_add(&app->hits, HUD_CARD_X, y, HUD_CARD_W, HUD_CARD_H, (uint8_t)GUI_HIT_CARD,
		(uint16_t)slot);

	int32_t fi = gui_store_flight_at_gate(&app->store, slot);
	if ((fi < 0) || (gui_flight_stats(&app->store, slot, &st) == false)) {
		(void)snprintf(text, sizeof(text), "SLOT %u: IDLE", (unsigned int)slot + 1u);
		gfx_text(HUD_CARD_IN, y + HUD_LINE_1, text, GUI_SLATE_L);
	} else {
		const gui_flight_t* f = &app->store.flights[fi];

		// Line 1: tag, label, departure, state
		gui_draw_tag(HUD_CARD_IN, y + HUD_LINE_1, slot, false);
		gui_flight_label(f->id, text);
		gfx_text(HUD_CARD_LABEL_X, y + HUD_LINE_1, text, GUI_CREAM);
		gui_format_clock(hud_clock_ticks(app, f->departure), false, hhmm);
		gfx_text(HUD_CARD_DEP_X, y + HUD_LINE_1, hhmm, GUI_SLATE_L);
		hud_state_pill(HUD_CARD_PILL_X, y + HUD_LINE_1 - 1, gui_flight_state(f->departure,
			app->now));

		// Line 2: countdown
		hud_countdown(app, y, f->departure);

		// Bar: boarded, in system, missed, over the passengers seen
		uint16_t counts[HUD_BAR_SEGMENTS] = {st.boarded, st.in_system, st.missed};
		const uint32_t colours[HUD_BAR_SEGMENTS] = {GUI_OK, gui_livery(slot), GUI_ALERT};
		int32_t widths[HUD_BAR_SEGMENTS] = {0};
		int32_t total = (int32_t)st.boarded + (int32_t)st.in_system + (int32_t)st.missed;
		gfx_rect(HUD_CARD_IN, y + HUD_LINE_BAR, HUD_BAR_W, HUD_BAR_H, GUI_OUTLINE);
		gui_bar_split(counts, HUD_BAR_SEGMENTS, total, HUD_BAR_INNER, widths);
		int32_t bx = HUD_CARD_IN + 1;
		for (int32_t i = 0; i < HUD_BAR_SEGMENTS; i++) {
			gfx_rect(bx, y + HUD_LINE_BAR + 1, widths[i], HUD_BAR_H - 2, colours[i]);
			bx += widths[i];
		}

		// Line 3: N (not on the wire), boarded, missed
		(void)snprintf(text, sizeof(text), "N:--  B:%u", (unsigned int)st.boarded);
		gfx_text(HUD_CARD_IN, y + HUD_LINE_3, text, GUI_CREAM);
		if (st.missed > 0u) {
			(void)snprintf(text, sizeof(text), "M:%u", (unsigned int)st.missed);
			(void)gui_draw_pill(HUD_CARD_M_X, y + HUD_LINE_3 - 2, text, GUI_ALERT_FILL,
				GUI_CREAM);
		} else {
			gfx_text(HUD_CARD_M_X, y + HUD_LINE_3, "M:0", GUI_SLATE_L);
		}

		// Line 4: where its passengers are
		(void)snprintf(text, sizeof(text), "C%u P%u S%u L%u Q%u",
			(unsigned int)st.stage[GUI_STAGE_CHECKIN], (unsigned int)st.stage[GUI_STAGE_PASSPORT],
			(unsigned int)st.stage[GUI_STAGE_SECURITY], (unsigned int)st.stage[GUI_STAGE_LOUNGE],
			(unsigned int)st.stage[GUI_STAGE_BOARDING]);
		gfx_text(HUD_CARD_IN, y + HUD_LINE_4, text, GUI_SLATE_L);
	}

	if ((((uint32_t)app->highlight >> slot) & 1u) != 0u) {
		gui_draw_selection(HUD_CARD_X, y, HUD_CARD_W, HUD_CARD_H);
	}
}

/**
 * @brief Whether a passenger is stored and marked missed.
 *
 * @param app: the state
 * @param id: passenger_id
 *
 * @return true when it is marked missed
 */
STATIC bool hud_pax_missed(const gui_app_t* app, uint16_t id) {
	int32_t idx = gui_store_find_pax(&app->store, id);

	return (idx >= 0) && (app->store.pax[idx].missed == true);
}

/**
 * @brief Writes the inspector line of a passenger.
 *
 * @param app: the state
 * @param line: the line, holding its prefix
 * @param max_chars: characters the line may hold
 * @param id: passenger_id
 * @param missed: out: whether the passenger is marked missed
 */
STATIC void hud_inspect_pax(const gui_app_t* app, char* line, size_t max_chars, uint16_t id,
	bool* missed) {
	char field[HUD_TEXT_BUF];

	*missed = false;
	(void)snprintf(field, sizeof(field), "PAX %04u", (unsigned int)id);
	(void)hud_append(line, max_chars, field);

	int32_t idx = gui_store_find_pax(&app->store, id);
	if (idx < 0) {
		(void)hud_append(line, max_chars, "LEFT");
		return;
	}

	const gui_pax_t* p = &app->store.pax[idx];
	*missed = p->missed;
	if (p->flight_known == true) {
		gui_flight_label(p->flight_id, field);
	} else {
		(void)snprintf(field, sizeof(field), "FL---");
	}
	(void)hud_append(line, max_chars, field);

	uint8_t stage = GUI_LOCATION_STAGE(p->location);
	uint8_t lane = GUI_LOCATION_LANE(p->location);
	if ((p->location == GUI_LOC_UNROUTED) || (stage >= (uint8_t)GUI_STAGE_COUNT)) {
		(void)hud_append(line, max_chars, "WALKING IN");
		return;
	}
	(void)snprintf(field, sizeof(field), "%s %u", hud_stage_names[stage], (unsigned int)lane + 1u);
	(void)hud_append(line, max_chars, field);

	int32_t pos = gui_store_pax_position(&app->store, idx);
	if ((pos == 0) && (gui_lane_serving(&app->store, stage, lane, app->now) == true)) {
		(void)snprintf(field, sizeof(field), "SERVING");
	} else {
		(void)snprintf(field, sizeof(field), "POS %d", (int)pos + 1);
	}
	(void)hud_append(line, max_chars, field);

	if (p->joined_known == true) {
		int32_t ticks = gui_tick_diff(app->now, p->joined);
		if (ticks < 0) {
			ticks = 0;
		}
		int32_t secs = (ticks * (int32_t)SIMULATION_MS_PER_TICK) / 1000;
		(void)snprintf(field, sizeof(field), "WAIT %d:%02d", (int)(secs / 60), (int)(secs % 60));
		(void)hud_append(line, max_chars, field);
	}
}

/**
 * @brief Writes the inspector line of a lane.
 *
 * @param app: the state
 * @param line: the line, holding its prefix
 * @param max_chars: characters the line may hold
 * @param id: (stage << 8) | lane
 */
STATIC void hud_inspect_lane(const gui_app_t* app, char* line, size_t max_chars, uint16_t id) {
	char field[HUD_TEXT_BUF];
	uint8_t stage = (uint8_t)(id >> 8);
	uint8_t lane = (uint8_t)(id & 0xFFu);
	const gui_lane_t* l = gui_store_lane(&app->store, stage, lane);

	if ((l == NULL) || (stage >= (uint8_t)GUI_STAGE_COUNT)) {
		return;
	}

	(void)snprintf(field, sizeof(field), "%s %u", hud_stage_names[stage], (unsigned int)lane + 1u);
	(void)hud_append(line, max_chars, field);
	(void)snprintf(field, sizeof(field), "COUNT %u", (unsigned int)l->count);
	(void)hud_append(line, max_chars, field);
	if (stage != (uint8_t)GUI_STAGE_LOUNGE) {
		bool serving = gui_lane_serving(&app->store, stage, lane, app->now);
		(void)hud_append(line, max_chars, (serving == true) ? "SERVING" : "IDLE");
	}
}

/**
 * @brief Draws the bottom strip: the inspector (pinned item, else hovered one, else the latest
 * event), the dropped-packet counter and the tag legend.
 *
 * @param app: the state
 */
STATIC void hud_bottom_strip(const gui_app_t* app) {
	char text[HUD_TEXT_BUF];
	char line[HUD_INSPECT_MAX + 8];
	gui_banner_event_t latest = {0};

	gfx_rect(0, HUD_BOTTOM_Y, GUI_CANVAS_W, GUI_BOTTOM_H, GUI_INK);
	gfx_rect(0, HUD_BOTTOM_Y, GUI_CANVAS_W, 1, GUI_SLATE_D);

	// Dropped packets (updates and snapshots whose seq was skipped)
	(void)snprintf(text, sizeof(text), "DROP %lu", (unsigned long)app->store.seq.dropped);
	int32_t drop_x = HUD_DROP_RIGHT - gui_text_width(text);
	gfx_text(drop_x, HUD_STRIP_TEXT_Y, text, (app->store.seq.dropped > 0u) ? GUI_CREAM :
		GUI_SLATE_L);

	// Inspector
	const gui_hit_t* item = NULL;
	const char* prefix = "";
	if (app->pin_valid == true) {
		item = &app->pin;
		prefix = "PIN:";
	} else if ((app->hover_valid == true) && ((app->hover.kind == (uint8_t)GUI_HIT_PAX) ||
		(app->hover.kind == (uint8_t)GUI_HIT_LANE))) {
		item = &app->hover;
		prefix = "HOVER:";
	} else {
		// nothing to inspect
	}

	if (item != NULL) {
		bool missed = false;
		char fields[HUD_INSPECT_MAX] = {0};
		int32_t room = drop_x - HUD_TEXT_X - GUI_FONT_CELL_W;
		if ((item->kind == (uint8_t)GUI_HIT_PAX) && (hud_pax_missed(app, item->id) == true)) {
			room -= gui_text_width("MISSED") + 4 + GUI_FONT_CELL_W;	// keep room for the pill
		}

		// Fields are added whole while they fit after the prefix and its space
		size_t max_chars = (size_t)(room / GUI_FONT_CELL_W);
		if (max_chars >= sizeof(fields)) {
			max_chars = sizeof(fields) - 1u;
		}
		max_chars -= strlen(prefix) + 1u;
		if (item->kind == (uint8_t)GUI_HIT_PAX) {
			hud_inspect_pax(app, fields, max_chars, item->id, &missed);
		} else {
			hud_inspect_lane(app, fields, max_chars, item->id);
		}
		(void)snprintf(line, sizeof(line), "%s %s", prefix, fields);

		uint32_t fg = (app->pin_valid == true) ? GUI_CREAM : GUI_SLATE_L;
		gfx_text(HUD_TEXT_X, HUD_STRIP_TEXT_Y, line, fg);
		if (missed == true) {
			int32_t px = HUD_TEXT_X + gui_text_width(line) + GUI_FONT_CELL_W;
			(void)gui_draw_pill(px, HUD_STRIP_TEXT_Y - 1, "MISSED", GUI_ALERT_FILL, GUI_CREAM);
		}
	} else if (gui_derive_latest_banner(&app->store, app->now, &latest) == true) {
		// Nothing inspected: the latest event, also once its banner has gone
		(void)snprintf(line, sizeof(line), "LAST: %s", latest.text);
		gfx_text(HUD_TEXT_X, HUD_STRIP_TEXT_Y, line, GUI_SLATE_L);
	} else {
		// nothing to show before the first deadline
	}

	// Legend: the four departing tags, the missed marker and the unknown flight's tag
	int32_t lx = HUD_LEGEND_X;
	for (uint8_t i = 0; i < (uint8_t)GUI_FLIGHTS; i++) {
		char letter[2] = {hud_legend_letters[i], '\0'};
		gui_draw_tag(lx, HUD_STRIP_TEXT_Y, i, false);
		gfx_text(lx + 8, HUD_STRIP_TEXT_Y, letter, GUI_CREAM);
		lx += HUD_LEGEND_PITCH;
	}
	gui_draw_box(lx + 4, HUD_STRIP_TEXT_Y, 8, 8, GUI_SLATE_D);
	gfx_text(lx + 14, HUD_STRIP_TEXT_Y, "MISSED", GUI_CREAM);
	lx += 14 + gui_text_width("MISSED") + 6;
	gui_draw_tag(lx, HUD_STRIP_TEXT_Y, (uint8_t)GUI_SLOT_UNKNOWN, false);
	gfx_text(lx + 8, HUD_STRIP_TEXT_Y, "UNKNOWN", GUI_CREAM);
}

/**
 * @brief Draws the banner shown, if any: a flight tag and the text naming the flight, on the
 * alert fill for warnings and on Slate Dark otherwise.
 *
 * @param app: the state
 */
STATIC void hud_banner(const gui_app_t* app) {
	const gui_banner_event_t* b = gui_banners_current(&app->banners);

	if (b == NULL) {
		return;
	}

	gui_draw_box(HUD_BANNER_X, HUD_BANNER_Y, HUD_BANNER_W, HUD_BANNER_H,
		(b->alert == true) ? GUI_ALERT_FILL : GUI_SLATE_D);
	gui_draw_tag(HUD_BANNER_X + 6, HUD_BANNER_Y + 5, b->slot, false);
	gfx_text(HUD_BANNER_X + 18, HUD_BANNER_Y + 4, b->text, GUI_CREAM);
}

/**
 * @brief Draws the H help overlay, centred on the viewport.
 */
STATIC void hud_help_overlay(void) {
	int32_t x = (GUI_VIEW_W - HUD_HELP_W) / 2;
	int32_t y = GUI_VIEW_Y + ((GUI_VIEW_H - HUD_HELP_H) / 2);

	gfx_rect(x, y, HUD_HELP_W, HUD_HELP_H, GUI_INK);
	gui_draw_frame(x, y, HUD_HELP_W, HUD_HELP_H, GUI_SLATE_L);
	gfx_text(x + 8, y + 8, "CONTROLS", GUI_CREAM);
	for (int32_t i = 0; i < HUD_HELP_LINES; i++) {
		int32_t ly = y + 8 + HUD_HELP_PITCH + (i * HUD_HELP_PITCH);
		gfx_text(x + 8, ly, hud_help[i].key, GUI_CREAM);
		gfx_text(x + 8 + HUD_HELP_KEY_W, ly, hud_help[i].action, GUI_SLATE_L);
	}
}


/* Public functions ----------------------------------------------------------*/
void gui_hud_draw(gui_app_t* app) {
	hud_top_bar(app);

	gfx_rect(HUD_SIDE_X, GUI_VIEW_Y, GUI_SIDEBAR_W, GUI_VIEW_H, GUI_INK);
	for (uint8_t slot = 0; slot < (uint8_t)GUI_FLIGHTS; slot++) {
		hud_card(app, slot);
	}

	hud_bottom_strip(app);
	hud_banner(app);
	if (app->show_help == true) {
		hud_help_overlay();
	}
}
