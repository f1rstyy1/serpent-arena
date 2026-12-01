/**
 * @file input.h
 * @brief Translates raw terminal bytes into game actions (pure, testable).
 */
#ifndef SA_CLIENT_INPUT_H
#define SA_CLIENT_INPUT_H

#include "common/types.h"

#include <stddef.h>

typedef enum sa_input_action {
    SA_ACTION_NONE = 0,
    SA_ACTION_MOVE, /**< See sa_input_event::direction. */
    SA_ACTION_QUIT
} sa_input_action;

typedef struct sa_input_event {
    sa_input_action action;
    sa_direction direction;
    size_t consumed; /**< Bytes consumed from the input (>= 1 if len > 0). */
} sa_input_event;

/**
 * Parses the next key from @p bytes. Understands WASD, vi keys (hjkl),
 * arrow-key escape sequences (ESC [ A..D and ESC O A..D) and q/Q to quit.
 * Unknown bytes yield SA_ACTION_NONE and are consumed, so a caller that
 * loops until the buffer is empty always terminates.
 */
sa_input_event sa_input_parse(const unsigned char *bytes, size_t length);

#endif /* SA_CLIENT_INPUT_H */
