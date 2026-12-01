/**
 * @file terminal.h
 * @brief Raw-mode terminal handling for the interactive client.
 *
 * In raw (non-canonical) mode key presses are delivered immediately and are
 * not echoed. The original settings are saved and restored on exit so the
 * user's shell is never left in a broken state. ISIG stays enabled so
 * Ctrl-C still raises SIGINT.
 */
#ifndef SA_CLIENT_TERMINAL_H
#define SA_CLIENT_TERMINAL_H

#include "common/status.h"

#include <stdbool.h>
#include <termios.h>

typedef struct sa_terminal {
    int fd;
    bool active;
    struct termios original;
} sa_terminal;

/** Switches @p fd to raw mode, clears the screen and hides the cursor. */
SA_NODISCARD sa_status sa_terminal_enter(sa_terminal *term, int fd);

/** Restores the original mode and shows the cursor. Idempotent. */
void sa_terminal_restore(sa_terminal *term);

#endif /* SA_CLIENT_TERMINAL_H */
