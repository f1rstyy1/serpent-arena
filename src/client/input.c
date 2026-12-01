#include "client/input.h"

enum { KEY_ESCAPE = 0x1B, ESCAPE_SEQUENCE_LEN = 3 };

static sa_input_event make_event(sa_input_action action, sa_direction direction,
                                 size_t consumed)
{
    sa_input_event event = {action, direction, consumed};
    return event;
}

static sa_input_event move(sa_direction direction, size_t consumed)
{
    return make_event(SA_ACTION_MOVE, direction, consumed);
}

sa_input_event sa_input_parse(const unsigned char *bytes, size_t length)
{
    if (bytes == NULL || length == 0) {
        return make_event(SA_ACTION_NONE, SA_DIR_UP, 0);
    }

    /* Arrow keys arrive as ESC '[' X (or ESC 'O' X in application mode). */
    if (bytes[0] == KEY_ESCAPE && length >= ESCAPE_SEQUENCE_LEN &&
        (bytes[1] == '[' || bytes[1] == 'O')) {
        switch (bytes[2]) {
        case 'A':
            return move(SA_DIR_UP, ESCAPE_SEQUENCE_LEN);
        case 'B':
            return move(SA_DIR_DOWN, ESCAPE_SEQUENCE_LEN);
        case 'C':
            return move(SA_DIR_RIGHT, ESCAPE_SEQUENCE_LEN);
        case 'D':
            return move(SA_DIR_LEFT, ESCAPE_SEQUENCE_LEN);
        default:
            return make_event(SA_ACTION_NONE, SA_DIR_UP, ESCAPE_SEQUENCE_LEN);
        }
    }

    switch (bytes[0]) {
    case 'w':
    case 'W':
    case 'k':
        return move(SA_DIR_UP, 1);
    case 's':
    case 'S':
    case 'j':
        return move(SA_DIR_DOWN, 1);
    case 'a':
    case 'A':
    case 'h':
        return move(SA_DIR_LEFT, 1);
    case 'd':
    case 'D':
    case 'l':
        return move(SA_DIR_RIGHT, 1);
    case 'q':
    case 'Q':
        return make_event(SA_ACTION_QUIT, SA_DIR_UP, 1);
    default:
        return make_event(SA_ACTION_NONE, SA_DIR_UP, 1);
    }
}
