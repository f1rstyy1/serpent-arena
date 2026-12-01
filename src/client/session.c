#include "client/session.h"

#include "common/net.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>

enum {
    SESSION_CONNECT_TIMEOUT_MS = 5000,
    SESSION_HANDSHAKE_TIMEOUT_MS = 5000,
    SESSION_IO_TIMEOUT_MS = 2000,
    SESSION_POLL_MS = 50,
    SESSION_HOST_BUF = 256
};

struct sa_session {
    /* Immutable after sa_session_start(). */
    char host[SESSION_HOST_BUF];
    char name[SA_NAME_BUF];
    uint16_t port;

    atomic_int refs;   /* caller + network thread; last one frees */
    atomic_bool stop;  /* set by sa_session_close() */
    atomic_int state;  /* sa_session_state; PLAYING publishes `fd` */
    int fd;            /* written by the thread before state becomes PLAYING */

    pthread_mutex_t lock; /* protects everything below */
    sa_session_info info;
    sa_snapshot snapshot;
    uint32_t seq;
};

/* ------------------------------------------------------------------------ */
/* Handshake (shared with the terminal client)                               */
/* ------------------------------------------------------------------------ */

sa_status sa_client_handshake(int fd, const char *name, int timeout_ms, sa_msg_welcome *welcome,
                              sa_reject_reason *reject_reason)
{
    if (name == NULL || welcome == NULL) {
        return SA_ERR_INVALID_ARG;
    }
    sa_msg_hello hello;
    sa_status status = sa_sanitize_name(name, strnlen(name, SA_NAME_BUF), hello.name);
    if (status != SA_OK) {
        return status;
    }

    uint8_t frame[SA_FRAME_HEADER_SIZE + SA_NAME_BUF + 1];
    size_t length = 0;
    status = sa_encode_hello(&hello, frame, sizeof frame, &length);
    if (status == SA_OK) {
        status = sa_net_send_all(fd, frame, length);
    }
    if (status != SA_OK) {
        return status;
    }

    /* A total deadline: a hostile server that trickles bytes cannot keep us waiting. */
    sa_frame_header header;
    uint8_t payload[SA_MAX_PAYLOAD];
    status = sa_net_recv_frame(fd, &header, payload, sizeof payload, timeout_ms);
    if (status != SA_OK) {
        return status;
    }
    if (header.type == SA_MSG_REJECT) {
        sa_msg_reject reject;
        if (reject_reason != NULL && sa_decode_reject(payload, header.length, &reject) == SA_OK) {
            *reject_reason = reject.reason;
        }
        return SA_ERR_REJECTED;
    }
    if (header.type != SA_MSG_WELCOME || sa_decode_welcome(payload, header.length, welcome) != SA_OK) {
        return SA_ERR_PROTOCOL;
    }
    return SA_OK;
}

/* ------------------------------------------------------------------------ */
/* Lifetime                                                                  */
/* ------------------------------------------------------------------------ */

static void session_release(sa_session *session)
{
    if (atomic_fetch_sub(&session->refs, 1) == 1) {
        sa_net_close(&session->fd);
        pthread_mutex_destroy(&session->lock);
        free(session);
    }
}

static void session_end(sa_session *session, sa_status status, sa_reject_reason reason)
{
    pthread_mutex_lock(&session->lock);
    session->info.state = SA_SESSION_ENDED;
    /* A stop requested by the user is a normal ending, not an error. */
    session->info.end_status = atomic_load(&session->stop) ? SA_OK : status;
    session->info.reject_reason = reason;
    pthread_mutex_unlock(&session->lock);
    atomic_store(&session->state, SA_SESSION_ENDED);
}

/* ------------------------------------------------------------------------ */
/* Network thread                                                            */
/* ------------------------------------------------------------------------ */

static sa_status connect_and_join(sa_session *session, sa_reject_reason *reason)
{
    int fd = -1;
    sa_status status =
        sa_net_connect(session->host, session->port, SESSION_CONNECT_TIMEOUT_MS, &fd);
    session->fd = fd; /* owned by the session from now on, closed on release */
    if (status == SA_OK) {
        status = sa_net_configure_stream(fd, SESSION_IO_TIMEOUT_MS);
    }
    sa_msg_welcome welcome;
    if (status == SA_OK && !atomic_load(&session->stop)) {
        status = sa_client_handshake(fd, session->name, SESSION_HANDSHAKE_TIMEOUT_MS, &welcome,
                                     reason);
    }
    if (status != SA_OK || atomic_load(&session->stop)) {
        return status;
    }

    pthread_mutex_lock(&session->lock);
    session->info.player_id = welcome.player_id;
    session->info.board_width = welcome.width;
    session->info.board_height = welcome.height;
    session->info.state = SA_SESSION_PLAYING;
    pthread_mutex_unlock(&session->lock);
    atomic_store(&session->state, SA_SESSION_PLAYING); /* publishes fd */
    return SA_OK;
}

static sa_status receive_loop(sa_session *session)
{
    static _Thread_local uint8_t payload[SA_MAX_PAYLOAD];
    static _Thread_local sa_snapshot incoming;

    while (!atomic_load(&session->stop)) {
        sa_status status = sa_net_wait_readable(session->fd, SESSION_POLL_MS);
        if (status == SA_ERR_TIMEOUT || status == SA_ERR_INTERRUPTED) {
            continue;
        }
        sa_frame_header header;
        if (status == SA_OK) {
            status = sa_net_recv_frame(session->fd, &header, payload, sizeof payload,
                                       SESSION_IO_TIMEOUT_MS);
        }
        if (status == SA_OK && header.type != SA_MSG_STATE) {
            status = SA_ERR_PROTOCOL;
        }
        if (status == SA_OK) {
            status = sa_decode_state(payload, header.length, &incoming);
        }
        if (status != SA_OK) {
            return status;
        }

        pthread_mutex_lock(&session->lock);
        session->snapshot = incoming;
        ++session->seq;
        pthread_mutex_unlock(&session->lock);
    }
    return SA_OK;
}

static void *session_thread(void *arg)
{
    sa_session *session = arg;
    sa_reject_reason reason = SA_REJECT_PROTOCOL;
    sa_status status = connect_and_join(session, &reason);
    if (status == SA_OK && !atomic_load(&session->stop)) {
        status = receive_loop(session);
    }
    session_end(session, status, reason);
    session_release(session);
    return NULL;
}

/* ------------------------------------------------------------------------ */
/* Public API                                                                */
/* ------------------------------------------------------------------------ */

sa_status sa_session_start(const char *host, uint16_t port, const char *name, sa_session **out)
{
    if (out == NULL) {
        return SA_ERR_INVALID_ARG;
    }
    *out = NULL;
    if (host == NULL || name == NULL || port == 0) {
        return SA_ERR_INVALID_ARG;
    }
    const size_t host_len = strnlen(host, SESSION_HOST_BUF);
    if (host_len == 0 || host_len >= SESSION_HOST_BUF) {
        return SA_ERR_INVALID_ARG;
    }

    sa_session *session = calloc(1, sizeof *session);
    if (session == NULL) {
        return SA_ERR_RESOURCE;
    }
    if (sa_sanitize_name(name, strnlen(name, SA_NAME_BUF), session->name) != SA_OK) {
        free(session);
        return SA_ERR_INVALID_ARG;
    }
    memcpy(session->host, host, host_len + 1);
    session->port = port;
    session->fd = -1;
    session->info.state = SA_SESSION_CONNECTING;
    session->info.end_status = SA_OK;
    atomic_init(&session->refs, 2);
    atomic_init(&session->stop, false);
    atomic_init(&session->state, SA_SESSION_CONNECTING);
    if (pthread_mutex_init(&session->lock, NULL) != 0) {
        free(session);
        return SA_ERR_RESOURCE;
    }

    /* Detached: sa_session_close() must never wait for a slow connect(). */
    pthread_attr_t attr;
    pthread_t thread;
    bool started = false;
    if (pthread_attr_init(&attr) == 0) {
        started = pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED) == 0 &&
                  pthread_create(&thread, &attr, session_thread, session) == 0;
        pthread_attr_destroy(&attr);
    }
    if (!started) {
        pthread_mutex_destroy(&session->lock);
        free(session);
        return SA_ERR_RESOURCE;
    }
    *out = session;
    return SA_OK;
}

sa_session_info sa_session_poll(sa_session *session)
{
    sa_session_info info;
    memset(&info, 0, sizeof info);
    if (session == NULL) {
        info.state = SA_SESSION_ENDED;
        info.end_status = SA_ERR_INVALID_ARG;
        return info;
    }
    pthread_mutex_lock(&session->lock);
    info = session->info;
    pthread_mutex_unlock(&session->lock);
    return info;
}

bool sa_session_latest(sa_session *session, sa_snapshot *out, uint32_t *seq)
{
    if (session == NULL || out == NULL || seq == NULL) {
        return false;
    }
    bool updated = false;
    pthread_mutex_lock(&session->lock);
    if (session->seq != *seq) {
        *out = session->snapshot;
        *seq = session->seq;
        updated = true;
    }
    pthread_mutex_unlock(&session->lock);
    return updated;
}

sa_status sa_session_steer(sa_session *session, sa_direction direction)
{
    if (session == NULL || !sa_direction_is_valid((int)direction)) {
        return SA_ERR_INVALID_ARG;
    }
    if (atomic_load(&session->state) != SA_SESSION_PLAYING) {
        return SA_ERR_CLOSED;
    }
    const sa_msg_input msg = {direction};
    uint8_t frame[SA_FRAME_HEADER_SIZE + 1];
    size_t length = 0;
    const sa_status status = sa_encode_input(&msg, frame, sizeof frame, &length);
    return status == SA_OK ? sa_net_send_all(session->fd, frame, length) : status;
}

void sa_session_close(sa_session *session)
{
    if (session == NULL) {
        return;
    }
    atomic_store(&session->stop, true);
    if (atomic_load(&session->state) == SA_SESSION_PLAYING) {
        uint8_t frame[SA_FRAME_HEADER_SIZE];
        size_t length = 0;
        if (sa_encode_bye(frame, sizeof frame, &length) == SA_OK) {
            SA_IGNORE(sa_net_send_all(session->fd, frame, length)); /* best effort */
        }
        (void)shutdown(session->fd, SHUT_RDWR); /* wakes the receiver at once */
    }
    session_release(session);
}

const char *sa_session_explain(const sa_session_info *info)
{
    if (info == NULL) {
        return "Unknown error.";
    }
    switch (info->end_status) {
    case SA_OK:
        return "Disconnected.";
    case SA_ERR_REFUSED:
        return "Nobody is hosting a game at that address and port. "
               "Ask the host to click 'Host game' first, and check the port.";
    case SA_ERR_TIMEOUT:
        return "The server did not answer. Check the address, make sure you are on the "
               "same network, and that the host's firewall allows the game.";
    case SA_ERR_RESOLVE:
        return "Unknown address. Type the host's IP, for example 192.168.1.23.";
    case SA_ERR_CLOSED:
        return "The server closed the connection (the host may have left the game).";
    case SA_ERR_VERSION:
        return "The server runs a different version of Serpent Arena.";
    case SA_ERR_REJECTED:
        switch (info->reject_reason) {
        case SA_REJECT_SERVER_FULL:
            return "The server is full (8 players). Try again later.";
        case SA_REJECT_BAD_NAME:
            return "The server did not accept that name. Try another one.";
        case SA_REJECT_VERSION:
            return "The server runs a different version of Serpent Arena.";
        case SA_REJECT_PROTOCOL:
        default:
            return "The server rejected the connection.";
        }
    case SA_ERR_INVALID_ARG:
        return "Please enter a name (1-15 characters), an address and a port.";
    default:
        return sa_status_str(info->end_status);
    }
}
