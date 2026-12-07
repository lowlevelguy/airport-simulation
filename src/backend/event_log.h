#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "clock.h"
#include "gui_protocol.h"


/* Types -----------------------------------------------------------------------------------------*/
typedef enum {
	EVENT_LOG_FLIGHT_CREATED,
	EVENT_LOG_FLIGHT_ASSIGNED,
	EVENT_LOG_PASSENGER_CREATED,
	EVENT_LOG_STAGE_ENTRY,
	EVENT_LOG_STAGE_EXIT,
	EVENT_LOG_MISSED_AT_CHECK_IN,
	EVENT_LOG_MISSED_AT_GATE,
	EVENT_LOG_BOARDED,
	EVENT_LOG_FLIGHT_FINISHED,
	EVENT_LOG_LANDING,
	EVENT_LOG_TAXI_IN,
	EVENT_LOG_ON_BLOCK,
	EVENT_LOG_TAXI_OUT,
	EVENT_LOG_TAKEOFF,
	EVENT_LOG_ARRIVAL_FLIGHT_CREATED,
	EVENT_LOG_ARRIVAL_PASSENGER_CREATED,
	EVENT_LOG_ARRIVAL_PASSENGER_RELEASED,
	EVENT_LOG_ARRIVAL_PASSPORT_ENTRY,
	EVENT_LOG_ARRIVAL_PASSPORT_SERVICE_START,
	EVENT_LOG_ARRIVAL_PASSPORT_EXIT,
	EVENT_LOG_ARRIVAL_BAGS_READY,
	EVENT_LOG_ARRIVAL_PASSENGER_EXITED,
	EVENT_LOG_ARRIVAL_PASSENGER_UNFINISHED,
	EVENT_LOG_ARRIVAL_FLIGHT_FINISHED,
} event_log_type_e;

#define EVENT_LOG_STAGE_ARRIVAL_PASSPORT (5u)

typedef enum {
	EVENT_LOG_STATUS_OK,
	EVENT_LOG_STATUS_INVALID,
	EVENT_LOG_STATUS_NOT_INITIALISED,
	EVENT_LOG_STATUS_IO_ERROR,
	EVENT_LOG_STATUS_LOCK_ERROR,
} event_log_status_e;

typedef struct {
	tick_t tick;
	event_log_type_e type;
	uint16_t passenger_id;
	uint8_t flight_id;
	uint8_t stage;
	uint8_t lane;
	bool has_passenger;
} event_log_record_t;


/* Functions -------------------------------------------------------------------------------------*/
/**
 * @brief Opens the CSV event log at @p path and writes its header.
 */
event_log_status_e event_log_init(const char* path);

/**
 * @brief Writes one structured simulation event as a CSV row.
 */
event_log_status_e event_log_write(const event_log_record_t* record);

/**
 * @brief Flushes and closes the event log.
 */
event_log_status_e event_log_deinit(void);
