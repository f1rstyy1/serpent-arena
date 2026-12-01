#include "game/game.h"

#include <string.h>

enum {
    DEFAULT_WIDTH = 30,
    DEFAULT_HEIGHT = 20,
    SPAWN_MARGIN = 2,     /* keep spawns away from walls */
    SPAWN_ATTEMPTS = 64,  /* random probes before falling back to a scan */
    DEFAULT_SEED = 0x5EEDu
};

/* ------------------------------------------------------------------------ */
/* Deterministic RNG (xorshift32): identical seeds give identical games,     */
/* which makes the simulation reproducible in tests.                         */
/* ------------------------------------------------------------------------ */

static uint32_t rng_next(uint32_t *state)
{
    uint32_t x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static uint8_t rng_range(uint32_t *state, uint8_t lo, uint8_t hi_exclusive)
{
    const uint32_t span = (uint32_t)(hi_exclusive - lo);
    return (uint8_t)(lo + rng_next(state) % span);
}

/* ------------------------------------------------------------------------ */
/* Helpers                                                                   */
/* ------------------------------------------------------------------------ */

static bool snake_contains(const sa_snake *snake, sa_point cell)
{
    for (uint16_t i = 0; i < snake->length; ++i) {
        if (sa_point_eq(snake->body[i], cell)) {
            return true;
        }
    }
    return false;
}

bool sa_game_cell_occupied(const sa_game *game, sa_point cell)
{
    for (uint8_t i = 0; i < game->food_count; ++i) {
        if (sa_point_eq(game->food[i], cell)) {
            return true;
        }
    }
    for (size_t i = 0; i < SA_MAX_PLAYERS; ++i) {
        const sa_snake *snake = &game->snakes[i];
        if (snake->in_use && snake->alive && snake_contains(snake, cell)) {
            return true;
        }
    }
    return false;
}

/* Finds a free cell at least @p margin cells away from every wall. */
static bool find_free_cell(sa_game *game, uint8_t margin, sa_point *out)
{
    const uint8_t x_lo = margin;
    const uint8_t y_lo = margin;
    const uint8_t x_hi = (uint8_t)(game->width - margin);
    const uint8_t y_hi = (uint8_t)(game->height - margin);
    if (x_lo >= x_hi || y_lo >= y_hi) {
        return false;
    }

    for (int attempt = 0; attempt < SPAWN_ATTEMPTS; ++attempt) {
        const sa_point cell = {rng_range(&game->rng_state, x_lo, x_hi),
                               rng_range(&game->rng_state, y_lo, y_hi)};
        if (!sa_game_cell_occupied(game, cell)) {
            *out = cell;
            return true;
        }
    }
    /* Crowded board: scan deterministically so a free cell is never missed. */
    for (uint8_t y = y_lo; y < y_hi; ++y) {
        for (uint8_t x = x_lo; x < x_hi; ++x) {
            const sa_point cell = {x, y};
            if (!sa_game_cell_occupied(game, cell)) {
                *out = cell;
                return true;
            }
        }
    }
    return false;
}

static void replenish_food(sa_game *game)
{
    while (game->food_count < game->target_food) {
        sa_point cell;
        if (!find_free_cell(game, 0, &cell)) {
            return; /* board is full; try again next tick */
        }
        game->food[game->food_count++] = cell;
    }
}

/* Places a snake of length 1 that grows to SA_START_LENGTH while moving
 * towards the centre of the board (so it never spawns facing a wall). */
static bool spawn_snake(sa_game *game, sa_snake *snake)
{
    sa_point head;
    if (!find_free_cell(game, SPAWN_MARGIN, &head)) {
        return false;
    }
    snake->alive = true;
    snake->body[0] = head;
    snake->length = 1;
    snake->pending_growth = SA_START_LENGTH - 1;
    snake->dir = head.x < game->width / 2 ? SA_DIR_RIGHT : SA_DIR_LEFT;
    snake->next_dir = snake->dir;
    snake->respawn_in = 0;
    return true;
}

static void kill_snake(sa_snake *snake)
{
    snake->alive = false;
    snake->length = 0;
    snake->pending_growth = 0;
    snake->respawn_in = SA_RESPAWN_TICKS;
}

/* Computes the cell in front of @p from; false if it is outside the board. */
static bool step(const sa_game *game, sa_point from, sa_direction dir, sa_point *out)
{
    int x = from.x;
    int y = from.y;
    switch (dir) {
    case SA_DIR_UP:
        --y;
        break;
    case SA_DIR_DOWN:
        ++y;
        break;
    case SA_DIR_LEFT:
        --x;
        break;
    case SA_DIR_RIGHT:
        ++x;
        break;
    case SA_DIR_COUNT:
        return false;
    }
    if (x < 0 || y < 0 || x >= game->width || y >= game->height) {
        return false;
    }
    out->x = (uint8_t)x;
    out->y = (uint8_t)y;
    return true;
}

/* Moves the snake so that @p head becomes body[0]. */
static void advance(sa_snake *snake, sa_point head)
{
    uint16_t new_length = snake->length;
    if (snake->pending_growth > 0) {
        if (snake->length < SA_MAX_SNAKE_LEN) {
            ++new_length;
        }
        --snake->pending_growth;
    }
    /* Shift segments towards the tail; the old tail falls off unless growing. */
    memmove(&snake->body[1], &snake->body[0], (size_t)(new_length - 1) * sizeof snake->body[0]);
    snake->body[0] = head;
    snake->length = new_length;
}

static void eat_food(sa_game *game, sa_snake *snake)
{
    for (uint8_t i = 0; i < game->food_count; ++i) {
        if (sa_point_eq(game->food[i], snake->body[0])) {
            snake->pending_growth = (uint16_t)(snake->pending_growth + SA_GROWTH_PER_FOOD);
            if (snake->score < UINT16_MAX) {
                ++snake->score;
            }
            game->food[i] = game->food[game->food_count - 1]; /* swap-remove */
            --game->food_count;
            return;
        }
    }
}

static void respawn_dead(sa_game *game)
{
    for (size_t i = 0; i < SA_MAX_PLAYERS; ++i) {
        sa_snake *snake = &game->snakes[i];
        if (!snake->in_use || snake->alive) {
            continue;
        }
        if (snake->respawn_in > 0) {
            --snake->respawn_in;
        }
        if (snake->respawn_in == 0) {
            (void)spawn_snake(game, snake); /* retried next tick if no space */
        }
    }
}

/* ------------------------------------------------------------------------ */
/* Public API                                                                */
/* ------------------------------------------------------------------------ */

void sa_game_default_config(sa_game_config *out)
{
    if (out == NULL) {
        return;
    }
    out->width = DEFAULT_WIDTH;
    out->height = DEFAULT_HEIGHT;
    out->food_count = SA_DEFAULT_FOOD;
    out->seed = 0;
}

sa_status sa_game_init(sa_game *game, const sa_game_config *config)
{
    if (game == NULL || config == NULL) {
        return SA_ERR_INVALID_ARG;
    }
    if (config->width < SA_MIN_BOARD_W || config->width > SA_MAX_BOARD_W ||
        config->height < SA_MIN_BOARD_H || config->height > SA_MAX_BOARD_H ||
        config->food_count > SA_MAX_FOOD) {
        return SA_ERR_INVALID_ARG;
    }
    memset(game, 0, sizeof *game);
    game->width = config->width;
    game->height = config->height;
    game->target_food = config->food_count;
    /* xorshift has a fixed point at 0, so a zero seed is defined away. */
    game->rng_state = config->seed != 0 ? config->seed : DEFAULT_SEED;
    for (uint8_t i = 0; i < SA_MAX_PLAYERS; ++i) {
        game->snakes[i].id = i;
    }
    replenish_food(game);
    return SA_OK;
}

sa_status sa_game_add_player(sa_game *game, const char *name, uint8_t *out_id)
{
    if (game == NULL || name == NULL || name[0] == '\0' || out_id == NULL) {
        return SA_ERR_INVALID_ARG;
    }
    for (uint8_t i = 0; i < SA_MAX_PLAYERS; ++i) {
        sa_snake *snake = &game->snakes[i];
        if (snake->in_use) {
            continue;
        }
        memset(snake, 0, sizeof *snake);
        snake->in_use = true;
        snake->id = i;
        const size_t name_len = strnlen(name, SA_MAX_NAME_LEN);
        memcpy(snake->name, name, name_len);
        snake->name[name_len] = '\0';
        if (!spawn_snake(game, snake)) {
            snake->alive = false;
            snake->respawn_in = 1; /* board crowded: spawn on next tick */
        }
        *out_id = i;
        return SA_OK;
    }
    return SA_ERR_FULL;
}

void sa_game_remove_player(sa_game *game, uint8_t id)
{
    if (game == NULL || id >= SA_MAX_PLAYERS) {
        return;
    }
    sa_snake *snake = &game->snakes[id];
    memset(snake, 0, sizeof *snake);
    snake->id = id;
}

void sa_game_set_direction(sa_game *game, uint8_t id, sa_direction dir)
{
    if (game == NULL || id >= SA_MAX_PLAYERS || !sa_direction_is_valid((int)dir)) {
        return;
    }
    sa_snake *snake = &game->snakes[id];
    if (!snake->in_use) {
        return;
    }
    /* Compare against the direction actually travelled, not the pending one:
     * otherwise two quick key presses inside one tick (e.g. UP then LEFT
     * while moving RIGHT) could turn the snake back into its own neck. */
    if (snake->length > 1 && dir == sa_direction_opposite(snake->dir)) {
        return;
    }
    snake->next_dir = dir;
}

void sa_game_tick(sa_game *game)
{
    if (game == NULL) {
        return;
    }
    ++game->tick;
    respawn_dead(game);

    sa_point new_heads[SA_MAX_PLAYERS];
    bool moved[SA_MAX_PLAYERS] = {false};
    bool dies[SA_MAX_PLAYERS] = {false};

    /* Phase 1: decide where every snake wants to go; walls kill. */
    for (size_t i = 0; i < SA_MAX_PLAYERS; ++i) {
        sa_snake *snake = &game->snakes[i];
        if (!snake->in_use || !snake->alive) {
            continue;
        }
        snake->dir = snake->next_dir;
        if (step(game, snake->body[0], snake->dir, &new_heads[i])) {
            moved[i] = true;
        } else {
            dies[i] = true;
        }
    }

    /* Phase 2: move everyone simultaneously, so the order of players in the
     * array never affects the outcome (fairness). */
    for (size_t i = 0; i < SA_MAX_PLAYERS; ++i) {
        if (moved[i]) {
            advance(&game->snakes[i], new_heads[i]);
        }
    }

    /* Phase 3: collisions against the post-move board. A head that lands on
     * any segment of another snake (including its head) or on its own body
     * dies. Head-on collisions are symmetric, so both snakes die. */
    for (size_t i = 0; i < SA_MAX_PLAYERS; ++i) {
        if (!moved[i]) {
            continue;
        }
        const sa_point head = game->snakes[i].body[0];
        for (size_t j = 0; j < SA_MAX_PLAYERS && !dies[i]; ++j) {
            /* Every snake that was alive at the start of the tick is an
             * obstacle, including one that just died on a wall: its body is
             * still on the board until the end of this tick. */
            if (!game->snakes[j].in_use || !game->snakes[j].alive) {
                continue;
            }
            const sa_snake *other = &game->snakes[j];
            for (uint16_t k = (i == j) ? 1 : 0; k < other->length; ++k) {
                if (sa_point_eq(other->body[k], head)) {
                    dies[i] = true;
                    break;
                }
            }
        }
    }

    for (size_t i = 0; i < SA_MAX_PLAYERS; ++i) {
        if (dies[i]) {
            kill_snake(&game->snakes[i]);
        }
    }

    /* Phase 4: survivors eat. */
    for (size_t i = 0; i < SA_MAX_PLAYERS; ++i) {
        sa_snake *snake = &game->snakes[i];
        if (snake->in_use && snake->alive) {
            eat_food(game, snake);
        }
    }
    replenish_food(game);
}

const sa_snake *sa_game_find(const sa_game *game, uint8_t id)
{
    if (game == NULL || id >= SA_MAX_PLAYERS || !game->snakes[id].in_use) {
        return NULL;
    }
    return &game->snakes[id];
}

size_t sa_game_player_count(const sa_game *game)
{
    if (game == NULL) {
        return 0;
    }
    size_t count = 0;
    for (size_t i = 0; i < SA_MAX_PLAYERS; ++i) {
        count += game->snakes[i].in_use ? 1u : 0u;
    }
    return count;
}
