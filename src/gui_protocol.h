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
#define GUI_MAX_SNAPSHOT_ELEMENTS	(248u)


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
} gui_element_type_e;

typedef enum {
	GUI_STAGE_CHECK_IN = 0,
	GUI_STAGE_PASSPORT = 1,
	GUI_STAGE_SECURITY = 2,
	GUI_STAGE_GATE_WAITING = 3,
	GUI_STAGE_BOARDING = 4,
	GUI_STAGE_NONE = 0xFF,
} gui_stage_e;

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
