/**
 * @file game.h
 * @brief Authoritative, deterministic game simulation (no I/O, no threads).
 *
 * The simulation is deliberately isolated from networking: it is a plain
 * data structure plus functions that transform it. This makes the rules
 * unit-testable without sockets and lets the server treat it as a black box
 * that it ticks under a mutex.
 *
 * Rules in brief: every tick each living snake advances one cell in its
 * current direction. Hitting a wall, any snake body or another snake's head
 * kills it (head-on collisions kill both). Eating food grows the snake by one
 * segment and scores a point. Dead snakes respawn after a short delay.
 *
 * Error handling philosophy: inputs that are merely *pointless* (removing an
 * absent player, reversing straight into yourself, an unknown direction) are
 * defined to be no-ops rather than errors, so callers never need to handle
 * them. Only genuine contract violations return an ::sa_status.
 */
#ifndef SA_GAME_GAME_H
#define SA_GAME_GAME_H

#include "common/status.h"
#include "common/types.h"

#include <stddef.h>
#include <stdint.h>

enum {
    SA_START_LENGTH = 3,     /**< Segments a freshly spawned snake grows to. */
    SA_RESPAWN_TICKS = 15,   /**< Ticks a dead snake waits before respawning. */
    SA_GROWTH_PER_FOOD = 1,  /**< Segments gained per food eaten. */
    SA_DEFAULT_FOOD = 6
};

typedef struct sa_snake {
    bool in_use;     /**< Slot is occupied by a connected player. */
    bool alive;      /**< Snake is on the board. */
    uint8_t id;      /**< Equal to the slot index; stable while connected. */
    char name[SA_NAME_BUF];
    sa_direction dir;      /**< Direction moved in the last tick. */
    sa_direction next_dir; /**< Direction requested for the next tick. */
    sa_point body[SA_MAX_SNAKE_LEN]; /**< body[0] is the head. */
    uint16_t length;
    uint16_t pending_growth; /**< Segments still to be added. */
    uint16_t score;
    uint16_t respawn_in; /**< Ticks until respawn while dead. */
} sa_snake;

typedef struct sa_game_config {
    uint8_t width;
    uint8_t height;
    uint8_t food_count; /**< Food items kept on the board (0..SA_MAX_FOOD). */
    uint32_t seed;      /**< RNG seed; 0 selects a fixed default. */
} sa_game_config;

typedef struct sa_game {
    uint8_t width;
    uint8_t height;
    uint32_t tick;
    uint32_t rng_state;
    uint8_t target_food;
    uint8_t food_count;
    sa_point food[SA_MAX_FOOD];
    sa_snake snakes[SA_MAX_PLAYERS];
} sa_game;

/** Fills @p out with sensible defaults (30x20 board, 6 food, seed 0). */
void sa_game_default_config(sa_game_config *out);

/** Initialises an empty game. SA_ERR_INVALID_ARG on bad dimensions. */
SA_NODISCARD sa_status sa_game_init(sa_game *game, const sa_game_config *config);

/**
 * Adds a player and spawns their snake.
 * @return SA_OK (id stored in @p out_id), SA_ERR_FULL or SA_ERR_INVALID_ARG.
 */
SA_NODISCARD sa_status sa_game_add_player(sa_game *game, const char *name, uint8_t *out_id);

/** Removes a player. Removing an unknown id is a no-op. */
void sa_game_remove_player(sa_game *game, uint8_t id);

/**
 * Requests a direction change, applied on the next tick. Requests that would
 * reverse a snake into its own neck, unknown ids and invalid directions are
 * ignored.
 */
void sa_game_set_direction(sa_game *game, uint8_t id, sa_direction dir);

/** Advances the simulation by exactly one tick. */
void sa_game_tick(sa_game *game);

/** Returns the player's snake or NULL if @p id is not in use. */
const sa_snake *sa_game_find(const sa_game *game, uint8_t id);

size_t sa_game_player_count(const sa_game *game);

/** True if any living snake segment or food item occupies @p cell. */
bool sa_game_cell_occupied(const sa_game *game, sa_point cell);

#endif /* SA_GAME_GAME_H */
