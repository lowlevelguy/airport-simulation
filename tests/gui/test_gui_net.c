// socket(), sockaddr_un and getpid() are POSIX, outside the C11 library
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif /* _POSIX_C_SOURCE */

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <unistd.h>

#include "unity.h"
#include "gui_net.h"


/* Test fixtures -------------------------------------------------------------*/
static gui_net_t net;
static gui_store_t store;
static gui_link_t rx_link;
static char path[GUI_NET_PATH_MAX];
static char sim_path[GUI_NET_PATH_MAX + 16];
static int client = -1;
static uint8_t big[GUI_NET_BUF + 4096];

void setUp(void) {
	(void)snprintf(path, sizeof(path), "/tmp/test_gui_net_%ld.sock", (long)getpid());
	(void)snprintf(sim_path, sizeof(sim_path), "%s%s", path, GUI_SIM_FEED_SUFFIX);
	gui_store_init(&store);
	gui_link_init(&rx_link);
	net.fd = -1;
	net.path[0] = '\0';
	client = -1;
}

void tearDown(void) {
	if (client >= 0) {
		(void)close(client);
	}
	gui_net_close(&net);
	(void)unlink(path);
	(void)unlink(sim_path);
}

static void address(const char* p, struct sockaddr_un* addr) {
	size_t len = strlen(p);
	TEST_ASSERT_TRUE(len < sizeof(addr->sun_path));
	memset(addr, 0, sizeof(*addr));
	addr->sun_family = AF_UNIX;
	memcpy(addr->sun_path, p, len + 1u);
}

/** A client socket, unbound (like the back end) or bound to a path (like the synthetic feed). */
static int open_client(const char* bind_path) {
	int fd = socket(AF_UNIX, SOCK_DGRAM, 0);
	TEST_ASSERT_TRUE(fd >= 0);
	if (bind_path != NULL) {
		struct sockaddr_un addr;
		address(bind_path, &addr);
		(void)unlink(bind_path);
		TEST_ASSERT_EQUAL_INT(0, bind(fd, (const struct sockaddr*)&addr, sizeof(addr)));
	}
	return fd;
}

static void send_bytes(int fd, const uint8_t* buf, size_t len) {
	struct sockaddr_un addr;
	address(path, &addr);
	ssize_t n = sendto(fd, buf, len, 0, (const struct sockaddr*)&addr, sizeof(addr));
	TEST_ASSERT_EQUAL_INT64((int64_t)len, (int64_t)n);
}

static void send_heartbeat(int fd, tick_t tick) {
	uint8_t buf[GUI_HEADER_SIZE];
	gui_header_t h = {GUI_PACKET_HEARTBEAT, 0, 0, tick};
	gui_header_encode(buf, &h);
	send_bytes(fd, buf, sizeof(buf));
}

static bool file_exists(const char* p) {
	struct stat st;
	return stat(p, &st) == 0;
}


/* Tests ---------------------------------------------------------------------*/
static void test_open_binds_the_path_and_close_removes_it(void) {
	TEST_ASSERT_TRUE(gui_net_open(&net, path));
	TEST_ASSERT_TRUE(net.fd >= 0);
	TEST_ASSERT_TRUE(file_exists(path));

	gui_net_close(&net);
	TEST_ASSERT_EQUAL_INT(-1, net.fd);
	TEST_ASSERT_FALSE(file_exists(path));

	gui_net_close(&net);	// closing twice is harmless
	TEST_ASSERT_EQUAL_INT(-1, net.fd);
}

static void test_open_over_a_stale_socket_file(void) {
	int stale = open_client(path);	// bound, then abandoned without unlink
	(void)close(stale);
	TEST_ASSERT_TRUE(file_exists(path));

	TEST_ASSERT_TRUE(gui_net_open(&net, path));

	client = open_client(NULL);
	send_heartbeat(client, 1);
	TEST_ASSERT_EQUAL_INT32(1, gui_net_poll(&net, &store, &rx_link, 10));
}

static void test_open_leaves_a_file_that_is_not_a_socket_alone(void) {
	FILE* f = fopen(path, "w");
	TEST_ASSERT_NOT_NULL(f);
	(void)fclose(f);

	TEST_ASSERT_FALSE(gui_net_open(&net, path));
	TEST_ASSERT_EQUAL_INT(-1, net.fd);
	TEST_ASSERT_TRUE(file_exists(path));
	(void)unlink(path);
}

static void test_the_socket_is_owner_only(void) {
	TEST_ASSERT_TRUE(gui_net_open(&net, path));

	struct stat st;
	TEST_ASSERT_EQUAL_INT(0, lstat(path, &st));
	TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)(st.st_mode & 0077u));
}

static void test_open_refuses_a_path_too_long(void) {
	char long_path[GUI_NET_PATH_MAX + 8];
	memset(long_path, 'a', sizeof(long_path) - 1u);
	long_path[0] = '/';
	long_path[sizeof(long_path) - 1u] = '\0';

	TEST_ASSERT_FALSE(gui_net_open(&net, long_path));
	TEST_ASSERT_EQUAL_INT(-1, net.fd);
	TEST_ASSERT_FALSE(gui_net_open(&net, ""));
}

static void test_poll_on_an_empty_socket_returns_at_once(void) {
	TEST_ASSERT_TRUE(gui_net_open(&net, path));

	TEST_ASSERT_EQUAL_INT32(0, gui_net_poll(&net, &store, &rx_link, 10));
	TEST_ASSERT_FALSE(rx_link.seen);
}

static void test_poll_on_a_closed_receiver_returns_zero(void) {
	TEST_ASSERT_EQUAL_INT32(0, gui_net_poll(&net, &store, &rx_link, 10));
}

static void test_datagrams_from_the_back_end_are_not_sim(void) {
	TEST_ASSERT_TRUE(gui_net_open(&net, path));
	client = open_client(NULL);

	send_heartbeat(client, 10);
	send_heartbeat(client, 11);
	send_heartbeat(client, 12);

	TEST_ASSERT_EQUAL_INT32(3, gui_net_poll(&net, &store, &rx_link, 1000));
	TEST_ASSERT_TRUE(rx_link.seen);
	TEST_ASSERT_FALSE(rx_link.sim);
	TEST_ASSERT_EQUAL_UINT32(1000, rx_link.last_ms);
	TEST_ASSERT_EQUAL(GUI_LINK_LIVE, gui_link_state(&rx_link, 1000));

	TEST_ASSERT_EQUAL_INT32(0, gui_net_poll(&net, &store, &rx_link, 1001));
}

static void test_datagrams_from_the_synthetic_feed_are_sim(void) {
	TEST_ASSERT_TRUE(gui_net_open(&net, path));
	client = open_client(sim_path);

	send_heartbeat(client, 10);
	TEST_ASSERT_EQUAL_INT32(1, gui_net_poll(&net, &store, &rx_link, 1000));
	TEST_ASSERT_TRUE(rx_link.sim);

	// The flag follows the sender of the last accepted datagram
	int back_end = open_client(NULL);
	send_heartbeat(back_end, 11);
	TEST_ASSERT_EQUAL_INT32(1, gui_net_poll(&net, &store, &rx_link, 1050));
	TEST_ASSERT_FALSE(rx_link.sim);

	send_heartbeat(client, 12);
	TEST_ASSERT_EQUAL_INT32(1, gui_net_poll(&net, &store, &rx_link, 1100));
	TEST_ASSERT_TRUE(rx_link.sim);
	(void)close(back_end);
}

static void test_a_bound_sender_without_the_suffix_is_not_sim(void) {
	char other[GUI_NET_PATH_MAX + 16];
	(void)snprintf(other, sizeof(other), "%s.other", path);

	TEST_ASSERT_TRUE(gui_net_open(&net, path));
	client = open_client(other);

	send_heartbeat(client, 10);
	TEST_ASSERT_EQUAL_INT32(1, gui_net_poll(&net, &store, &rx_link, 1000));
	TEST_ASSERT_FALSE(rx_link.sim);
	(void)unlink(other);
}

static void test_an_oversized_datagram_is_discarded_and_the_loop_goes_on(void) {
	int size = (int)sizeof(big) * 4;

	TEST_ASSERT_TRUE(gui_net_open(&net, path));
	client = open_client(NULL);
	(void)setsockopt(client, SOL_SOCKET, SO_SNDBUF, &size, (socklen_t)sizeof(size));

	send_heartbeat(client, 10);
	memset(big, 0, sizeof(big));
	gui_header_t h = {GUI_PACKET_HEARTBEAT, 0, 0, 77};
	gui_header_encode(big, &h);		// valid, but longer than the receive buffer
	send_bytes(client, big, sizeof(big));
	send_heartbeat(client, 11);

	TEST_ASSERT_EQUAL_INT32(2, gui_net_poll(&net, &store, &rx_link, 1000));
	TEST_ASSERT_EQUAL_INT32(0, gui_net_poll(&net, &store, &rx_link, 1001));
}


int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_open_binds_the_path_and_close_removes_it);
	RUN_TEST(test_open_over_a_stale_socket_file);
	RUN_TEST(test_open_leaves_a_file_that_is_not_a_socket_alone);
	RUN_TEST(test_the_socket_is_owner_only);
	RUN_TEST(test_open_refuses_a_path_too_long);
	RUN_TEST(test_poll_on_an_empty_socket_returns_at_once);
	RUN_TEST(test_poll_on_a_closed_receiver_returns_zero);
	RUN_TEST(test_datagrams_from_the_back_end_are_not_sim);
	RUN_TEST(test_datagrams_from_the_synthetic_feed_are_sim);
	RUN_TEST(test_a_bound_sender_without_the_suffix_is_not_sim);
	RUN_TEST(test_an_oversized_datagram_is_discarded_and_the_loop_goes_on);
	return UNITY_END();
}
