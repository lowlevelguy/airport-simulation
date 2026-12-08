#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "clock.h"


/* Configuration ---------------------------------------------------------------------------------*/
#define GUI_PROTOCOL_MAGIC		(0xA5u)
#define GUI_HEADER_SIZE			(8u)
#define GUI_ELEMENT_SIZE		(4u)
#define GUI_SOCKET_PATH			"/tmp/airport_gui.sock"

#define GUI_LOCATION(stage, lane) \
	((uint8_t)((((lane) & 0xFu) << 4) | ((stage) & 0xFu)))
#define GUI_LOCATION_STAGE(loc)	((uint8_t)((loc) & 0xFu))
#define GUI_LOCATION_LANE(loc)	((uint8_t)((loc) >> 4))
#define GUI_LOCATION_REMOVED		(0xFFu)
#define GUI_LOCATION_UNROUTED	(0xFEu)

#define GUI_STAGE_CHECK_IN_LANES	(12u)
#define GUI_STAGE_PASSPORT_LANES	(6u)
#define GUI_STAGE_SECURITY_LANES	(4u)
#define GUI_STAGE_GATE_LANES		(4u)
#define GUI_STAGE_BOARDING_LANES	(4u)
#define GUI_FLIGHT_CAPACITY		(4u)
#define GUI_PASSENGER_CAPACITY		(240u)
/* Snapshot size: one capability element, created+assigned+aircraft per live flight, one
 * aircraft element per arriving flight of a run (8), and one moved element per passenger. */
#define GUI_MAX_SNAPSHOT_ELEMENTS \
	(GUI_PASSENGER_CAPACITY + (3u * GUI_FLIGHT_CAPACITY) + 8u + 1u)

// The airport as the wire sees it. Both sides include this header, so the stage numbers, the lane
// counts, the deadlines and the socket path cannot drift apart.
#define GUI_FLIGHTS				4		// active departing flights = gates = tag slots 0..3
#define GUI_GATES				4
#define GUI_CHECKIN_LANES		12		// 3 per flight: lanes 3 * group .. 3 * group + 2
#define GUI_PASSPORT_LANES		6
#define GUI_SECURITY_LANES		4

// Deadlines of a flight, in ticks before its scheduled departure (iteration 1 plan, SRS 5.3)
#define GUI_TICKS_PER_MIN		((int32_t)(60000 / SIMULATION_MS_PER_TICK))	// 120
#define GUI_T_CHECKIN_OPEN		((int32_t)(180 * GUI_TICKS_PER_MIN))
#define GUI_T_CHECKIN_CLOSE		((int32_t)(60 * GUI_TICKS_PER_MIN))
#define GUI_T_BOARD_OPEN		((int32_t)(40 * GUI_TICKS_PER_MIN))
#define GUI_T_GATE_CLOSE		((int32_t)(15 * GUI_TICKS_PER_MIN))



/* Types -----------------------------------------------------------------------------------------*/
typedef enum {
	GUI_PACKET_UPDATE = 0,
	GUI_PACKET_SNAPSHOT = 1,
	GUI_PACKET_HEARTBEAT = 2,
} gui_packet_kind_e;

typedef enum {
	GUI_PROTOCOL_OK,
	GUI_PROTOCOL_ERR_SHORT,
	GUI_PROTOCOL_ERR_MAGIC,
	GUI_PROTOCOL_ERR_KIND,
	GUI_PROTOCOL_ERR_TYPE,
} gui_protocol_status_e;

typedef enum {
	GUI_ELEMENT_FLIGHT_CREATED = 0,
	GUI_ELEMENT_PASSENGER_CREATED = 1,
	GUI_ELEMENT_PASSENGER_MOVED = 2,
	GUI_ELEMENT_FLIGHT_ASSIGNED = 3,
	GUI_ELEMENT_AIRCRAFT_MOVED = 4,
	GUI_ELEMENT_CAPABILITY = 5,
} gui_element_type_e;

/* Capability bits carried by GUI_ELEMENT_CAPABILITY (snapshot only; absent means none set). */
#define GUI_CAPABILITY_AIRCRAFT	(1u << 0)
#define GUI_CAPABILITY_ARRIVALS	(1u << 1)

/* Flight identifiers at or above this offset are arriving flights (the back end assigns them
 * from the aircraft arrival schedule); the front end uses it to tell arriving passengers from
 * departing ones in PASSENGER_CREATED elements. */
#define GUI_ARRIVAL_FLIGHT_ID_OFFSET	(128u)

/**
 * Aircraft phase, carried by GUI_ELEMENT_AIRCRAFT_MOVED. Each value is a real back-end state
 * or queue: see the iteration-2 aircraft plan, section 10, for the mapping to the states the
 * front end draws. GUI_AIRCRAFT_PHASE_NONE is the front end's "no aircraft reported yet".
 */
typedef enum {
	GUI_AIRCRAFT_APPROACH = 0,
	GUI_AIRCRAFT_LANDING = 1,
	GUI_AIRCRAFT_TAXI_IN = 2,
	GUI_AIRCRAFT_AT_STAND = 3,
	GUI_AIRCRAFT_PUSHBACK = 4,
	GUI_AIRCRAFT_TAXI_OUT = 5,
	GUI_AIRCRAFT_HOLD = 6,
	GUI_AIRCRAFT_TAKEOFF = 7,
	GUI_AIRCRAFT_REMOVED = 8,
} gui_aircraft_phase_e;

#define GUI_AIRCRAFT_PHASE_NONE	(0xFFu)

/* Planned phase durations ride in the aircraft element's fourth byte as a code: the duration
 * in ticks divided by this quantum, rounded up, so every service phase's draw fits (the
 * largest cap is 3600 ticks). Code 0 means unknown (queueing phases and dwells are drawn
 * stepped by the front end). The 8-simulated-second resolution is far below one frame at
 * the usual speed factors. */
#define GUI_AIRCRAFT_DURATION_TICKS_PER_CODE	(16u)
#define GUI_AIRCRAFT_DURATION_UNKNOWN			(0u)

typedef enum {
	GUI_STAGE_CHECK_IN = 0,
	GUI_STAGE_PASSPORT = 1,
	GUI_STAGE_SECURITY = 2,
	GUI_STAGE_GATE_WAITING = 3,
	GUI_STAGE_BOARDING = 4,
	GUI_STAGE_DEPLANE = 5,		// arriving passengers leaving their aircraft; lane = gate
	GUI_STAGE_COUNT,
	GUI_STAGE_NONE = 0xFF,
} gui_stage_e;

/* The front end's older names for the same wire stages. */
#define GUI_STAGE_CHECKIN	GUI_STAGE_CHECK_IN
#define GUI_STAGE_LOUNGE	GUI_STAGE_GATE_WAITING

typedef struct {
	uint8_t kind;
	uint16_t count;
	uint16_t seq;
	tick_t tick;
} gui_header_t;

typedef struct {
	uint8_t type;
	uint8_t flight_id;
	uint8_t location;
	uint8_t check_in_group;
	uint8_t gate;
	uint16_t passenger_id;
	tick_t departure_tick;
	uint8_t aircraft_phase;
	uint8_t aircraft_gate;
	uint8_t aircraft_duration_code;
	uint16_t capability_mask;
} gui_element_t;

typedef struct {
	bool started;
	uint16_t next;
	uint32_t dropped;
} gui_seq_tracker_t;


/* Functions -------------------------------------------------------------------------------------*/
/**
 * @brief Writes a fixed-width, little-endian wire header.
 */
void gui_header_encode(uint8_t* out, const gui_header_t* header);

/**
 * @brief Decodes a header and validates the datagram length and packet kind.
 */
gui_protocol_status_e gui_header_decode(const uint8_t* buf, size_t len, gui_header_t* header);

/**
 * @brief Initialises a packet sequence tracker.
 */
void gui_seq_init(gui_seq_tracker_t* tracker);

/**
 * @brief Records an update or snapshot sequence number.
 */
void gui_seq_observe(gui_seq_tracker_t* tracker, uint16_t seq);

/**
 * @brief Encodes one four-byte protocol element.
 */
void gui_element_encode(uint8_t* out, const gui_element_t* element);

/**
 * @brief Decodes one four-byte protocol element.
 */
gui_protocol_status_e gui_element_decode(const uint8_t* in, gui_element_t* element);
