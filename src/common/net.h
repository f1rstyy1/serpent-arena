/**
 * @file net.h
 * @brief Thin, error-checked wrapper around POSIX TCP sockets.
 *
 * The wrapper hides the classic socket pitfalls behind small functions:
 *  - partial send()/recv() are looped until complete,
 *  - every blocking operation has an *overall* deadline, so a peer that
 *    trickles one byte at a time cannot hold a thread hostage (a plain
 *    SO_RCVTIMEO only bounds each individual recv() call),
 *  - EINTR is reported as SA_ERR_INTERRUPTED so Ctrl-C always gets through,
 *  - SIGPIPE is suppressed per-socket/per-call where the OS allows it,
 *  - errors map to distinct statuses (timeout, closed, refused, ...).
 */
#ifndef SA_COMMON_NET_H
#define SA_COMMON_NET_H

#include "common/protocol.h"
#include "common/status.h"

#include <stddef.h>
#include <stdint.h>

/**
 * Creates a non-blocking listening TCP socket (non-blocking so a connection
 * that is reset between poll() and accept() cannot block the accept loop).
 * @p host may be NULL for "any address".
 */
SA_NODISCARD sa_status sa_net_listen(const char *host, uint16_t port, int *out_fd);

/**
 * Connects to @p host:@p port (IPv4 or IPv6) within @p timeout_ms.
 * @return SA_OK, SA_ERR_RESOLVE, SA_ERR_REFUSED, SA_ERR_TIMEOUT,
 *         SA_ERR_INTERRUPTED or SA_ERR_IO.
 */
SA_NODISCARD sa_status sa_net_connect(const char *host, uint16_t port, int timeout_ms,
                                      int *out_fd);

/**
 * Applies the standard options for a game connection: blocking mode,
 * TCP_NODELAY (low latency for tiny packets), SIGPIPE suppression and a
 * per-call send/receive timeout as a last line of defence.
 */
SA_NODISCARD sa_status sa_net_configure_stream(int fd, int timeout_ms);

/** Port a socket is bound to (useful after binding port 0 in tests). */
SA_NODISCARD sa_status sa_net_local_port(int fd, uint16_t *out_port);

/** Waits until @p fd is readable: SA_OK, SA_ERR_TIMEOUT, SA_ERR_INTERRUPTED or SA_ERR_IO. */
SA_NODISCARD sa_status sa_net_wait_readable(int fd, int timeout_ms);

/** Sends all bytes (blocking, bounded by the socket's SO_SNDTIMEO). */
SA_NODISCARD sa_status sa_net_send_all(int fd, const void *data, size_t length);

/** Switches O_NONBLOCK on or off. */
SA_NODISCARD sa_status sa_net_set_nonblocking(int fd, bool enable);

/**
 * Sends all bytes *without ever blocking*. If the socket buffer is full the
 * function returns SA_ERR_TIMEOUT; a prefix of the data may then already be
 * queued, so the stream is no longer frame-aligned and the caller must drop
 * the connection. Used by the server's broadcast, which must never stall.
 *
 * @pre @p fd is in non-blocking mode (sa_net_set_nonblocking). We do not
 * rely on MSG_DONTWAIT alone: on some macOS versions it is ignored for
 * blocking sockets (found by test_try_send_never_blocks_on_full_buffer).
 */
SA_NODISCARD sa_status sa_net_try_send_all(int fd, const void *data, size_t length);

/** Receives exactly @p length bytes within @p timeout_ms in total. */
SA_NODISCARD sa_status sa_net_recv_all(int fd, void *data, size_t length, int timeout_ms);

/**
 * Receives one complete frame within @p timeout_ms in total. The header is
 * validated before the payload is read, so an oversized or foreign frame is
 * rejected (SA_ERR_TOO_LARGE / SA_ERR_VERSION / SA_ERR_PROTOCOL) without
 * buffering it.
 * @param payload buffer of @p capacity bytes (SA_MAX_PAYLOAD is always enough;
 *        a smaller capacity enforces a tighter per-message limit)
 */
SA_NODISCARD sa_status sa_net_recv_frame(int fd, sa_frame_header *header, uint8_t *payload,
                                         size_t capacity, int timeout_ms);

/** Closes *@p fd if open and sets it to -1 (idempotent). */
void sa_net_close(int *fd);

#endif /* SA_COMMON_NET_H */
