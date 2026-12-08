#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif /* _POSIX_C_SOURCE */


/* Includes --------------------------------------------------------------------------------------*/
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include "clock.h"
#include "event_log.h"
#include "flight_generator.h"
#include "gui_protocol.h"
#include "log.h"
#include "telemetry.h"


/* Macros ----------------------------------------------------------------------------------------*/
#define TELEMETRY_EVENT_CAPACITY	(512u)
#define TELEMETRY_UPDATE_ELEMENTS	(256u)
/* The packet buffer holds the largest packet, which is a snapshot. */
#define TELEMETRY_PACKET_CAPACITY \
	(GUI_HEADER_SIZE + (GUI_MAX_SNAPSHOT_ELEMENTS * GUI_ELEMENT_SIZE))
/* One remembered aircraft phase per arriving flight of a run (SIMULATION_MAX_FLIGHTS). */
#define TELEMETRY_AIRCRAFT_ARRIVALS_MAX	(8u)


/* Private types ---------------------------------------------------------------------------------*/
typedef struct {
	bool active;
	uint8_t id;
	uint8_t group;
	tick_t departure;
	uint8_t aircraft_phase;
	uint8_t aircraft_duration_code;
} telemetry_flight_t;

typedef struct {
	bool used;
	uint8_t id;
	uint8_t aircraft_phase;
	uint8_t aircraft_duration_code;
	uint8_t gate;
} telemetry_aircraft_t;

typedef struct {
	bool used;
	uint8_t flight_id;
	uint16_t id;
	uint8_t location;
} telemetry_arrival_passenger_t;

typedef struct {
	bool used;
	bool located;
	uint8_t flight_id;
	uint16_t id;
	uint8_t location;
	uint64_t order;
} telemetry_passenger_t;


/* Private variables -----------------------------------------------------------------------------*/
static pthread_mutex_t telemetry_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t telemetry_condition = PTHREAD_COND_INITIALIZER;
static telemetry_flight_t flights[GUI_FLIGHT_CAPACITY];
static telemetry_aircraft_t aircraft_arrivals[TELEMETRY_AIRCRAFT_ARRIVALS_MAX];
static telemetry_arrival_passenger_t arrival_passengers[GUI_PASSENGER_CAPACITY];
static bool flight_id_seen[UINT8_MAX + 1u];
static telemetry_passenger_t passengers[GUI_PASSENGER_CAPACITY];
static gui_element_t pending_events[TELEMETRY_EVENT_CAPACITY];
static gui_element_t sender_events[TELEMETRY_UPDATE_ELEMENTS];
static gui_element_t snapshot_elements[GUI_MAX_SNAPSHOT_ELEMENTS];
static telemetry_passenger_t snapshot_passengers[GUI_PASSENGER_CAPACITY];
static uint8_t packet[TELEMETRY_PACKET_CAPACITY];
static struct sockaddr_un destination;
static socklen_t destination_length;
static pthread_t sender_thread;
static uint16_t pending_head;
static uint16_t pending_count;
static uint16_t sequence;
static uint64_t passenger_order;
static uint16_t snapshot_passenger_count;
static uint16_t snapshot_period_ms;
static uint16_t heartbeat_period_ms;
static int socket_fd = -1;
static bool telemetry_initialised;
static bool telemetry_started;
static bool stop_requested;
static bool event_overflow;
static bool event_log_open;


/* Private functions -----------------------------------------------------------------------------*/
/**
 * @brief Reads monotonic milliseconds for sender scheduling.
 */
static uint64_t telemetry_now_ms(void) {
	struct timespec now = {0};
	(void)clock_gettime(CLOCK_MONOTONIC, &now);
	return ((uint64_t)now.tv_sec * 1000u) + ((uint64_t)now.tv_nsec / 1000000u);
}

/**
 * @brief Converts a monotonic delay into a realtime condition-variable deadline.
 */
static void telemetry_realtime_deadline(uint64_t delay_ms, struct timespec* deadline) {
	(void)clock_gettime(CLOCK_REALTIME, deadline);

	uint64_t nanoseconds = (uint64_t)deadline->tv_nsec
		+ ((delay_ms % 1000u) * 1000000u);
	deadline->tv_sec += (time_t)(delay_ms / 1000u + (nanoseconds / 1000000000u));
	deadline->tv_nsec = (long)(nanoseconds % 1000000000u);
}

/**
 * @brief Adds one protocol element to the overwriting update ring.
 */
static void telemetry_enqueue_locked(const gui_element_t* element) {
	if (pending_count == TELEMETRY_EVENT_CAPACITY) {
		pending_head = (uint16_t)((pending_head + 1u) % TELEMETRY_EVENT_CAPACITY);
		pending_count--;
		event_overflow = true;
	}

	uint16_t tail = (uint16_t)((pending_head + pending_count) % TELEMETRY_EVENT_CAPACITY);
	pending_events[tail] = *element;
	pending_count++;
	pthread_cond_signal(&telemetry_condition);
}

/**
 * @brief Builds a log record using the current simulation tick.
 */
static void telemetry_log_record(event_log_record_t* record, event_log_type_e type,
		uint8_t flight_id, const passenger_t* passenger, uint8_t stage, uint8_t lane) {
	*record = (event_log_record_t){
		.tick = clock_get_tick_count(),
		.type = type,
		.passenger_id = (passenger != NULL) ? passenger->id : 0u,
		.flight_id = flight_id,
		.stage = stage,
		.lane = lane,
		.has_passenger = (passenger != NULL),
	};
}

/**
 * @brief Writes a CSV event and records an explicit error if the sink fails.
 */
static telemetry_status_e telemetry_log(event_log_record_t record) {
	if (event_log_open == false) {
		return TELEMETRY_STATUS_OK;
	}
	if (event_log_write(&record) != EVENT_LOG_STATUS_OK) {
		LOG_ERROR("telemetry event log write failed");
		return TELEMETRY_STATUS_EVENT_LOG_ERROR;
	}
	return TELEMETRY_STATUS_OK;
}

/**
 * @brief Finds a live flight by its identifier while holding @c telemetry_mutex.
 */
static int32_t telemetry_find_flight_locked(uint8_t flight_id) {
	for (uint8_t i = 0u; i < GUI_FLIGHT_CAPACITY; i++) {
		if ((flights[i].active == true) && (flights[i].id == flight_id)) {
			return (int32_t)i;
		}
	}
	return -1;
}

/**
 * @brief Finds a remembered arrival aircraft by flight identifier while holding the lock.
 */
static int32_t telemetry_find_aircraft_locked(uint8_t flight_id) {
	for (uint8_t i = 0u; i < TELEMETRY_AIRCRAFT_ARRIVALS_MAX; i++) {
		if ((aircraft_arrivals[i].used == true) && (aircraft_arrivals[i].id == flight_id)) {
			return (int32_t)i;
		}
	}
	return -1;
}

/**
 * @brief Finds a passenger record by its run-unique identifier while holding the lock.
 */
static int32_t telemetry_find_passenger_locked(uint16_t passenger_id) {
	for (uint16_t i = 0u; i < GUI_PASSENGER_CAPACITY; i++) {
		if ((passengers[i].used == true) && (passengers[i].id == passenger_id)) {
			return (int32_t)i;
		}
	}
	return -1;
}

/**
 * @brief Finds an arriving passenger by its identifier while holding the lock.
 */
static int32_t telemetry_find_arrival_passenger_locked(uint16_t passenger_id) {
	for (uint16_t i = 0u; i < GUI_PASSENGER_CAPACITY; i++) {
		if ((arrival_passengers[i].used == true)
				&& (arrival_passengers[i].id == passenger_id)) {
			return (int32_t)i;
		}
	}
	return -1;
}

/**
 * @brief Finds a free arriving-passenger slot while holding the lock.
 */
static int32_t telemetry_free_arrival_passenger_locked(void) {
	for (uint16_t i = 0u; i < GUI_PASSENGER_CAPACITY; i++) {
		if (arrival_passengers[i].used == false) {
			return (int32_t)i;
		}
	}
	return -1;
}

/**
 * @brief Reports whether @p flight_id was reported to telemetry and has closed since.
 *
 * @param flight_id: identifier of the flight to look for
 *
 * @return @c true if the flight was reported and is no longer live, so its passengers were
 * released and are no longer tracked
 */
static bool telemetry_flight_closed_locked(uint8_t flight_id) {
	return (flight_id_seen[flight_id] == true)
		&& (telemetry_find_flight_locked(flight_id) < 0);
}

/**
 * @brief Finds an unused passenger record while holding the lock.
 */
static int32_t telemetry_free_passenger_locked(void) {
	for (uint16_t i = 0u; i < GUI_PASSENGER_CAPACITY; i++) {
		if (passengers[i].used == false) {
			return (int32_t)i;
		}
	}
	return -1;
}

/**
 * @brief Checks whether the lane coordinates are part of the shared GUI protocol.
 */
static bool telemetry_valid_location(uint8_t stage, uint8_t lane) {
	switch (stage) {
		case GUI_STAGE_CHECK_IN:		return lane < GUI_STAGE_CHECK_IN_LANES;
		case GUI_STAGE_PASSPORT:		return lane < GUI_STAGE_PASSPORT_LANES;
		case GUI_STAGE_SECURITY:		return lane < GUI_STAGE_SECURITY_LANES;
		case GUI_STAGE_GATE_WAITING:	return lane < GUI_STAGE_GATE_LANES;
		case GUI_STAGE_BOARDING:		return lane < GUI_STAGE_BOARDING_LANES;
		case GUI_STAGE_DEPLANE:			return lane < GUI_GATES;
		default:						return false;
	}
}

/**
 * @brief Compares snapshot passengers by location then lane-entry order.
 */
static bool telemetry_snapshot_after(const telemetry_passenger_t* left,
		const telemetry_passenger_t* right) {
	return (left->location > right->location)
		|| ((left->location == right->location) && (left->order > right->order));
}

/**
 * @brief Encodes the current complete state into the telemetry packet buffer.
 */
static size_t telemetry_build_snapshot(void) {
	uint16_t element_count = 0u;

	(void)pthread_mutex_lock(&telemetry_mutex);
	snapshot_elements[element_count++] = (gui_element_t){
		.type = GUI_ELEMENT_CAPABILITY,
		.capability_mask = GUI_CAPABILITY_AIRCRAFT | GUI_CAPABILITY_ARRIVALS,
	};
	for (uint8_t i = 0u; i < GUI_FLIGHT_CAPACITY; i++) {
		if (flights[i].active == false) {
			continue;
		}
		snapshot_elements[element_count++] = (gui_element_t){
			.type = GUI_ELEMENT_FLIGHT_CREATED,
			.flight_id = flights[i].id,
			.departure_tick = (uint16_t)flights[i].departure,
		};
		snapshot_elements[element_count++] = (gui_element_t){
			.type = GUI_ELEMENT_FLIGHT_ASSIGNED,
			.flight_id = flights[i].id,
			.check_in_group = flights[i].group,
			.gate = flights[i].group,
		};
		snapshot_elements[element_count++] = (gui_element_t){
			.type = GUI_ELEMENT_AIRCRAFT_MOVED,
			.flight_id = flights[i].id,
			.aircraft_phase = flights[i].aircraft_phase,
			.aircraft_gate = flights[i].group,
			.aircraft_duration_code = flights[i].aircraft_duration_code,
		};
	}
	for (uint8_t i = 0u; i < TELEMETRY_AIRCRAFT_ARRIVALS_MAX; i++) {
		if (aircraft_arrivals[i].used == false) {
			continue;
		}
		snapshot_elements[element_count++] = (gui_element_t){
			.type = GUI_ELEMENT_AIRCRAFT_MOVED,
			.flight_id = aircraft_arrivals[i].id,
			.aircraft_phase = aircraft_arrivals[i].aircraft_phase,
			.aircraft_gate = aircraft_arrivals[i].gate,
			.aircraft_duration_code = aircraft_arrivals[i].aircraft_duration_code,
		};
	}

	snapshot_passenger_count = 0u;
	for (uint16_t i = 0u; i < GUI_PASSENGER_CAPACITY; i++) {
		if ((passengers[i].used == true) && (passengers[i].located == true)) {
			snapshot_passengers[snapshot_passenger_count++] = passengers[i];
		}
	}
	pending_head = 0u;
	pending_count = 0u;
	event_overflow = false;
	(void)pthread_mutex_unlock(&telemetry_mutex);

	for (uint16_t i = 1u; i < snapshot_passenger_count; i++) {
		telemetry_passenger_t value = snapshot_passengers[i];
		uint16_t j = i;
		while ((j > 0u)
				&& telemetry_snapshot_after(&snapshot_passengers[j - 1u], &value)) {
			snapshot_passengers[j] = snapshot_passengers[j - 1u];
			j--;
		}
		snapshot_passengers[j] = value;
	}

	for (uint16_t i = 0u; i < snapshot_passenger_count; i++) {
		snapshot_elements[element_count++] = (gui_element_t){
			.type = GUI_ELEMENT_PASSENGER_MOVED,
			.location = snapshot_passengers[i].location,
			.passenger_id = snapshot_passengers[i].id,
		};
	}

	/* Arriving passengers fill whatever passenger budget the departures left; the bound
	 * keeps the snapshot inside GUI_PASSENGER_CAPACITY across both tables. */
	uint16_t arrival_added = 0u;
	for (uint16_t i = 0u; i < GUI_PASSENGER_CAPACITY; i++) {
		if ((arrival_passengers[i].used == true)
				&& (arrival_passengers[i].location != GUI_LOCATION_UNROUTED)
				&& ((uint32_t)snapshot_passenger_count + arrival_added
					< (uint32_t)GUI_PASSENGER_CAPACITY)) {
			snapshot_elements[element_count++] = (gui_element_t){
				.type = GUI_ELEMENT_PASSENGER_MOVED,
				.location = arrival_passengers[i].location,
				.passenger_id = arrival_passengers[i].id,
			};
			arrival_added++;
		}
	}

	gui_header_t header = {
		.kind = GUI_PACKET_SNAPSHOT,
		.count = element_count,
		.seq = sequence++,
		.tick = (uint16_t)clock_get_tick_count(),
	};
	gui_header_encode(packet, &header);
	for (uint16_t i = 0u; i < element_count; i++) {
		gui_element_encode(&packet[GUI_HEADER_SIZE + ((size_t)i * GUI_ELEMENT_SIZE)],
			&snapshot_elements[i]);
	}
	return GUI_HEADER_SIZE + ((size_t)element_count * GUI_ELEMENT_SIZE);
}

/**
 * @brief Sends one datagram; an absent or busy front end is expected and non-fatal.
 */
static bool telemetry_send(size_t length) {
	ssize_t sent = sendto(socket_fd, packet, length, 0,
		(const struct sockaddr*)&destination, destination_length);
	if (sent == (ssize_t)length) {
		return true;
	}
	if ((sent < 0) && (errno != ENOENT) && (errno != ECONNREFUSED)
			&& (errno != EAGAIN) && (errno != EWOULDBLOCK)) {
		LOG_ERROR("telemetry datagram send failed: %s", strerror(errno));
	}
	return false;
}

/**
 * @brief Sends a batch of queued state updates.
 */
static bool telemetry_send_updates(uint16_t count) {
	gui_header_t header = {
		.kind = GUI_PACKET_UPDATE,
		.count = count,
		.seq = sequence++,
		.tick = (uint16_t)clock_get_tick_count(),
	};
	gui_header_encode(packet, &header);
	for (uint16_t i = 0u; i < count; i++) {
		gui_element_encode(&packet[GUI_HEADER_SIZE + ((size_t)i * GUI_ELEMENT_SIZE)],
			&sender_events[i]);
	}
	return telemetry_send(GUI_HEADER_SIZE + ((size_t)count * GUI_ELEMENT_SIZE));
}

/**
 * @brief Sends an empty heartbeat packet.
 */
static bool telemetry_send_heartbeat(void) {
	gui_header_t header = {
		.kind = GUI_PACKET_HEARTBEAT,
		.tick = (uint16_t)clock_get_tick_count(),
	};
	gui_header_encode(packet, &header);
	return telemetry_send(GUI_HEADER_SIZE);
}

/**
 * @brief Sender thread drains events, repairs overflow with snapshots and sends heartbeats.
 */
static void* telemetry_sender(void* params) {
	(void)params;
	uint64_t now = telemetry_now_ms();
	uint64_t next_snapshot = now;
	uint64_t next_heartbeat = now + heartbeat_period_ms;
	uint64_t last_packet = 0u;
	bool final_drain = false;

	for (;;) {
		bool send_snapshot = false;
		bool send_heartbeat = false;
		uint16_t event_count = 0u;

		(void)pthread_mutex_lock(&telemetry_mutex);
		now = telemetry_now_ms();
		while ((pending_count == 0u) && (event_overflow == false)
				&& (stop_requested == false)
				&& (now < next_snapshot) && (now < next_heartbeat)) {
			uint64_t wake_at = (next_snapshot < next_heartbeat)
				? next_snapshot : next_heartbeat;
			struct timespec deadline = {0};
			telemetry_realtime_deadline(wake_at - now, &deadline);
			(void)pthread_cond_timedwait(&telemetry_condition, &telemetry_mutex, &deadline);
			now = telemetry_now_ms();
		}

		if (event_overflow == true) {
			event_overflow = false;
			pending_head = 0u;
			pending_count = 0u;
			send_snapshot = true;
		} else if (now >= next_snapshot) {
			send_snapshot = true;
		} else if (pending_count > 0u) {
			event_count = (pending_count > TELEMETRY_UPDATE_ELEMENTS)
				? TELEMETRY_UPDATE_ELEMENTS : pending_count;
			for (uint16_t i = 0u; i < event_count; i++) {
				sender_events[i] = pending_events[pending_head];
				pending_head = (uint16_t)((pending_head + 1u) % TELEMETRY_EVENT_CAPACITY);
			}
			pending_count = (uint16_t)(pending_count - event_count);
		} else if (now >= next_heartbeat) {
			send_heartbeat = true;
		}

		final_drain = (stop_requested == true) && (pending_count == 0u)
			&& (event_overflow == false);
		(void)pthread_mutex_unlock(&telemetry_mutex);

		bool packet_sent = false;
		if (send_snapshot == true) {
			packet_sent = telemetry_send(telemetry_build_snapshot());
			next_snapshot = telemetry_now_ms() + snapshot_period_ms;
		} else if (event_count > 0u) {
			packet_sent = telemetry_send_updates(event_count);
		} else if ((send_heartbeat == true) && (last_packet + heartbeat_period_ms
				<= telemetry_now_ms())) {
			packet_sent = telemetry_send_heartbeat();
		}

		now = telemetry_now_ms();
		if (packet_sent == true) {
			last_packet = now;
		}
		if (send_heartbeat == true) {
			next_heartbeat = now + heartbeat_period_ms;
		}
		if (final_drain == true) {
			break;
		}
	}
	return NULL;
}


/* Public functions ------------------------------------------------------------------------------*/
void telemetry_config_default(telemetry_config_t* config) {
	if (config == NULL) {
		return;
	}
	config->socket_path = GUI_SOCKET_PATH;
	config->event_log_path = "airport-events.csv";
	config->snapshot_period_ms = 1000u;
	config->heartbeat_period_ms = 100u;
}

telemetry_status_e telemetry_init(const telemetry_config_t* config) {
	telemetry_config_t defaults;
	struct sockaddr_un addr = {0};

	if (config == NULL) {
		telemetry_config_default(&defaults);
		config = &defaults;
	}
	if ((config->socket_path == NULL) || (config->socket_path[0] == '\0')
			|| (config->event_log_path == NULL) || (config->event_log_path[0] == '\0')
			|| (config->snapshot_period_ms == 0u) || (config->heartbeat_period_ms == 0u)
			|| (strlen(config->socket_path) >= sizeof(addr.sun_path))) {
		return TELEMETRY_STATUS_INVALID;
	}
	if (pthread_mutex_lock(&telemetry_mutex) != 0) {
		return TELEMETRY_STATUS_STATE_ERROR;
	}
	if (telemetry_initialised == true) {
		pthread_mutex_unlock(&telemetry_mutex);
		return TELEMETRY_STATUS_ALREADY_INITIALISED;
	}

	socket_fd = socket(AF_UNIX, SOCK_DGRAM, 0);
	if (socket_fd < 0) {
		pthread_mutex_unlock(&telemetry_mutex);
		return TELEMETRY_STATUS_STATE_ERROR;
	}
	int flags = fcntl(socket_fd, F_GETFL, 0);
	if ((flags < 0) || (fcntl(socket_fd, F_SETFL, flags | O_NONBLOCK) != 0)) {
		(void)close(socket_fd);
		socket_fd = -1;
		pthread_mutex_unlock(&telemetry_mutex);
		return TELEMETRY_STATUS_STATE_ERROR;
	}

	addr.sun_family = AF_UNIX;
	(void)memcpy(addr.sun_path, config->socket_path, strlen(config->socket_path) + 1u);
	destination = addr;
	destination_length = (socklen_t)(offsetof(struct sockaddr_un, sun_path)
		+ strlen(config->socket_path) + 1u);

	if (event_log_init(config->event_log_path) != EVENT_LOG_STATUS_OK) {
		(void)close(socket_fd);
		socket_fd = -1;
		pthread_mutex_unlock(&telemetry_mutex);
		return TELEMETRY_STATUS_EVENT_LOG_ERROR;
	}
	event_log_open = true;
	memset(flights, 0, sizeof(flights));
	memset(flight_id_seen, 0, sizeof(flight_id_seen));
	memset(passengers, 0, sizeof(passengers));
	memset(pending_events, 0, sizeof(pending_events));
	pending_head = 0u;
	pending_count = 0u;
	sequence = 0u;
	passenger_order = 0u;
	snapshot_period_ms = config->snapshot_period_ms;
	heartbeat_period_ms = config->heartbeat_period_ms;
	stop_requested = false;
	event_overflow = false;
	telemetry_started = false;
	telemetry_initialised = true;
	pthread_mutex_unlock(&telemetry_mutex);
	return TELEMETRY_STATUS_OK;
}

telemetry_status_e telemetry_start(void) {
	if (pthread_mutex_lock(&telemetry_mutex) != 0) {
		return TELEMETRY_STATUS_STATE_ERROR;
	}
	if ((telemetry_initialised == false) || (telemetry_started == true)) {
		pthread_mutex_unlock(&telemetry_mutex);
		return TELEMETRY_STATUS_INVALID;
	}

	stop_requested = false;
	if (pthread_create(&sender_thread, NULL, telemetry_sender, NULL) != 0) {
		pthread_mutex_unlock(&telemetry_mutex);
		return TELEMETRY_STATUS_THREAD_ERROR;
	}
	telemetry_started = true;
	pthread_mutex_unlock(&telemetry_mutex);
	return TELEMETRY_STATUS_OK;
}

telemetry_status_e telemetry_stop(void) {
	if (pthread_mutex_lock(&telemetry_mutex) != 0) {
		return TELEMETRY_STATUS_STATE_ERROR;
	}
	if ((telemetry_initialised == false) || (telemetry_started == false)) {
		pthread_mutex_unlock(&telemetry_mutex);
		return TELEMETRY_STATUS_NOT_INITIALISED;
	}
	stop_requested = true;
	pthread_cond_broadcast(&telemetry_condition);
	pthread_mutex_unlock(&telemetry_mutex);

	if (pthread_join(sender_thread, NULL) != 0) {
		return TELEMETRY_STATUS_THREAD_ERROR;
	}
	if (pthread_mutex_lock(&telemetry_mutex) != 0) {
		return TELEMETRY_STATUS_STATE_ERROR;
	}
	telemetry_started = false;
	pthread_mutex_unlock(&telemetry_mutex);
	return TELEMETRY_STATUS_OK;
}

telemetry_status_e telemetry_deinit(void) {
	if (pthread_mutex_lock(&telemetry_mutex) != 0) {
		return TELEMETRY_STATUS_STATE_ERROR;
	}
	if ((telemetry_initialised == false) || (telemetry_started == true)) {
		pthread_mutex_unlock(&telemetry_mutex);
		return TELEMETRY_STATUS_INVALID;
	}
	telemetry_initialised = false;
	bool close_event_log = event_log_open;
	event_log_open = false;
	if (socket_fd >= 0) {
		(void)close(socket_fd);
		socket_fd = -1;
	}
	pthread_mutex_unlock(&telemetry_mutex);

	if (close_event_log == true) {
		return (event_log_deinit() == EVENT_LOG_STATUS_OK)
			? TELEMETRY_STATUS_OK : TELEMETRY_STATUS_EVENT_LOG_ERROR;
	}
	return TELEMETRY_STATUS_OK;
}

telemetry_status_e telemetry_flight_created(const flight_t* flight) {
	if ((flight == NULL) || (flight->lane_group_idx >= GUI_FLIGHT_CAPACITY)) {
		return TELEMETRY_STATUS_INVALID;
	}
	if (pthread_mutex_lock(&telemetry_mutex) != 0) {
		return TELEMETRY_STATUS_STATE_ERROR;
	}
	if (telemetry_initialised == false) {
		pthread_mutex_unlock(&telemetry_mutex);
		return TELEMETRY_STATUS_OK;
	}
	if ((flights[flight->lane_group_idx].active == true)
			|| (flight_id_seen[flight->id] == true)) {
		pthread_mutex_unlock(&telemetry_mutex);
		return TELEMETRY_STATUS_STATE_ERROR;
	}

	event_log_record_t record;
	telemetry_log_record(&record, EVENT_LOG_FLIGHT_CREATED, flight->id, NULL,
		GUI_STAGE_NONE, 0u);
	telemetry_status_e status = telemetry_log(record);
	if (status == TELEMETRY_STATUS_OK) {
		record.type = EVENT_LOG_FLIGHT_ASSIGNED;
		status = telemetry_log(record);
	}
	if (status != TELEMETRY_STATUS_OK) {
		pthread_mutex_unlock(&telemetry_mutex);
		return status;
	}

	flights[flight->lane_group_idx] = (telemetry_flight_t){
		.active = true,
		.id = flight->id,
		.group = flight->lane_group_idx,
		.departure = flight->departure_time,
		.aircraft_phase = GUI_AIRCRAFT_AT_STAND,
	};
	flight_id_seen[flight->id] = true;
	gui_element_t created = {
		.type = GUI_ELEMENT_FLIGHT_CREATED,
		.flight_id = flight->id,
		.departure_tick = (uint16_t)flight->departure_time,
	};
	gui_element_t assigned = {
		.type = GUI_ELEMENT_FLIGHT_ASSIGNED,
		.flight_id = flight->id,
		.check_in_group = flight->lane_group_idx,
		.gate = flight->lane_group_idx,
	};
	telemetry_enqueue_locked(&created);
	telemetry_enqueue_locked(&assigned);
	gui_element_t aircraft = {
		.type = GUI_ELEMENT_AIRCRAFT_MOVED,
		.flight_id = flight->id,
		.aircraft_phase = GUI_AIRCRAFT_AT_STAND,
		.aircraft_gate = flight->lane_group_idx,
	};
	telemetry_enqueue_locked(&aircraft);
	pthread_mutex_unlock(&telemetry_mutex);
	return TELEMETRY_STATUS_OK;
}

telemetry_status_e telemetry_flight_finished(const flight_t* flight) {
	if (flight == NULL) {
		return TELEMETRY_STATUS_INVALID;
	}
	if (pthread_mutex_lock(&telemetry_mutex) != 0) {
		return TELEMETRY_STATUS_STATE_ERROR;
	}
	if (telemetry_initialised == false) {
		pthread_mutex_unlock(&telemetry_mutex);
		return TELEMETRY_STATUS_OK;
	}
	int32_t flight_index = telemetry_find_flight_locked(flight->id);
	if ((flight_index < 0) || (flights[flight_index].group != flight->lane_group_idx)) {
		pthread_mutex_unlock(&telemetry_mutex);
		return TELEMETRY_STATUS_STATE_ERROR;
	}

	event_log_record_t record;
	telemetry_log_record(&record, EVENT_LOG_FLIGHT_FINISHED, flight->id, NULL,
		GUI_STAGE_NONE, 0u);
	telemetry_status_e status = telemetry_log(record);
	if (status != TELEMETRY_STATUS_OK) {
		pthread_mutex_unlock(&telemetry_mutex);
		return status;
	}
	flights[flight_index].active = false;
	for (uint16_t i = 0u; i < GUI_PASSENGER_CAPACITY; i++) {
		if ((passengers[i].used == true) && (passengers[i].flight_id == flight->id)) {
			passengers[i].used = false;
		}
	}
	pthread_mutex_unlock(&telemetry_mutex);
	return TELEMETRY_STATUS_OK;
}

telemetry_status_e telemetry_passenger_created(const passenger_t* passenger) {
	if (passenger == NULL) {
		return TELEMETRY_STATUS_INVALID;
	}
	if (pthread_mutex_lock(&telemetry_mutex) != 0) {
		return TELEMETRY_STATUS_STATE_ERROR;
	}
	if (telemetry_initialised == false) {
		pthread_mutex_unlock(&telemetry_mutex);
		return TELEMETRY_STATUS_OK;
	}
	if (passenger->flight == NULL) {
		pthread_mutex_unlock(&telemetry_mutex);
		return TELEMETRY_STATUS_INVALID;
	}
	if (telemetry_find_flight_locked(passenger->flight->id) < 0) {
		pthread_mutex_unlock(&telemetry_mutex);
		return TELEMETRY_STATUS_STATE_ERROR;
	}
	if (telemetry_find_passenger_locked(passenger->id) >= 0) {
		pthread_mutex_unlock(&telemetry_mutex);
		return TELEMETRY_STATUS_STATE_ERROR;
	}
	int32_t slot = telemetry_free_passenger_locked();
	if (slot < 0) {
		pthread_mutex_unlock(&telemetry_mutex);
		return TELEMETRY_STATUS_STATE_FULL;
	}

	event_log_record_t record;
	telemetry_log_record(&record, EVENT_LOG_PASSENGER_CREATED,
		passenger->flight->id, passenger, GUI_STAGE_NONE, 0u);
	telemetry_status_e status = telemetry_log(record);
	if (status == TELEMETRY_STATUS_OK) {
		passengers[slot] = (telemetry_passenger_t){
			.used = true,
			.flight_id = passenger->flight->id,
			.id = passenger->id,
			.location = GUI_LOCATION_UNROUTED,
		};
		gui_element_t element = {
			.type = GUI_ELEMENT_PASSENGER_CREATED,
			.flight_id = passenger->flight->id,
			.passenger_id = passenger->id,
		};
		telemetry_enqueue_locked(&element);
	}
	pthread_mutex_unlock(&telemetry_mutex);
	return status;
}

telemetry_status_e telemetry_passenger_moved(const passenger_t* passenger,
		uint8_t stage, uint8_t lane) {
	if (passenger == NULL) {
		return TELEMETRY_STATUS_INVALID;
	}
	if (pthread_mutex_lock(&telemetry_mutex) != 0) {
		return TELEMETRY_STATUS_STATE_ERROR;
	}
	if (telemetry_initialised == false) {
		pthread_mutex_unlock(&telemetry_mutex);
		return TELEMETRY_STATUS_OK;
	}
	if ((passenger->flight == NULL) || (telemetry_valid_location(stage, lane) == false)) {
		pthread_mutex_unlock(&telemetry_mutex);
		return TELEMETRY_STATUS_INVALID;
	}
	int32_t index = telemetry_find_passenger_locked(passenger->id);
	if (index < 0) {
		if (telemetry_flight_closed_locked(passenger->flight->id) == true) {
			// The flight closed and released its passengers: there is nothing left to observe.
			LOG_DEBUG("passenger %u of closed flight %u is no longer tracked, ignoring its move",
				(unsigned)passenger->id, (unsigned)passenger->flight->id);
			pthread_mutex_unlock(&telemetry_mutex);
			return TELEMETRY_STATUS_OK;
		}
		pthread_mutex_unlock(&telemetry_mutex);
		return TELEMETRY_STATUS_STATE_ERROR;
	}
	if (passengers[index].flight_id != passenger->flight->id) {
		pthread_mutex_unlock(&telemetry_mutex);
		return TELEMETRY_STATUS_STATE_ERROR;
	}

	telemetry_status_e status = TELEMETRY_STATUS_OK;
	if (passengers[index].located == true) {
		uint8_t old_stage = GUI_LOCATION_STAGE(passengers[index].location);
		uint8_t old_lane = GUI_LOCATION_LANE(passengers[index].location);
		event_log_record_t record;
		telemetry_log_record(&record, EVENT_LOG_STAGE_EXIT, passenger->flight->id,
			passenger, old_stage, old_lane);
		status = telemetry_log(record);
	}
	if (status == TELEMETRY_STATUS_OK) {
		event_log_record_t record;
		telemetry_log_record(&record, EVENT_LOG_STAGE_ENTRY, passenger->flight->id,
			passenger, stage, lane);
		status = telemetry_log(record);
	}
	if (status == TELEMETRY_STATUS_OK) {
		passengers[index].located = true;
		passengers[index].location = GUI_LOCATION(stage, lane);
		passengers[index].order = ++passenger_order;
		gui_element_t element = {
			.type = GUI_ELEMENT_PASSENGER_MOVED,
			.location = passengers[index].location,
			.passenger_id = passenger->id,
		};
		telemetry_enqueue_locked(&element);
	}
	pthread_mutex_unlock(&telemetry_mutex);
	return status;
}

telemetry_status_e telemetry_passenger_removed(const passenger_t* passenger,
		event_log_type_e reason) {
	if (passenger == NULL) {
		return TELEMETRY_STATUS_INVALID;
	}
	if (pthread_mutex_lock(&telemetry_mutex) != 0) {
		return TELEMETRY_STATUS_STATE_ERROR;
	}
	if (telemetry_initialised == false) {
		pthread_mutex_unlock(&telemetry_mutex);
		return TELEMETRY_STATUS_OK;
	}
	if ((passenger->flight == NULL) || ((reason != EVENT_LOG_MISSED_AT_CHECK_IN)
				&& (reason != EVENT_LOG_MISSED_AT_GATE)
				&& (reason != EVENT_LOG_BOARDED))) {
		pthread_mutex_unlock(&telemetry_mutex);
		return TELEMETRY_STATUS_INVALID;
	}
	int32_t index = telemetry_find_passenger_locked(passenger->id);
	if (index < 0) {
		if (telemetry_flight_closed_locked(passenger->flight->id) == true) {
			// The flight closed and released its passengers: there is nothing left to observe.
			LOG_DEBUG("passenger %u of closed flight %u is no longer tracked, ignoring its removal",
				(unsigned)passenger->id, (unsigned)passenger->flight->id);
			pthread_mutex_unlock(&telemetry_mutex);
			return TELEMETRY_STATUS_OK;
		}
		pthread_mutex_unlock(&telemetry_mutex);
		return TELEMETRY_STATUS_STATE_ERROR;
	}
	if (passengers[index].flight_id != passenger->flight->id) {
		pthread_mutex_unlock(&telemetry_mutex);
		return TELEMETRY_STATUS_STATE_ERROR;
	}

	telemetry_status_e status = TELEMETRY_STATUS_OK;
	uint8_t stage = GUI_STAGE_NONE;
	uint8_t lane = 0u;
	if (passengers[index].located == true) {
		stage = GUI_LOCATION_STAGE(passengers[index].location);
		lane = GUI_LOCATION_LANE(passengers[index].location);
		event_log_record_t record;
		telemetry_log_record(&record, EVENT_LOG_STAGE_EXIT, passenger->flight->id,
			passenger, stage, lane);
		status = telemetry_log(record);
	}
	if (status == TELEMETRY_STATUS_OK) {
		event_log_record_t record;
		telemetry_log_record(&record, reason, passenger->flight->id, passenger,
			(reason == EVENT_LOG_MISSED_AT_CHECK_IN) ? GUI_STAGE_CHECK_IN : stage,
			lane);
		status = telemetry_log(record);
	}
	if (status == TELEMETRY_STATUS_OK) {
		passengers[index].used = false;
		gui_element_t element = {
			.type = GUI_ELEMENT_PASSENGER_MOVED,
			.location = GUI_LOCATION_REMOVED,
			.passenger_id = passenger->id,
		};
		telemetry_enqueue_locked(&element);
	}
	pthread_mutex_unlock(&telemetry_mutex);
	return status;
}

telemetry_status_e telemetry_arrival_passenger_created(
		const arrival_passenger_t* passenger) {
	if ((passenger == NULL) || (passenger->flight == NULL)) {
		return TELEMETRY_STATUS_INVALID;
	}
	if (pthread_mutex_lock(&telemetry_mutex) != 0) {
		return TELEMETRY_STATUS_STATE_ERROR;
	}
	if (telemetry_initialised == false) {
		pthread_mutex_unlock(&telemetry_mutex);
		return TELEMETRY_STATUS_OK;
	}
	if (telemetry_find_arrival_passenger_locked(passenger->id) >= 0) {
		pthread_mutex_unlock(&telemetry_mutex);
		return TELEMETRY_STATUS_STATE_ERROR;
	}
	const int32_t slot = telemetry_free_arrival_passenger_locked();

	if (slot < 0) {
		pthread_mutex_unlock(&telemetry_mutex);
		return TELEMETRY_STATUS_STATE_FULL;
	}

	arrival_passengers[slot] = (telemetry_arrival_passenger_t){
		.used = true,
		.flight_id = passenger->flight->id,
		.id = passenger->id,
		.location = GUI_LOCATION_UNROUTED,
	};
	gui_element_t element = {
		.type = GUI_ELEMENT_PASSENGER_CREATED,
		.flight_id = passenger->flight->id,
		.passenger_id = passenger->id,
	};
	telemetry_enqueue_locked(&element);
	pthread_mutex_unlock(&telemetry_mutex);
	return TELEMETRY_STATUS_OK;
}

telemetry_status_e telemetry_arrival_passenger_moved(const arrival_passenger_t* passenger,
		uint8_t stage, uint8_t lane) {
	if ((passenger == NULL) || (passenger->flight == NULL)
			|| (telemetry_valid_location(stage, lane) == false)) {
		return TELEMETRY_STATUS_INVALID;
	}
	if (pthread_mutex_lock(&telemetry_mutex) != 0) {
		return TELEMETRY_STATUS_STATE_ERROR;
	}
	if (telemetry_initialised == false) {
		pthread_mutex_unlock(&telemetry_mutex);
		return TELEMETRY_STATUS_OK;
	}

	int32_t index = telemetry_find_arrival_passenger_locked(passenger->id);

	if (index < 0) {
		index = telemetry_free_arrival_passenger_locked();
	}
	if (index < 0) {
		pthread_mutex_unlock(&telemetry_mutex);
		return TELEMETRY_STATUS_STATE_FULL;
	}

	const uint8_t location = GUI_LOCATION(stage, lane);

	arrival_passengers[index] = (telemetry_arrival_passenger_t){
		.used = true,
		.flight_id = passenger->flight->id,
		.id = passenger->id,
		.location = location,
	};
	gui_element_t element = {
		.type = GUI_ELEMENT_PASSENGER_MOVED,
		.location = location,
		.passenger_id = passenger->id,
	};
	telemetry_enqueue_locked(&element);
	pthread_mutex_unlock(&telemetry_mutex);
	return TELEMETRY_STATUS_OK;
}

telemetry_status_e telemetry_arrival_passenger_removed(
		const arrival_passenger_t* passenger) {
	if ((passenger == NULL) || (passenger->flight == NULL)) {
		return TELEMETRY_STATUS_INVALID;
	}
	if (pthread_mutex_lock(&telemetry_mutex) != 0) {
		return TELEMETRY_STATUS_STATE_ERROR;
	}
	if (telemetry_initialised == false) {
		pthread_mutex_unlock(&telemetry_mutex);
		return TELEMETRY_STATUS_OK;
	}

	const int32_t index = telemetry_find_arrival_passenger_locked(passenger->id);

	if (index >= 0) {
		arrival_passengers[index].used = false;
		gui_element_t element = {
			.type = GUI_ELEMENT_PASSENGER_MOVED,
			.location = GUI_LOCATION_REMOVED,
			.passenger_id = passenger->id,
		};
		telemetry_enqueue_locked(&element);
	}
	pthread_mutex_unlock(&telemetry_mutex);
	return TELEMETRY_STATUS_OK;
}

telemetry_status_e telemetry_aircraft_moved(const flight_t* flight, uint8_t aircraft_phase,
		tick_t planned_ticks) {
	if ((flight == NULL) || (aircraft_phase > (uint8_t)GUI_AIRCRAFT_REMOVED)) {
		return TELEMETRY_STATUS_INVALID;
	}
	if (pthread_mutex_lock(&telemetry_mutex) != 0) {
		return TELEMETRY_STATUS_STATE_ERROR;
	}
	if (telemetry_initialised == false) {
		pthread_mutex_unlock(&telemetry_mutex);
		return TELEMETRY_STATUS_OK;
	}

	uint32_t duration_code = ((uint32_t)planned_ticks
		+ (GUI_AIRCRAFT_DURATION_TICKS_PER_CODE - 1u))
		/ GUI_AIRCRAFT_DURATION_TICKS_PER_CODE;
	if (duration_code > (uint32_t)UINT8_MAX) {
		duration_code = (uint32_t)UINT8_MAX;
	}

	if (flight->id >= FLIGHT_GENERATOR_ARRIVAL_ID_OFFSET) {
		int32_t index = telemetry_find_aircraft_locked(flight->id);

		if (aircraft_phase == GUI_AIRCRAFT_REMOVED) {
			// Arrival aircraft leave the system at the gate: forget them so snapshots omit
			// them (the update element below is the last word a live front end hears).
			if (index >= 0) {
				aircraft_arrivals[index].used = false;
			}
		} else {
			if (index < 0) {
				for (uint8_t i = 0u; (index < 0) && (i < TELEMETRY_AIRCRAFT_ARRIVALS_MAX);
						i++) {
					if (aircraft_arrivals[i].used == false) {
						index = (int32_t)i;
					}
				}
			}
			if (index >= 0) {
				aircraft_arrivals[index] = (telemetry_aircraft_t){
					.used = true,
					.id = flight->id,
					.aircraft_phase = aircraft_phase,
					.aircraft_duration_code = (uint8_t)duration_code,
					.gate = flight->lane_group_idx,
				};
			}
		}
	} else {
		const int32_t index = telemetry_find_flight_locked(flight->id);

		if (index >= 0) {
			flights[index].aircraft_phase = aircraft_phase;
			flights[index].aircraft_duration_code = (uint8_t)duration_code;
		}
	}

	gui_element_t element = {
		.type = GUI_ELEMENT_AIRCRAFT_MOVED,
		.flight_id = flight->id,
		.aircraft_phase = aircraft_phase,
		.aircraft_gate = flight->lane_group_idx,
		.aircraft_duration_code = (uint8_t)duration_code,
	};
	telemetry_enqueue_locked(&element);
	pthread_mutex_unlock(&telemetry_mutex);
	return TELEMETRY_STATUS_OK;
}

void telemetry_require_ok(telemetry_status_e status, const char* operation) {
	if ((status != TELEMETRY_STATUS_OK) || (operation == NULL)) {
		LOG_ERROR("telemetry observation failed for %s (status %u)",
			(operation != NULL) ? operation : "unknown operation", (unsigned)status);
		(void)fprintf(stderr, "fatal telemetry observation failure: %s (status %u)\n",
			(operation != NULL) ? operation : "unknown operation", (unsigned)status);
		abort();
	}
}
