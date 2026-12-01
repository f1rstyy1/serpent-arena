#include "server/server.h"

#include "common/log.h"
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
    ACCEPT_POLL_MS = 200,  /* how often the accept loop re-checks `running` */
    CLIENT_POLL_MS = 200,  /* same for client threads */
    IO_TIMEOUT_MS = 1000,  /* deadline for a whole frame once it has started */
    ACCEPT_BACKOFF_MS = 100, /* pause when out of file descriptors */
    /* Largest payloads a client may legitimately send; anything bigger is
     * rejected before it is read. */
    HELLO_MAX_PAYLOAD = 1 + SA_MAX_NAME_LEN,
    CLIENT_MAX_PAYLOAD = 1,
    MAX_CONNECTIONS = SA_MAX_PLAYERS + SA_PENDING_SLOTS,
    NS_PER_MS = 1000000,
    NS_PER_SEC = 1000000000
};

typedef enum client_state {
    CLIENT_FREE = 0, /* slot unused */
    CLIENT_ACTIVE,   /* thread running */
    CLIENT_FINISHED  /* thread done, waiting to be joined and closed */
} client_state;

typedef struct client_slot {
    client_state state;
    int fd;
    pthread_t thread;
    bool in_game;        /* player exists in the simulation */
    bool receives_state; /* tick thread may send snapshots */
    uint8_t player_id;
    struct sa_server *server;
} client_slot;

struct sa_server {
    sa_server_config config;
    int listen_fd;
    uint16_t port;
    atomic_bool running;
    pthread_t tick_thread;
    bool tick_thread_started;

    /* Everything below is protected by `lock`. */
    pthread_mutex_t lock;
    sa_game game;
    client_slot clients[MAX_CONNECTIONS];
    sa_snapshot snapshot;        /* scratch space for the tick thread */
    uint8_t frame[SA_MAX_FRAME]; /* scratch space for the tick thread */
};

/* ------------------------------------------------------------------------ */
/* Helpers                                                                   */
/* ------------------------------------------------------------------------ */

static void send_reject(int fd, sa_reject_reason reason)
{
    const sa_msg_reject msg = {reason};
    uint8_t frame[SA_FRAME_HEADER_SIZE + 1];
    size_t length = 0;
    if (sa_encode_reject(&msg, frame, sizeof frame, &length) == SA_OK) {
        SA_IGNORE(sa_net_send_all(fd, frame, length)); /* best effort: we hang up anyway */
    }
}

static void build_snapshot(const sa_game *game, sa_snapshot *snap)
{
    snap->tick = game->tick;
    snap->width = game->width;
    snap->height = game->height;
    snap->food_count = game->food_count;
    memcpy(snap->food, game->food, sizeof snap->food);
    snap->player_count = 0;
    for (size_t i = 0; i < SA_MAX_PLAYERS; ++i) {
        const sa_snake *snake = &game->snakes[i];
        if (!snake->in_use) {
            continue;
        }
        sa_snapshot_player *player = &snap->players[snap->player_count++];
        player->id = snake->id;
        player->alive = snake->alive;
        player->score = snake->score;
        memcpy(player->name, snake->name, sizeof player->name);
        player->length = snake->length;
        memcpy(player->body, snake->body, (size_t)snake->length * sizeof snake->body[0]);
    }
}

static void timespec_add_ms(struct timespec *ts, long ms)
{
    ts->tv_nsec += ms * NS_PER_MS;
    while (ts->tv_nsec >= NS_PER_SEC) {
        ts->tv_nsec -= NS_PER_SEC;
        ++ts->tv_sec;
    }
}

/* Sleeps until the absolute CLOCK_MONOTONIC time @p deadline. Absolute
 * deadlines avoid drift: a slow tick does not delay all following ticks.
 * (macOS lacks clock_nanosleep, so we sleep the remaining relative time.) */
static void sleep_until(const struct timespec *deadline)
{
    for (;;) {
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        long long remaining = (long long)(deadline->tv_sec - now.tv_sec) * NS_PER_SEC +
                              (deadline->tv_nsec - now.tv_nsec);
        if (remaining <= 0) {
            return;
        }
        struct timespec rel = {(time_t)(remaining / NS_PER_SEC), (long)(remaining % NS_PER_SEC)};
        if (nanosleep(&rel, NULL) == 0) {
            return;
        }
        if (errno != EINTR) {
            return;
        }
    }
}

/* ------------------------------------------------------------------------ */
/* Tick thread                                                               */
/* ------------------------------------------------------------------------ */

/* Called with the lock held. Sends never block: a client whose socket buffer
 * (hundreds of KiB, i.e. many seconds of snapshots) is full has stopped
 * reading, so it is disconnected instead of stalling everybody else
 * (shutdown wakes its thread, which then cleans up). See docs/DESIGN.md. */
static void broadcast_locked(sa_server *server, size_t frame_length)
{
    for (size_t i = 0; i < MAX_CONNECTIONS; ++i) {
        client_slot *slot = &server->clients[i];
        if (slot->state != CLIENT_ACTIVE || !slot->receives_state) {
            continue;
        }
        const sa_status status = sa_net_try_send_all(slot->fd, server->frame, frame_length);
        if (status != SA_OK) {
            SA_LOG_WARN("dropping player %u: %s", (unsigned)slot->player_id,
                        sa_status_str(status));
            slot->receives_state = false;
            (void)shutdown(slot->fd, SHUT_RDWR);
        }
    }
}

static void *tick_thread_main(void *arg)
{
    sa_server *server = arg;
    struct timespec next;
    clock_gettime(CLOCK_MONOTONIC, &next);

    while (atomic_load(&server->running)) {
        timespec_add_ms(&next, server->config.tick_ms);
        /* If we fell behind (e.g. the machine was suspended), restart the
         * schedule from now instead of running a burst of catch-up ticks
         * that would make every snake jump several cells. */
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        if (now.tv_sec > next.tv_sec || (now.tv_sec == next.tv_sec && now.tv_nsec > next.tv_nsec)) {
            next = now;
        }
        sleep_until(&next);

        pthread_mutex_lock(&server->lock);
        sa_game_tick(&server->game);
        build_snapshot(&server->game, &server->snapshot);
        size_t length = 0;
        const sa_status status =
            sa_encode_state(&server->snapshot, server->frame, sizeof server->frame, &length);
        if (status == SA_OK) {
            broadcast_locked(server, length);
        } else {
            SA_LOG_ERROR("failed to encode snapshot: %s", sa_status_str(status));
        }
        pthread_mutex_unlock(&server->lock);
    }
    return NULL;
}

/* ------------------------------------------------------------------------ */
/* Client threads                                                            */
/* ------------------------------------------------------------------------ */

static sa_reject_reason reject_reason_for(sa_status status)
{
    switch (status) {
    case SA_ERR_VERSION:
        return SA_REJECT_VERSION;
    case SA_ERR_INVALID_ARG:
        return SA_REJECT_BAD_NAME;
    case SA_ERR_FULL:
        return SA_REJECT_SERVER_FULL;
    default:
        return SA_REJECT_PROTOCOL;
    }
}

/* Reads HELLO, adds the player and answers WELCOME. On failure the client
 * receives a REJECT with the reason (when the connection is still usable). */
static sa_status handshake(sa_server *server, client_slot *slot)
{
    /* One deadline for the whole HELLO frame and a tiny size cap: a client
     * trickling bytes cannot hold the slot for longer than the timeout. */
    sa_frame_header header;
    uint8_t payload[HELLO_MAX_PAYLOAD];
    sa_status status = sa_net_recv_frame(slot->fd, &header, payload, sizeof payload,
                                         server->config.handshake_timeout_ms);
    sa_msg_hello hello;
    if (status == SA_OK) {
        status = header.type == SA_MSG_HELLO ? sa_decode_hello(payload, header.length, &hello)
                                             : SA_ERR_PROTOCOL;
    }
    if (status != SA_OK) {
        if (status != SA_ERR_CLOSED && status != SA_ERR_TIMEOUT && status != SA_ERR_IO &&
            status != SA_ERR_INTERRUPTED) {
            send_reject(slot->fd, reject_reason_for(status));
        }
        return status;
    }

    pthread_mutex_lock(&server->lock);
    uint8_t player_id = 0;
    status = sa_game_add_player(&server->game, hello.name, &player_id);
    if (status == SA_OK) {
        const sa_msg_welcome welcome = {player_id, server->game.width, server->game.height,
                                        server->config.tick_ms};
        uint8_t frame[SA_FRAME_HEADER_SIZE + 8];
        size_t length = 0;
        status = sa_encode_welcome(&welcome, frame, sizeof frame, &length);
        if (status == SA_OK) {
            /* Sent under the lock: the tick thread also writes to this socket
             * and must not interleave a snapshot with the WELCOME frame. */
            status = sa_net_try_send_all(slot->fd, frame, length);
        }
        if (status == SA_OK) {
            slot->player_id = player_id;
            slot->in_game = true;
            slot->receives_state = true;
        } else {
            sa_game_remove_player(&server->game, player_id);
        }
    }
    pthread_mutex_unlock(&server->lock);

    if (status == SA_ERR_FULL) {
        send_reject(slot->fd, SA_REJECT_SERVER_FULL);
    } else if (status == SA_OK) {
        SA_LOG_INFO("player %u '%s' joined", (unsigned)player_id, hello.name);
    }
    return status;
}

static void input_loop(sa_server *server, client_slot *slot)
{
    uint8_t payload[CLIENT_MAX_PAYLOAD];
    while (atomic_load(&server->running)) {
        sa_status status = sa_net_wait_readable(slot->fd, CLIENT_POLL_MS);
        if (status == SA_ERR_TIMEOUT || status == SA_ERR_INTERRUPTED) {
            continue;
        }
        sa_frame_header header;
        if (status == SA_OK) {
            /* Once a frame has started it must complete within IO_TIMEOUT_MS. */
            status = sa_net_recv_frame(slot->fd, &header, payload, sizeof payload, IO_TIMEOUT_MS);
        }
        if (status != SA_OK) {
            if (status != SA_ERR_CLOSED) {
                SA_LOG_WARN("player %u: %s", (unsigned)slot->player_id, sa_status_str(status));
            }
            return;
        }

        if (header.type == SA_MSG_BYE) {
            return;
        }
        sa_msg_input input;
        if (header.type != SA_MSG_INPUT ||
            sa_decode_input(payload, header.length, &input) != SA_OK) {
            SA_LOG_WARN("player %u sent an invalid message, disconnecting",
                        (unsigned)slot->player_id);
            return;
        }
        pthread_mutex_lock(&server->lock);
        sa_game_set_direction(&server->game, slot->player_id, input.direction);
        pthread_mutex_unlock(&server->lock);
    }
}

static void *client_thread_main(void *arg)
{
    client_slot *slot = arg;
    sa_server *server = slot->server;

    if (handshake(server, slot) == SA_OK) {
        input_loop(server, slot);
    }

    pthread_mutex_lock(&server->lock);
    if (slot->in_game) {
        SA_LOG_INFO("player %u left", (unsigned)slot->player_id);
        sa_game_remove_player(&server->game, slot->player_id);
    }
    slot->in_game = false;
    slot->receives_state = false;
    slot->state = CLIENT_FINISHED;
    pthread_mutex_unlock(&server->lock);
    return NULL;
}

/* ------------------------------------------------------------------------ */
/* Accept loop                                                               */
/* ------------------------------------------------------------------------ */

/* Joins finished client threads and frees their slots. The descriptor is
 * closed only after the join, so no thread can ever use a recycled fd. */
static void reap_finished(sa_server *server)
{
    for (size_t i = 0; i < MAX_CONNECTIONS; ++i) {
        client_slot *slot = &server->clients[i];
        pthread_mutex_lock(&server->lock);
        const bool finished = slot->state == CLIENT_FINISHED;
        pthread_mutex_unlock(&server->lock);
        if (!finished) {
            continue;
        }
        pthread_join(slot->thread, NULL);
        pthread_mutex_lock(&server->lock);
        sa_net_close(&slot->fd);
        slot->state = CLIENT_FREE;
        pthread_mutex_unlock(&server->lock);
    }
}

static void accept_one(sa_server *server)
{
    int fd = accept(server->listen_fd, NULL, NULL);
    if (fd < 0) {
        if (errno == EMFILE || errno == ENFILE) {
            /* The pending connection keeps the listener readable, so without
             * a pause we would spin at 100% CPU until a descriptor frees up. */
            SA_LOG_WARN("out of file descriptors, pausing accept");
            const struct timespec pause = {0, (long)ACCEPT_BACKOFF_MS * NS_PER_MS};
            nanosleep(&pause, NULL);
        }
        return; /* EAGAIN (peer already gone), EINTR, ...: try again later */
    }
    /* Client sockets are non-blocking so the broadcast can never stall on a
     * client that stopped reading; all reads go through poll() first. */
    if (sa_net_configure_stream(fd, IO_TIMEOUT_MS) != SA_OK ||
        sa_net_set_nonblocking(fd, true) != SA_OK) {
        sa_net_close(&fd);
        return;
    }

    pthread_mutex_lock(&server->lock);
    client_slot *slot = NULL;
    for (size_t i = 0; i < MAX_CONNECTIONS && slot == NULL; ++i) {
        if (server->clients[i].state == CLIENT_FREE) {
            slot = &server->clients[i];
        }
    }
    if (slot != NULL) {
        memset(slot, 0, sizeof *slot);
        slot->state = CLIENT_ACTIVE;
        slot->fd = fd;
        slot->server = server;
    }
    pthread_mutex_unlock(&server->lock);

    if (slot == NULL) {
        send_reject(fd, SA_REJECT_SERVER_FULL);
        sa_net_close(&fd);
        return;
    }
    if (pthread_create(&slot->thread, NULL, client_thread_main, slot) != 0) {
        SA_LOG_ERROR("pthread_create failed for new client");
        pthread_mutex_lock(&server->lock);
        sa_net_close(&slot->fd);
        slot->state = CLIENT_FREE;
        pthread_mutex_unlock(&server->lock);
    }
}

static void shutdown_clients(sa_server *server)
{
    pthread_mutex_lock(&server->lock);
    for (size_t i = 0; i < MAX_CONNECTIONS; ++i) {
        client_slot *slot = &server->clients[i];
        if (slot->state != CLIENT_FREE) {
            (void)shutdown(slot->fd, SHUT_RDWR); /* wakes blocked recv() */
        }
    }
    pthread_mutex_unlock(&server->lock);

    for (size_t i = 0; i < MAX_CONNECTIONS; ++i) {
        client_slot *slot = &server->clients[i];
        pthread_mutex_lock(&server->lock);
        const bool used = slot->state != CLIENT_FREE;
        pthread_mutex_unlock(&server->lock);
        if (used) {
            pthread_join(slot->thread, NULL);
            pthread_mutex_lock(&server->lock);
            sa_net_close(&slot->fd);
            slot->state = CLIENT_FREE;
            pthread_mutex_unlock(&server->lock);
        }
    }
}

/* ------------------------------------------------------------------------ */
/* Public API                                                                */
/* ------------------------------------------------------------------------ */

void sa_server_default_config(sa_server_config *out)
{
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof *out);
    out->port = SA_DEFAULT_PORT;
    out->tick_ms = SA_DEFAULT_TICK_MS;
    out->handshake_timeout_ms = SA_DEFAULT_HANDSHAKE_MS;
    sa_game_default_config(&out->game);
}

sa_status sa_server_create(const sa_server_config *config, sa_server **out)
{
    if (config == NULL || out == NULL || config->tick_ms < SA_MIN_TICK_MS ||
        config->tick_ms > SA_MAX_TICK_MS ||
        config->handshake_timeout_ms < SA_MIN_HANDSHAKE_MS ||
        config->handshake_timeout_ms > SA_MAX_HANDSHAKE_MS ||
        memchr(config->bind_host, '\0', sizeof config->bind_host) == NULL) {
        return SA_ERR_INVALID_ARG;
    }

    sa_server *server = calloc(1, sizeof *server);
    if (server == NULL) {
        return SA_ERR_RESOURCE;
    }
    server->config = *config;
    server->listen_fd = -1;
    atomic_init(&server->running, true);
    for (size_t i = 0; i < MAX_CONNECTIONS; ++i) {
        server->clients[i].fd = -1;
    }

    sa_status status = sa_game_init(&server->game, &config->game);
    if (status != SA_OK) {
        free(server);
        return status;
    }
    if (pthread_mutex_init(&server->lock, NULL) != 0) {
        free(server);
        return SA_ERR_RESOURCE;
    }

    const char *host = config->bind_host[0] != '\0' ? config->bind_host : NULL;
    status = sa_net_listen(host, config->port, &server->listen_fd);
    if (status == SA_OK) {
        status = sa_net_local_port(server->listen_fd, &server->port);
    }
    if (status != SA_OK) {
        sa_server_destroy(server);
        return status;
    }
    *out = server;
    return SA_OK;
}

uint16_t sa_server_port(const sa_server *server)
{
    return server != NULL ? server->port : 0;
}

sa_status sa_server_run(sa_server *server)
{
    if (server == NULL || server->listen_fd < 0) {
        return SA_ERR_INVALID_ARG;
    }
    if (pthread_create(&server->tick_thread, NULL, tick_thread_main, server) != 0) {
        return SA_ERR_RESOURCE;
    }
    server->tick_thread_started = true;
    SA_LOG_INFO("listening on port %u (board %ux%u, tick %u ms)", (unsigned)server->port,
                (unsigned)server->game.width, (unsigned)server->game.height,
                (unsigned)server->config.tick_ms);

    sa_status result = SA_OK;
    while (atomic_load(&server->running)) {
        reap_finished(server);
        const sa_status status = sa_net_wait_readable(server->listen_fd, ACCEPT_POLL_MS);
        if (status == SA_OK) {
            accept_one(server);
        } else if (status != SA_ERR_TIMEOUT && status != SA_ERR_INTERRUPTED) {
            /* EINTR is expected: it is how SIGINT reaches us. */
            SA_LOG_ERROR("listening socket failed: %s", sa_status_str(status));
            result = status;
            atomic_store(&server->running, false);
        }
    }

    SA_LOG_INFO("shutting down");
    /* Stop the tick thread first so nothing writes to client sockets while
     * they are being torn down. */
    pthread_join(server->tick_thread, NULL);
    server->tick_thread_started = false;
    shutdown_clients(server);
    return result;
}

void sa_server_stop(sa_server *server)
{
    if (server != NULL) {
        atomic_store(&server->running, false);
    }
}

void sa_server_destroy(sa_server *server)
{
    if (server == NULL) {
        return;
    }
    sa_net_close(&server->listen_fd);
    pthread_mutex_destroy(&server->lock);
    free(server);
}
