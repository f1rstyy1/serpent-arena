/**
 * @file client.h
 * @brief Game client: connects, joins, renders snapshots and sends input.
 *
 * Threading model: a *receiver thread* owns the socket's read side, decodes
 * snapshots and renders them; the calling thread owns the write side and the
 * keyboard. The two threads share only atomics, so no mutex is needed.
 */
#ifndef SA_CLIENT_CLIENT_H
#define SA_CLIENT_CLIENT_H

#include "common/status.h"
#include "common/types.h"

#include <signal.h>
#include <stdbool.h>
#include <stdint.h>

typedef struct sa_client_config {
    const char *host;
    uint16_t port;
    char name[SA_NAME_BUF];
    bool bot;          /**< Let the built-in autopilot steer. */
    bool render;       /**< Draw the board (off for headless runs/tests). */
    bool use_color;    /**< ANSI colours when rendering. */
    uint32_t max_frames; /**< Leave after this many snapshots; 0 = unlimited. */
    /** Set asynchronously (e.g. by a SIGINT handler) to request exit; may be NULL. */
    volatile sig_atomic_t *stop_flag;
} sa_client_config;

/** Summary of a finished session. */
typedef struct sa_client_result {
    uint8_t player_id;
    uint16_t final_score;
    uint32_t frames_received;
} sa_client_result;

/**
 * Runs a complete client session and blocks until the player quits, the
 * server goes away, @p config->stop_flag is raised or max_frames is reached.
 * @return SA_OK on a normal exit, SA_ERR_REJECTED if the server refused us,
 *         or the network/protocol error that ended the session.
 */
SA_NODISCARD sa_status sa_client_run(const sa_client_config *config, sa_client_result *result);

#endif /* SA_CLIENT_CLIENT_H */
