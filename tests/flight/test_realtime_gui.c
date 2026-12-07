#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif /* _POSIX_C_SOURCE */


/* Includes --------------------------------------------------------------------------------------*/
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

#include "unity.h"
#include "aircraft.h"
#include "arrival_simulation.h"
#include "clock.h"
#include "flight_generator.h"
#include "gui_protocol.h"
#include "simulation.h"
#include "stages/stages.h"
#include "telemetry.h"


/* Macros ----------------------------------------------------------------------------------------*/
#define TEST_SOCKET_PATH			"/tmp/airport-realtime-gui-test.sock"
#define TEST_EVENT_LOG				"test_realtime_gui_events.csv"


/* Private variables -----------------------------------------------------------------------------*/
static int receiver_fd = -1;
static uint8_t packet_buffer[GUI_HEADER_SIZE + GUI_MAX_SNAPSHOT_ELEMENTS * GUI_ELEMENT_SIZE];


/* Private functions -----------------------------------------------------------------------------*/
/**
 * @brief Binds the test receiver to the telemetry socket path.
 *
 * @return @c true if the receiver is listening, @c false otherwise
 */
static bool open_receiver(void) {
	struct sockaddr_un address = {0};

	(void)unlink(TEST_SOCKET_PATH);
	receiver_fd = socket(AF_UNIX, SOCK_DGRAM, 0);
	if (receiver_fd < 0) {
		return false;
	}
	address.sun_family = AF_UNIX;
	(void)memcpy(address.sun_path, TEST_SOCKET_PATH, strlen(TEST_SOCKET_PATH) + 1u);
	if (bind(receiver_fd, (const struct sockaddr*)&address, sizeof(address)) != 0) {
		return false;
	}
	struct timeval timeout = {.tv_sec = 0, .tv_usec = 200000};
	(void)setsockopt(receiver_fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
	return true;
}

/**
 * @brief Drains the receiver and decodes every datagram header.
 *
 * @param packets: destination for the total number of datagrams
 * @param state_packets: destination for the update and snapshot datagrams
 * @param invalid: destination for the datagrams that fail to decode
 */
static void receive_packets(uint16_t* packets, uint16_t* state_packets, uint16_t* invalid) {
	*packets = 0u;
	*state_packets = 0u;
	*invalid = 0u;

	for (;;) {
		const ssize_t received = recv(receiver_fd, packet_buffer, sizeof(packet_buffer), 0);
		if (received <= 0) {
			return;
		}
		gui_header_t header;
		if (gui_header_decode(packet_buffer, (size_t)received, &header) != GUI_PROTOCOL_OK) {
			(*invalid)++;
			continue;
		}
		(*packets)++;
		if ((header.kind == GUI_PACKET_UPDATE) || (header.kind == GUI_PACKET_SNAPSHOT)) {
			(*state_packets)++;
		}
	}
}

/**
 * @brief Counts the CSV rows of the given event type.
 *
 * @param event_type: event type to count
 *
 * @return the number of matching rows, or -1 if the log cannot be read
 */
static int count_events(const char* event_type) {
	FILE* file = fopen(TEST_EVENT_LOG, "r");
	if (file == NULL) {
		return -1;
	}

	char line[256];
	char row_type[32];
	int count = 0;
	unsigned tick = 0u;

	while (fgets(line, (int)sizeof(line), file) != NULL) {
		if ((sscanf(line, "%u,%31[^,]", &tick, row_type) == 2)
				&& (strcmp(row_type, event_type) == 0)) {
			count++;
		}
	}

	(void)fclose(file);
	return count;
}


/* Unit tests -----------------------------------------------------------------------------------*/
/**
 * @brief The driver runs on the real clock and its flight reaches the GUI and the CSV event log.
 */
void test_driver_runs_on_the_real_clock_and_feeds_the_gui(void) {
	telemetry_config_t telemetry = {
		.socket_path = TEST_SOCKET_PATH,
		.event_log_path = TEST_EVENT_LOG,
		// No periodic packet during the run: the sender only wakes for events, so no timed wait
		// expires here (the fields are 16-bit milliseconds).
		.snapshot_period_ms = UINT16_MAX,
		.heartbeat_period_ms = UINT16_MAX,
	};
	flight_generator_config_t schedule;
	uint16_t packets = 0u;
	uint16_t state_packets = 0u;
	uint16_t invalid = 0u;
	bool aircraft_drained = false;

	(void)remove(TEST_EVENT_LOG);
	TEST_ASSERT_TRUE(open_receiver());

	clock_init();
	TEST_ASSERT_EQUAL_INT(TELEMETRY_STATUS_OK, telemetry_init(&telemetry));
	TEST_ASSERT_EQUAL_INT(TELEMETRY_STATUS_OK, telemetry_start());
	stages_init();
	aircraft_init();
	aircraft_stages_init();

	flight_generator_config_default(&schedule);
	schedule.flight_count = 1u;
	schedule.horizon_ticks = 100u;
	if (TEST_PROTECT()) {
		TEST_ASSERT_EQUAL_INT(SIMULATION_STATUS_OK, simulation_run(&schedule));
		// The real clock must have advanced past the flight's check-in opening.
		TEST_ASSERT_TRUE(clock_get_tick_count() > 1000u);
		aircraft_stages_deinit();
		aircraft_drained = true;
		on_block_event_t on_blocks[AIRCRAFT_ON_BLOCK_CAPACITY];
		uint8_t on_block_count = 0u;
		while ((on_block_count < AIRCRAFT_ON_BLOCK_CAPACITY)
				&& aircraft_on_block_next(&on_blocks[on_block_count])) on_block_count++;
		TEST_ASSERT_EQUAL_UINT8(AIRCRAFT_ON_BLOCK_CAPACITY, on_block_count);
		arrival_simulation_config_t arrivals;
		arrival_simulation_config_default(&arrivals);
		arrivals.release_delay_ticks = 2u;
		arrivals.release_window_ticks = 2u;
		arrivals.flights.bags_delay_ticks = 20u;
		arrivals.passport.mean_service_seconds = 1u;
		TEST_ASSERT_EQUAL_INT(ARRIVAL_SIMULATION_OK,
			arrival_simulation_run_on_blocks(&arrivals, on_blocks, on_block_count));
	}

	if (!aircraft_drained) aircraft_stages_deinit();
	stages_deinit();
	TEST_ASSERT_EQUAL_INT(TELEMETRY_STATUS_OK, telemetry_stop());
	TEST_ASSERT_EQUAL_INT(TELEMETRY_STATUS_OK, telemetry_deinit());

	receive_packets(&packets, &state_packets, &invalid);
	TEST_ASSERT_EQUAL_UINT(0u, invalid);
	TEST_ASSERT_TRUE(packets > 0u);
	TEST_ASSERT_TRUE(state_packets > 0u);
	TEST_ASSERT_EQUAL_INT(1, count_events("flight_created"));
	TEST_ASSERT_EQUAL_INT(1, count_events("flight_finished"));
	TEST_ASSERT_EQUAL_INT(AIRCRAFT_ON_BLOCK_CAPACITY, count_events("on_block"));
	TEST_ASSERT_TRUE(count_events("arrival_passenger_exited") > 0);

	(void)close(receiver_fd);
	receiver_fd = -1;
	(void)unlink(TEST_SOCKET_PATH);
	TEST_ASSERT_EQUAL_INT(0, remove(TEST_EVENT_LOG));
}


/* Unity harness ---------------------------------------------------------------------------------*/
void setUp(void) {
}

void tearDown(void) {
}

int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_driver_runs_on_the_real_clock_and_feeds_the_gui);
	return UNITY_END();
}
