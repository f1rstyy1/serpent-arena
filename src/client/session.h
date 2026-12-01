/**
 * @file session.h
 * @brief A game connection that never blocks the caller (used by the GUI).
 *
 * The terminal client (client.h) owns its thread for the whole game. A
 * graphical client cannot do that: its main thread must redraw 60 times per
 * second, even while a slow connect() or handshake is in progress. A
 * session therefore runs *all* blocking network work on a background
 * thread and exposes only non-blocking queries:
 *
 *     sa_session_start()      -> returns immediately, state CONNECTING
 *     sa_session_poll()       -> CONNECTING / PLAYING / ENDED (+ reason)
 *     sa_session_latest()     -> copy of the newest snapshot, if any
 *     sa_session_steer()      -> send a direction change
 *     sa_session_close()      -> returns immediately, never waits
 *
 * Ownership: the session is reference counted (caller + network thread).
 * sa_session_close() drops the caller's reference and wakes the thread; the
 * last one out frees the memory. This is what makes "Cancel" instant even
 * while connect() is still waiting for a timeout.
 */
#ifndef SA_CLIENT_SESSION_H
#define SA_CLIENT_SESSION_H

#include "common/protocol.h"
#include "common/status.h"

#include <stdbool.h>
#include <stdint.h>

typedef enum sa_session_state {
    SA_SESSION_CONNECTING = 0, /**< connect() + HELLO/WELCOME in progress. */
    SA_SESSION_PLAYING = 1,    /**< Joined; snapshots are arriving. */
    SA_SESSION_ENDED = 2       /**< Finished; see sa_session_info::end_status. */
} sa_session_state;

/** What the caller can learn about a session without blocking. */
typedef struct sa_session_info {
    sa_session_state state;
    sa_status end_status;           /**< Why it ended (valid when ENDED). */
    sa_reject_reason reject_reason; /**< Valid when end_status == SA_ERR_REJECTED. */
    uint8_t player_id;              /**< Valid once PLAYING. */
    uint8_t board_width;            /**< From WELCOME, valid once PLAYING. */
    uint8_t board_height;
} sa_session_info;

typedef struct sa_session sa_session;

/**
 * Starts connecting to @p host:@p port as @p name in the background.
 * @return SA_ERR_INVALID_ARG for a bad name/host, SA_ERR_RESOURCE if the
 *         thread cannot be created, SA_OK otherwise (*@p out is then valid
 *         and must eventually be passed to sa_session_close()).
 */
SA_NODISCARD sa_status sa_session_start(const char *host, uint16_t port, const char *name,
                                        sa_session **out);

/** Current state; never blocks. */
sa_session_info sa_session_poll(sa_session *session);

/**
 * Copies the newest snapshot into @p out if it is newer than *@p seq, and
 * updates *@p seq. Start with *seq == 0.
 * @return true if @p out was updated.
 */
bool sa_session_latest(sa_session *session, sa_snapshot *out, uint32_t *seq);

/** Sends a direction change. SA_ERR_CLOSED unless the session is PLAYING. */
SA_NODISCARD sa_status sa_session_steer(sa_session *session, sa_direction direction);

/** Says goodbye, stops the thread and releases the caller's reference. NULL is a no-op. */
void sa_session_close(sa_session *session);

/**
 * Performs the HELLO -> WELCOME/REJECT handshake on a connected socket.
 * Shared by the terminal client and the session thread.
 * @param reject_reason set when SA_ERR_REJECTED is returned (may be NULL)
 */
SA_NODISCARD sa_status sa_client_handshake(int fd, const char *name, int timeout_ms,
                                           sa_msg_welcome *welcome,
                                           sa_reject_reason *reject_reason);

/** One friendly, actionable sentence explaining why a session ended. */
const char *sa_session_explain(const sa_session_info *info);

#endif /* SA_CLIENT_SESSION_H */
