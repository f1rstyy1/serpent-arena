/* End-to-end tests: a real server on an ephemeral loopback port, driven by
 * hand-written protocol clients and by the real client library. */
#include "client/client.h"
#include "common/log.h"
#include "common/net.h"
#include "common/protocol.h"
#include "server/server.h"
#include "test_framework.h"

#include <pthread.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>

enum { TEST_HANDSHAKE_MS = 400 };

static sa_server *g_server = NULL;
static pthread_t g_server_thread;
static sa_status g_server_status = SA_ERR_IO;
static uint8_t g_payload[SA_MAX_PAYLOAD];

static void *server_thread(void *arg)
{
    (void)arg;
    g_server_status = sa_server_run(g_server);
    return NULL;
}

static uint16_t start_server(void)
{
    sa_server_config config;
    sa_server_default_config(&config);
    snprintf(config.bind_host, sizeof config.bind_host, "127.0.0.1");
    config.port = 0;
    config.tick_ms = SA_MIN_TICK_MS;
    config.handshake_timeout_ms = TEST_HANDSHAKE_MS;
    CHECK_EQ_INT(sa_server_create(&config, &g_server), SA_OK);
    CHECK_EQ_INT(pthread_create(&g_server_thread, NULL, server_thread, NULL), 0);
    return sa_server_port(g_server);
}

static void stop_server(void)
{
    sa_server_stop(g_server);
    pthread_join(g_server_thread, NULL);
    CHECK_EQ_INT(g_server_status, SA_OK);
    sa_server_destroy(g_server);
    g_server = NULL;
}

static int connect_raw(uint16_t port)
{
    int fd = -1;
    CHECK_EQ_INT(sa_net_connect("127.0.0.1", port, 3000, &fd), SA_OK);
    CHECK_EQ_INT(sa_net_configure_stream(fd, 3000), SA_OK);
    return fd;
}

static void send_hello(int fd, const char *name)
{
    sa_msg_hello hello;
    snprintf(hello.name, sizeof hello.name, "%s", name);
    uint8_t frame[64];
    size_t length = 0;
    CHECK_EQ_INT(sa_encode_hello(&hello, frame, sizeof frame, &length), SA_OK);
    CHECK_EQ_INT(sa_net_send_all(fd, frame, length), SA_OK);
}

/* Performs HELLO/WELCOME and returns the assigned id (or -1). */
static int join_raw(int fd, const char *name)
{
    send_hello(fd, name);
    sa_frame_header header;
    if (sa_net_recv_frame(fd, &header, g_payload, sizeof g_payload, 3000) != SA_OK ||
        header.type != SA_MSG_WELCOME) {
        return -1;
    }
    sa_msg_welcome welcome;
    CHECK_EQ_INT(sa_decode_welcome(g_payload, header.length, &welcome), SA_OK);
    return welcome.player_id;
}

static sa_reject_reason expect_reject(int fd)
{
    sa_frame_header header;
    CHECK_EQ_INT(sa_net_recv_frame(fd, &header, g_payload, sizeof g_payload, 3000), SA_OK);
    CHECK_EQ_INT(header.type, SA_MSG_REJECT);
    sa_msg_reject reject = {SA_REJECT_PROTOCOL};
    CHECK_EQ_INT(sa_decode_reject(g_payload, header.length, &reject), SA_OK);
    return reject.reason;
}

static void test_join_receive_state_and_steer(void)
{
    const uint16_t port = start_server();
    int fd = connect_raw(port);
    const int id = join_raw(fd, "tester");
    CHECK(id >= 0);

    /* The next snapshots must contain us. */
    static sa_snapshot snap;
    bool seen_self = false;
    for (int i = 0; i < 5 && !seen_self; ++i) {
        sa_frame_header header;
        CHECK_EQ_INT(sa_net_recv_frame(fd, &header, g_payload, sizeof g_payload, 3000), SA_OK);
        CHECK_EQ_INT(header.type, SA_MSG_STATE);
        CHECK_EQ_INT(sa_decode_state(g_payload, header.length, &snap), SA_OK);
        for (size_t p = 0; p < snap.player_count; ++p) {
            if (snap.players[p].id == id) {
                seen_self = true;
                CHECK_STR_EQ(snap.players[p].name, "tester");
            }
        }
    }
    CHECK(seen_self);

    /* Steering must be accepted silently (the server keeps streaming). */
    const sa_msg_input input = {SA_DIR_UP};
    uint8_t frame[8];
    size_t length = 0;
    CHECK_EQ_INT(sa_encode_input(&input, frame, sizeof frame, &length), SA_OK);
    CHECK_EQ_INT(sa_net_send_all(fd, frame, length), SA_OK);
    sa_frame_header header;
    CHECK_EQ_INT(sa_net_recv_frame(fd, &header, g_payload, sizeof g_payload, 3000), SA_OK);
    CHECK_EQ_INT(header.type, SA_MSG_STATE);

    CHECK_EQ_INT(sa_encode_bye(frame, sizeof frame, &length), SA_OK);
    CHECK_EQ_INT(sa_net_send_all(fd, frame, length), SA_OK);
    sa_net_close(&fd);
    stop_server();
}

static void test_server_full_rejects_extra_player(void)
{
    const uint16_t port = start_server();
    int fds[SA_MAX_PLAYERS];
    for (int i = 0; i < SA_MAX_PLAYERS; ++i) {
        fds[i] = connect_raw(port);
        CHECK(join_raw(fds[i], "p") >= 0);
    }
    int extra = connect_raw(port);
    send_hello(extra, "late");
    CHECK_EQ_INT(expect_reject(extra), SA_REJECT_SERVER_FULL);
    sa_net_close(&extra);
    for (int i = 0; i < SA_MAX_PLAYERS; ++i) {
        sa_net_close(&fds[i]);
    }
    stop_server();
}

static void test_bad_handshakes_are_rejected(void)
{
    const uint16_t port = start_server();

    int fd = connect_raw(port);
    const uint8_t wrong_version[] = {42, SA_MSG_HELLO, 0, 0};
    CHECK_EQ_INT(sa_net_send_all(fd, wrong_version, sizeof wrong_version), SA_OK);
    CHECK_EQ_INT(expect_reject(fd), SA_REJECT_VERSION);
    sa_net_close(&fd);

    fd = connect_raw(port);
    const uint8_t blank_name[] = {SA_PROTOCOL_VERSION, SA_MSG_HELLO, 0, 3, 2, ' ', ' '};
    CHECK_EQ_INT(sa_net_send_all(fd, blank_name, sizeof blank_name), SA_OK);
    CHECK_EQ_INT(expect_reject(fd), SA_REJECT_BAD_NAME);
    sa_net_close(&fd);

    fd = connect_raw(port);
    const uint8_t input_first[] = {SA_PROTOCOL_VERSION, SA_MSG_INPUT, 0, 1, SA_DIR_UP};
    CHECK_EQ_INT(sa_net_send_all(fd, input_first, sizeof input_first), SA_OK);
    CHECK_EQ_INT(expect_reject(fd), SA_REJECT_PROTOCOL);
    sa_net_close(&fd);

    stop_server();
}

static void test_player_slot_is_freed_on_disconnect(void)
{
    const uint16_t port = start_server();
    int fds[SA_MAX_PLAYERS];
    for (int i = 0; i < SA_MAX_PLAYERS; ++i) {
        fds[i] = connect_raw(port);
        CHECK(join_raw(fds[i], "p") >= 0);
    }
    sa_net_close(&fds[3]); /* abrupt disconnect, no BYE */

    /* The server needs a moment to notice; retry for up to ~2 s. */
    int id = -1;
    for (int attempt = 0; attempt < 40 && id < 0; ++attempt) {
        sa_test_sleep_ms(50);
        int fd = connect_raw(port);
        id = join_raw(fd, "newcomer");
        if (id >= 0) {
            fds[3] = fd;
        } else {
            sa_net_close(&fd);
        }
    }
    CHECK(id >= 0);
    for (int i = 0; i < SA_MAX_PLAYERS; ++i) {
        sa_net_close(&fds[i]);
    }
    stop_server();
}

static void test_real_client_with_bot_plays_and_exits(void)
{
    const uint16_t port = start_server();
    sa_client_config config;
    memset(&config, 0, sizeof config);
    config.host = "127.0.0.1";
    config.port = port;
    snprintf(config.name, sizeof config.name, "botty");
    config.bot = true;
    config.render = false;
    config.max_frames = 30;

    sa_client_result result;
    memset(&result, 0, sizeof result);
    CHECK_EQ_INT(sa_client_run(&config, &result), SA_OK);
    CHECK_EQ_INT(result.frames_received, 30);
    stop_server();
}

static void test_client_reports_connection_refused(void)
{
    int listener = -1;
    CHECK_EQ_INT(sa_net_listen("127.0.0.1", 0, &listener), SA_OK);
    uint16_t port = 0;
    CHECK_EQ_INT(sa_net_local_port(listener, &port), SA_OK);
    sa_net_close(&listener);

    sa_client_config config;
    memset(&config, 0, sizeof config);
    config.host = "127.0.0.1";
    config.port = port;
    snprintf(config.name, sizeof config.name, "nobody");
    CHECK_EQ_INT(sa_client_run(&config, NULL), SA_ERR_REFUSED);
}

/* Regression (security review, reproduced slot-exhaustion attack): a client
 * that trickles its HELLO one byte at a time must be cut off by the total
 * handshake deadline instead of holding its slot forever. */
static void test_trickling_handshake_is_cut_off(void)
{
    const uint16_t port = start_server();
    int fd = connect_raw(port);
    const uint8_t header[] = {SA_PROTOCOL_VERSION, SA_MSG_HELLO, 0, 10};
    CHECK_EQ_INT(sa_net_send_all(fd, header, sizeof header), SA_OK);

    /* Keep sending one byte every 100 ms, past the 400 ms deadline. */
    sa_status status = SA_OK;
    for (int i = 0; i < 10 && status == SA_OK; ++i) {
        sa_test_sleep_ms(100);
        const uint8_t byte = 'x';
        status = sa_net_send_all(fd, &byte, 1);
    }
    /* The server must have hung up: the read side sees EOF or a reset. */
    uint8_t sink[16];
    const sa_status read_status = sa_net_recv_all(fd, sink, sizeof sink, 2000);
    CHECK(read_status == SA_ERR_CLOSED || status != SA_OK);
    sa_net_close(&fd);
    stop_server();
}

static void test_oversized_hello_is_rejected_unread(void)
{
    const uint16_t port = start_server();
    int fd = connect_raw(port);
    const uint8_t header[] = {SA_PROTOCOL_VERSION, SA_MSG_HELLO, 0x0F, 0xA0}; /* 4000 bytes */
    CHECK_EQ_INT(sa_net_send_all(fd, header, sizeof header), SA_OK);
    CHECK_EQ_INT(expect_reject(fd), SA_REJECT_PROTOCOL);
    sa_net_close(&fd);
    stop_server();
}

/* Idle/half-open sockets use the extra pending slots, so all players can
 * still join while they are connected. */
static void test_idle_connections_do_not_lock_out_players(void)
{
    const uint16_t port = start_server();
    int idle[SA_PENDING_SLOTS];
    for (int i = 0; i < SA_PENDING_SLOTS; ++i) {
        idle[i] = connect_raw(port);
    }
    int players[SA_MAX_PLAYERS];
    for (int i = 0; i < SA_MAX_PLAYERS; ++i) {
        players[i] = connect_raw(port);
        CHECK(join_raw(players[i], "p") >= 0);
    }
    for (int i = 0; i < SA_PENDING_SLOTS; ++i) {
        sa_net_close(&idle[i]);
    }
    for (int i = 0; i < SA_MAX_PLAYERS; ++i) {
        sa_net_close(&players[i]);
    }
    stop_server();
}

static void test_server_rejects_invalid_config(void)
{
    sa_server_config config;
    sa_server_default_config(&config);
    config.tick_ms = 1;
    sa_server *server = NULL;
    CHECK_EQ_INT(sa_server_create(&config, &server), SA_ERR_INVALID_ARG);
    sa_server_default_config(&config);
    config.game.width = 255;
    CHECK_EQ_INT(sa_server_create(&config, &server), SA_ERR_INVALID_ARG);
    CHECK(server == NULL);
}

static void ignore_signal(int signum)
{
    (void)signum;
}

/* Regression: EINTR in the accept loop (any signal with a handler, such as
 * the SIGINT handler in arena-server) must not be treated as a fatal error. */
static void test_signal_does_not_kill_accept_loop(void)
{
    struct sigaction action;
    memset(&action, 0, sizeof action);
    action.sa_handler = ignore_signal; /* no SA_RESTART: poll() gets EINTR */
    sigemptyset(&action.sa_mask);
    sigaction(SIGUSR1, &action, NULL);

    const uint16_t port = start_server();
    sa_test_sleep_ms(50);
    for (int i = 0; i < 5; ++i) {
        pthread_kill(g_server_thread, SIGUSR1);
        sa_test_sleep_ms(20);
    }
    int fd = connect_raw(port);
    CHECK(join_raw(fd, "survivor") >= 0); /* still serving */
    sa_net_close(&fd);
    stop_server(); /* asserts the run loop returned SA_OK */
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    sa_log_set_level(SA_LOG_LEVEL_WARN);
    RUN_TEST(test_join_receive_state_and_steer);
    RUN_TEST(test_server_full_rejects_extra_player);
    RUN_TEST(test_bad_handshakes_are_rejected);
    RUN_TEST(test_player_slot_is_freed_on_disconnect);
    RUN_TEST(test_real_client_with_bot_plays_and_exits);
    RUN_TEST(test_client_reports_connection_refused);
    RUN_TEST(test_server_rejects_invalid_config);
    RUN_TEST(test_trickling_handshake_is_cut_off);
    RUN_TEST(test_oversized_hello_is_rejected_unread);
    RUN_TEST(test_idle_connections_do_not_lock_out_players);
    RUN_TEST(test_signal_does_not_kill_accept_loop);
    return TEST_SUMMARY();
}
