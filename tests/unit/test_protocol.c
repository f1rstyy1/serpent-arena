#include "common/protocol.h"
#include "test_framework.h"

static uint8_t g_frame[SA_MAX_FRAME];

/* Splits an encoded frame into header + payload pointer. */
static const uint8_t *decode_frame(size_t frame_len, sa_frame_header *header)
{
    CHECK(frame_len >= SA_FRAME_HEADER_SIZE);
    CHECK_EQ_INT(sa_frame_header_decode(g_frame, header), SA_OK);
    CHECK_EQ_INT(header->length + SA_FRAME_HEADER_SIZE, frame_len);
    return g_frame + SA_FRAME_HEADER_SIZE;
}

static void test_hello_roundtrip(void)
{
    sa_msg_hello hello = {"alice"};
    size_t length = 0;
    CHECK_EQ_INT(sa_encode_hello(&hello, g_frame, sizeof g_frame, &length), SA_OK);
    sa_frame_header header;
    const uint8_t *payload = decode_frame(length, &header);
    CHECK_EQ_INT(header.type, SA_MSG_HELLO);
    sa_msg_hello decoded;
    CHECK_EQ_INT(sa_decode_hello(payload, header.length, &decoded), SA_OK);
    CHECK_STR_EQ(decoded.name, "alice");
}

static void test_welcome_reject_input_bye_roundtrip(void)
{
    size_t length = 0;
    sa_frame_header header;

    const sa_msg_welcome welcome = {3, 30, 20, 100};
    CHECK_EQ_INT(sa_encode_welcome(&welcome, g_frame, sizeof g_frame, &length), SA_OK);
    const uint8_t *payload = decode_frame(length, &header);
    sa_msg_welcome w;
    CHECK_EQ_INT(sa_decode_welcome(payload, header.length, &w), SA_OK);
    CHECK_EQ_INT(w.player_id, 3);
    CHECK_EQ_INT(w.width, 30);
    CHECK_EQ_INT(w.height, 20);
    CHECK_EQ_INT(w.tick_ms, 100);

    const sa_msg_reject reject = {SA_REJECT_SERVER_FULL};
    CHECK_EQ_INT(sa_encode_reject(&reject, g_frame, sizeof g_frame, &length), SA_OK);
    payload = decode_frame(length, &header);
    sa_msg_reject r;
    CHECK_EQ_INT(sa_decode_reject(payload, header.length, &r), SA_OK);
    CHECK_EQ_INT(r.reason, SA_REJECT_SERVER_FULL);

    const sa_msg_input input = {SA_DIR_LEFT};
    CHECK_EQ_INT(sa_encode_input(&input, g_frame, sizeof g_frame, &length), SA_OK);
    payload = decode_frame(length, &header);
    sa_msg_input i;
    CHECK_EQ_INT(sa_decode_input(payload, header.length, &i), SA_OK);
    CHECK_EQ_INT(i.direction, SA_DIR_LEFT);

    CHECK_EQ_INT(sa_encode_bye(g_frame, sizeof g_frame, &length), SA_OK);
    (void)decode_frame(length, &header);
    CHECK_EQ_INT(header.type, SA_MSG_BYE);
    CHECK_EQ_INT(header.length, 0);
}

static sa_snapshot make_snapshot(void)
{
    sa_snapshot snap;
    memset(&snap, 0, sizeof snap);
    snap.tick = 123456;
    snap.width = 30;
    snap.height = 20;
    snap.food_count = 2;
    snap.food[0] = (sa_point){1, 2};
    snap.food[1] = (sa_point){29, 19};
    snap.player_count = 2;
    snap.players[0].id = 0;
    snap.players[0].alive = true;
    snap.players[0].score = 7;
    snprintf(snap.players[0].name, SA_NAME_BUF, "%s", "bob");
    snap.players[0].length = 3;
    snap.players[0].body[0] = (sa_point){5, 5};
    snap.players[0].body[1] = (sa_point){4, 5};
    snap.players[0].body[2] = (sa_point){3, 5};
    snap.players[1].id = 5;
    snap.players[1].alive = false;
    snprintf(snap.players[1].name, SA_NAME_BUF, "%s", "carol");
    return snap;
}

static void test_state_roundtrip(void)
{
    const sa_snapshot snap = make_snapshot();
    size_t length = 0;
    CHECK_EQ_INT(sa_encode_state(&snap, g_frame, sizeof g_frame, &length), SA_OK);
    sa_frame_header header;
    const uint8_t *payload = decode_frame(length, &header);

    static sa_snapshot decoded;
    CHECK_EQ_INT(sa_decode_state(payload, header.length, &decoded), SA_OK);
    CHECK_EQ_INT(decoded.tick, 123456);
    CHECK_EQ_INT(decoded.food_count, 2);
    CHECK_EQ_INT(decoded.food[1].x, 29);
    CHECK_EQ_INT(decoded.player_count, 2);
    CHECK_STR_EQ(decoded.players[0].name, "bob");
    CHECK_EQ_INT(decoded.players[0].score, 7);
    CHECK_EQ_INT(decoded.players[0].length, 3);
    CHECK_EQ_INT(decoded.players[0].body[2].x, 3);
    CHECK(decoded.players[0].alive);
    CHECK(!decoded.players[1].alive);
    CHECK_EQ_INT(decoded.players[1].id, 5);
}

static void test_max_size_state_fits_in_one_frame(void)
{
    static sa_snapshot snap;
    memset(&snap, 0, sizeof snap);
    snap.width = SA_MAX_BOARD_W;
    snap.height = SA_MAX_BOARD_H;
    snap.food_count = SA_MAX_FOOD;
    snap.player_count = SA_MAX_PLAYERS;
    for (uint8_t p = 0; p < SA_MAX_PLAYERS; ++p) {
        snap.players[p].id = p;
        snap.players[p].alive = true;
        memset(snap.players[p].name, 'x', SA_MAX_NAME_LEN);
        snap.players[p].length = SA_MAX_SNAKE_LEN;
    }
    size_t length = 0;
    CHECK_EQ_INT(sa_encode_state(&snap, g_frame, sizeof g_frame, &length), SA_OK);
    CHECK(length <= SA_MAX_FRAME);
}

static void test_header_validation(void)
{
    sa_frame_header header;
    const uint8_t bad_version[] = {99, SA_MSG_HELLO, 0, 0};
    CHECK_EQ_INT(sa_frame_header_decode(bad_version, &header), SA_ERR_VERSION);
    const uint8_t bad_type[] = {SA_PROTOCOL_VERSION, 0x7F, 0, 0};
    CHECK_EQ_INT(sa_frame_header_decode(bad_type, &header), SA_ERR_PROTOCOL);
    const uint8_t too_large[] = {SA_PROTOCOL_VERSION, SA_MSG_STATE, 0xFF, 0xFF};
    CHECK_EQ_INT(sa_frame_header_decode(too_large, &header), SA_ERR_TOO_LARGE);
}

static void test_truncated_and_trailing_payloads_are_rejected(void)
{
    sa_msg_input input;
    const uint8_t empty[1] = {0};
    CHECK_EQ_INT(sa_decode_input(empty, 0, &input), SA_ERR_PROTOCOL);
    const uint8_t trailing[] = {SA_DIR_UP, 0x00};
    CHECK_EQ_INT(sa_decode_input(trailing, sizeof trailing, &input), SA_ERR_PROTOCOL);
    const uint8_t bad_dir[] = {9};
    CHECK_EQ_INT(sa_decode_input(bad_dir, sizeof bad_dir, &input), SA_ERR_PROTOCOL);

    /* Every strict prefix of a valid snapshot must be rejected. */
    const sa_snapshot snap = make_snapshot();
    size_t length = 0;
    CHECK_EQ_INT(sa_encode_state(&snap, g_frame, sizeof g_frame, &length), SA_OK);
    static sa_snapshot decoded;
    const size_t payload_len = length - SA_FRAME_HEADER_SIZE;
    for (size_t cut = 0; cut < payload_len; ++cut) {
        CHECK_EQ_INT(sa_decode_state(g_frame + SA_FRAME_HEADER_SIZE, cut, &decoded),
                     SA_ERR_PROTOCOL);
    }
}

static void test_state_rejects_out_of_bounds_coordinates(void)
{
    sa_snapshot snap = make_snapshot();
    size_t length = 0;
    CHECK_EQ_INT(sa_encode_state(&snap, g_frame, sizeof g_frame, &length), SA_OK);
    /* payload: tick(4) w(1) h(1) food_count(1) food0.x ... -> corrupt food0.x */
    g_frame[SA_FRAME_HEADER_SIZE + 7] = 200;
    static sa_snapshot decoded;
    CHECK_EQ_INT(sa_decode_state(g_frame + SA_FRAME_HEADER_SIZE, length - SA_FRAME_HEADER_SIZE,
                                 &decoded),
                 SA_ERR_PROTOCOL);
    CHECK_EQ_INT(decoded.player_count, 0); /* never half-decoded */
}

static void test_state_rejects_duplicate_player_ids(void)
{
    sa_snapshot snap = make_snapshot();
    snap.players[1].id = snap.players[0].id;
    size_t length = 0;
    CHECK_EQ_INT(sa_encode_state(&snap, g_frame, sizeof g_frame, &length), SA_OK);
    static sa_snapshot decoded;
    CHECK_EQ_INT(sa_decode_state(g_frame + SA_FRAME_HEADER_SIZE, length - SA_FRAME_HEADER_SIZE,
                                 &decoded),
                 SA_ERR_PROTOCOL);
}

static void test_encoders_validate_arguments(void)
{
    size_t length = 0;
    const sa_msg_input bad_input = {(sa_direction)7};
    CHECK_EQ_INT(sa_encode_input(&bad_input, g_frame, sizeof g_frame, &length),
                 SA_ERR_INVALID_ARG);
    const sa_msg_welcome bad_welcome = {SA_MAX_PLAYERS, 30, 20, 100};
    CHECK_EQ_INT(sa_encode_welcome(&bad_welcome, g_frame, sizeof g_frame, &length),
                 SA_ERR_INVALID_ARG);
    sa_msg_hello empty = {""};
    CHECK_EQ_INT(sa_encode_hello(&empty, g_frame, sizeof g_frame, &length), SA_ERR_INVALID_ARG);
    sa_msg_hello hello = {"dave"};
    CHECK_EQ_INT(sa_encode_hello(&hello, g_frame, 3, &length), SA_ERR_TOO_LARGE);
}

static void test_name_sanitising(void)
{
    char out[SA_NAME_BUF];
    CHECK_EQ_INT(sa_sanitize_name("  neo  ", 7, out), SA_OK);
    CHECK_STR_EQ(out, "neo");

    /* A terminal escape sequence must never reach other players' screens. */
    const char evil[] = "\x1b[2Jhax\n";
    CHECK_EQ_INT(sa_sanitize_name(evil, sizeof evil - 1, out), SA_OK);
    CHECK_STR_EQ(out, "_[2Jhax_");

    CHECK_EQ_INT(sa_sanitize_name("", 0, out), SA_ERR_INVALID_ARG);
    CHECK_EQ_INT(sa_sanitize_name("    ", 4, out), SA_ERR_INVALID_ARG);
    CHECK_EQ_INT(sa_sanitize_name("0123456789abcdef", 16, out), SA_ERR_INVALID_ARG);
    CHECK_EQ_INT(sa_sanitize_name("0123456789abcde", 15, out), SA_OK);
}

static void test_hello_with_blank_name_is_invalid_arg(void)
{
    const uint8_t payload[] = {3, ' ', ' ', ' '};
    sa_msg_hello hello;
    CHECK_EQ_INT(sa_decode_hello(payload, sizeof payload, &hello), SA_ERR_INVALID_ARG);
    const uint8_t too_long[] = {40};
    CHECK_EQ_INT(sa_decode_hello(too_long, sizeof too_long, &hello), SA_ERR_PROTOCOL);
}

int main(void)
{
    RUN_TEST(test_hello_roundtrip);
    RUN_TEST(test_welcome_reject_input_bye_roundtrip);
    RUN_TEST(test_state_roundtrip);
    RUN_TEST(test_max_size_state_fits_in_one_frame);
    RUN_TEST(test_header_validation);
    RUN_TEST(test_truncated_and_trailing_payloads_are_rejected);
    RUN_TEST(test_state_rejects_out_of_bounds_coordinates);
    RUN_TEST(test_state_rejects_duplicate_player_ids);
    RUN_TEST(test_encoders_validate_arguments);
    RUN_TEST(test_name_sanitising);
    RUN_TEST(test_hello_with_blank_name_is_invalid_arg);
    return TEST_SUMMARY();
}
