#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "gui_protocol.h"


/**
 * Liveness of the back end and the displayed simulation tick (docs/gui/plan.md, section 6.2).
 * Pure C: real time comes in as milliseconds from the caller. Any packet proves the sender is
 * alive; three heartbeat periods without one mean it is lost (hung or not running); packets
 * whose tick does not advance for that long mean the simulation clock has stalled.
 */

/* Constants -------------------------------------------------------------------------------------*/
#define GUI_HEARTBEAT_MS		100		// the back end's heartbeat period (proposed)
#define GUI_LOST_MS				(3 * GUI_HEARTBEAT_MS)
#define GUI_STALL_MS			(3 * GUI_HEARTBEAT_MS)
#define GUI_EXTRAPOLATE_MS		GUI_HEARTBEAT_MS	// the tick is extrapolated this far at most


/* Types -----------------------------------------------------------------------------------------*/
typedef enum {
	GUI_LINK_LOST,				// no packet for GUI_LOST_MS, or none yet
	GUI_LINK_LIVE,				// packets arrive and the tick advances
	GUI_LINK_STALLED,			// packets arrive but the tick has not changed for GUI_STALL_MS
} gui_link_state_e;

typedef struct {
	bool seen;					// a packet has been received
	uint32_t last_ms;			// real time of the last packet
	tick_t last_tick;			// its tick
	uint32_t tick_ms;			// real time at which the tick last changed
	bool sim;					// the last packet came from the synthetic feed
} gui_link_t;


/* Function prototypes----------------------------------------------------------------------------*/
/**
 * @brief Starts a link with no packet seen.
 *
 * @param link: the link
 */
void gui_link_init(gui_link_t* link);

/**
 * @brief Records an accepted packet of any kind.
 *
 * @param link: the link
 * @param tick: the packet's tick
 * @param from_sim: whether it came from the synthetic feed (see gui_net.h)
 * @param now_ms: real time in milliseconds
 */
void gui_link_packet(gui_link_t* link, tick_t tick, bool from_sim, uint32_t now_ms);

/**
 * @brief State of the link at a real time.
 *
 * @param link: the link
 * @param now_ms: real time in milliseconds
 *
 * @return LOST, LIVE or STALLED
 */
gui_link_state_e gui_link_state(const gui_link_t* link, uint32_t now_ms);

/**
 * @brief The simulation tick to display: the last packet's tick, extrapolated at the simulation
 * speed (REALTIME_TO_SIMULATION_MULTIPLIER) from the real time at which the tick last changed,
 * for at most GUI_EXTRAPOLATE_MS, so a stalled or lost back end freezes the clock instead of
 * letting it run ahead. Deterministic once frozen.
 *
 * @param link: the link
 * @param now_ms: real time in milliseconds
 *
 * @return the tick (0 before any packet)
 */
tick_t gui_link_tick(const gui_link_t* link, uint32_t now_ms);
