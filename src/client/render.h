/**
 * @file render.h
 * @brief Renders a snapshot into a terminal frame (pure, testable).
 *
 * Rendering produces a string instead of writing to the terminal directly:
 * the whole frame is emitted with one write() (no flicker) and tests can
 * inspect the output without a terminal.
 */
#ifndef SA_CLIENT_RENDER_H
#define SA_CLIENT_RENDER_H

#include "common/protocol.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { SA_RENDER_BUFFER_SIZE = 64 * 1024 /**< Always enough for any board. */ };

typedef struct sa_render_options {
    uint8_t self_id; /**< Highlighted in the scoreboard. */
    bool use_color;  /**< ANSI colours; plain ASCII otherwise. */
    const char *status_line; /**< Optional text under the scoreboard. */
} sa_render_options;

/**
 * Writes a complete frame (cursor-home + board + scoreboard) into @p out.
 * @return bytes written (excluding the terminator), or 0 if @p capacity was
 *         too small; @p out is always NUL-terminated when capacity > 0.
 */
size_t sa_render_snapshot(const sa_snapshot *snap, const sa_render_options *options, char *out,
                          size_t capacity);

#endif /* SA_CLIENT_RENDER_H */
