#include <pthread.h>
#include <stdio.h>
#include <string.h>

#include "event_log.h"


/* Private variables -----------------------------------------------------------------------------*/
static pthread_mutex_t event_log_mutex = PTHREAD_MUTEX_INITIALIZER;
static FILE* event_log_stream;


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
		default:						return "";
	}

	(void)snprintf(buffer, buffer_size, "%s_%u", name, (unsigned)lane);
	return buffer;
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

	char queue_buffer[32];
	const char* queue_name = event_log_queue_name(record->stage, record->lane,
		queue_buffer, sizeof(queue_buffer));

	if (pthread_mutex_lock(&event_log_mutex) != 0) {
		return EVENT_LOG_STATUS_LOCK_ERROR;
	}
	if (event_log_stream == NULL) {
		pthread_mutex_unlock(&event_log_mutex);
		return EVENT_LOG_STATUS_NOT_INITIALISED;
	}

	int result = fprintf(event_log_stream, "%u,%s,", (unsigned)record->tick, type_name);
	if (result >= 0) {
		if (record->has_passenger == true) {
			result = fprintf(event_log_stream, "%u,", (unsigned)record->passenger_id);
		} else {
			result = fputc(',', event_log_stream);
		}
	}
	if (result >= 0) {
		result = fprintf(event_log_stream, "%u,%s\n", (unsigned)record->flight_id,
			queue_name);
	}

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

	int flush_status = fflush(event_log_stream);
	int close_status = fclose(event_log_stream);
	event_log_stream = NULL;
	pthread_mutex_unlock(&event_log_mutex);

	return ((flush_status == 0) && (close_status == 0))
		? EVENT_LOG_STATUS_OK : EVENT_LOG_STATUS_IO_ERROR;
}
