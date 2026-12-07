#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "event_log.h"


/* Private variables -----------------------------------------------------------------------------*/
static pthread_mutex_t event_log_mutex = PTHREAD_MUTEX_INITIALIZER;
static FILE* event_log_stream;
#define EVENT_LOG_ARRIVAL_RECORD_CAPACITY (4096u)
static event_log_record_t arrival_records[EVENT_LOG_ARRIVAL_RECORD_CAPACITY];
static size_t arrival_record_count;


/* Private functions -----------------------------------------------------------------------------*/
/**
 * @brief Maps an event type to its stable CSV representation.
 */
static const char* event_log_type_name(event_log_type_e type) {
	switch (type) {
		case EVENT_LOG_FLIGHT_CREATED:		return "flight_created";
		case EVENT_LOG_FLIGHT_ASSIGNED:		return "flight_assigned";
		case EVENT_LOG_PASSENGER_CREATED:	return "passenger_created";
		case EVENT_LOG_STAGE_ENTRY:			return "stage_entry";
		case EVENT_LOG_STAGE_EXIT:			return "stage_exit";
		case EVENT_LOG_MISSED_AT_CHECK_IN:	return "missed_at_check_in";
		case EVENT_LOG_MISSED_AT_GATE:		return "missed_at_gate";
		case EVENT_LOG_BOARDED:				return "boarded";
		case EVENT_LOG_FLIGHT_FINISHED:		return "flight_finished";
		case EVENT_LOG_LANDING:				return "landing";
		case EVENT_LOG_TAXI_IN:				return "taxi_in";
		case EVENT_LOG_ON_BLOCK:			return "on_block";
		case EVENT_LOG_TAXI_OUT:			return "taxi_out";
		case EVENT_LOG_TAKEOFF:				return "takeoff";
		case EVENT_LOG_ARRIVAL_FLIGHT_CREATED:		return "arrival_flight_created";
		case EVENT_LOG_ARRIVAL_PASSENGER_CREATED:	return "arrival_passenger_created";
		case EVENT_LOG_ARRIVAL_PASSENGER_RELEASED:	return "arrival_passenger_released";
		case EVENT_LOG_ARRIVAL_PASSPORT_ENTRY:	return "arrival_passport_entry";
		case EVENT_LOG_ARRIVAL_PASSPORT_SERVICE_START:	return "arrival_passport_service_start";
		case EVENT_LOG_ARRIVAL_PASSPORT_EXIT:	return "arrival_passport_exit";
		case EVENT_LOG_ARRIVAL_BAGS_READY:		return "arrival_bags_ready";
		case EVENT_LOG_ARRIVAL_PASSENGER_EXITED:	return "arrival_passenger_exited";
		case EVENT_LOG_ARRIVAL_PASSENGER_UNFINISHED:	return "arrival_passenger_unfinished";
		case EVENT_LOG_ARRIVAL_FLIGHT_FINISHED:	return "arrival_flight_finished";
		default:							return NULL;
	}
}

/**
 * @brief Writes the queue field for a stage and lane.
 */
static const char* event_log_queue_name(uint8_t stage, uint8_t lane, char* buffer,
		size_t buffer_size) {
	const char* name = NULL;

	switch (stage) {
		case GUI_STAGE_CHECK_IN:		name = "check_in"; break;
		case GUI_STAGE_PASSPORT:		name = "passport"; break;
		case GUI_STAGE_SECURITY:		name = "security"; break;
		case GUI_STAGE_GATE_WAITING:	name = "gate_waiting"; break;
		case GUI_STAGE_BOARDING:		name = "boarding"; break;
		case EVENT_LOG_STAGE_ARRIVAL_PASSPORT: name = "arrival_passport"; break;
		default:						return "";
	}

	(void)snprintf(buffer, buffer_size, "%s_%u", name, (unsigned)lane);
	return buffer;
}

static uint8_t event_log_arrival_rank(event_log_type_e type) {
	switch (type) {
		case EVENT_LOG_FLIGHT_CREATED:
		case EVENT_LOG_FLIGHT_ASSIGNED:
		case EVENT_LOG_PASSENGER_CREATED:
		case EVENT_LOG_STAGE_ENTRY:
		case EVENT_LOG_STAGE_EXIT:
		case EVENT_LOG_MISSED_AT_CHECK_IN:
		case EVENT_LOG_MISSED_AT_GATE:
		case EVENT_LOG_BOARDED:
		case EVENT_LOG_FLIGHT_FINISHED:
		case EVENT_LOG_LANDING:
		case EVENT_LOG_TAXI_IN:
		case EVENT_LOG_ON_BLOCK:
		case EVENT_LOG_TAXI_OUT:
		case EVENT_LOG_TAKEOFF:
			return UINT8_MAX;
		case EVENT_LOG_ARRIVAL_FLIGHT_CREATED: return 0u;
		case EVENT_LOG_ARRIVAL_PASSENGER_CREATED: return 1u;
		case EVENT_LOG_ARRIVAL_BAGS_READY: return 2u;
		case EVENT_LOG_ARRIVAL_PASSPORT_EXIT: return 3u;
		case EVENT_LOG_ARRIVAL_PASSENGER_RELEASED: return 4u;
		case EVENT_LOG_ARRIVAL_PASSPORT_ENTRY: return 5u;
		case EVENT_LOG_ARRIVAL_PASSPORT_SERVICE_START: return 6u;
		case EVENT_LOG_ARRIVAL_PASSENGER_EXITED: return 7u;
		case EVENT_LOG_ARRIVAL_PASSENGER_UNFINISHED: return 8u;
		case EVENT_LOG_ARRIVAL_FLIGHT_FINISHED: return 9u;
		default: return UINT8_MAX;
	}
}

static int event_log_arrival_compare(const void* left, const void* right) {
	const event_log_record_t* a = left;
	const event_log_record_t* b = right;
	if (a->tick != b->tick) return (a->tick < b->tick) ? -1 : 1;
	const uint8_t a_rank = event_log_arrival_rank(a->type);
	const uint8_t b_rank = event_log_arrival_rank(b->type);
	if (a_rank != b_rank) return (a_rank < b_rank) ? -1 : 1;
	if (a->flight_id != b->flight_id) return (a->flight_id < b->flight_id) ? -1 : 1;
	if (a->passenger_id != b->passenger_id)
		return (a->passenger_id < b->passenger_id) ? -1 : 1;
	if (a->lane != b->lane) return (a->lane < b->lane) ? -1 : 1;
	return 0;
}

static int event_log_write_record(FILE* stream, const event_log_record_t* record) {
	const char* type_name = event_log_type_name(record->type);
	char queue_buffer[32];
	const bool arrival_event = (record->type >= EVENT_LOG_ARRIVAL_FLIGHT_CREATED);
	const bool arrival_lane_event = (record->type == EVENT_LOG_ARRIVAL_PASSPORT_ENTRY)
		|| (record->type == EVENT_LOG_ARRIVAL_PASSPORT_SERVICE_START)
		|| (record->type == EVENT_LOG_ARRIVAL_PASSPORT_EXIT);
	const char* queue_name = (arrival_event && !arrival_lane_event) ? ""
		: event_log_queue_name(record->stage, record->lane, queue_buffer, sizeof(queue_buffer));
	int result = fprintf(stream, "%u,%s,", (unsigned)record->tick, type_name);
	if (result >= 0) {
		result = (record->has_passenger == true)
			? fprintf(stream, "%u,", (unsigned)record->passenger_id)
			: fputc(',', stream);
	}
	if (result >= 0) result = fprintf(stream, "%u,%s\n", (unsigned)record->flight_id, queue_name);
	return result;
}


/* Public functions ------------------------------------------------------------------------------*/
event_log_status_e event_log_init(const char* path) {
	if ((path == NULL) || (path[0] == '\0')) {
		return EVENT_LOG_STATUS_INVALID;
	}
	if (pthread_mutex_lock(&event_log_mutex) != 0) {
		return EVENT_LOG_STATUS_LOCK_ERROR;
	}

	if (event_log_stream != NULL) {
		(void)fclose(event_log_stream);
		event_log_stream = NULL;
	}
	arrival_record_count = 0u;

	event_log_stream = fopen(path, "w");
	if (event_log_stream == NULL) {
		pthread_mutex_unlock(&event_log_mutex);
		return EVENT_LOG_STATUS_IO_ERROR;
	}
	if (fputs("timestamp,event_type,passenger_id,flight_id,queue\n",
			event_log_stream) == EOF) {
		(void)fclose(event_log_stream);
		event_log_stream = NULL;
		pthread_mutex_unlock(&event_log_mutex);
		return EVENT_LOG_STATUS_IO_ERROR;
	}

	pthread_mutex_unlock(&event_log_mutex);
	return EVENT_LOG_STATUS_OK;
}

event_log_status_e event_log_write(const event_log_record_t* record) {
	if (record == NULL) {
		return EVENT_LOG_STATUS_INVALID;
	}

	const char* type_name = event_log_type_name(record->type);
	if (type_name == NULL) {
		return EVENT_LOG_STATUS_INVALID;
	}

	if (pthread_mutex_lock(&event_log_mutex) != 0) {
		return EVENT_LOG_STATUS_LOCK_ERROR;
	}
	if (event_log_stream == NULL) {
		pthread_mutex_unlock(&event_log_mutex);
		return EVENT_LOG_STATUS_NOT_INITIALISED;
	}

	if (record->type >= EVENT_LOG_ARRIVAL_FLIGHT_CREATED) {
		if (arrival_record_count >= EVENT_LOG_ARRIVAL_RECORD_CAPACITY) {
			pthread_mutex_unlock(&event_log_mutex);
			return EVENT_LOG_STATUS_IO_ERROR;
		}
		arrival_records[arrival_record_count++] = *record;
		pthread_mutex_unlock(&event_log_mutex);
		return EVENT_LOG_STATUS_OK;
	}
	const int result = event_log_write_record(event_log_stream, record);

	pthread_mutex_unlock(&event_log_mutex);
	return (result < 0) ? EVENT_LOG_STATUS_IO_ERROR : EVENT_LOG_STATUS_OK;
}

event_log_status_e event_log_deinit(void) {
	if (pthread_mutex_lock(&event_log_mutex) != 0) {
		return EVENT_LOG_STATUS_LOCK_ERROR;
	}
	if (event_log_stream == NULL) {
		pthread_mutex_unlock(&event_log_mutex);
		return EVENT_LOG_STATUS_NOT_INITIALISED;
	}
	qsort(arrival_records, arrival_record_count, sizeof(arrival_records[0]),
		event_log_arrival_compare);
	int write_status = 0;
	for (size_t i = 0u; i < arrival_record_count; i++) {
		if (event_log_write_record(event_log_stream, &arrival_records[i]) < 0) write_status = -1;
	}

	int flush_status = fflush(event_log_stream);
	int close_status = fclose(event_log_stream);
	event_log_stream = NULL;
	pthread_mutex_unlock(&event_log_mutex);

	arrival_record_count = 0u;
	return ((flush_status == 0) && (close_status == 0) && (write_status == 0))
		? EVENT_LOG_STATUS_OK : EVENT_LOG_STATUS_IO_ERROR;
}
