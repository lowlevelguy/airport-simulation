/* Includes ------------------------------------------------------------------*/
#include <stddef.h>

#include "gui_store.h"


/* Public functions ----------------------------------------------------------*/
// Skeleton stub: replaced by the module's implementation.
void gui_store_init(gui_store_t* store) {
	(void)store;
}

gui_protocol_status_e gui_store_apply(gui_store_t* store, const uint8_t* buf, size_t len, gui_header_t* out_header) {
	(void)store;
	(void)buf;
	(void)len;
	(void)out_header;
	return (gui_protocol_status_e)0;
}

uint8_t gui_store_stage_lanes(uint8_t stage) {
	(void)stage;
	return (uint8_t)0;
}

int32_t gui_store_lane_index(uint8_t stage, uint8_t lane) {
	(void)stage;
	(void)lane;
	return (int32_t)0;
}

const gui_lane_t* gui_store_lane(const gui_store_t* store, uint8_t stage, uint8_t lane) {
	(void)store;
	(void)stage;
	(void)lane;
	return NULL;
}

int32_t gui_store_find_pax(const gui_store_t* store, uint16_t id) {
	(void)store;
	(void)id;
	return (int32_t)0;
}

int32_t gui_store_pax_position(const gui_store_t* store, int32_t pax_index) {
	(void)store;
	(void)pax_index;
	return (int32_t)0;
}

int32_t gui_store_find_flight(const gui_store_t* store, uint8_t flight_id) {
	(void)store;
	(void)flight_id;
	return (int32_t)0;
}

int32_t gui_store_flight_at_gate(const gui_store_t* store, uint8_t gate) {
	(void)store;
	(void)gate;
	return (int32_t)0;
}

size_t gui_store_dump(const gui_store_t* store, char* out, size_t cap) {
	(void)store;
	(void)out;
	(void)cap;
	return (size_t)0;
}
