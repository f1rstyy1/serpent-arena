#include "game/game.h"
#include "test_framework.h"

/* Game state is ~2.5 KiB; keep it static to stay friendly to small stacks. */
static sa_game g_game;

static sa_game_config config(uint8_t food)
{
    sa_game_config cfg;
    sa_game_default_config(&cfg);
    cfg.food_count = food;
    cfg.seed = 42;
    return cfg;
}

/* Places a living snake by hand so rule tests are fully deterministic. */
static sa_snake *place_snake(uint8_t id, const sa_point *body, uint16_t length, sa_direction dir)
{
    sa_snake *snake = &g_game.snakes[id];
    memset(snake, 0, sizeof *snake);
    snake->in_use = true;
    snake->alive = true;
    snake->id = id;
    snprintf(snake->name, SA_NAME_BUF, "p%u", (unsigned)id);
    for (uint16_t i = 0; i < length; ++i) {
        snake->body[i] = body[i];
    }
    snake->length = length;
    snake->dir = dir;
    snake->next_dir = dir;
    return snake;
}

static void init_empty_board(void)
{
    const sa_game_config cfg = config(0);
    CHECK_EQ_INT(sa_game_init(&g_game, &cfg), SA_OK);
}

static void test_init_validates_config(void)
{
    sa_game_config cfg = config(4);
    cfg.width = SA_MIN_BOARD_W - 1;
    CHECK_EQ_INT(sa_game_init(&g_game, &cfg), SA_ERR_INVALID_ARG);
    cfg = config(SA_MAX_FOOD + 1);
    CHECK_EQ_INT(sa_game_init(&g_game, &cfg), SA_ERR_INVALID_ARG);
    CHECK_EQ_INT(sa_game_init(NULL, &cfg), SA_ERR_INVALID_ARG);

    cfg = config(4);
    CHECK_EQ_INT(sa_game_init(&g_game, &cfg), SA_OK);
    CHECK_EQ_INT(g_game.food_count, 4);
    CHECK_EQ_INT(sa_game_player_count(&g_game), 0);
}

static void test_add_players_until_full(void)
{
    init_empty_board();
    for (int i = 0; i < SA_MAX_PLAYERS; ++i) {
        uint8_t id = 0xFF;
        CHECK_EQ_INT(sa_game_add_player(&g_game, "p", &id), SA_OK);
        CHECK_EQ_INT(id, i);
        CHECK(sa_game_find(&g_game, id)->alive);
    }
    uint8_t id = 0;
    CHECK_EQ_INT(sa_game_add_player(&g_game, "late", &id), SA_ERR_FULL);
    CHECK_EQ_INT(sa_game_add_player(&g_game, "", &id), SA_ERR_INVALID_ARG);
    CHECK_EQ_INT(sa_game_player_count(&g_game), SA_MAX_PLAYERS);
}

static void test_remove_player_frees_slot_and_ignores_unknown(void)
{
    init_empty_board();
    uint8_t id = 0;
    CHECK_EQ_INT(sa_game_add_player(&g_game, "neo", &id), SA_OK);
    sa_game_remove_player(&g_game, id);
    CHECK(sa_game_find(&g_game, id) == NULL);
    sa_game_remove_player(&g_game, id);  /* already gone: no-op */
    sa_game_remove_player(&g_game, 200); /* out of range: no-op */
    CHECK_EQ_INT(sa_game_player_count(&g_game), 0);
    uint8_t again = 0;
    CHECK_EQ_INT(sa_game_add_player(&g_game, "trinity", &again), SA_OK);
    CHECK_EQ_INT(again, id); /* slot is reused */
}

static void test_snake_moves_one_cell_per_tick(void)
{
    init_empty_board();
    const sa_point body[] = {{10, 10}, {9, 10}, {8, 10}};
    const sa_snake *snake = place_snake(0, body, 3, SA_DIR_RIGHT);
    sa_game_tick(&g_game);
    CHECK_EQ_INT(snake->body[0].x, 11);
    CHECK_EQ_INT(snake->body[0].y, 10);
    CHECK_EQ_INT(snake->body[2].x, 9); /* tail followed */
    CHECK_EQ_INT(snake->length, 3);
}

static void test_reversal_is_ignored_but_turns_work(void)
{
    init_empty_board();
    const sa_point body[] = {{10, 10}, {9, 10}, {8, 10}};
    const sa_snake *snake = place_snake(0, body, 3, SA_DIR_RIGHT);
    sa_game_set_direction(&g_game, 0, SA_DIR_LEFT); /* straight back: ignored */
    sa_game_tick(&g_game);
    CHECK(snake->alive);
    CHECK_EQ_INT(snake->body[0].x, 11);

    /* UP then LEFT within one tick must not reverse into the neck. */
    sa_game_set_direction(&g_game, 0, SA_DIR_UP);
    sa_game_set_direction(&g_game, 0, SA_DIR_LEFT);
    sa_game_tick(&g_game);
    CHECK(snake->alive);
    CHECK_EQ_INT(snake->body[0].x, 11);
    CHECK_EQ_INT(snake->body[0].y, 9);

    sa_game_set_direction(&g_game, 0, (sa_direction)99); /* invalid: ignored */
    sa_game_set_direction(&g_game, 7, SA_DIR_UP);        /* unknown id: ignored */
    sa_game_tick(&g_game);
    CHECK_EQ_INT(snake->body[0].y, 8);
}

static void test_wall_collision_kills(void)
{
    init_empty_board();
    const sa_point body[] = {{0, 5}, {1, 5}};
    const sa_snake *snake = place_snake(0, body, 2, SA_DIR_LEFT);
    sa_game_tick(&g_game);
    CHECK(!snake->alive);
    CHECK_EQ_INT(snake->length, 0);
    CHECK_EQ_INT(snake->respawn_in, SA_RESPAWN_TICKS);
}

static void test_self_collision_kills(void)
{
    init_empty_board();
    /* A hook shape: moving UP from (5,5) lands on (5,4), part of the body. */
    const sa_point body[] = {{5, 5}, {6, 5}, {6, 4}, {5, 4}, {4, 4}};
    const sa_snake *snake = place_snake(0, body, 5, SA_DIR_UP);
    sa_game_tick(&g_game);
    CHECK(!snake->alive);
}

static void test_moving_into_vacated_tail_is_safe(void)
{
    init_empty_board();
    /* A 2x2 loop: the head moves into the cell the tail leaves this tick. */
    const sa_point body[] = {{5, 5}, {6, 5}, {6, 4}, {5, 4}};
    const sa_snake *snake = place_snake(0, body, 4, SA_DIR_UP);
    sa_game_tick(&g_game);
    CHECK(snake->alive);
}

static void test_head_on_collision_kills_both(void)
{
    init_empty_board();
    const sa_point a[] = {{10, 10}, {9, 10}};
    const sa_point b[] = {{12, 10}, {13, 10}};
    const sa_snake *sa = place_snake(0, a, 2, SA_DIR_RIGHT);
    const sa_snake *sb = place_snake(1, b, 2, SA_DIR_LEFT);
    sa_game_tick(&g_game); /* both heads enter (11,10) */
    CHECK(!sa->alive);
    CHECK(!sb->alive);
}

static void test_running_into_another_body_kills_only_attacker(void)
{
    init_empty_board();
    const sa_point attacker[] = {{10, 9}, {10, 8}};
    const sa_point wall[] = {{12, 10}, {11, 10}, {10, 10}, {9, 10}};
    const sa_snake *a = place_snake(0, attacker, 2, SA_DIR_DOWN);
    const sa_snake *w = place_snake(1, wall, 4, SA_DIR_RIGHT);
    sa_game_tick(&g_game);
    CHECK(!a->alive);
    CHECK(w->alive);
}

/* Regression (code review): a snake that dies on a wall this tick still
 * occupies its cells for this tick, so running into it is fatal. */
static void test_body_of_snake_dying_on_wall_is_still_an_obstacle(void)
{
    init_empty_board();
    const sa_point doomed[] = {{0, 5}, {1, 5}, {2, 5}};
    const sa_point attacker[] = {{1, 4}, {1, 3}};
    const sa_snake *d = place_snake(0, doomed, 3, SA_DIR_LEFT); /* hits the wall */
    const sa_snake *a = place_snake(1, attacker, 2, SA_DIR_DOWN); /* into (1,5) */
    sa_game_tick(&g_game);
    CHECK(!d->alive);
    CHECK(!a->alive);
}

static void test_eating_grows_and_scores(void)
{
    init_empty_board();
    const sa_point body[] = {{10, 10}, {9, 10}};
    const sa_snake *snake = place_snake(0, body, 2, SA_DIR_RIGHT);
    g_game.food[0] = (sa_point){11, 10};
    g_game.food_count = 1;

    sa_game_tick(&g_game); /* eat */
    CHECK_EQ_INT(snake->score, 1);
    CHECK_EQ_INT(g_game.food_count, 0); /* target_food is 0: not replenished */
    sa_game_tick(&g_game);              /* growth applied while moving */
    CHECK_EQ_INT(snake->length, 3);
}

static void test_food_is_replenished(void)
{
    const sa_game_config cfg = config(5);
    CHECK_EQ_INT(sa_game_init(&g_game, &cfg), SA_OK);
    g_game.food_count = 1; /* pretend four were eaten */
    sa_game_tick(&g_game);
    CHECK_EQ_INT(g_game.food_count, 5);
}

static void test_dead_snake_respawns_after_delay(void)
{
    init_empty_board();
    const sa_point body[] = {{0, 5}};
    const sa_snake *snake = place_snake(0, body, 1, SA_DIR_LEFT);
    sa_game_tick(&g_game);
    CHECK(!snake->alive);
    for (int i = 0; i < SA_RESPAWN_TICKS - 1; ++i) {
        sa_game_tick(&g_game);
        CHECK(!snake->alive);
    }
    sa_game_tick(&g_game);
    CHECK(snake->alive);
    CHECK(snake->length >= 1);
}

static void test_simulation_is_deterministic(void)
{
    static sa_game first;
    static sa_game second;
    const sa_game_config cfg = config(6);
    CHECK_EQ_INT(sa_game_init(&first, &cfg), SA_OK);
    CHECK_EQ_INT(sa_game_init(&second, &cfg), SA_OK);
    uint8_t id = 0;
    CHECK_EQ_INT(sa_game_add_player(&first, "a", &id), SA_OK);
    CHECK_EQ_INT(sa_game_add_player(&second, "a", &id), SA_OK);
    for (int i = 0; i < 200; ++i) {
        const sa_direction dir = (sa_direction)((i / 7) % SA_DIR_COUNT);
        sa_game_set_direction(&first, 0, dir);
        sa_game_set_direction(&second, 0, dir);
        sa_game_tick(&first);
        sa_game_tick(&second);
    }
    CHECK(memcmp(&first, &second, sizeof first) == 0);
}

static void test_long_random_game_keeps_invariants(void)
{
    const sa_game_config cfg = config(SA_MAX_FOOD);
    CHECK_EQ_INT(sa_game_init(&g_game, &cfg), SA_OK);
    for (int i = 0; i < SA_MAX_PLAYERS; ++i) {
        uint8_t id = 0;
        CHECK_EQ_INT(sa_game_add_player(&g_game, "bot", &id), SA_OK);
    }
    uint32_t rng = 7;
    for (int t = 0; t < 5000; ++t) {
        for (uint8_t p = 0; p < SA_MAX_PLAYERS; ++p) {
            rng = rng * 1103515245u + 12345u;
            sa_game_set_direction(&g_game, p, (sa_direction)((rng >> 16) % SA_DIR_COUNT));
        }
        sa_game_tick(&g_game);
        for (uint8_t p = 0; p < SA_MAX_PLAYERS; ++p) {
            const sa_snake *s = &g_game.snakes[p];
            CHECK(s->length <= SA_MAX_SNAKE_LEN);
            for (uint16_t k = 0; k < s->length; ++k) {
                CHECK(s->body[k].x < g_game.width && s->body[k].y < g_game.height);
            }
        }
        CHECK(g_game.food_count <= SA_MAX_FOOD);
    }
}

int main(void)
{
    RUN_TEST(test_init_validates_config);
    RUN_TEST(test_add_players_until_full);
    RUN_TEST(test_remove_player_frees_slot_and_ignores_unknown);
    RUN_TEST(test_snake_moves_one_cell_per_tick);
    RUN_TEST(test_reversal_is_ignored_but_turns_work);
    RUN_TEST(test_wall_collision_kills);
    RUN_TEST(test_self_collision_kills);
    RUN_TEST(test_moving_into_vacated_tail_is_safe);
    RUN_TEST(test_head_on_collision_kills_both);
    RUN_TEST(test_running_into_another_body_kills_only_attacker);
    RUN_TEST(test_body_of_snake_dying_on_wall_is_still_an_obstacle);
    RUN_TEST(test_eating_grows_and_scores);
    RUN_TEST(test_food_is_replenished);
    RUN_TEST(test_dead_snake_respawns_after_delay);
    RUN_TEST(test_simulation_is_deterministic);
    RUN_TEST(test_long_random_game_keeps_invariants);
    return TEST_SUMMARY();
}
