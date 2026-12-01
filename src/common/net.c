#include "common/net.h"

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

enum { SA_LISTEN_BACKLOG = 16, SA_PORT_STR_LEN = 8, SA_MS_PER_SEC = 1000, SA_US_PER_MS = 1000,
       SA_NS_PER_MS = 1000000 };

/* Linux suppresses SIGPIPE per call; BSD/macOS per socket (SO_NOSIGPIPE). */
#if defined(MSG_NOSIGNAL)
#define SA_SEND_FLAGS MSG_NOSIGNAL
#else
#define SA_SEND_FLAGS 0
#endif

/* ------------------------------------------------------------------------ */
/* Helpers                                                                   */
/* ------------------------------------------------------------------------ */

static long long monotonic_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * SA_MS_PER_SEC + ts.tv_nsec / SA_NS_PER_MS;
}

/* Milliseconds left until @p deadline, clamped to [0, INT_MAX-ish]. */
static int remaining_ms(long long deadline)
{
    const long long left = deadline - monotonic_ms();
    if (left <= 0) {
        return 0;
    }
    return left > 0x7FFFFFFF ? 0x7FFFFFFF : (int)left;
}

static bool is_would_block(int err)
{
    return err == EAGAIN || err == EWOULDBLOCK;
}

sa_status sa_net_set_nonblocking(int fd, bool enable)
{
    if (fd < 0) {
        return SA_ERR_INVALID_ARG;
    }
    const int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) {
        return SA_ERR_IO;
    }
    const int wanted = enable ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK);
    if (wanted != flags && fcntl(fd, F_SETFL, wanted) != 0) {
        return SA_ERR_IO;
    }
    return SA_OK;
}

/* Waits for @p events on @p fd for at most @p timeout_ms. */
static sa_status wait_for(int fd, short events, int timeout_ms)
{
    struct pollfd pfd;
    pfd.fd = fd;
    pfd.events = events;
    pfd.revents = 0;
    const int rc = poll(&pfd, 1, timeout_ms);
    if (rc > 0) {
        /* POLLHUP/POLLERR count as "ready": the next call reports why. */
        return SA_OK;
    }
    if (rc == 0) {
        return SA_ERR_TIMEOUT;
    }
    return errno == EINTR ? SA_ERR_INTERRUPTED : SA_ERR_IO;
}

static sa_status resolve(const char *host, uint16_t port, bool passive, struct addrinfo **out)
{
    char port_text[SA_PORT_STR_LEN];
    snprintf(port_text, sizeof port_text, "%u", (unsigned)port);

    struct addrinfo hints;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = passive ? AI_PASSIVE : 0;

    return getaddrinfo(host, port_text, &hints, out) == 0 ? SA_OK : SA_ERR_RESOLVE;
}

/* ------------------------------------------------------------------------ */
/* Connection set-up                                                         */
/* ------------------------------------------------------------------------ */

sa_status sa_net_listen(const char *host, uint16_t port, int *out_fd)
{
    if (out_fd == NULL) {
        return SA_ERR_INVALID_ARG;
    }
    struct addrinfo *list = NULL;
    sa_status status = resolve(host, port, true, &list);
    if (status != SA_OK) {
        return status;
    }

    status = SA_ERR_IO;
    for (const struct addrinfo *ai = list; ai != NULL; ai = ai->ai_next) {
        int fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) {
            continue;
        }
        const int enable = 1;
        /* Allow quick restarts while old connections sit in TIME_WAIT. */
        (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &enable, sizeof enable);
        if (bind(fd, ai->ai_addr, ai->ai_addrlen) == 0 && listen(fd, SA_LISTEN_BACKLOG) == 0 &&
            sa_net_set_nonblocking(fd, true) == SA_OK) {
            *out_fd = fd;
            status = SA_OK;
            break;
        }
        sa_net_close(&fd);
    }
    freeaddrinfo(list);
    return status;
}

/* Non-blocking connect with a deadline. Retrying connect() after EINTR is
 * wrong for TCP (the attempt continues in the background), so we poll for
 * writability and read the outcome from SO_ERROR instead. */
static sa_status connect_one(const struct addrinfo *ai, long long deadline, int *out_fd)
{
    int fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
    if (fd < 0) {
        return SA_ERR_IO;
    }
    sa_status status = sa_net_set_nonblocking(fd, true);
    if (status == SA_OK && connect(fd, ai->ai_addr, ai->ai_addrlen) != 0) {
        if (errno == EINPROGRESS || errno == EINTR) {
            status = wait_for(fd, POLLOUT, remaining_ms(deadline));
            int err = 0;
            socklen_t len = sizeof err;
            if (status == SA_OK &&
                (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) != 0 || err != 0)) {
                status = err == ECONNREFUSED ? SA_ERR_REFUSED : SA_ERR_IO;
            }
        } else {
            status = errno == ECONNREFUSED ? SA_ERR_REFUSED : SA_ERR_IO;
        }
    }
    if (status == SA_OK) {
        status = sa_net_set_nonblocking(fd, false);
    }
    if (status != SA_OK) {
        sa_net_close(&fd);
        return status;
    }
    *out_fd = fd;
    return SA_OK;
}

sa_status sa_net_connect(const char *host, uint16_t port, int timeout_ms, int *out_fd)
{
    if (host == NULL || out_fd == NULL || timeout_ms < 0) {
        return SA_ERR_INVALID_ARG;
    }
    struct addrinfo *list = NULL;
    sa_status status = resolve(host, port, false, &list);
    if (status != SA_OK) {
        return status;
    }

    const long long deadline = monotonic_ms() + timeout_ms;
    status = SA_ERR_IO;
    for (const struct addrinfo *ai = list; ai != NULL; ai = ai->ai_next) {
        status = connect_one(ai, deadline, out_fd);
        /* Try the next address (e.g. IPv4 after IPv6) unless the user gave
         * up or we ran out of time. */
        if (status == SA_OK || status == SA_ERR_INTERRUPTED || status == SA_ERR_TIMEOUT) {
            break;
        }
    }
    freeaddrinfo(list);
    return status;
}

static struct timeval ms_to_timeval(int timeout_ms)
{
    struct timeval tv;
    tv.tv_sec = timeout_ms / SA_MS_PER_SEC;
    tv.tv_usec = (timeout_ms % SA_MS_PER_SEC) * SA_US_PER_MS;
    return tv;
}

sa_status sa_net_configure_stream(int fd, int timeout_ms)
{
    if (fd < 0 || timeout_ms < 0) {
        return SA_ERR_INVALID_ARG;
    }
    /* On BSD/macOS accepted sockets inherit O_NONBLOCK from the listener. */
    if (sa_net_set_nonblocking(fd, false) != SA_OK) {
        return SA_ERR_IO;
    }
    const int enable = 1;
    if (setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &enable, sizeof enable) != 0) {
        return SA_ERR_IO;
    }
#if defined(SO_NOSIGPIPE)
    if (setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &enable, sizeof enable) != 0) {
        return SA_ERR_IO;
    }
#endif
    const struct timeval tv = ms_to_timeval(timeout_ms);
    if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv) != 0 ||
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv) != 0) {
        return SA_ERR_IO;
    }
    return SA_OK;
}

sa_status sa_net_local_port(int fd, uint16_t *out_port)
{
    if (fd < 0 || out_port == NULL) {
        return SA_ERR_INVALID_ARG;
    }
    struct sockaddr_storage addr;
    socklen_t addr_len = sizeof addr;
    if (getsockname(fd, (struct sockaddr *)&addr, &addr_len) != 0) {
        return SA_ERR_IO;
    }
    if (addr.ss_family == AF_INET) {
        const struct sockaddr_in *v4 = (const struct sockaddr_in *)&addr;
        *out_port = ntohs(v4->sin_port);
        return SA_OK;
    }
    if (addr.ss_family == AF_INET6) {
        const struct sockaddr_in6 *v6 = (const struct sockaddr_in6 *)&addr;
        *out_port = ntohs(v6->sin6_port);
        return SA_OK;
    }
    return SA_ERR_IO;
}

sa_status sa_net_wait_readable(int fd, int timeout_ms)
{
    if (fd < 0) {
        return SA_ERR_INVALID_ARG;
    }
    return wait_for(fd, POLLIN, timeout_ms);
}

/* ------------------------------------------------------------------------ */
/* Data transfer                                                             */
/* ------------------------------------------------------------------------ */

static sa_status send_loop(int fd, const void *data, size_t length, int flags)
{
    if (fd < 0 || (data == NULL && length > 0)) {
        return SA_ERR_INVALID_ARG;
    }
    const uint8_t *cursor = data;
    size_t left = length;
    while (left > 0) {
        const ssize_t sent = send(fd, cursor, left, flags);
        if (sent < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (is_would_block(errno)) {
                return SA_ERR_TIMEOUT;
            }
            return (errno == EPIPE || errno == ECONNRESET) ? SA_ERR_CLOSED : SA_ERR_IO;
        }
        cursor += sent;
        left -= (size_t)sent;
    }
    return SA_OK;
}

sa_status sa_net_send_all(int fd, const void *data, size_t length)
{
    return send_loop(fd, data, length, SA_SEND_FLAGS);
}

sa_status sa_net_try_send_all(int fd, const void *data, size_t length)
{
#if defined(MSG_DONTWAIT)
    return send_loop(fd, data, length, SA_SEND_FLAGS | MSG_DONTWAIT);
#else
    return send_loop(fd, data, length, SA_SEND_FLAGS); /* bounded by SO_SNDTIMEO */
#endif
}

sa_status sa_net_recv_all(int fd, void *data, size_t length, int timeout_ms)
{
    if (fd < 0 || (data == NULL && length > 0) || timeout_ms < 0) {
        return SA_ERR_INVALID_ARG;
    }
    const long long deadline = monotonic_ms() + timeout_ms;
    uint8_t *cursor = data;
    size_t left = length;
    while (left > 0) {
        /* One deadline for the whole buffer: trickling bytes cannot extend it. */
        const int wait = remaining_ms(deadline);
        if (wait == 0) {
            return SA_ERR_TIMEOUT;
        }
        const sa_status ready = wait_for(fd, POLLIN, wait);
        if (ready != SA_OK) {
            return ready;
        }
        const ssize_t got = recv(fd, cursor, left, 0);
        if (got == 0) {
            return SA_ERR_CLOSED;
        }
        if (got < 0) {
            if (errno == EINTR) {
                return SA_ERR_INTERRUPTED;
            }
            if (is_would_block(errno)) {
                continue; /* spurious wake-up; the deadline still applies */
            }
            return errno == ECONNRESET ? SA_ERR_CLOSED : SA_ERR_IO;
        }
        cursor += got;
        left -= (size_t)got;
    }
    return SA_OK;
}

sa_status sa_net_recv_frame(int fd, sa_frame_header *header, uint8_t *payload, size_t capacity,
                            int timeout_ms)
{
    if (header == NULL || (payload == NULL && capacity > 0) || timeout_ms < 0) {
        return SA_ERR_INVALID_ARG;
    }
    const long long deadline = monotonic_ms() + timeout_ms;
    uint8_t raw[SA_FRAME_HEADER_SIZE];
    sa_status status = sa_net_recv_all(fd, raw, sizeof raw, timeout_ms);
    if (status != SA_OK) {
        return status;
    }
    status = sa_frame_header_decode(raw, header);
    if (status != SA_OK) {
        return status;
    }
    if (header->length > capacity) {
        return SA_ERR_TOO_LARGE;
    }
    if (header->length == 0) {
        return SA_OK;
    }
    const int left = remaining_ms(deadline);
    return left == 0 ? SA_ERR_TIMEOUT : sa_net_recv_all(fd, payload, header->length, left);
}

void sa_net_close(int *fd)
{
    if (fd != NULL && *fd >= 0) {
        (void)close(*fd);
        *fd = -1;
    }
}
