// recvfrom, sockaddr_un, clock_gettime and fcntl are POSIX, outside the C11 library
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif /* _POSIX_C_SOURCE */


/* Includes ------------------------------------------------------------------*/
#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include "gui_derive.h"
#include "gui_net.h"


/* Macros --------------------------------------------------------------------*/
#ifndef BUILD_TESTING
#define STATIC static
#else
#define STATIC
#endif

// Datagrams read per call at most, so a flood cannot starve a frame
#define NET_MAX_PER_POLL		4096
#define NET_SUFFIX_LEN			(sizeof(GUI_SIM_FEED_SUFFIX) - 1u)

_Static_assert(GUI_NET_PATH_MAX <= sizeof(((struct sockaddr_un*)NULL)->sun_path),
	"GUI_NET_PATH_MAX must fit sockaddr_un.sun_path");


/* Private variables ---------------------------------------------------------*/
STATIC uint8_t net_buf[GUI_NET_BUF];


/* Private functions ---------------------------------------------------------*/
/**
 * @brief Whether a datagram came from the synthetic feed: its sender is bound to a path ending
 * with GUI_SIM_FEED_SUFFIX (the real back end sends from an unbound socket).
 *
 * @param from: the sender's address, as recvfrom() filled it
 * @param from_len: its length, as recvfrom() returned it
 *
 * @return true for the synthetic feed
 */
STATIC bool net_from_sim(const struct sockaddr_un* from, socklen_t from_len) {
	size_t offset = offsetof(struct sockaddr_un, sun_path);

	if ((size_t)from_len <= offset) {
		return false;			// unbound sender
	}

	size_t room = (size_t)from_len - offset;
	if (room > sizeof(from->sun_path)) {
		room = sizeof(from->sun_path);
	}
	if (from->sun_path[0] == '\0') {
		return false;			// unbound, or an abstract address
	}

	size_t len = 0;
	while ((len < room) && (from->sun_path[len] != '\0')) {
		len++;
	}
	if (len < NET_SUFFIX_LEN) {
		return false;
	}

	return memcmp(&from->sun_path[len - NET_SUFFIX_LEN], GUI_SIM_FEED_SUFFIX, NET_SUFFIX_LEN) == 0;
}


/* Public functions ----------------------------------------------------------*/
bool gui_net_open(gui_net_t* net, const char* path) {
	net->fd = -1;
	net->path[0] = '\0';

	size_t len = strlen(path);
	if ((len == 0u) || (len >= (size_t)GUI_NET_PATH_MAX)) {
		return false;
	}

	// A stale socket file left by a front end that did not close is removed, but only when it is
	// a socket of this user: anything else at the path is someone else's, and is left alone
	struct stat st;
	if (lstat(path, &st) == 0) {
		if ((S_ISSOCK(st.st_mode) == 0) || (st.st_uid != geteuid())) {
			return false;
		}
		(void)unlink(path);
	}

	int fd = socket(AF_UNIX, SOCK_DGRAM, 0);
	if (fd < 0) {
		return false;
	}

	struct sockaddr_un addr = {0};
	addr.sun_family = AF_UNIX;
	(void)memcpy(addr.sun_path, path, len + 1u);

	// Created owner-only (0600), so only this user's processes can send to the front end. The
	// process is single-threaded here, so changing the umask around bind() is safe.
	mode_t old_mask = umask(0077);
	int bound = bind(fd, (const struct sockaddr*)&addr, (socklen_t)sizeof(addr));
	(void)umask(old_mask);
	if (bound != 0) {
		(void)close(fd);
		return false;
	}

	int flags = fcntl(fd, F_GETFL, 0);
	if ((flags < 0) || (fcntl(fd, F_SETFL, flags | O_NONBLOCK) != 0)) {
		(void)close(fd);
		(void)unlink(path);
		return false;
	}

	net->fd = fd;
	(void)memcpy(net->path, path, len + 1u);
	return true;
}

void gui_net_close(gui_net_t* net) {
	if (net->fd >= 0) {
		(void)close(net->fd);
	}
	if (net->path[0] != '\0') {
		(void)unlink(net->path);
	}

	net->fd = -1;
	net->path[0] = '\0';
}

int32_t gui_net_poll(gui_net_t* net, gui_store_t* store, gui_link_t* link, uint32_t now_ms) {
	int32_t accepted = 0;

	if (net->fd < 0) {
		return 0;
	}

	for (int32_t i = 0; i < NET_MAX_PER_POLL; i++) {
		struct sockaddr_un from = {0};
		socklen_t from_len = (socklen_t)sizeof(from);

		// MSG_TRUNC: Linux returns the real length, so an oversized datagram can be told apart
		ssize_t n = recvfrom(net->fd, net_buf, sizeof(net_buf), MSG_TRUNC,
			(struct sockaddr*)&from, &from_len);
		if (n < 0) {
			if (errno == EINTR) {
				continue;
			}
			break;				// EAGAIN: nothing more pending (or an error: try next frame)
		}
		if ((size_t)n > sizeof(net_buf)) {
			continue;			// truncated: discarded whole
		}

		gui_header_t header = {0};
		if (gui_derive_apply(store, net_buf, (size_t)n, &header) == GUI_PROTOCOL_OK) {
			gui_link_packet(link, header.tick, net_from_sim(&from, from_len), now_ms);
			accepted++;
		}
	}

	return accepted;
}

uint32_t gui_net_now_ms(void) {
	struct timespec ts = {0};

	(void)clock_gettime(CLOCK_MONOTONIC, &ts);

	uint64_t ms = ((uint64_t)ts.tv_sec * 1000u) + ((uint64_t)ts.tv_nsec / 1000000u);
	return (uint32_t)(ms & 0xFFFFFFFFu);
}
