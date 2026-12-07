// sockets, sigaction and clock_nanosleep are POSIX, outside the C11 library
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif /* _POSIX_C_SOURCE */


/* Includes ------------------------------------------------------------------*/
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include "gui_net.h"
#include "sim_scenario.h"


/* Macros --------------------------------------------------------------------*/
#ifndef BUILD_TESTING
#define STATIC static
#else
#define STATIC
#endif

#define FEED_SPEED_SCALE		1000u		// the speed is kept in thousandths
#define FEED_SPEED_MAX			(1000u * FEED_SPEED_SCALE)
#define FEED_NS_PER_MS			1000000u


/* Private variables ---------------------------------------------------------*/
STATIC volatile sig_atomic_t feed_stop = 0;
STATIC sim_scenario_t feed_scenario;		// several kilobytes: not on the stack
STATIC uint8_t feed_packet[SIM_PACKET_MAX];


/* Private functions ---------------------------------------------------------*/
/**
 * @brief SIGINT and SIGTERM handler: asks the main loop to stop.
 *
 * @param sig: the signal
 */
STATIC void feed_on_signal(int sig) {
	(void)sig;
	feed_stop = 1;
}

/**
 * @brief Monotonic real time.
 *
 * @return nanoseconds since an arbitrary start
 */
STATIC uint64_t feed_now_ns(void) {
	struct timespec ts = {0};

	(void)clock_gettime(CLOCK_MONOTONIC, &ts);
	return ((uint64_t)ts.tv_sec * 1000000000u) + (uint64_t)ts.tv_nsec;
}

/**
 * @brief Sleeps until a monotonic time (returns early on a signal).
 *
 * @param wake_ns: the time, as feed_now_ns() counts it
 */
STATIC void feed_sleep_until(uint64_t wake_ns) {
	struct timespec ts = {0};

	ts.tv_sec = (time_t)(wake_ns / 1000000000u);
	ts.tv_nsec = (long)(wake_ns % 1000000000u);
	(void)clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL);
}

/**
 * @brief Parses the command line.
 *
 * @param argc: argument count
 * @param argv: arguments
 * @param path: out: the front end's socket path
 * @param speed: out: scenario milliseconds per real millisecond, in thousandths
 *
 * @return true when the arguments are valid
 */
STATIC bool feed_parse(int argc, char** argv, const char** path, uint32_t* speed) {
	*path = GUI_SOCKET_PATH;
	*speed = FEED_SPEED_SCALE;

	for (int i = 1; i < argc; i++) {
		if ((strcmp(argv[i], "--socket") == 0) && ((i + 1) < argc)) {
			i++;
			*path = argv[i];
		} else if ((strcmp(argv[i], "--speed") == 0) && ((i + 1) < argc)) {
			char* end = NULL;
			i++;
			double x = strtod(argv[i], &end);
			bool in_range = (x > 0.0) && (x <= (double)(FEED_SPEED_MAX / FEED_SPEED_SCALE));
			if ((end == argv[i]) || (*end != '\0') || (in_range == false)) {
				return false;		// NaN is out of range too
			}
			*speed = (uint32_t)((x * (double)FEED_SPEED_SCALE) + 0.5);
			if (*speed == 0u) {
				*speed = 1u;
			}
		} else {
			return false;
		}
	}

	return true;
}

/**
 * @brief Fills a socket address.
 *
 * @param addr: out: the address
 * @param path: the socket path (checked to fit)
 */
STATIC void feed_address(struct sockaddr_un* addr, const char* path) {
	(void)memset(addr, 0, sizeof(*addr));
	addr->sun_family = AF_UNIX;
	(void)memcpy(addr->sun_path, path, strlen(path) + 1u);
}

/**
 * @brief Opens the sending socket, bound to the front end's path plus GUI_SIM_FEED_SUFFIX so the
 * front end can tell the feed from the back end; sends never block.
 *
 * @param own: the path to bind
 *
 * @return the socket, or -1
 */
STATIC int feed_open(const char* own) {
	struct sockaddr_un addr;
	int fd = socket(AF_UNIX, SOCK_DGRAM, 0);

	if (fd < 0) {
		return -1;
	}

	feed_address(&addr, own);
	(void)unlink(own);			// a stale one from a feed that was killed
	if (bind(fd, (const struct sockaddr*)&addr, (socklen_t)sizeof(addr)) != 0) {
		(void)close(fd);
		return -1;
	}

	int flags = fcntl(fd, F_GETFL, 0);
	if ((flags < 0) || (fcntl(fd, F_SETFL, flags | O_NONBLOCK) != 0)) {
		(void)close(fd);
		(void)unlink(own);
		return -1;
	}

	return fd;
}


/* Public functions ----------------------------------------------------------*/
/**
 * @brief Synthetic feed: `sim_feed [--socket PATH] [--speed X]`. Plays the scripted scenario
 * (sim_scenario.h) to the front end's socket in real time multiplied by X, sending without
 * blocking and ignoring errors (the front end may be absent), and exits when it is done.
 *
 * @param argc: argument count
 * @param argv: arguments
 *
 * @return 0 when the scenario is done, 1 when interrupted, 2 on bad arguments or socket setup
 */
int main(int argc, char** argv) {
	const char* path = NULL;
	uint32_t speed = 0;
	char own[GUI_NET_PATH_MAX];
	struct sockaddr_un dest;
	struct sigaction action;
	uint32_t sent = 0;
	uint32_t delivered = 0;

	if (feed_parse(argc, argv, &path, &speed) == false) {
		(void)fprintf(stderr, "usage: sim_feed [--socket PATH] [--speed X]\n");
		return 2;
	}
	if ((strlen(path) + sizeof(GUI_SIM_FEED_SUFFIX)) > sizeof(own)) {
		(void)fprintf(stderr, "sim_feed: socket path too long: %s\n", path);
		return 2;
	}
	(void)snprintf(own, sizeof(own), "%s%s", path, GUI_SIM_FEED_SUFFIX);
	feed_address(&dest, path);

	(void)memset(&action, 0, sizeof(action));
	action.sa_handler = feed_on_signal;
	(void)sigemptyset(&action.sa_mask);
	(void)sigaction(SIGINT, &action, NULL);
	(void)sigaction(SIGTERM, &action, NULL);

	int fd = feed_open(own);
	if (fd < 0) {
		(void)fprintf(stderr, "sim_feed: cannot bind %s: %s\n", own, strerror(errno));
		return 2;
	}

	(void)printf("sim_feed: SIM FEED -> %s\n", path);
	(void)fflush(stdout);

	sim_scenario_init(&feed_scenario);
	uint64_t start_ns = feed_now_ns();

	while ((feed_stop == 0) && (sim_scenario_done(&feed_scenario) == false)) {
		uint64_t real_ms = (feed_now_ns() - start_ns) / FEED_NS_PER_MS;
		uint64_t scene_ms = (real_ms * speed) / FEED_SPEED_SCALE;
		uint32_t t_ms = (scene_ms > 0xFFFFFFFFu) ? 0xFFFFFFFFu : (uint32_t)scene_ms;

		size_t len = sim_scenario_next(&feed_scenario, t_ms, feed_packet, sizeof(feed_packet));
		while (len > 0u) {
			ssize_t n = sendto(fd, feed_packet, len, 0, (const struct sockaddr*)&dest,
				(socklen_t)sizeof(dest));
			sent++;
			if (n == (ssize_t)len) {
				delivered++;
			}
			len = sim_scenario_next(&feed_scenario, t_ms, feed_packet, sizeof(feed_packet));
		}

		if (sim_scenario_done(&feed_scenario) == false) {
			// Real time at which the next step is due, rounded up
			uint64_t due_ms = (((uint64_t)feed_scenario.next_ms * FEED_SPEED_SCALE) + speed - 1u)
				/ speed;
			feed_sleep_until(start_ns + (due_ms * FEED_NS_PER_MS));
		}
	}

	(void)close(fd);
	(void)unlink(own);

	if (feed_stop != 0) {
		(void)printf("sim_feed: interrupted, %u datagrams sent (%u delivered)\n", sent, delivered);
		return 1;
	}

	(void)printf("sim_feed: done, %u datagrams sent (%u delivered)\n", sent, delivered);
	return 0;
}
