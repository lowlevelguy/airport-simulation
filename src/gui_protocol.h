#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "clock.h"


/**
 * Wire format between the telemetry thread (back end) and the front end, shared by both sides so
 * that a mismatch fails at compile time. Strictly binary, fixed-width, little-endian. One packet
 * is one datagram: a header, then `count` elements of `GUI_ELEMENT_SIZE` bytes each.
 * There is no ACK and no retransmission; a snapshot repairs any loss.
 */

/* Macros ----------------------------------------------------------------------------------------*/
#define GUI_PROTOCOL_MAGIC		(0xA5u)		// "A5": Airport 5imulation
#define GUI_HEADER_SIZE			(8u)
#define GUI_ELEMENT_SIZE		(4u)

// A passenger's location byte: stage in the low nibble, lane in the high one (stage 0 is the first)
#define GUI_LOCATION(stage, lane)	((uint8_t)((((lane) & 0xFu) << 4) | ((stage) & 0xFu)))
#define GUI_LOCATION_STAGE(loc)		((uint8_t)((loc) & 0xFu))
#define GUI_LOCATION_LANE(loc)		((uint8_t)((loc) >> 4))
#define GUI_LOCATION_REMOVED		(0xFFu)		// the passenger left (boarded, missed, went home)

// The airport as the wire sees it. Both sides include this header, so the stage numbers, the lane
// counts, the deadlines and the socket path cannot drift apart.
#define GUI_FLIGHTS				4		// active departing flights = gates = tag slots 0..3
#define GUI_GATES				4
#define GUI_CHECKIN_LANES		12		// 3 per flight: lanes 3 * group .. 3 * group + 2
#define GUI_PASSPORT_LANES		6
#define GUI_SECURITY_LANES		4

typedef enum {
	GUI_STAGE_CHECKIN = 0,		// lanes 0..11
	GUI_STAGE_PASSPORT = 1,		// lanes 0..5
	GUI_STAGE_SECURITY = 2,		// lanes 0..3
	GUI_STAGE_LOUNGE = 3,		// gate waiting area: lane = gate
	GUI_STAGE_BOARDING = 4,		// boarding lane: lane = gate
	GUI_STAGE_COUNT,
} gui_stage_e;

// Deadlines of a flight, in ticks before its scheduled departure (iteration 1 plan, SRS 5.3)
#define GUI_TICKS_PER_MIN		(60000 / SIMULATION_MS_PER_TICK)	// 120
#define GUI_T_CHECKIN_OPEN		(180 * GUI_TICKS_PER_MIN)
#define GUI_T_CHECKIN_CLOSE		(60 * GUI_TICKS_PER_MIN)
#define GUI_T_BOARD_OPEN		(40 * GUI_TICKS_PER_MIN)
#define GUI_T_GATE_CLOSE		(15 * GUI_TICKS_PER_MIN)

// Where the front end binds its datagram socket and the back end sends (the front end can
// override it with --socket)
#define GUI_SOCKET_PATH			"/tmp/airport_gui.sock"


/* Types -----------------------------------------------------------------------------------------*/
typedef enum {
	GUI_PACKET_UPDATE = 0,		// state updates, applied on top of the stored state
	GUI_PACKET_SNAPSHOT = 1,	// the whole state: replaces the stored state, dropping what it omits
	GUI_PACKET_HEARTBEAT = 2,	// liveness only: carries the tick, `count` and `seq` are reserved
} gui_packet_kind_e;

typedef enum {
	GUI_PROTOCOL_OK,
	GUI_PROTOCOL_ERR_SHORT,		// fewer bytes than a header, or than `count` elements need
	GUI_PROTOCOL_ERR_MAGIC,
	GUI_PROTOCOL_ERR_KIND,
	GUI_PROTOCOL_ERR_TYPE,		// unknown element type
} gui_protocol_status_e;

typedef enum {
	GUI_ELEMENT_FLIGHT_CREATED = 0,
	GUI_ELEMENT_PASSENGER_CREATED = 1,	// a passenger that has not been routed to a lane yet
	GUI_ELEMENT_PASSENGER_MOVED = 2,	// into a lane (appended at its tail) or out (REMOVED)
	GUI_ELEMENT_FLIGHT_ASSIGNED = 3,	// the check-in lane group and the gate of a flight
} gui_element_type_e;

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

/**
 * Wire layout, byte offsets: 0 type, then the fields of that type. Only the fields of the
 * element's type are encoded and decoded.
 *
 *   FLIGHT_CREATED:    1 flight_id, 2..3 departure_tick
 *   FLIGHT_ASSIGNED:   1 flight_id, 2 check_in_group, 3 gate
 *   PASSENGER_CREATED: 1 flight_id, 2..3 passenger_id
 *   PASSENGER_MOVED:   1 location, 2..3 passenger_id
 */
typedef struct {
	uint8_t type;				// gui_element_type_e
	uint8_t flight_id;
	uint8_t location;
	uint8_t check_in_group;		// lanes 3 * group .. 3 * group + 2
	uint8_t gate;
	uint16_t passenger_id;		// run-unique
	tick_t departure_tick;
} gui_element_t;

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
 * @note For an update or a snapshot, @p len must hold `count` elements; extra bytes are ignored.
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

/**
 * @brief Writes an element.
 *
 * @param out: GUI_ELEMENT_SIZE bytes
 * @param element: the element
 */
void gui_element_encode(uint8_t* out, const gui_element_t* element);

/**
 * @brief Reads an element.
 *
 * @param in: GUI_ELEMENT_SIZE bytes, element `i` of a packet starts at `GUI_HEADER_SIZE +
 *            i * GUI_ELEMENT_SIZE`
 * @param element: filled on success
 *
 * @return GUI_PROTOCOL_OK, or GUI_PROTOCOL_ERR_TYPE (discard the datagram)
 */
gui_protocol_status_e gui_element_decode(const uint8_t* in, gui_element_t* element);
