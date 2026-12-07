/* Includes ------------------------------------------------------------------*/
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "gui_derive.h"


/* Macros --------------------------------------------------------------------*/
#ifndef BUILD_TESTING
#define STATIC static
#else
#define STATIC
#endif

#define DERIVE_AMBER_TICKS		(10 * GUI_TICKS_PER_MIN)	// countdown turns amber below this
#define DERIVE_RED_TICKS		(3 * GUI_TICKS_PER_MIN)		// ... and red below this
#define DERIVE_CHECKIN_ALERT	(15 * GUI_TICKS_PER_MIN)	// check-in badge: to check-in close
#define DERIVE_GATE_ALERT		(10 * GUI_TICKS_PER_MIN)	// passport, security: to gate close
#define DERIVE_FLOW_WINDOW_MS	(1000u)						// flow meter window
#define DERIVE_FLOW_PERIOD_MS	(DERIVE_FLOW_WINDOW_MS / GUI_FLOW_SAMPLES)	// between samples
#define DERIVE_BANNER_COUNT		(6)

_Static_assert(GUI_STORE_T_CHECKIN_CLOSE == GUI_T_CHECKIN_CLOSE,
	"the store's check-in group lookup must close check-in when the cards do");


/* Types ---------------------------------------------------------------------*/
/** A deadline banner: when it fires (ticks before departure) and what it says. */
typedef struct {
	int32_t ticks;
	gui_banner_kind_e kind;
	bool alert;
	const char* text;
} derive_banner_rule_t;


/* Private variables ---------------------------------------------------------*/
// In time order (furthest from departure first)
STATIC const derive_banner_rule_t derive_banner_rules[DERIVE_BANNER_COUNT] = {
	{180 * GUI_TICKS_PER_MIN, GUI_BANNER_CHECKIN_OPEN, false, "CHECK-IN OPEN"},
	{75 * GUI_TICKS_PER_MIN, GUI_BANNER_CHECKIN_WARN, true, "CHECK-IN CLOSES T-15M"},
	{60 * GUI_TICKS_PER_MIN, GUI_BANNER_CHECKIN_CLOSED, false, "CHECK-IN CLOSED"},
	{40 * GUI_TICKS_PER_MIN, GUI_BANNER_BOARD_OPEN, false, "BOARDING OPEN"},
	{25 * GUI_TICKS_PER_MIN, GUI_BANNER_GATE_WARN, true, "GATE CLOSES T-10M"},
	{15 * GUI_TICKS_PER_MIN, GUI_BANNER_GATE_CLOSED, false, "GATE CLOSED"},
};


/* Private functions ---------------------------------------------------------*/
/**
 * @brief Whether a passenger of a flight stands in a stage, or is unrouted.
 *
 * @param store: the store
 * @param flight_id: wire flight_id
 * @param stage: a gui_stage_e value
 * @param unrouted: whether an unrouted passenger counts too
 *
 * @return true when at least one such passenger exists
 */
STATIC bool derive_flight_has_pax(const gui_store_t* store, uint8_t flight_id, uint8_t stage,
	bool unrouted) {
	for (int32_t i = 0; i < GUI_MAX_PAX; i++) {
		const gui_pax_t* p = &store->pax[i];
		if ((p->used == false) || (p->flight_known == false) || (p->flight_id != flight_id)) {
			continue;
		}
		if (p->location == GUI_LOC_UNROUTED) {
			if (unrouted == true) {
				return true;
			}
		} else if (GUI_LOCATION_STAGE(p->location) == stage) {
			return true;
		} else {
			// elsewhere
		}
	}

	return false;
}

/**
 * @brief Ring index of a flow meter sample, counted back from the newest.
 *
 * @param flow: the meter (not empty)
 * @param back: how many samples to step back from the newest
 *
 * @return the ring index
 */
STATIC int32_t derive_flow_index(const gui_flow_t* flow, int32_t back) {
	return (flow->head + flow->count - 1 - back + GUI_FLOW_SAMPLES) % GUI_FLOW_SAMPLES;
}

/**
 * @brief Fills a banner from its rule and the flight it announces.
 *
 * @param e: the banner
 * @param rule: the deadline rule
 * @param slot: tag slot of the flight
 * @param f: the flight
 */
STATIC void derive_banner_fill(gui_banner_event_t* e, const derive_banner_rule_t* rule,
	uint8_t slot, const gui_flight_t* f) {
	char label[6];

	gui_flight_label(f->id, label);
	e->kind = rule->kind;
	e->slot = slot;
	e->alert = rule->alert;
	(void)snprintf(e->text, sizeof(e->text), "%s %s", label, rule->text);
	e->flight_id = f->id;
}


/* Public functions ----------------------------------------------------------*/
int32_t gui_tick_diff(tick_t a, tick_t b) {
	uint16_t d = (uint16_t)(a - b);

	if (d >= 0x8000u) {
		return (int32_t)d - 0x10000;
	}

	return (int32_t)d;
}

void gui_clock_init(gui_clock_t* clock) {
	clock->started = false;
	clock->last = 0;
	clock->ticks = 0;
}

void gui_clock_observe(gui_clock_t* clock, tick_t tick) {
	// The first tick counts from zero, so the clock reads the simulated time of day however
	// late the front end started (it wraps every 2^16 ticks, about 9.1 h, like the wire)
	if (clock->started == false) {
		clock->started = true;
		clock->ticks = (uint32_t)tick;
		clock->last = tick;
		return;
	}

	int32_t step = gui_tick_diff(tick, clock->last);
	if (step > 0) {
		clock->ticks += (uint32_t)step;
		clock->last = tick;
	}
}

void gui_format_clock(uint32_t ticks, bool seconds, char* out) {
	uint64_t total = ((uint64_t)ticks * (uint64_t)SIMULATION_MS_PER_TICK) / 1000u;
	uint32_t ss = (uint32_t)(total % 60u);
	uint32_t mm = (uint32_t)((total / 60u) % 60u);
	uint32_t hh = (uint32_t)((total / 3600u) % 24u);

	if (seconds == true) {
		(void)snprintf(out, 9, "%02u:%02u:%02u", (unsigned int)hh, (unsigned int)mm,
			(unsigned int)ss);
	} else {
		(void)snprintf(out, 9, "%02u:%02u", (unsigned int)hh, (unsigned int)mm);
	}
}

/*
 * A departure more than 32767 ticks (about 273 minutes) ahead wraps to the past and reads
 * CLOSED. The back end creates flights at most a few hours ahead, so this is accepted.
 */
gui_flight_state_e gui_flight_state(tick_t departure, tick_t now) {
	int32_t d = gui_tick_diff(departure, now);

	if (d > GUI_T_CHECKIN_OPEN) {
		return GUI_FLIGHT_SCHED;
	}
	if (d > GUI_T_CHECKIN_CLOSE) {
		return GUI_FLIGHT_CHECKIN;
	}
	if (d > GUI_T_BOARD_OPEN) {
		return GUI_FLIGHT_GATE;
	}
	if (d > GUI_T_GATE_CLOSE) {
		return GUI_FLIGHT_BOARD;
	}

	return GUI_FLIGHT_CLOSED;
}

void gui_flight_countdown(tick_t departure, tick_t now, gui_countdown_t* out) {
	int32_t d = gui_tick_diff(departure, now);
	int32_t remaining = 0;

	out->kind = GUI_COUNTDOWN_NONE;
	switch (gui_flight_state(departure, now)) {
	case GUI_FLIGHT_SCHED:
		out->kind = GUI_COUNTDOWN_OPENS;
		remaining = d - GUI_T_CHECKIN_OPEN;
		break;
	case GUI_FLIGHT_CHECKIN:
		out->kind = GUI_COUNTDOWN_CHK;
		remaining = d - GUI_T_CHECKIN_CLOSE;
		break;
	case GUI_FLIGHT_GATE:
	case GUI_FLIGHT_BOARD:
		out->kind = GUI_COUNTDOWN_GATE;
		remaining = d - GUI_T_GATE_CLOSE;
		break;
	case GUI_FLIGHT_CLOSED:
	default:
		break;
	}

	bool urgent = (out->kind == GUI_COUNTDOWN_CHK) || (out->kind == GUI_COUNTDOWN_GATE);
	out->minutes = (remaining + GUI_TICKS_PER_MIN - 1) / GUI_TICKS_PER_MIN;
	out->amber = (urgent == true) && (remaining < DERIVE_AMBER_TICKS);
	out->red = (urgent == true) && (remaining < DERIVE_RED_TICKS);
}

void gui_flight_label(uint8_t flight_id, char* out) {
	(void)snprintf(out, 6, "FL%03u", (unsigned int)flight_id);
}

void gui_derive_update(gui_store_t* store, tick_t now) {
	for (int32_t i = 0; i < GUI_MAX_PAX; i++) {
		gui_pax_t* p = &store->pax[i];
		if ((p->used == false) || (p->flight_known == false) || (p->missed == true)) {
			continue;
		}
		int32_t fi = gui_store_find_flight(store, p->flight_id);
		if (fi < 0) {
			continue;
		}

		gui_flight_state_e st = gui_flight_state(store->flights[fi].departure, now);
		bool checkin_closed = (st == GUI_FLIGHT_GATE) || (st == GUI_FLIGHT_BOARD)
			|| (st == GUI_FLIGHT_CLOSED);
		int32_t position = gui_store_pax_position(store, i);
		uint8_t stage = GUI_LOCATION_STAGE(p->location);
		bool unrouted = (p->location == GUI_LOC_UNROUTED);
		bool waiting_checkin = (unrouted == true)
			|| ((stage == (uint8_t)GUI_STAGE_CHECKIN) && (position != 0));
		bool boarding_head = (unrouted == false) && (stage == (uint8_t)GUI_STAGE_BOARDING)
			&& (position == 0);

		if (((checkin_closed == true) && (waiting_checkin == true))
			|| ((st == GUI_FLIGHT_CLOSED) && (boarding_head == false))) {
			p->missed = true;
		}
	}
}

gui_protocol_status_e gui_derive_apply(gui_store_t* store, const uint8_t* buf, size_t len,
	gui_header_t* out_header) {
	gui_header_t header = {0};

	if ((gui_header_decode(buf, len, &header) == GUI_PROTOCOL_OK)
		&& (header.kind == (uint8_t)GUI_PACKET_UPDATE) && (store->have_tick == true)) {
		gui_derive_update(store, header.tick);
	}

	gui_protocol_status_e status = gui_store_apply(store, buf, len, out_header);
	if (status == GUI_PROTOCOL_OK) {
		gui_derive_update(store, out_header->tick);
	}

	return status;
}

bool gui_flight_stats(const gui_store_t* store, uint8_t slot, gui_flight_stats_t* out) {
	(void)memset(out, 0, sizeof(*out));

	int32_t fi = gui_store_flight_at_gate(store, slot);
	if ((slot >= GUI_FLIGHTS) || (fi < 0)) {
		return false;
	}

	const gui_flight_t* f = &store->flights[fi];
	out->boarded = f->boarded;
	out->missed = f->missed_gone;
	for (int32_t i = 0; i < GUI_MAX_PAX; i++) {
		const gui_pax_t* p = &store->pax[i];
		if ((p->used == false) || (p->flight_known == false) || (p->flight_id != f->id)) {
			continue;
		}
		if (p->missed == true) {
			out->missed++;
		} else {
			out->in_system++;
		}
		uint8_t stage = GUI_LOCATION_STAGE(p->location);
		if ((p->location != GUI_LOC_UNROUTED) && (stage < (uint8_t)GUI_STAGE_COUNT)) {
			out->stage[stage]++;
		}
	}

	return true;
}

void gui_bar_split(const uint16_t* counts, int32_t n, int32_t total, int32_t width,
	int32_t* out_widths) {
	int64_t sum = 0;

	for (int32_t i = 0; i < n; i++) {
		out_widths[i] = 0;
		sum += (int64_t)counts[i];
	}
	if ((total <= 0) || (width <= 0) || (n <= 0)) {
		return;
	}

	// Floors first, then the leftover pixels to the largest remainders (ties: lower index)
	int64_t target = ((2 * (int64_t)width * sum) + (int64_t)total) / (2 * (int64_t)total);
	int64_t used = 0;
	for (int32_t i = 0; i < n; i++) {
		out_widths[i] = (int32_t)(((int64_t)width * (int64_t)counts[i]) / (int64_t)total);
		used += (int64_t)out_widths[i];
	}
	for (int64_t left = target - used; left > 0; left--) {
		int32_t best = -1;
		int64_t best_rem = 0;
		for (int32_t i = 0; i < n; i++) {
			int64_t share = (int64_t)width * (int64_t)counts[i];
			int64_t whole = share / (int64_t)total;
			int64_t rem = share % (int64_t)total;
			if (((int64_t)out_widths[i] == whole) && (rem > best_rem)) {
				best = i;
				best_rem = rem;
			}
		}
		if (best < 0) {
			break;
		}
		out_widths[best]++;
	}

	// A non-zero count is at least 1 px wide, taken from the widest segment while it can give
	for (int32_t i = 0; i < n; i++) {
		if ((counts[i] == 0u) || (out_widths[i] > 0)) {
			continue;
		}
		int32_t widest = 0;
		for (int32_t j = 1; j < n; j++) {
			if (out_widths[j] > out_widths[widest]) {
				widest = j;
			}
		}
		if (out_widths[widest] < 2) {
			break;
		}
		out_widths[widest]--;
		out_widths[i] = 1;
	}
}

bool gui_lane_serving(const gui_store_t* store, uint8_t stage, uint8_t lane, tick_t now) {
	const gui_lane_t* l = gui_store_lane(store, stage, lane);
	if ((l == NULL) || (l->count == 0u)) {
		return false;
	}

	bool serving = false;
	int32_t fi = -1;
	switch (stage) {
	case (uint8_t)GUI_STAGE_CHECKIN:
		fi = gui_store_flight_of_group(store, (uint8_t)(lane / 3u), now);
		serving = (fi >= 0)
			&& (gui_flight_state(store->flights[fi].departure, now) == GUI_FLIGHT_CHECKIN);
		break;
	case (uint8_t)GUI_STAGE_BOARDING:
		fi = gui_store_flight_at_gate(store, lane);
		serving = (fi >= 0)
			&& (gui_flight_state(store->flights[fi].departure, now) == GUI_FLIGHT_BOARD);
		break;
	case (uint8_t)GUI_STAGE_PASSPORT:
	case (uint8_t)GUI_STAGE_SECURITY:
		serving = true;
		break;
	case (uint8_t)GUI_STAGE_LOUNGE:
	default:
		break;
	}

	return serving;
}

bool gui_building_alert(const gui_store_t* store, uint8_t stage, tick_t now) {
	bool checkin = (stage == (uint8_t)GUI_STAGE_CHECKIN);
	if ((checkin == false) && (stage != (uint8_t)GUI_STAGE_PASSPORT)
		&& (stage != (uint8_t)GUI_STAGE_SECURITY)) {
		return false;
	}

	for (int32_t i = 0; i < GUI_STORE_FLIGHTS; i++) {
		const gui_flight_t* f = &store->flights[i];
		if (f->used == false) {
			continue;
		}
		gui_flight_state_e st = gui_flight_state(f->departure, now);
		int32_t d = gui_tick_diff(f->departure, now);
		bool late = false;
		if (checkin == true) {
			late = (f->assigned == true) && (st == GUI_FLIGHT_CHECKIN)
				&& ((d - GUI_T_CHECKIN_CLOSE) <= DERIVE_CHECKIN_ALERT);
		} else {
			late = (st == GUI_FLIGHT_BOARD) && ((d - GUI_T_GATE_CLOSE) <= DERIVE_GATE_ALERT);
		}
		if ((late == true) && (derive_flight_has_pax(store, f->id, stage, checkin) == true)) {
			return true;
		}
	}

	return false;
}

int32_t gui_derive_banners(const gui_store_t* store, tick_t prev, tick_t now,
	gui_banner_event_t* out, int32_t max) {
	int32_t step = gui_tick_diff(now, prev);
	int32_t written = 0;

	if ((step <= 0) || (step >= GUI_TICKS_PER_MIN)) {
		return 0;
	}

	for (uint8_t slot = 0; slot < (uint8_t)GUI_FLIGHTS; slot++) {
		int32_t fi = gui_store_flight_at_gate(store, slot);
		if (fi < 0) {
			continue;
		}
		const gui_flight_t* f = &store->flights[fi];
		int32_t d_prev = gui_tick_diff(f->departure, prev);
		int32_t d_now = gui_tick_diff(f->departure, now);

		for (int32_t r = 0; r < DERIVE_BANNER_COUNT; r++) {
			const derive_banner_rule_t* rule = &derive_banner_rules[r];
			if ((d_prev <= rule->ticks) || (rule->ticks < d_now) || (written >= max)) {
				continue;
			}
			derive_banner_fill(&out[written], rule, slot, f);
			written++;
		}
	}

	return written;
}

bool gui_derive_latest_banner(const gui_store_t* store, tick_t now, gui_banner_event_t* out) {
	bool found = false;
	int32_t best_age = 0;			// ticks since the latest crossing found

	for (uint8_t slot = 0; slot < (uint8_t)GUI_FLIGHTS; slot++) {
		int32_t fi = gui_store_flight_at_gate(store, slot);
		if (fi < 0) {
			continue;
		}
		const gui_flight_t* f = &store->flights[fi];
		int32_t d_now = gui_tick_diff(f->departure, now);

		// Rules in time order: a later one of the flight is a more recent crossing
		for (int32_t r = 0; r < DERIVE_BANNER_COUNT; r++) {
			const derive_banner_rule_t* rule = &derive_banner_rules[r];
			int32_t age = rule->ticks - d_now;
			if ((age < 0) || ((found == true) && (age > best_age))) {
				continue;			// not crossed yet, or older than the one found
			}
			derive_banner_fill(out, rule, slot, f);
			best_age = age;
			found = true;
		}
	}

	return found;
}

void gui_banners_init(gui_banners_t* banners) {
	(void)memset(banners, 0, sizeof(*banners));
}

void gui_banners_push(gui_banners_t* banners, const gui_banner_event_t* event) {
	if (banners->count >= GUI_MAX_BANNERS) {
		// The oldest is stale: drop it (it was being shown, so the next one starts afresh)
		banners->head = (banners->head + 1) % GUI_MAX_BANNERS;
		banners->count--;
		banners->shown_ms = 0;
	}

	banners->ring[(banners->head + banners->count) % GUI_MAX_BANNERS] = *event;
	banners->count++;
}

bool gui_banner_current(const gui_store_t* store, const gui_banner_event_t* event, tick_t now) {
	int32_t fi = gui_store_flight_at_gate(store, event->slot);
	if ((event->slot >= (uint8_t)GUI_FLIGHTS) || (fi < 0)
		|| (store->flights[fi].id != event->flight_id)) {
		return false;			// gone, or its slot holds another flight now
	}

	gui_flight_state_e announced = GUI_FLIGHT_CLOSED;
	switch (event->kind) {
	case GUI_BANNER_CHECKIN_OPEN:
	case GUI_BANNER_CHECKIN_WARN:
		announced = GUI_FLIGHT_CHECKIN;
		break;
	case GUI_BANNER_CHECKIN_CLOSED:
		announced = GUI_FLIGHT_GATE;
		break;
	case GUI_BANNER_BOARD_OPEN:
	case GUI_BANNER_GATE_WARN:
		announced = GUI_FLIGHT_BOARD;
		break;
	case GUI_BANNER_GATE_CLOSED:
	default:
		announced = GUI_FLIGHT_CLOSED;
		break;
	}

	return gui_flight_state(store->flights[fi].departure, now) == announced;
}

int32_t gui_banners_prune(gui_banners_t* banners, const gui_store_t* store, tick_t now) {
	int32_t kept = 0;
	int32_t dropped = 0;

	// Compacts the ring in place, oldest first: a kept banner never moves past an unread one
	for (int32_t i = 0; i < banners->count; i++) {
		const gui_banner_event_t* e = &banners->ring[(banners->head + i) % GUI_MAX_BANNERS];
		if (gui_banner_current(store, e, now) == false) {
			if (i == 0) {
				banners->shown_ms = 0;	// the shown one: the next one starts afresh
			}
			dropped++;
			continue;
		}
		if (dropped > 0) {
			banners->ring[(banners->head + kept) % GUI_MAX_BANNERS] = *e;
		}
		kept++;
	}
	banners->count = kept;

	return dropped;
}

void gui_banners_update(gui_banners_t* banners, uint32_t dt_ms) {
	if (banners->count <= 0) {
		return;
	}

	uint32_t limit = (banners->count > 1) ? (uint32_t)GUI_BANNER_SHORT_MS : (uint32_t)GUI_BANNER_MS;
	banners->shown_ms += dt_ms;
	if (banners->shown_ms >= limit) {
		banners->head = (banners->head + 1) % GUI_MAX_BANNERS;
		banners->count--;
		banners->shown_ms = 0;
	}
}

const gui_banner_event_t* gui_banners_current(const gui_banners_t* banners) {
	if (banners->count <= 0) {
		return NULL;
	}

	return &banners->ring[banners->head];
}

void gui_flow_init(gui_flow_t* flow) {
	(void)memset(flow, 0, sizeof(*flow));
}

void gui_flow_sample(gui_flow_t* flow, const uint32_t* exits, uint32_t now_ms) {
	if ((flow->count > 0)
		&& ((now_ms - flow->time_ms[derive_flow_index(flow, 0)]) < DERIVE_FLOW_PERIOD_MS)) {
		return;
	}

	int32_t at = 0;
	if (flow->count < GUI_FLOW_SAMPLES) {
		at = (flow->head + flow->count) % GUI_FLOW_SAMPLES;
		flow->count++;
	} else {
		at = flow->head;	// overwrite the oldest
		flow->head = (flow->head + 1) % GUI_FLOW_SAMPLES;
	}

	flow->time_ms[at] = now_ms;
	for (int32_t c = 0; c < GUI_FLOW_STAGES; c++) {
		flow->exits[at][c] = exits[c];	// concourse c follows stage c
	}
}

float gui_flow_rate(const gui_flow_t* flow, int32_t concourse) {
	if ((concourse < 0) || (concourse >= GUI_FLOW_STAGES) || (flow->count < 2)) {
		return 0.0f;
	}

	int32_t newest = derive_flow_index(flow, 0);
	int32_t oldest = newest;
	for (int32_t back = flow->count - 1; back > 0; back--) {
		int32_t i = derive_flow_index(flow, back);
		if ((flow->time_ms[newest] - flow->time_ms[i]) <= DERIVE_FLOW_WINDOW_MS) {
			oldest = i;
			break;
		}
	}

	uint32_t dt = flow->time_ms[newest] - flow->time_ms[oldest];
	if (dt == 0u) {
		return 0.0f;
	}

	uint32_t delta = flow->exits[newest][concourse] - flow->exits[oldest][concourse];
	return ((float)delta * 1000.0f) / (float)dt;
}
