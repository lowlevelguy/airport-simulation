#include "gui_protocol.h"


/* Public functions ------------------------------------------------------------------------------*/
void gui_header_encode(uint8_t* out, const gui_header_t* header) {
	uint16_t count = header->count;
	uint16_t seq = header->seq;

	if (header->kind == GUI_PACKET_HEARTBEAT) {
		count = 0u;
		seq = 0u;
	}

	out[0] = (uint8_t)GUI_PROTOCOL_MAGIC;
	out[1] = header->kind;
	out[2] = (uint8_t)(count & 0xFFu);
	out[3] = (uint8_t)(count >> 8);
	out[4] = (uint8_t)(seq & 0xFFu);
	out[5] = (uint8_t)(seq >> 8);
	out[6] = (uint8_t)(header->tick & 0xFFu);
	out[7] = (uint8_t)(header->tick >> 8);
}

gui_protocol_status_e gui_header_decode(const uint8_t* buf, size_t len, gui_header_t* header) {
	if (len < GUI_HEADER_SIZE) {
		return GUI_PROTOCOL_ERR_SHORT;
	}
	if (buf[0] != GUI_PROTOCOL_MAGIC) {
		return GUI_PROTOCOL_ERR_MAGIC;
	}
	if (buf[1] > GUI_PACKET_HEARTBEAT) {
		return GUI_PROTOCOL_ERR_KIND;
	}

	header->kind = buf[1];
	header->count = (uint16_t)((uint16_t)buf[2] | (uint16_t)((uint16_t)buf[3] << 8));
	header->seq = (uint16_t)((uint16_t)buf[4] | (uint16_t)((uint16_t)buf[5] << 8));
	header->tick = (uint16_t)((uint16_t)buf[6] | (uint16_t)((uint16_t)buf[7] << 8));

	if (header->kind == GUI_PACKET_HEARTBEAT) {
		header->count = 0u;
		header->seq = 0u;
	} else if (len - GUI_HEADER_SIZE < (size_t)header->count * GUI_ELEMENT_SIZE) {
		return GUI_PROTOCOL_ERR_SHORT;
	}

	return GUI_PROTOCOL_OK;
}

void gui_seq_init(gui_seq_tracker_t* tracker) {
	tracker->started = false;
	tracker->next = 0u;
	tracker->dropped = 0u;
}

void gui_seq_observe(gui_seq_tracker_t* tracker, uint16_t seq) {
	if (tracker->started == true) {
		tracker->dropped += (uint16_t)(seq - tracker->next);
	}

	tracker->started = true;
	tracker->next = (uint16_t)(seq + 1u);
}

void gui_element_encode(uint8_t* out, const gui_element_t* element) {
	uint16_t wide = element->passenger_id;
	uint8_t narrow = element->flight_id;

	if (element->type == GUI_ELEMENT_FLIGHT_CREATED) {
		wide = element->departure_tick;
	} else if (element->type == GUI_ELEMENT_FLIGHT_ASSIGNED) {
		wide = (uint16_t)((uint16_t)element->check_in_group
			| (uint16_t)((uint16_t)element->gate << 8));
	} else if (element->type == GUI_ELEMENT_PASSENGER_MOVED) {
		narrow = element->location;
	} else if (element->type == GUI_ELEMENT_AIRCRAFT_MOVED) {
		/* Byte 2 packs phase (low nibble) and gate (high nibble); byte 3 is the duration code. */
		wide = (uint16_t)(((uint16_t)(element->aircraft_phase & 0xFu)
				| ((uint16_t)(element->aircraft_gate & 0xFu) << 4))
			| ((uint16_t)element->aircraft_duration_code << 8));
	} else if (element->type == GUI_ELEMENT_CAPABILITY) {
		narrow = 0u;
		wide = element->capability_mask;
	}

	out[0] = element->type;
	out[1] = narrow;
	out[2] = (uint8_t)(wide & 0xFFu);
	out[3] = (uint8_t)(wide >> 8);
}

gui_protocol_status_e gui_element_decode(const uint8_t* in, gui_element_t* element) {
	if (in[0] > GUI_ELEMENT_CAPABILITY) {
		return GUI_PROTOCOL_ERR_TYPE;
	}

	uint16_t wide = (uint16_t)((uint16_t)in[2] | (uint16_t)((uint16_t)in[3] << 8));
	*element = (gui_element_t){0};
	element->type = in[0];
	if (in[0] == GUI_ELEMENT_FLIGHT_CREATED) {
		element->flight_id = in[1];
		element->departure_tick = wide;
	} else if (in[0] == GUI_ELEMENT_FLIGHT_ASSIGNED) {
		element->flight_id = in[1];
		element->check_in_group = in[2];
		element->gate = in[3];
	} else if (in[0] == GUI_ELEMENT_PASSENGER_MOVED) {
		element->location = in[1];
		element->passenger_id = wide;
	} else if (in[0] == GUI_ELEMENT_AIRCRAFT_MOVED) {
		element->flight_id = in[1];
		element->aircraft_phase = (uint8_t)(in[2] & 0xFu);
		element->aircraft_gate = (uint8_t)(in[2] >> 4);
		element->aircraft_duration_code = in[3];
	} else if (in[0] == GUI_ELEMENT_CAPABILITY) {
		element->capability_mask = wide;
	} else {
		element->flight_id = in[1];
		element->passenger_id = wide;
	}

	return GUI_PROTOCOL_OK;
}
