/**
 * @file host.h
 * @brief "Host game" for the GUI: an in-process server plus optional bots.
 *
 * Hosting from the GUI must not require a second terminal, so the server
 * library runs on a background thread of the GUI process itself. Other
 * players connect to this machine's LAN address (sa_lan_addresses()).
 *
 * This module has no graphics dependency and is unit-tested.
 */
#ifndef SA_GUI_HOST_H
#define SA_GUI_HOST_H

#include "common/status.h"
#include "common/types.h"

#include <stddef.h>
#include <stdint.h>

enum {
    SA_ADDR_BUF = 46, /**< Fits any textual IPv4/IPv6 address (INET6_ADDRSTRLEN). */
    SA_HOST_MAX_BOTS = SA_MAX_PLAYERS - 1 /**< Always leave a seat for the host. */
};

typedef struct sa_host sa_host;

/**
 * Starts a server listening on all interfaces at @p port (0 = any free port).
 * @return SA_ERR_IO if the port is already in use, or another server error.
 */
SA_NODISCARD sa_status sa_host_start(uint16_t port, sa_host **out);

/** Port the server actually listens on. */
uint16_t sa_host_port(const sa_host *host);

/** Adds an autopilot player. SA_ERR_FULL once SA_HOST_MAX_BOTS are running. */
SA_NODISCARD sa_status sa_host_add_bot(sa_host *host);

/** Number of bots started so far. */
size_t sa_host_bot_count(const sa_host *host);

/** Stops the bots and the server, waits for their threads and frees @p host. */
void sa_host_stop(sa_host *host);

/**
 * Lists this machine's IPv4 addresses that other computers can reach
 * (loopback and link-local addresses are skipped; private LAN ranges such
 * as 192.168.x.x come first).
 * @return number of addresses written to @p out (at most @p max).
 */
size_t sa_lan_addresses(char out[][SA_ADDR_BUF], size_t max);

#endif /* SA_GUI_HOST_H */
