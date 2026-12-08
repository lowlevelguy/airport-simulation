#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "gui_link.h"
#include "gui_store.h"


/**
 * The receiving end of the wire (docs/gui/plan.md, section 6): an AF_UNIX SOCK_DGRAM socket
 * that the front end binds, read without blocking once per frame on the main thread, so the
 * store needs no lock. Each datagram goes to gui_store_apply() and, when accepted, to
 * gui_link_packet().
 *
 * The synthetic feed binds its own sending socket to the front end's path plus
 * GUI_SIM_FEED_SUFFIX; the real back end sends from an unbound socket. The sender's address,
 * which recvfrom() reports, is how the front end tells the two apart without touching the wire.
 */

/* Constants -------------------------------------------------------------------------------------*/
#define GUI_SOCKET_PATH			"/tmp/airport_gui.sock"	// default; the back end must agree
#define GUI_SIM_FEED_SUFFIX		".simfeed"
#define GUI_NET_PATH_MAX		108		// sizeof(sockaddr_un.sun_path) on Linux
#define GUI_NET_BUF				65536	// largest datagram read; longer ones are discarded


/* Types -----------------------------------------------------------------------------------------*/
typedef struct {
	int fd;						// -1 when closed
	char path[GUI_NET_PATH_MAX];
} gui_net_t;


/* Function prototypes----------------------------------------------------------------------------*/
/**
 * @brief Binds the socket, removing a stale socket file at the path first.
 *
 * @param net: the receiver
 * @param path: the socket path (shorter than GUI_NET_PATH_MAX)
 *
 * @return true on success
 */
bool gui_net_open(gui_net_t* net, const char* path);

/**
 * @brief Closes the socket and removes its file.
 *
 * @param net: the receiver
 */
void gui_net_close(gui_net_t* net);

/**
 * @brief Reads every pending datagram without blocking and applies it.
 *
 * @param net: the receiver
 * @param store: the store to update
 * @param link: the link to tell about accepted packets
 * @param now_ms: real time in milliseconds (gui_net_now_ms())
 *
 * @return the number of datagrams accepted
 */
int32_t gui_net_poll(gui_net_t* net, gui_store_t* store, gui_link_t* link, uint32_t now_ms);

/**
 * @brief Monotonic real time.
 *
 * @return milliseconds since an arbitrary start, wrapping at 2^32
 */
uint32_t gui_net_now_ms(void);
