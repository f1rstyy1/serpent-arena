/**
 * @file server.h
 * @brief Multi-threaded game server.
 *
 * Threading model (see docs/DESIGN.md for the reasoning):
 *  - the thread calling sa_server_run() accepts connections and reaps
 *    finished client threads;
 *  - one *tick thread* advances the simulation at a fixed rate and
 *    broadcasts a snapshot to every playing client;
 *  - one *client thread* per connection performs the handshake and then
 *    applies the player's inputs.
 * A single mutex protects the game state and the client table.
 *
 * The server is an opaque object so tests can run it in-process on an
 * ephemeral port.
 */
#ifndef SA_SERVER_SERVER_H
#define SA_SERVER_SERVER_H

#include "common/status.h"
#include "game/game.h"

#include <stdint.h>

enum {
    SA_DEFAULT_PORT = 5555,
    SA_DEFAULT_TICK_MS = 100,
    SA_MIN_TICK_MS = 20,
    SA_MAX_TICK_MS = 1000,
    SA_DEFAULT_HANDSHAKE_MS = 3000,
    SA_MIN_HANDSHAKE_MS = 100,
    SA_MAX_HANDSHAKE_MS = 60000,
    /** Connections that may be mid-handshake on top of the player slots, so
     *  half-open or idle sockets can never lock real players out. */
    SA_PENDING_SLOTS = 4,
    SA_HOST_BUF = 256
};

typedef struct sa_server_config {
    char bind_host[SA_HOST_BUF]; /**< Empty string = all interfaces. */
    uint16_t port;               /**< 0 = pick an ephemeral port. */
    uint16_t tick_ms;            /**< Simulation period in milliseconds. */
    uint16_t handshake_timeout_ms; /**< Total time a client gets to send HELLO. */
    sa_game_config game;
} sa_server_config;

typedef struct sa_server sa_server;

/** Fills @p out with defaults: all interfaces, port 5555, 100 ms ticks. */
void sa_server_default_config(sa_server_config *out);

/** Validates the config, binds the listening socket and allocates state. */
SA_NODISCARD sa_status sa_server_create(const sa_server_config *config, sa_server **out);

/** The port actually bound (resolves port 0). */
uint16_t sa_server_port(const sa_server *server);

/** Serves until sa_server_stop() is called. Joins all threads before return. */
SA_NODISCARD sa_status sa_server_run(sa_server *server);

/**
 * Requests shutdown. Thread-safe and async-signal-safe (a single lock-free
 * atomic store), so it may be called from a SIGINT handler.
 */
void sa_server_stop(sa_server *server);

/** Releases all resources. Must not be called while sa_server_run() runs. */
void sa_server_destroy(sa_server *server);

#endif /* SA_SERVER_SERVER_H */
