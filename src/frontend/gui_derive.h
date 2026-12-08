#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "gui_store.h"


/**
 * Everything the views need that the wire does not carry, derived from the store and the
 * simulation tick (docs/gui/frontend-plan.md, sections 4.3, 4.6 and 5.3). Pure C. Deadlines are
 * the iteration 1 ones (check-in T-180..T-60, boarding T-40..T-15). Ticks wrap at 2^16, so every
 * comparison goes through gui_tick_diff().
 */

/* Constants -------------------------------------------------------------------------------------*/
#define GUI_TICKS_PER_MIN		((int32_t)(60000 / SIMULATION_MS_PER_TICK))	// 120
#define GUI_T_CHECKIN_OPEN		((int32_t)(180 * GUI_TICKS_PER_MIN))	// before departure
#define GUI_T_CHECKIN_CLOSE		((int32_t)(60 * GUI_TICKS_PER_MIN))
#define GUI_T_BOARD_OPEN		((int32_t)(40 * GUI_TICKS_PER_MIN))
#define GUI_T_GATE_CLOSE		((int32_t)(15 * GUI_TICKS_PER_MIN))

#define GUI_BANNER_TEXT			40		// bytes, including the terminator
#define GUI_MAX_BANNERS			8		// ring of banners waiting or shown
#define GUI_BANNER_MS			2500	// real time a banner is shown
#define GUI_BANNER_SHORT_MS		1200	// ... when another one is waiting
#define GUI_FLOW_STAGES			3		// concourses after check-in, passport and security
#define GUI_FLOW_SAMPLES		16		// ring of (time, exits) samples, one second of history


/* Types -----------------------------------------------------------------------------------------*/
typedef enum {
	GUI_FLIGHT_SCHED,			// before check-in opens
	GUI_FLIGHT_CHECKIN,			// T-180 .. T-60
	GUI_FLIGHT_GATE,			// T-60 .. T-40: check-in closed, boarding not open
	GUI_FLIGHT_BOARD,			// T-40 .. T-15
	GUI_FLIGHT_CLOSED,			// from T-15
} gui_flight_state_e;

typedef enum {
	GUI_COUNTDOWN_NONE,			// closed
	GUI_COUNTDOWN_OPENS,		// to check-in open: "OPENS T-62M"
	GUI_COUNTDOWN_CHK,			// to check-in close: "CHK T-11M"
	GUI_COUNTDOWN_GATE,			// to gate close: "GATE T-24M"
} gui_countdown_kind_e;

typedef struct {
	gui_countdown_kind_e kind;
	int32_t minutes;			// whole minutes, rounded up (never 0 before the deadline)
	bool amber;					// under 10 minutes
	bool red;					// under 3 minutes: red pill, flashing at 1 Hz
} gui_countdown_t;

/** Extends the 16-bit wire tick to a 32-bit count from the first tick seen. */
typedef struct {
	bool started;
	tick_t last;
	uint32_t ticks;				// ticks since the first observed tick
} gui_clock_t;

/** Counts of one flight, for its card (docs/gui/frontend-plan.md, section 4.6). */
typedef struct {
	uint16_t boarded;			// gui_flight_t.boarded
	uint16_t missed;			// missed_gone plus visible passengers marked missed
	uint16_t in_system;			// visible passengers not marked missed (any stage, or unrouted)
	uint16_t stage[GUI_STAGE_COUNT];	// visible passengers per stage: C P S L Q
} gui_flight_stats_t;

typedef enum {
	GUI_BANNER_CHECKIN_OPEN,	// T-180 "FL104 CHECK-IN OPEN"
	GUI_BANNER_CHECKIN_WARN,	// T-75  "FL104 CHECK-IN CLOSES T-15M"
	GUI_BANNER_CHECKIN_CLOSED,	// T-60  "FL104 CHECK-IN CLOSED"
	GUI_BANNER_BOARD_OPEN,		// T-40  "FL104 BOARDING OPEN"
	GUI_BANNER_GATE_WARN,		// T-25  "FL104 GATE CLOSES T-10M"
	GUI_BANNER_GATE_CLOSED,		// T-15  "FL104 GATE CLOSED"
} gui_banner_kind_e;

typedef struct {
	gui_banner_kind_e kind;
	uint8_t slot;				// tag slot of the flight
	bool alert;					// a warning (drawn on the alert fill), otherwise Slate Dark
	char text[GUI_BANNER_TEXT];
	uint8_t flight_id;			// wire flight_id of the flight it announces
} gui_banner_event_t;

/** Banners waiting or shown, oldest first; the oldest is dropped on overflow (it is stale). */
typedef struct {
	gui_banner_event_t ring[GUI_MAX_BANNERS];
	int32_t head;				// the banner shown
	int32_t count;
	uint32_t shown_ms;			// how long the head has been shown
} gui_banners_t;

/** Throughput of the three concourses over a sliding one-second real-time window. */
typedef struct {
	uint32_t time_ms[GUI_FLOW_SAMPLES];
	uint32_t exits[GUI_FLOW_SAMPLES][GUI_FLOW_STAGES];
	int32_t head;
	int32_t count;
} gui_flow_t;


/* Function prototypes----------------------------------------------------------------------------*/
/**
 * @brief Signed difference of two wire ticks, modulo 2^16.
 *
 * @param a: a tick
 * @param b: a tick
 *
 * @return a - b in -32768..32767
 */
int32_t gui_tick_diff(tick_t a, tick_t b);

/**
 * @brief Starts a clock.
 *
 * @param clock: the clock
 */
void gui_clock_init(gui_clock_t* clock);

/**
 * @brief Advances the clock to a newer tick (a tick behind the last one is ignored).
 *
 * @param clock: the clock
 * @param tick: the displayed tick of this frame
 */
void gui_clock_observe(gui_clock_t* clock, tick_t tick);

/**
 * @brief Formats a duration as "HH:MM" (or "HH:MM:SS" when @p seconds is true), hours wrapping
 * at 24.
 *
 * @param ticks: simulation ticks
 * @param seconds: whether to show seconds
 * @param out: at least 9 bytes
 */
void gui_format_clock(uint32_t ticks, bool seconds, char* out);

/**
 * @brief State of a flight at a tick.
 *
 * @param departure: the flight's departure tick
 * @param now: the current tick
 *
 * @return the state
 */
gui_flight_state_e gui_flight_state(tick_t departure, tick_t now);

/**
 * @brief The countdown a flight card shows.
 *
 * @param departure: the flight's departure tick
 * @param now: the current tick
 * @param out: the countdown
 */
void gui_flight_countdown(tick_t departure, tick_t now, gui_countdown_t* out);

/**
 * @brief Formats a flight label from its wire ID: "FL" and three digits.
 *
 * @param flight_id: wire flight_id
 * @param out: at least 6 bytes
 */
void gui_flight_label(uint8_t flight_id, char* out);

/**
 * @brief Updates the sticky missed flags.
 *
 * @param store: the store
 * @param now: the current tick
 *
 * @details A passenger of a known, stored flight becomes missed once check-in has closed while
 * it is in check-in or unrouted and not at the head of its lane (the head is in service and may
 * finish), or once the gate has closed while it is anywhere but the head of its boarding lane.
 * The flag is never cleared while the passenger exists.
 */
void gui_derive_update(gui_store_t* store, tick_t now);

/**
 * @brief Applies one datagram to the store (gui_store_apply()), evaluating the missed rule at the
 * datagram's own tick: before an update, so that a passenger who crossed a deadline and is
 * removed by that update is still counted missed, and after any packet.
 *
 * @param store: the store
 * @param buf: the datagram
 * @param len: its length
 * @param out_header: its header, filled when the datagram is accepted
 *
 * @return GUI_PROTOCOL_OK when accepted, as gui_store_apply()
 *
 * @note Without it the rule only runs once per frame, and a frame that receives the deadline and
 * the removal together would miss the passenger: the count would then depend on the frame rate.
 * Not before a snapshot: after a gap the old state is stale and must not be judged at a late tick.
 */
gui_protocol_status_e gui_derive_apply(gui_store_t* store, const uint8_t* buf, size_t len,
	gui_header_t* out_header);

/**
 * @brief Counts of the flight holding a tag slot.
 *
 * @param store: the store
 * @param slot: 0..GUI_FLIGHTS - 1
 * @param out: the counts (all zero when the slot is idle)
 *
 * @return true when an assigned flight holds the slot
 */
bool gui_flight_stats(const gui_store_t* store, uint8_t slot, gui_flight_stats_t* out);

/**
 * @brief Splits a bar into segments by largest-remainder rounding.
 *
 * @param counts: segment counts
 * @param n: number of segments
 * @param total: the whole (at least the sum of @p counts; 0 draws nothing)
 * @param width: bar width in pixels
 * @param out_widths: n widths; they sum to round(width * sum / total), and a non-zero count is
 * at least 1 px wide when the sum allows it
 */
void gui_bar_split(const uint16_t* counts, int32_t n, int32_t total, int32_t width,
	int32_t* out_widths);

/**
 * @brief Whether the head of a lane is being served (its server LED is filled).
 *
 * @param store: the store
 * @param stage: a gui_stage_e value
 * @param lane: lane within the stage
 * @param now: the current tick
 *
 * @return true when the lane is not empty and its stage is open: check-in lanes while the flight
 * their group serves (gui_store_flight_of_group()) is in check-in, boarding lanes while their
 * flight is boarding, passport and security always; the gate waiting area has no server
 */
bool gui_lane_serving(const gui_store_t* store, uint8_t stage, uint8_t lane, tick_t now);

/**
 * @brief Whether a map building shows its red "!" badge.
 *
 * @param store: the store
 * @param stage: GUI_STAGE_CHECKIN, GUI_STAGE_PASSPORT or GUI_STAGE_SECURITY (others: false)
 * @param now: the current tick
 *
 * @return check-in: a flight within 15 minutes of check-in close still has passengers in
 * check-in (or unrouted); passport and security: a flight within 10 minutes of gate close still
 * has passengers there
 */
bool gui_building_alert(const gui_store_t* store, uint8_t stage, tick_t now);

/**
 * @brief Finds the deadline banners crossed between two frames.
 *
 * @param store: the store
 * @param prev: the tick of the previous frame
 * @param now: the tick of this frame
 * @param out: room for @p max events
 * @param max: capacity of @p out
 *
 * @return the number of events written; none when @p now is not after @p prev or the step is a
 * minute or more (a resynchronisation, not a crossing)
 */
int32_t gui_derive_banners(const gui_store_t* store, tick_t prev, tick_t now,
	gui_banner_event_t* out, int32_t max);

/**
 * @brief Empties a banner ring.
 *
 * @param banners: the ring
 */
void gui_banners_init(gui_banners_t* banners);

/**
 * @brief The latest event: the deadline banner most recently crossed, at @p now, by a flight
 * holding a gate (the bottom strip shows it while nothing is inspected).
 *
 * @param store: the store
 * @param now: the current tick
 * @param out: the banner, filled when one is found
 *
 * @return true when a flight holding a gate has crossed at least one deadline
 *
 * @details Derived from the model alone, not from the banners queued: a frame's tick step of a
 * minute or more queues none (gui_derive_banners()), and a front end started late has queued
 * none, yet both show the same latest event. Of crossings at the same tick, the one
 * gui_derive_banners() lists last is taken.
 */
bool gui_derive_latest_banner(const gui_store_t* store, tick_t now, gui_banner_event_t* out);

/**
 * @brief Queues a banner; when the ring is full the oldest is dropped.
 *
 * @param banners: the ring
 * @param event: the banner
 */
void gui_banners_push(gui_banners_t* banners, const gui_banner_event_t* event);

/**
 * @brief Whether a banner still announces the present: the flight it names still holds its slot
 * and is still in the state the banner announces.
 *
 * @param store: the store
 * @param event: the banner
 * @param now: the current tick
 *
 * @return true while the flight is in check-in (CHECKIN_OPEN, CHECKIN_WARN), waiting for
 * boarding (CHECKIN_CLOSED), boarding (BOARD_OPEN, GATE_WARN) or closed (GATE_CLOSED); false
 * once it has moved on, or when no flight, or another flight, holds the slot
 */
bool gui_banner_current(const gui_store_t* store, const gui_banner_event_t* event, tick_t now);

/**
 * @brief Drops every queued banner that is no longer current (gui_banner_current()), keeping the
 * order of the others; when the shown one is dropped, the next one starts afresh.
 *
 * @param banners: the ring
 * @param store: the store
 * @param now: the current tick
 *
 * @return the number of banners dropped
 */
int32_t gui_banners_prune(gui_banners_t* banners, const gui_store_t* store, tick_t now);

/**
 * @brief Advances real time: the shown banner retires after GUI_BANNER_MS, or after
 * GUI_BANNER_SHORT_MS when another is waiting.
 *
 * @param banners: the ring
 * @param dt_ms: real time since the previous call
 */
void gui_banners_update(gui_banners_t* banners, uint32_t dt_ms);

/**
 * @brief The banner to show.
 *
 * @param banners: the ring
 *
 * @return the banner, or NULL when none
 */
const gui_banner_event_t* gui_banners_current(const gui_banners_t* banners);

/**
 * @brief Empties a flow meter.
 *
 * @param flow: the meter
 */
void gui_flow_init(gui_flow_t* flow);

/**
 * @brief Records the store's cumulative exit counters at a real time.
 *
 * @param flow: the meter
 * @param exits: gui_store_t.exits
 * @param now_ms: real time in milliseconds
 */
void gui_flow_sample(gui_flow_t* flow, const uint32_t* exits, uint32_t now_ms);

/**
 * @brief Exits per second through a concourse over the last second.
 *
 * @param flow: the meter
 * @param concourse: 0 after check-in, 1 after passport, 2 after security
 *
 * @return the rate; 0 when idle
 */
float gui_flow_rate(const gui_flow_t* flow, int32_t concourse);
