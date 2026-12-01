#include "client/client.h"

#include "client/bot.h"
#include "client/input.h"
#include "client/render.h"
#include "client/session.h"
#include "client/terminal.h"
#include "common/net.h"
#include "common/protocol.h"

#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

enum {
    CONNECT_TIMEOUT_MS = 5000,
    HANDSHAKE_TIMEOUT_MS = 5000,
    BOT_REFRESH_ITERATIONS = 16, /* ~0.5 s at INPUT_POLL_MS */
    IO_TIMEOUT_MS = 2000,
    RECV_POLL_MS = 100,
    INPUT_POLL_MS = 30,
    KEY_BUFFER = 64,
    STATUS_LINE_LEN = 128,
    NO_DIRECTION = -1
};

typedef struct client_session {
    const sa_client_config *config;
    int fd;
    uint8_t self_id;
    atomic_bool running;
    atomic_int bot_direction; /* written by receiver, read by main thread */
    sa_status receiver_status;     /* written by receiver, read after join */
    sa_client_result result;       /* written by receiver, read after join */
    sa_snapshot snapshot;          /* receiver-thread private */
    char render_buffer[SA_RENDER_BUFFER_SIZE]; /* receiver-thread private */
} client_session;

static bool stop_requested(const client_session *session)
{
    const volatile sig_atomic_t *flag = session->config->stop_flag;
    return flag != NULL && *flag != 0;
}

static void write_stdout(const char *data, size_t length)
{
    while (length > 0) {
        const ssize_t written = write(STDOUT_FILENO, data, length);
        if (written <= 0) {
            return; /* rendering is best effort */
        }
        data += written;
        length -= (size_t)written;
    }
}

static sa_status send_frame(int fd, const uint8_t *frame, size_t length)
{
    return sa_net_send_all(fd, frame, length);
}

static sa_status send_direction(int fd, sa_direction direction)
{
    const sa_msg_input msg = {direction};
    uint8_t frame[SA_FRAME_HEADER_SIZE + 1];
    size_t length = 0;
    const sa_status status = sa_encode_input(&msg, frame, sizeof frame, &length);
    return status == SA_OK ? send_frame(fd, frame, length) : status;
}

static void send_bye(int fd)
{
    uint8_t frame[SA_FRAME_HEADER_SIZE];
    size_t length = 0;
    if (sa_encode_bye(frame, sizeof frame, &length) == SA_OK) {
        (void)send_frame(fd, frame, length); /* best effort on the way out */
    }
}

/* Sends HELLO and waits for WELCOME/REJECT (shared logic lives in session.c). */
static sa_status join(client_session *session)
{
    sa_msg_welcome welcome;
    sa_reject_reason reason = SA_REJECT_PROTOCOL;
    const sa_status status = sa_client_handshake(session->fd, session->config->name,
                                                 HANDSHAKE_TIMEOUT_MS, &welcome, &reason);
    if (status == SA_ERR_REJECTED) {
        fprintf(stderr, "server rejected us: %s\n", sa_reject_reason_str(reason));
    }
    if (status != SA_OK) {
        return status;
    }
    session->self_id = welcome.player_id;
    session->result.player_id = welcome.player_id;
    return SA_OK;
}

static void handle_snapshot(client_session *session)
{
    const sa_snapshot *snap = &session->snapshot;
    for (size_t i = 0; i < snap->player_count; ++i) {
        if (snap->players[i].id == session->self_id) {
            session->result.final_score = snap->players[i].score;
        }
    }

    if (session->config->bot) {
        const int previous = atomic_load(&session->bot_direction);
        const sa_direction current =
            previous == NO_DIRECTION ? SA_DIR_RIGHT : (sa_direction)previous;
        atomic_store(&session->bot_direction, (int)sa_bot_choose(snap, session->self_id, current));
    }

    if (session->config->render) {
        char status_line[STATUS_LINE_LEN];
        snprintf(status_line, sizeof status_line, "%s | move: WASD / arrows / hjkl | quit: q",
                 session->config->bot ? "bot mode" : "you are '>'");
        const sa_render_options options = {session->self_id, session->config->use_color,
                                           status_line};
        const size_t length = sa_render_snapshot(snap, &options, session->render_buffer,
                                                 sizeof session->render_buffer);
        write_stdout(session->render_buffer, length);
    }
}

static void *receiver_main(void *arg)
{
    client_session *session = arg;
    uint8_t payload[SA_MAX_PAYLOAD];
    sa_status status = SA_OK;

    while (atomic_load(&session->running)) {
        status = sa_net_wait_readable(session->fd, RECV_POLL_MS);
        if (status == SA_ERR_TIMEOUT || status == SA_ERR_INTERRUPTED) {
            status = SA_OK; /* re-check `running` (Ctrl-C is handled by main) */
            continue;
        }
        sa_frame_header header;
        if (status == SA_OK) {
            status = sa_net_recv_frame(session->fd, &header, payload, sizeof payload,
                                       IO_TIMEOUT_MS);
        }
        if (status == SA_OK && header.type != SA_MSG_STATE) {
            status = SA_ERR_PROTOCOL;
        }
        if (status == SA_OK) {
            status = sa_decode_state(payload, header.length, &session->snapshot);
        }
        if (status != SA_OK) {
            break;
        }

        handle_snapshot(session);
        ++session->result.frames_received;
        const uint32_t max_frames = session->config->max_frames;
        if (max_frames != 0 && session->result.frames_received >= max_frames) {
            break;
        }
    }

    /* If the main thread asked us to stop, the socket error is expected. */
    session->receiver_status = atomic_load(&session->running) ? status : SA_OK;
    atomic_store(&session->running, false);
    return NULL;
}

/* Main-thread loop: keyboard (when interactive) and bot steering. */
static void input_loop(client_session *session, bool interactive)
{
    int last_sent = NO_DIRECTION;
    unsigned iterations = 0;
    unsigned char keys[KEY_BUFFER];

    while (atomic_load(&session->running) && !stop_requested(session)) {
        if (interactive) {
            if (sa_net_wait_readable(STDIN_FILENO, INPUT_POLL_MS) == SA_OK) {
                const ssize_t count = read(STDIN_FILENO, keys, sizeof keys);
                if (count == 0 || (count < 0 && errno != EINTR && errno != EAGAIN)) {
                    return; /* stdin closed or broken: leave instead of spinning */
                }
                size_t offset = 0;
                while (count > 0 && offset < (size_t)count) {
                    const sa_input_event event = sa_input_parse(keys + offset, (size_t)count - offset);
                    offset += event.consumed;
                    if (event.action == SA_ACTION_QUIT) {
                        return;
                    }
                    if (event.action == SA_ACTION_MOVE && !session->config->bot &&
                        send_direction(session->fd, event.direction) != SA_OK) {
                        return;
                    }
                }
            }
        } else {
            const struct timespec pause = {0, (long)INPUT_POLL_MS * 1000000L};
            nanosleep(&pause, NULL);
        }

        if (session->config->bot) {
            /* Re-send periodically even if unchanged: after a respawn the
             * server resets our heading, so "already sent" may be stale. */
            const bool refresh = ++iterations % BOT_REFRESH_ITERATIONS == 0;
            const int wanted = atomic_load(&session->bot_direction);
            if (wanted != NO_DIRECTION && (wanted != last_sent || refresh)) {
                if (send_direction(session->fd, (sa_direction)wanted) != SA_OK) {
                    return;
                }
                last_sent = wanted;
            }
        }
    }
}

sa_status sa_client_run(const sa_client_config *config, sa_client_result *result)
{
    if (result != NULL) {
        memset(result, 0, sizeof *result);
    }
    if (config == NULL || config->host == NULL) {
        return SA_ERR_INVALID_ARG;
    }

    client_session *session = calloc(1, sizeof *session);
    if (session == NULL) {
        return SA_ERR_RESOURCE;
    }
    session->config = config;
    session->fd = -1;
    atomic_init(&session->running, true);
    atomic_init(&session->bot_direction, NO_DIRECTION);

    sa_status status =
        sa_net_connect(config->host, config->port, CONNECT_TIMEOUT_MS, &session->fd);
    if (status == SA_OK) {
        status = sa_net_configure_stream(session->fd, IO_TIMEOUT_MS);
    }
    if (status == SA_OK) {
        status = join(session);
    }
    if (status != SA_OK) {
        sa_net_close(&session->fd);
        free(session);
        return status;
    }

    sa_terminal terminal = {0};
    const bool interactive = config->render && sa_terminal_enter(&terminal, STDIN_FILENO) == SA_OK;

    pthread_t receiver;
    if (pthread_create(&receiver, NULL, receiver_main, session) != 0) {
        sa_terminal_restore(&terminal);
        sa_net_close(&session->fd);
        free(session);
        return SA_ERR_RESOURCE;
    }

    input_loop(session, interactive);

    /* Orderly shutdown: tell the server, then wake the receiver. */
    atomic_store(&session->running, false);
    send_bye(session->fd);
    (void)shutdown(session->fd, SHUT_RDWR);
    pthread_join(receiver, NULL);
    sa_terminal_restore(&terminal);

    status = session->receiver_status;
    if (result != NULL) {
        *result = session->result;
    }
    sa_net_close(&session->fd);
    free(session);
    return status;
}
