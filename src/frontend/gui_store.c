/* Includes ------------------------------------------------------------------*/
#include <stddef.h>

#include "gui_store.h"


/* Private variables ---------------------------------------------------------*/
// Lanes per stage, and where each stage's records start in gui_store_t.lanes
static const uint8_t store_lanes[GUI_STAGE_COUNT] = {
	GUI_CHECKIN_LANES, GUI_PASSPORT_LANES, GUI_SECURITY_LANES, GUI_GATES, GUI_GATES,
};
static const uint8_t store_first[GUI_STAGE_COUNT] = {0, 12, 18, 22, 26};

_Static_assert(GUI_CHECKIN_LANES + GUI_PASSPORT_LANES + GUI_SECURITY_LANES + (2 * GUI_GATES)
	== GUI_LANES, "lane records must cover every stage");
_Static_assert(GUI_MAX_PAX <= 255, "lanes hold passenger indices as uint8_t");


/* Public functions ----------------------------------------------------------*/
// Skeleton stub: replaced by the module's implementation.
void gui_store_init(gui_store_t* store) {
	(void)store;
}

// Skeleton stub: replaced by the module's implementation.
gui_protocol_status_e gui_store_apply(gui_store_t* store, const uint8_t* buf, size_t len,
	gui_header_t* out_header) {
	(void)store;
	(void)buf;
	(void)len;
	(void)out_header;
	return GUI_PROTOCOL_OK;
}

uint8_t gui_store_stage_lanes(uint8_t stage) {
	if (stage >= (uint8_t)GUI_STAGE_COUNT) {
		return 0;
	}

	return store_lanes[stage];
}

int32_t gui_store_lane_index(uint8_t stage, uint8_t lane) {
	if (lane >= gui_store_stage_lanes(stage)) {
		return -1;
	}

	return (int32_t)store_first[stage] + (int32_t)lane;
}

const gui_lane_t* gui_store_lane(const gui_store_t* store, uint8_t stage, uint8_t lane) {
	int32_t index = gui_store_lane_index(stage, lane);

	if (index < 0) {
		return NULL;
	}

	return &store->lanes[index];
}

int32_t gui_store_find_pax(const gui_store_t* store, uint16_t id) {
	for (int32_t i = 0; i < GUI_MAX_PAX; i++) {
		if ((store->pax[i].used == true) && (store->pax[i].id == id)) {
			return i;
		}
	}

	return -1;
}

int32_t gui_store_pax_position(const gui_store_t* store, int32_t pax_index) {
	if ((pax_index < 0) || (pax_index >= GUI_MAX_PAX) || (store->pax[pax_index].used == false)) {
		return -1;
	}

	uint8_t loc = store->pax[pax_index].location;
	const gui_lane_t* lane = gui_store_lane(store, GUI_LOCATION_STAGE(loc), GUI_LOCATION_LANE(loc));
	if (lane == NULL) {
		return -1;
	}

	for (int32_t i = 0; i < (int32_t)lane->count; i++) {
		if ((int32_t)lane->pax[i] == pax_index) {
			return i;
		}
	}

	return -1;
}

int32_t gui_store_find_flight(const gui_store_t* store, uint8_t flight_id) {
	for (int32_t i = 0; i < GUI_STORE_FLIGHTS; i++) {
		if ((store->flights[i].used == true) && (store->flights[i].id == flight_id)) {
			return i;
		}
	}

	return -1;
}

int32_t gui_store_flight_at_gate(const gui_store_t* store, uint8_t gate) {
	for (int32_t i = 0; i < GUI_STORE_FLIGHTS; i++) {
		const gui_flight_t* f = &store->flights[i];
		if ((f->used == true) && (f->assigned == true) && (f->gate == gate)) {
			return i;
		}
	}

	return -1;
}

// Skeleton stub: replaced by the module's implementation.
size_t gui_store_dump(const gui_store_t* store, char* out, size_t cap) {
	(void)store;
	if (cap > 0u) {
		out[0] = '\0';
	}
	return 0;
}
