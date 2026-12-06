#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "clock.h"


/**
 * Wire format between the telemetry thread (back end) and the front end, shared by both sides so
 * that a mismatch fails at compile time. Strictly binary, fixed-width, little-endian. One packet
 * is one datagram: a header, then `count` elements (the element format is not defined yet).
 * There is no ACK and no retransmission; a snapshot repairs any loss.
 */

/* Macros ----------------------------------------------------------------------------------------*/
#define GUI_PROTOCOL_MAGIC		(0xA5u)		// "A5": Airport 5imulation
#define GUI_HEADER_SIZE			(8u)


/* Types -----------------------------------------------------------------------------------------*/
typedef enum {
	GUI_PACKET_UPDATE = 0,		// state updates, applied on top of the stored state
	GUI_PACKET_SNAPSHOT = 1,	// the whole state: replaces the stored state, dropping what it omits
	GUI_PACKET_HEARTBEAT = 2,	// liveness only: carries the tick, `count` and `seq` are reserved
} gui_packet_kind_e;

typedef enum {
	GUI_PROTOCOL_OK,
	GUI_PROTOCOL_ERR_SHORT,		// fewer bytes than a header
	GUI_PROTOCOL_ERR_MAGIC,
	GUI_PROTOCOL_ERR_KIND,
} gui_protocol_status_e;

/**
 * Wire layout, byte offsets: 0 magic, 1 kind, 2..3 count, 4..5 seq, 6..7 tick.
 * `seq` counts updates and snapshots only (not heartbeats), and wraps.
 */
typedef struct {
	uint8_t kind;				// gui_packet_kind_e
	uint16_t count;				// elements that follow (reserved for a heartbeat)
	uint16_t seq;				// reserved for a heartbeat
	tick_t tick;				// simulation tick when the packet was built
} gui_header_t;

/** Counts packets lost between the sender and the receiver, from gaps in `seq`. */
typedef struct {
	bool started;
	uint16_t next;				// the seq expected next
	uint32_t dropped;			// packets missed so far
} gui_seq_tracker_t;


/* Functions -------------------------------------------------------------------------------------*/
/**
 * @brief Writes a header.
 *
 * @param out: GUI_HEADER_SIZE bytes
 * @param header: the header; for a heartbeat `count` and `seq` are written as zero
 */
void gui_header_encode(uint8_t* out, const gui_header_t* header);

/**
 * @brief Reads and validates a header.
 *
 * @param buf: the received datagram
 * @param len: its length in bytes
 * @param header: filled on success; for a heartbeat `count` and `seq` are zero
 *
 * @return GUI_PROTOCOL_OK, or why the datagram must be discarded
 *
 * @note Checking that @p len matches `count` waits for the element format.
 */
gui_protocol_status_e gui_header_decode(const uint8_t* buf, size_t len, gui_header_t* header);

/**
 * @brief Starts a tracker.
 *
 * @param tracker: the tracker
 */
void gui_seq_init(gui_seq_tracker_t* tracker);

/**
 * @brief Records the `seq` of a received update or snapshot (not of a heartbeat).
 *
 * @param tracker: the tracker
 * @param seq: the `seq` of the packet
 */
void gui_seq_observe(gui_seq_tracker_t* tracker, uint16_t seq);
