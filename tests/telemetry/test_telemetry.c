#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif /* _POSIX_C_SOURCE */


/* Includes --------------------------------------------------------------------------------------*/
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

#include "unity.h"
#include "clock.h"
#include "flight.h"
#include "gui_protocol.h"
#include "passenger.h"
#include "telemetry.h"


/* Private variables -----------------------------------------------------------------------------*/
static _Atomic tick_t fake_tick;
static int receiver_fd = -1;
static char socket_path[sizeof(((struct sockaddr_un*)NULL)->sun_path)];
static const char* event_log_path = "test_telemetry_events.csv";
static uint8_t packet[GUI_HEADER_SIZE + GUI_MAX_SNAPSHOT_ELEMENTS * GUI_ELEMENT_SIZE];
static char log_contents[1024];


/* Clock stub ------------------------------------------------------------------------------------*/
tick_t clock_get_tick_count(void) {
	return atomic_load_explicit(&fake_tick, memory_order_relaxed);
}


/* Helpers ---------------------------------------------------------------------------------------*/
static bool telemetry_test_open_receiver(void) {
	struct sockaddr_un address = {0};
	(void)snprintf(socket_path, sizeof(socket_path), "/tmp/airport-test-%ld.sock",
		(long)getpid());
	(void)unlink(socket_path);

	receiver_fd = socket(AF_UNIX, SOCK_DGRAM, 0);
	if (receiver_fd < 0) {
		return false;
	}
	address.sun_family = AF_UNIX;
	(void)memcpy(address.sun_path, socket_path, strlen(socket_path) + 1u);
	return bind(receiver_fd, (const struct sockaddr*)&address, sizeof(address)) == 0;
}

static ssize_t telemetry_test_receive(uint8_t* buffer, size_t capacity) {
	struct timeval timeout = {.tv_sec = 2, .tv_usec = 0};
	(void)setsockopt(receiver_fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
	return recv(receiver_fd, buffer, capacity, 0);
}


/* Tests -----------------------------------------------------------------------------------------*/
/**
 * @brief A closed flight releases its passengers: their late observations are ignored, but an
 * observation of a passenger that was never tracked is still an error.
 */
void test_observations_of_a_closed_flight_are_ignored(void) {
	telemetry_config_t config = {
		.socket_path = socket_path,
		.event_log_path = event_log_path,
		.snapshot_period_ms = 1000u,
		.heartbeat_period_ms = 100u,
	};
	flight_t flight;
	passenger_t passenger;

	TEST_ASSERT_TRUE(telemetry_test_open_receiver());
	(void)remove(event_log_path);
	TEST_ASSERT_EQUAL(TELEMETRY_STATUS_OK, telemetry_init(&config));

	memset(&flight, 0, sizeof(flight));
	flight.id = 5u;
	flight.lane_group_idx = 2u;
	TEST_ASSERT_EQUAL(TELEMETRY_STATUS_OK, telemetry_flight_created(&flight));
	passenger_init(&passenger, 0x0221u, &flight);
	TEST_ASSERT_EQUAL(TELEMETRY_STATUS_OK, telemetry_passenger_created(&passenger));
	TEST_ASSERT_EQUAL(TELEMETRY_STATUS_OK, telemetry_flight_finished(&flight));

	// The flight released its passengers, so their late observations are ignored.
	TEST_ASSERT_EQUAL(TELEMETRY_STATUS_OK,
		telemetry_passenger_moved(&passenger, GUI_STAGE_CHECK_IN, 3u));
	TEST_ASSERT_EQUAL(TELEMETRY_STATUS_OK,
		telemetry_passenger_removed(&passenger, EVENT_LOG_BOARDED));

	// A passenger of a live flight that was never tracked is still an error.
	memset(&flight, 0, sizeof(flight));
	flight.id = 6u;
	flight.lane_group_idx = 3u;
	TEST_ASSERT_EQUAL(TELEMETRY_STATUS_OK, telemetry_flight_created(&flight));
	passenger_init(&passenger, 0x0222u, &flight);
	TEST_ASSERT_EQUAL(TELEMETRY_STATUS_STATE_ERROR,
		telemetry_passenger_moved(&passenger, GUI_STAGE_CHECK_IN, 3u));

	TEST_ASSERT_EQUAL(TELEMETRY_STATUS_OK, telemetry_deinit());
}

void test_sender_emits_snapshot_updates_and_csv_events(void) {
	telemetry_config_t config = {
		.socket_path = socket_path,
		.event_log_path = event_log_path,
		.snapshot_period_ms = 1000u,
		.heartbeat_period_ms = 100u,
	};
	flight_t flight;
	passenger_t passenger;
	gui_header_t header = {0};
	gui_element_t element = {0};
	FILE* log_file;

	TEST_ASSERT_TRUE(telemetry_test_open_receiver());
	(void)remove(event_log_path);
	atomic_store_explicit(&fake_tick, 7u, memory_order_relaxed);
	TEST_ASSERT_EQUAL(TELEMETRY_STATUS_OK, telemetry_init(&config));

	flight_init(&flight, 3u, 1u, 1u, 1200u);
	TEST_ASSERT_EQUAL(TELEMETRY_STATUS_OK, telemetry_flight_created(&flight));
	passenger_init(&passenger, 0x0123u, &flight);
	TEST_ASSERT_EQUAL(TELEMETRY_STATUS_OK, telemetry_passenger_created(&passenger));
	TEST_ASSERT_EQUAL(TELEMETRY_STATUS_OK,
		telemetry_passenger_moved(&passenger, GUI_STAGE_CHECK_IN, 3u));
	TEST_ASSERT_EQUAL(TELEMETRY_STATUS_OK,
		telemetry_aircraft_moved(&flight, GUI_AIRCRAFT_TAXI_OUT, 1600u));
	TEST_ASSERT_EQUAL(TELEMETRY_STATUS_OK, telemetry_start());

	ssize_t received = telemetry_test_receive(packet, sizeof(packet));
	TEST_ASSERT_TRUE(received >= (ssize_t)(GUI_HEADER_SIZE + 5u * GUI_ELEMENT_SIZE));
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, gui_header_decode(packet, (size_t)received, &header));
	TEST_ASSERT_EQUAL_UINT8(GUI_PACKET_SNAPSHOT, header.kind);
	// Capability, flight created/assigned, aircraft phase, then the passenger's lane entry.
	TEST_ASSERT_EQUAL_UINT16(5u, header.count);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK,
		gui_element_decode(&packet[GUI_HEADER_SIZE], &element));
	TEST_ASSERT_EQUAL_UINT8(GUI_ELEMENT_CAPABILITY, element.type);
	TEST_ASSERT_EQUAL_UINT16(GUI_CAPABILITY_AIRCRAFT, element.capability_mask);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK,
		gui_element_decode(&packet[GUI_HEADER_SIZE + GUI_ELEMENT_SIZE], &element));
	TEST_ASSERT_EQUAL_UINT8(GUI_ELEMENT_FLIGHT_CREATED, element.type);
	TEST_ASSERT_EQUAL_UINT8(flight.id, element.flight_id);
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK,
		gui_element_decode(&packet[GUI_HEADER_SIZE + (3u * GUI_ELEMENT_SIZE)], &element));
	TEST_ASSERT_EQUAL_UINT8(GUI_ELEMENT_AIRCRAFT_MOVED, element.type);
	TEST_ASSERT_EQUAL_UINT8(flight.id, element.flight_id);
	TEST_ASSERT_EQUAL_UINT8(GUI_AIRCRAFT_TAXI_OUT, element.aircraft_phase);
	// 1600 planned ticks at 16 ticks per code.
	TEST_ASSERT_EQUAL_UINT8(100u, element.aircraft_duration_code);

	TEST_ASSERT_EQUAL(TELEMETRY_STATUS_OK,
		telemetry_passenger_removed(&passenger, EVENT_LOG_BOARDED));
	received = telemetry_test_receive(packet, sizeof(packet));
	TEST_ASSERT_TRUE(received >= (ssize_t)(GUI_HEADER_SIZE + GUI_ELEMENT_SIZE));
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, gui_header_decode(packet, (size_t)received, &header));
	TEST_ASSERT_EQUAL_UINT8(GUI_PACKET_UPDATE, header.kind);

	TEST_ASSERT_EQUAL(TELEMETRY_STATUS_OK, telemetry_stop());
	TEST_ASSERT_EQUAL(TELEMETRY_STATUS_OK, telemetry_deinit());

	log_file = fopen(event_log_path, "r");
	TEST_ASSERT_NOT_NULL(log_file);
	TEST_ASSERT_TRUE(fread(log_contents, 1u, sizeof(log_contents) - 1u, log_file) > 0u);
	TEST_ASSERT_EQUAL_INT(0, fclose(log_file));
	TEST_ASSERT_NOT_NULL(strstr(log_contents, "flight_created"));
	TEST_ASSERT_NOT_NULL(strstr(log_contents, "passenger_created"));
	TEST_ASSERT_NOT_NULL(strstr(log_contents, "stage_entry"));
	TEST_ASSERT_NOT_NULL(strstr(log_contents, "stage_exit"));
	TEST_ASSERT_NOT_NULL(strstr(log_contents, "boarded"));
	TEST_ASSERT_EQUAL_INT(0, remove(event_log_path));

	(void)close(receiver_fd);
	receiver_fd = -1;
	(void)unlink(socket_path);
}

/**
 * @brief A snapshot carries a passenger that is created but not yet routed as PASSENGER_CREATED.
 */
void test_snapshot_includes_unrouted_passengers(void) {
	telemetry_config_t config = {
		.socket_path = socket_path,
		.event_log_path = event_log_path,
		.snapshot_period_ms = 1000u,
		.heartbeat_period_ms = 100u,
	};
	flight_t flight;
	passenger_t passenger;
	gui_header_t header = {0};
	gui_element_t element = {0};

	TEST_ASSERT_TRUE(telemetry_test_open_receiver());
	(void)remove(event_log_path);
	TEST_ASSERT_EQUAL(TELEMETRY_STATUS_OK, telemetry_init(&config));

	flight_init(&flight, 3u, 1u, 1u, 1200u);
	TEST_ASSERT_EQUAL(TELEMETRY_STATUS_OK, telemetry_flight_created(&flight));
	passenger_init(&passenger, 0x0123u, &flight);
	TEST_ASSERT_EQUAL(TELEMETRY_STATUS_OK, telemetry_passenger_created(&passenger));
	TEST_ASSERT_EQUAL(TELEMETRY_STATUS_OK, telemetry_start());

	ssize_t received = telemetry_test_receive(packet, sizeof(packet));
	TEST_ASSERT_TRUE(received >= (ssize_t)(GUI_HEADER_SIZE + 3u * GUI_ELEMENT_SIZE));
	TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK, gui_header_decode(packet, (size_t)received, &header));
	TEST_ASSERT_EQUAL_UINT8(GUI_PACKET_SNAPSHOT, header.kind);
	bool found = false;
	for (uint16_t i = 0u; i < header.count; i++) {
		TEST_ASSERT_EQUAL(GUI_PROTOCOL_OK,
			gui_element_decode(&packet[GUI_HEADER_SIZE + ((size_t)i * GUI_ELEMENT_SIZE)], &element));
		if (element.type == GUI_ELEMENT_PASSENGER_CREATED) {
			found = true;
			break;
		}
	}
	TEST_ASSERT_TRUE(found);
	TEST_ASSERT_EQUAL_UINT8(flight.id, element.flight_id);
	TEST_ASSERT_EQUAL_UINT16(0x0123u, element.passenger_id);

	TEST_ASSERT_EQUAL(TELEMETRY_STATUS_OK, telemetry_stop());
	TEST_ASSERT_EQUAL(TELEMETRY_STATUS_OK, telemetry_deinit());
}

void setUp(void) {
	atomic_store_explicit(&fake_tick, 0u, memory_order_relaxed);
}

void tearDown(void) {
	if (receiver_fd >= 0) {
		(void)close(receiver_fd);
		receiver_fd = -1;
	}
	if (socket_path[0] != '\0') {
		(void)unlink(socket_path);
	}
	(void)remove(event_log_path);
	memset(log_contents, 0, sizeof(log_contents));
}

int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_observations_of_a_closed_flight_are_ignored);
	RUN_TEST(test_sender_emits_snapshot_updates_and_csv_events);
	RUN_TEST(test_snapshot_includes_unrouted_passengers);
	return UNITY_END();
}
