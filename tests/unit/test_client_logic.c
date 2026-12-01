/* Unit tests for the client's pure logic: key parsing, rendering, bot. */
#include "client/bot.h"
#include "client/input.h"
#include "client/render.h"
#include "test_framework.h"

static void test_input_letters_and_vi_keys(void)
{
    const unsigned char keys[] = "wasdWASDhjklq";
    const sa_direction expected[] = {SA_DIR_UP,   SA_DIR_LEFT, SA_DIR_DOWN, SA_DIR_RIGHT,
                                     SA_DIR_UP,   SA_DIR_LEFT, SA_DIR_DOWN, SA_DIR_RIGHT,
                                     SA_DIR_LEFT, SA_DIR_DOWN, SA_DIR_UP,   SA_DIR_RIGHT};
    for (size_t i = 0; i < 12; ++i) {
        const sa_input_event ev = sa_input_parse(keys + i, 1);
        CHECK_EQ_INT(ev.action, SA_ACTION_MOVE);
        CHECK_EQ_INT(ev.direction, expected[i]);
        CHECK_EQ_INT(ev.consumed, 1);
    }
    CHECK_EQ_INT(sa_input_parse(keys + 12, 1).action, SA_ACTION_QUIT);
}

static void test_input_arrow_sequences(void)
{
    const unsigned char up[] = {0x1B, '[', 'A'};
    const unsigned char left_app_mode[] = {0x1B, 'O', 'D'};
    sa_input_event ev = sa_input_parse(up, sizeof up);
    CHECK_EQ_INT(ev.action, SA_ACTION_MOVE);
    CHECK_EQ_INT(ev.direction, SA_DIR_UP);
    CHECK_EQ_INT(ev.consumed, 3);
    ev = sa_input_parse(left_app_mode, sizeof left_app_mode);
    CHECK_EQ_INT(ev.direction, SA_DIR_LEFT);
}

static void test_input_unknown_bytes_are_consumed(void)
{
    const unsigned char junk[] = {'x', 0x1B};
    CHECK_EQ_INT(sa_input_parse(junk, 2).action, SA_ACTION_NONE);
    CHECK_EQ_INT(sa_input_parse(junk, 2).consumed, 1);
    CHECK_EQ_INT(sa_input_parse(junk + 1, 1).consumed, 1); /* lone ESC */
    CHECK_EQ_INT(sa_input_parse(junk, 0).consumed, 0);
    CHECK_EQ_INT(sa_input_parse(NULL, 5).action, SA_ACTION_NONE);
}

static sa_snapshot g_snap;

static void make_scene(void)
{
    memset(&g_snap, 0, sizeof g_snap);
    g_snap.width = 12;
    g_snap.height = 10;
    g_snap.tick = 99;
    g_snap.food_count = 1;
    g_snap.food[0] = (sa_point){8, 5};
    g_snap.player_count = 1;
    sa_snapshot_player *p = &g_snap.players[0];
    p->id = 2;
    p->alive = true;
    p->score = 4;
    snprintf(p->name, SA_NAME_BUF, "%s", "zoe");
    p->length = 2;
    p->body[0] = (sa_point){5, 5};
    p->body[1] = (sa_point){4, 5};
}

static void test_render_contains_board_and_scoreboard(void)
{
    make_scene();
    static char out[SA_RENDER_BUFFER_SIZE];
    const sa_render_options options = {2, false, "hello"};
    const size_t length = sa_render_snapshot(&g_snap, &options, out, sizeof out);
    CHECK(length > 0);
    CHECK_EQ_INT(strlen(out), length);
    CHECK(strstr(out, "zoe") != NULL);
    CHECK(strstr(out, "@@") != NULL); /* head */
    CHECK(strstr(out, "cc") != NULL); /* body glyph for id 2 */
    CHECK(strstr(out, "<>") != NULL); /* food */
    CHECK(strstr(out, "hello") != NULL);
    CHECK(strstr(out, "\x1b[4") == NULL); /* no colour codes in plain mode */
}

static void test_render_reports_small_buffer(void)
{
    make_scene();
    char tiny[32];
    const sa_render_options options = {0, true, NULL};
    CHECK_EQ_INT(sa_render_snapshot(&g_snap, &options, tiny, sizeof tiny), 0);
    CHECK_EQ_INT(tiny[0], '\0');
    CHECK_EQ_INT(sa_render_snapshot(NULL, &options, tiny, sizeof tiny), 0);
}

static void test_bot_heads_towards_food(void)
{
    make_scene(); /* head (5,5) moving right, food at (8,5) */
    CHECK_EQ_INT(sa_bot_choose(&g_snap, 2, SA_DIR_RIGHT), SA_DIR_RIGHT);
    g_snap.food[0] = (sa_point){5, 1}; /* food straight up */
    CHECK_EQ_INT(sa_bot_choose(&g_snap, 2, SA_DIR_RIGHT), SA_DIR_UP);
}

static void test_bot_avoids_walls_and_bodies(void)
{
    make_scene();
    sa_snapshot_player *p = &g_snap.players[0];
    p->body[0] = (sa_point){11, 5}; /* at the right wall */
    p->body[1] = (sa_point){10, 5};
    g_snap.food[0] = (sa_point){11, 9};
    const sa_direction dir = sa_bot_choose(&g_snap, 2, SA_DIR_RIGHT);
    CHECK(dir != SA_DIR_RIGHT); /* would hit the wall */
    CHECK(dir != SA_DIR_LEFT);  /* would hit its own neck */
    CHECK_EQ_INT(dir, SA_DIR_DOWN);
}

static void test_bot_handles_absent_player(void)
{
    make_scene();
    CHECK_EQ_INT(sa_bot_choose(&g_snap, 7, SA_DIR_LEFT), SA_DIR_LEFT);
    CHECK_EQ_INT(sa_bot_choose(NULL, 2, SA_DIR_LEFT), SA_DIR_UP);
}

int main(void)
{
    RUN_TEST(test_input_letters_and_vi_keys);
    RUN_TEST(test_input_arrow_sequences);
    RUN_TEST(test_input_unknown_bytes_are_consumed);
    RUN_TEST(test_render_contains_board_and_scoreboard);
    RUN_TEST(test_render_reports_small_buffer);
    RUN_TEST(test_bot_heads_towards_food);
    RUN_TEST(test_bot_avoids_walls_and_bodies);
    RUN_TEST(test_bot_handles_absent_player);
    return TEST_SUMMARY();
}
