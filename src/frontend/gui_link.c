/* Includes ------------------------------------------------------------------*/
#include <stddef.h>

#include "gui_link.h"


/* Macros --------------------------------------------------------------------*/
#ifndef BUILD_TESTING
#define STATIC static
#else
#define STATIC
#endif

// Real milliseconds to ticks at the simulation speed: 80 * ms / 500 = 0.16 tick per ms
#define LINK_TICKS_NUM			((uint32_t)REALTIME_TO_SIMULATION_MULTIPLIER)
#define LINK_TICKS_DEN			((uint32_t)SIMULATION_MS_PER_TICK)
#define LINK_HALF_RANGE			(0x80000000u)


/* Private functions ---------------------------------------------------------*/
/**
 * @brief Real time elapsed since an earlier instant, across the 2^32 wrap of the millisecond
 * counter.
 *
 * @param now_ms: the current real time
 * @param then_ms: the earlier real time
 *
 * @return now_ms - then_ms modulo 2^32, or 0 when @p then_ms is in fact later than @p now_ms
 * (a packet stamped after the caller read its clock)
 */
STATIC uint32_t link_elapsed(uint32_t now_ms, uint32_t then_ms) {
	uint32_t elapsed = now_ms - then_ms;

	if (elapsed >= LINK_HALF_RANGE) {
		return 0;
	}

	return elapsed;
}


/* Public functions ----------------------------------------------------------*/
void gui_link_init(gui_link_t* link) {
	*link = (gui_link_t){0};
}

void gui_link_packet(gui_link_t* link, tick_t tick, bool from_sim, uint32_t now_ms) {
	if ((link->seen == false) || (tick != link->last_tick)) {
		link->tick_ms = now_ms;
	}

	link->seen = true;
	link->last_ms = now_ms;
	link->last_tick = tick;
	link->sim = from_sim;
}

gui_link_state_e gui_link_state(const gui_link_t* link, uint32_t now_ms) {
	if (link->seen == false) {
		return GUI_LINK_LOST;
	}
	if (link_elapsed(now_ms, link->last_ms) >= (uint32_t)GUI_LOST_MS) {
		return GUI_LINK_LOST;
	}
	if (link_elapsed(now_ms, link->tick_ms) >= (uint32_t)GUI_STALL_MS) {
		return GUI_LINK_STALLED;
	}

	return GUI_LINK_LIVE;
}

tick_t gui_link_tick(const gui_link_t* link, uint32_t now_ms) {
	if (link->seen == false) {
		return (tick_t)0;
	}

	uint32_t elapsed = link_elapsed(now_ms, link->tick_ms);
	if (elapsed > (uint32_t)GUI_EXTRAPOLATE_MS) {
		elapsed = (uint32_t)GUI_EXTRAPOLATE_MS;
	}

	return (tick_t)(link->last_tick + (tick_t)(elapsed * LINK_TICKS_NUM / LINK_TICKS_DEN));
}
