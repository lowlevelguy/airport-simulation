/* Includes ------------------------------------------------------------------*/
#include <stddef.h>

#include "gui_link.h"


/* Public functions ----------------------------------------------------------*/
// Skeleton stub: replaced by the module's implementation.
void gui_link_init(gui_link_t* link) {
	(void)link;
}

void gui_link_packet(gui_link_t* link, tick_t tick, bool from_sim, uint32_t now_ms) {
	(void)link;
	(void)tick;
	(void)from_sim;
	(void)now_ms;
}

gui_link_state_e gui_link_state(const gui_link_t* link, uint32_t now_ms) {
	(void)link;
	(void)now_ms;
	return (gui_link_state_e)0;
}

tick_t gui_link_tick(const gui_link_t* link, uint32_t now_ms) {
	(void)link;
	(void)now_ms;
	return (tick_t)0;
}
