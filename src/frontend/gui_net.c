/* Includes ------------------------------------------------------------------*/
#include <stddef.h>

#include "gui_net.h"


/* Public functions ----------------------------------------------------------*/
// Skeleton stub: replaced by the module's implementation.
bool gui_net_open(gui_net_t* net, const char* path) {
	(void)net;
	(void)path;
	return false;
}

void gui_net_close(gui_net_t* net) {
	(void)net;
}

int32_t gui_net_poll(gui_net_t* net, gui_store_t* store, gui_link_t* link, uint32_t now_ms) {
	(void)net;
	(void)store;
	(void)link;
	(void)now_ms;
	return (int32_t)0;
}

uint32_t gui_net_now_ms(void) {
	return (uint32_t)0;
}
