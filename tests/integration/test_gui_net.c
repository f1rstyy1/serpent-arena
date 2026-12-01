/* Tests for the GUI's networking back end: the non-blocking session
 * (client/session.h) and in-process hosting with bots (gui/host.h).
 * Everything runs against real servers on loopback; no graphics needed. */
#include "client/session.h"
#include "common/log.h"
#include "common/net.h"
#include "gui/host.h"
#include "test_framework.h"

#include <signal.h>
#include <time.h>

enum { WAIT_MS = 3000, STEP_MS = 10 };

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void sleep_ms(long ms)
{
    const struct timespec pause = {ms / 1000, (ms % 1000) * 1000000L};
    nanosleep(&pause, NULL);
}

/* Polls until the session reaches @p wanted (or ENDED); returns the last info. */
static sa_session_info wait_state(sa_session *session, sa_session_state wanted)
{
    const long long deadline = now_ms() + WAIT_MS;
    sa_session_info info = sa_session_poll(session);
    while (info.state != wanted && info.state != SA_SESSION_ENDED && now_ms() < deadline) {
        sleep_ms(STEP_MS);
        info = sa_session_poll(session);
    }
    return info;
}

/* Waits for a snapshot in which @p predicate holds. */
static bool wait_snapshot(sa_session *session, sa_snapshot *snap, uint8_t self_id,
                          bool (*predicate)(const sa_snapshot *, uint8_t))
{
    uint32_t seq = 0;
    const long long deadline = now_ms() + WAIT_MS;
    while (now_ms() < deadline) {
        if (sa_session_latest(session, snap, &seq) && predicate(snap, self_id)) {
            return true;
        }
        sleep_ms(STEP_MS);
    }
    return false;
}

static bool contains_self(const sa_snapshot *snap, uint8_t self_id)
{
    for (size_t i = 0; i < snap->player_count; ++i) {
        if (snap->players[i].id == self_id) {
            return true;
        }
    }
    return false;
}

static bool has_three_players(const sa_snapshot *snap, uint8_t self_id)
{
    (void)self_id;
    return snap->player_count == 3;
}

static uint16_t unused_port(void)
{
    int listener = -1;
    uint16_t port = 0;
    CHECK_EQ_INT(sa_net_listen("127.0.0.1", 0, &listener), SA_OK);
    CHECK_EQ_INT(sa_net_local_port(listener, &port), SA_OK);
    sa_net_close(&listener);
    return port;
}

static void test_session_joins_host_and_receives_snapshots(void)
{
    sa_host *host = NULL;
    CHECK_EQ_INT(sa_host_start(0, &host), SA_OK);
    sa_session *session = NULL;
    CHECK_EQ_INT(sa_session_start("127.0.0.1", sa_host_port(host), "alice", &session), SA_OK);

    const sa_session_info info = wait_state(session, SA_SESSION_PLAYING);
    CHECK_EQ_INT(info.state, SA_SESSION_PLAYING);
    CHECK(info.board_width >= SA_MIN_BOARD_W && info.board_height >= SA_MIN_BOARD_H);

    static sa_snapshot snap;
    CHECK(wait_snapshot(session, &snap, info.player_id, contains_self));
    CHECK_EQ_INT(sa_session_steer(session, SA_DIR_UP), SA_OK);
    CHECK_EQ_INT(sa_session_steer(session, (sa_direction)42), SA_ERR_INVALID_ARG);

    sa_session_close(session);
    sa_host_stop(host);
}

static void test_latest_reports_only_new_snapshots(void)
{
    sa_host *host = NULL;
    CHECK_EQ_INT(sa_host_start(0, &host), SA_OK);
    sa_session *session = NULL;
    CHECK_EQ_INT(sa_session_start("127.0.0.1", sa_host_port(host), "frank", &session), SA_OK);
    const sa_session_info info = wait_state(session, SA_SESSION_PLAYING);
    static sa_snapshot snap;
    CHECK(wait_snapshot(session, &snap, info.player_id, contains_self));

    /* Right after a read the same sequence number yields "nothing new"
     * (ticks are 100 ms apart, so two immediate calls see the same seq). */
    uint32_t seq = 0;
    CHECK(sa_session_latest(session, &snap, &seq));
    const uint32_t first = seq;
    const bool again = sa_session_latest(session, &snap, &seq);
    CHECK(!again || seq != first);
    CHECK(!sa_session_latest(NULL, &snap, &seq));

    sa_session_close(session);
    sa_host_stop(host);
}

static void test_session_reports_refused_with_advice(void)
{
    sa_session *session = NULL;
    CHECK_EQ_INT(sa_session_start("127.0.0.1", unused_port(), "bob", &session), SA_OK);
    const sa_session_info info = wait_state(session, SA_SESSION_ENDED);
    CHECK_EQ_INT(info.state, SA_SESSION_ENDED);
    CHECK_EQ_INT(info.end_status, SA_ERR_REFUSED);
    CHECK(strstr(sa_session_explain(&info), "Host game") != NULL);
    CHECK_EQ_INT(sa_session_steer(session, SA_DIR_UP), SA_ERR_CLOSED);
    sa_session_close(session);
}

static void test_session_rejects_bad_arguments(void)
{
    sa_session *session = (sa_session *)&session; /* must be reset to NULL */
    CHECK_EQ_INT(sa_session_start("127.0.0.1", 5555, "   ", &session), SA_ERR_INVALID_ARG);
    CHECK(session == NULL);
    CHECK_EQ_INT(sa_session_start("", 5555, "x", &session), SA_ERR_INVALID_ARG);
    CHECK_EQ_INT(sa_session_start(NULL, 5555, "x", &session), SA_ERR_INVALID_ARG);
    CHECK_EQ_INT(sa_session_start("127.0.0.1", 0, "x", &session), SA_ERR_INVALID_ARG);
    CHECK_EQ_INT(sa_session_start("127.0.0.1", 5555, "x", NULL), SA_ERR_INVALID_ARG);
    sa_session_close(NULL); /* no-op */
    CHECK_EQ_INT(sa_session_poll(NULL).state, SA_SESSION_ENDED);
}

/* "Cancel" must be instant even while the handshake is still waiting: a
 * listener that never accepts leaves the session stuck in CONNECTING. */
static void test_close_while_connecting_returns_immediately(void)
{
    int listener = -1;
    uint16_t port = 0;
    CHECK_EQ_INT(sa_net_listen("127.0.0.1", 0, &listener), SA_OK);
    CHECK_EQ_INT(sa_net_local_port(listener, &port), SA_OK);

    sa_session *session = NULL;
    CHECK_EQ_INT(sa_session_start("127.0.0.1", port, "carol", &session), SA_OK);
    sleep_ms(50);
    CHECK_EQ_INT(sa_session_poll(session).state, SA_SESSION_CONNECTING);

    const long long started = now_ms();
    sa_session_close(session);
    CHECK(now_ms() - started < 100);
    sa_net_close(&listener); /* lets the detached thread finish and free */
    sleep_ms(100);
}

static void test_session_ends_when_host_leaves(void)
{
    sa_host *host = NULL;
    CHECK_EQ_INT(sa_host_start(0, &host), SA_OK);
    sa_session *session = NULL;
    CHECK_EQ_INT(sa_session_start("127.0.0.1", sa_host_port(host), "dave", &session), SA_OK);
    CHECK_EQ_INT(wait_state(session, SA_SESSION_PLAYING).state, SA_SESSION_PLAYING);

    sa_host_stop(host);
    const sa_session_info info = wait_state(session, SA_SESSION_ENDED);
    CHECK_EQ_INT(info.state, SA_SESSION_ENDED);
    CHECK(info.end_status != SA_OK);
    CHECK(strlen(sa_session_explain(&info)) > 0);
    sa_session_close(session);
}

static void test_host_bots_join_and_are_capped(void)
{
    sa_host *host = NULL;
    CHECK_EQ_INT(sa_host_start(0, &host), SA_OK);
    CHECK_EQ_INT(sa_host_add_bot(host), SA_OK);
    CHECK_EQ_INT(sa_host_add_bot(host), SA_OK);
    CHECK_EQ_INT(sa_host_bot_count(host), 2);

    sa_session *session = NULL;
    CHECK_EQ_INT(sa_session_start("127.0.0.1", sa_host_port(host), "erin", &session), SA_OK);
    const sa_session_info info = wait_state(session, SA_SESSION_PLAYING);
    static sa_snapshot snap;
    CHECK(wait_snapshot(session, &snap, info.player_id, has_three_players));

    for (size_t i = 2; i < SA_HOST_MAX_BOTS; ++i) {
        CHECK_EQ_INT(sa_host_add_bot(host), SA_OK);
    }
    CHECK_EQ_INT(sa_host_add_bot(host), SA_ERR_FULL);
    CHECK_EQ_INT(sa_host_add_bot(NULL), SA_ERR_INVALID_ARG);

    /* 7 bots + erin = 8 players: once all bots are in, the next player is
     * told the server is full. */
    static sa_snapshot full;
    uint32_t seq = 0;
    const long long deadline = now_ms() + WAIT_MS;
    while ((full.player_count < SA_MAX_PLAYERS) && now_ms() < deadline) {
        (void)sa_session_latest(session, &full, &seq);
        sleep_ms(STEP_MS);
    }
    CHECK_EQ_INT(full.player_count, SA_MAX_PLAYERS);

    sa_session *extra = NULL;
    CHECK_EQ_INT(sa_session_start("127.0.0.1", sa_host_port(host), "late", &extra), SA_OK);
    const sa_session_info rejected = wait_state(extra, SA_SESSION_ENDED);
    CHECK_EQ_INT(rejected.end_status, SA_ERR_REJECTED);
    CHECK_EQ_INT(rejected.reject_reason, SA_REJECT_SERVER_FULL);
    CHECK(strstr(sa_session_explain(&rejected), "full") != NULL);

    sa_session_close(extra);
    sa_session_close(session);
    sa_host_stop(host);
}

static void test_host_on_busy_port_fails_cleanly(void)
{
    sa_host *first = NULL;
    CHECK_EQ_INT(sa_host_start(0, &first), SA_OK);
    sa_host *second = (sa_host *)&second;
    CHECK(sa_host_start(sa_host_port(first), &second) != SA_OK);
    CHECK(second == NULL);
    sa_host_stop(first);
    sa_host_stop(NULL); /* no-op */
}

static void test_lan_addresses_skip_loopback(void)
{
    char addresses[4][SA_ADDR_BUF];
    const size_t count = sa_lan_addresses(addresses, 4);
    CHECK(count <= 4);
    for (size_t i = 0; i < count; ++i) {
        CHECK(strncmp(addresses[i], "127.", 4) != 0);
        CHECK(strncmp(addresses[i], "169.254.", 8) != 0);
    }
    CHECK_EQ_INT(sa_lan_addresses(addresses, 0), 0);
    CHECK_EQ_INT(sa_lan_addresses(NULL, 4), 0);
}

static void test_explain_covers_every_ending(void)
{
    sa_session_info info;
    memset(&info, 0, sizeof info);
    const sa_status statuses[] = {SA_OK, SA_ERR_REFUSED, SA_ERR_TIMEOUT, SA_ERR_RESOLVE,
                                  SA_ERR_CLOSED, SA_ERR_VERSION, SA_ERR_REJECTED,
                                  SA_ERR_INVALID_ARG, SA_ERR_IO};
    for (size_t i = 0; i < sizeof statuses / sizeof statuses[0]; ++i) {
        info.end_status = statuses[i];
        CHECK(strlen(sa_session_explain(&info)) > 0);
    }
    CHECK(sa_session_explain(NULL) != NULL);
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    sa_log_set_level(SA_LOG_LEVEL_ERROR);
    RUN_TEST(test_session_joins_host_and_receives_snapshots);
    RUN_TEST(test_latest_reports_only_new_snapshots);
    RUN_TEST(test_session_reports_refused_with_advice);
    RUN_TEST(test_session_rejects_bad_arguments);
    RUN_TEST(test_close_while_connecting_returns_immediately);
    RUN_TEST(test_session_ends_when_host_leaves);
    RUN_TEST(test_host_bots_join_and_are_capped);
    RUN_TEST(test_host_on_busy_port_fails_cleanly);
    RUN_TEST(test_lan_addresses_skip_loopback);
    RUN_TEST(test_explain_covers_every_ending);
    return TEST_SUMMARY();
}
