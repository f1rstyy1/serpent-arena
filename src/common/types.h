/**
 * @file types.h
 * @brief Domain types and compile-time limits shared by client and server.
 *
 * All limits are compile-time constants so that every buffer in the program
 * has a statically known size: no unbounded allocations driven by network
 * input are ever needed.
 */
#ifndef SA_COMMON_TYPES_H
#define SA_COMMON_TYPES_H

#include <stdbool.h>
#include <stdint.h>

/** Compile-time limits of the game world and protocol. */
enum {
    SA_MAX_PLAYERS = 8,     /**< Simultaneous players per server. */
    SA_MAX_NAME_LEN = 15,   /**< Visible characters in a player name. */
    SA_NAME_BUF = SA_MAX_NAME_LEN + 1, /**< Name buffer incl. terminator. */
    SA_MAX_SNAKE_LEN = 128, /**< Segments a snake can grow to. */
    SA_MAX_FOOD = 16,       /**< Food items that can exist at once. */
    SA_MIN_BOARD_W = 10,
    SA_MIN_BOARD_H = 10,
    SA_MAX_BOARD_W = 64,
    SA_MAX_BOARD_H = 32
};

/** Movement direction of a snake. Values are part of the wire format. */
typedef enum sa_direction {
    SA_DIR_UP = 0,
    SA_DIR_RIGHT = 1,
    SA_DIR_DOWN = 2,
    SA_DIR_LEFT = 3,
    SA_DIR_COUNT = 4 /**< Number of valid directions (not a direction). */
} sa_direction;

/** A cell on the board. Coordinates always fit into a byte. */
typedef struct sa_point {
    uint8_t x;
    uint8_t y;
} sa_point;

static inline bool sa_point_eq(sa_point a, sa_point b)
{
    return a.x == b.x && a.y == b.y;
}

static inline bool sa_direction_is_valid(int dir)
{
    return dir >= 0 && dir < SA_DIR_COUNT;
}

/** The direction pointing the other way (UP <-> DOWN, LEFT <-> RIGHT). */
static inline sa_direction sa_direction_opposite(sa_direction dir)
{
    return (sa_direction)(((int)dir + 2) % SA_DIR_COUNT);
}

#endif /* SA_COMMON_TYPES_H */
