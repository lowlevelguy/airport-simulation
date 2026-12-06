/* Includes ------------------------------------------------------------------*/
#include "gui_protocol.h"


/* Public functions ----------------------------------------------------------*/
void gui_header_encode(uint8_t* out, const gui_header_t* header) {
	uint16_t count = header->count;
	uint16_t seq = header->seq;

	if (header->kind == GUI_PACKET_HEARTBEAT) {
		count = 0;
		seq = 0;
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
	header->tick = (tick_t)((tick_t)buf[6] | (tick_t)((tick_t)buf[7] << 8));

	if (header->kind == GUI_PACKET_HEARTBEAT) {
		header->count = 0;
		header->seq = 0;
	}

	return GUI_PROTOCOL_OK;
}

void gui_seq_init(gui_seq_tracker_t* tracker) {
	tracker->started = false;
	tracker->next = 0;
	tracker->dropped = 0;
}

void gui_seq_observe(gui_seq_tracker_t* tracker, uint16_t seq) {
	if (tracker->started) {
		tracker->dropped += (uint16_t)(seq - tracker->next);	// modulo 2^16, so a wrap is not a gap
	}

	tracker->started = true;
	tracker->next = (uint16_t)(seq + 1u);
}
