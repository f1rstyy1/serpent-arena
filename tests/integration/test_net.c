#include "common/net.h"
#include "common/protocol.h"
#include "test_framework.h"

#include <pthread.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>

static void make_pair(int fds[2])
{
    CHECK_EQ_INT(socketpair(AF_UNIX, SOCK_STREAM, 0, fds), 0);
}

static void test_frame_roundtrip_over_socketpair(void)
{
    int fds[2];
    make_pair(fds);
    const sa_msg_input input = {SA_DIR_DOWN};
    uint8_t frame[SA_FRAME_HEADER_SIZE + 1];
    size_t length = 0;
    CHECK_EQ_INT(sa_encode_input(&input, frame, sizeof frame, &length), SA_OK);
    CHECK_EQ_INT(sa_net_send_all(fds[0], frame, length), SA_OK);

    sa_frame_header header;
    uint8_t payload[SA_MAX_PAYLOAD];
    CHECK_EQ_INT(sa_net_recv_frame(fds[1], &header, payload, sizeof payload, 3000), SA_OK);
    CHECK_EQ_INT(header.type, SA_MSG_INPUT);
    sa_msg_input decoded;
    CHECK_EQ_INT(sa_decode_input(payload, header.length, &decoded), SA_OK);
    CHECK_EQ_INT(decoded.direction, SA_DIR_DOWN);
    sa_net_close(&fds[0]);
    sa_net_close(&fds[1]);
}

static void test_eof_is_reported_as_closed(void)
{
    int fds[2];
    make_pair(fds);
    sa_net_close(&fds[0]);
    uint8_t byte = 0;
    CHECK_EQ_INT(sa_net_recv_all(fds[1], &byte, 1, 1000), SA_ERR_CLOSED);
    sa_net_close(&fds[1]);
}

static void test_oversized_frame_is_rejected_before_payload(void)
{
    int fds[2];
    make_pair(fds);
    /* Header announces 1000 bytes but the receiver only offers 16. */
    const uint8_t header_bytes[] = {SA_PROTOCOL_VERSION, SA_MSG_STATE, 0x03, 0xE8};
    CHECK_EQ_INT(sa_net_send_all(fds[0], header_bytes, sizeof header_bytes), SA_OK);
    sa_frame_header header;
    uint8_t payload[16];
    CHECK_EQ_INT(sa_net_recv_frame(fds[1], &header, payload, sizeof payload, 3000), SA_ERR_TOO_LARGE);
    sa_net_close(&fds[0]);
    sa_net_close(&fds[1]);
}

static void test_wait_readable_times_out(void)
{
    int fds[2];
    make_pair(fds);
    CHECK_EQ_INT(sa_net_wait_readable(fds[1], 10), SA_ERR_TIMEOUT);
    const uint8_t byte = 1;
    CHECK_EQ_INT(sa_net_send_all(fds[0], &byte, 1), SA_OK);
    CHECK_EQ_INT(sa_net_wait_readable(fds[1], 1000), SA_OK);
    sa_net_close(&fds[0]);
    sa_net_close(&fds[1]);
}

static void test_tcp_listen_connect_on_loopback(void)
{
    int listener = -1;
    CHECK_EQ_INT(sa_net_listen("127.0.0.1", 0, &listener), SA_OK);
    uint16_t port = 0;
    CHECK_EQ_INT(sa_net_local_port(listener, &port), SA_OK);
    CHECK(port != 0);

    int client = -1;
    CHECK_EQ_INT(sa_net_connect("127.0.0.1", port, 3000, &client), SA_OK);
    CHECK_EQ_INT(sa_net_configure_stream(client, 500), SA_OK);
    /* The listener is non-blocking: connect() can return before the kernel
     * queues the connection, so wait for it instead of racing accept()
     * (flaked on macOS CI with EAGAIN). */
    CHECK_EQ_INT(sa_net_wait_readable(listener, 1000), SA_OK);
    int server_side = accept(listener, NULL, NULL);
    CHECK(server_side >= 0);

    const char message[] = "ping";
    CHECK_EQ_INT(sa_net_send_all(client, message, sizeof message), SA_OK);
    char received[sizeof message];
    CHECK_EQ_INT(sa_net_recv_all(server_side, received, sizeof received, 1000), SA_OK);
    CHECK_STR_EQ(received, "ping");

    /* Receive timeout configured above must surface as SA_ERR_TIMEOUT. */
    uint8_t byte = 0;
    CHECK_EQ_INT(sa_net_recv_all(client, &byte, 1, 200), SA_ERR_TIMEOUT);

    sa_net_close(&server_side);
    sa_net_close(&client);
    sa_net_close(&listener);
}

static void test_connect_to_closed_port_fails(void)
{
    int listener = -1;
    CHECK_EQ_INT(sa_net_listen("127.0.0.1", 0, &listener), SA_OK);
    uint16_t port = 0;
    CHECK_EQ_INT(sa_net_local_port(listener, &port), SA_OK);
    sa_net_close(&listener); /* nobody listens there any more */

    int client = -1;
    CHECK_EQ_INT(sa_net_connect("127.0.0.1", port, 3000, &client), SA_ERR_REFUSED);
    CHECK_EQ_INT(client, -1);
}

static void test_invalid_arguments(void)
{
    CHECK_EQ_INT(sa_net_send_all(-1, "x", 1), SA_ERR_INVALID_ARG);
    CHECK_EQ_INT(sa_net_connect(NULL, 1, 1000, NULL), SA_ERR_INVALID_ARG);
    int fd = -1;
    sa_net_close(&fd); /* idempotent on closed descriptors */
    CHECK_EQ_INT(fd, -1);
}

/* Regression (security review): a peer trickling bytes must not be able to
 * extend the deadline, which is total and not per recv() call. */
static void *trickle_writer(void *arg)
{
    const int fd = *(const int *)arg;
    for (int i = 0; i < 10; ++i) {
        const uint8_t byte = 0;
        if (sa_net_send_all(fd, &byte, 1) != SA_OK) {
            break;
        }
        sa_test_sleep_ms(50); /* 50 ms between bytes */
    }
    return NULL;
}

static void test_recv_deadline_is_total_not_per_call(void)
{
    int fds[2];
    make_pair(fds);
    pthread_t writer;
    CHECK_EQ_INT(pthread_create(&writer, NULL, trickle_writer, &fds[0]), 0);
    uint8_t buffer[10];
    /* 10 bytes arrive over ~500 ms; a 200 ms total deadline must expire. */
    CHECK_EQ_INT(sa_net_recv_all(fds[1], buffer, sizeof buffer, 200), SA_ERR_TIMEOUT);
    pthread_join(writer, NULL);
    sa_net_close(&fds[0]);
    sa_net_close(&fds[1]);
}

static void test_try_send_never_blocks_on_full_buffer(void)
{
    int fds[2];
    make_pair(fds);
    static uint8_t chunk[4096];
    CHECK_EQ_INT(sa_net_set_nonblocking(fds[0], true), SA_OK);
    sa_status status = SA_OK;
    /* Nobody reads fds[1], so the socket buffer must fill up eventually. */
    for (int i = 0; i < 100000 && status == SA_OK; ++i) {
        status = sa_net_try_send_all(fds[0], chunk, sizeof chunk);
    }
    CHECK_EQ_INT(status, SA_ERR_TIMEOUT);
    sa_net_close(&fds[0]);
    sa_net_close(&fds[1]);
}

static void test_unknown_host_is_a_resolve_error(void)
{
    int fd = -1;
    CHECK_EQ_INT(sa_net_connect("no-such-host.invalid", 5555, 1000, &fd), SA_ERR_RESOLVE);
    CHECK_EQ_INT(fd, -1);
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    RUN_TEST(test_recv_deadline_is_total_not_per_call);
    RUN_TEST(test_try_send_never_blocks_on_full_buffer);
    RUN_TEST(test_unknown_host_is_a_resolve_error);
    RUN_TEST(test_frame_roundtrip_over_socketpair);
    RUN_TEST(test_eof_is_reported_as_closed);
    RUN_TEST(test_oversized_frame_is_rejected_before_payload);
    RUN_TEST(test_wait_readable_times_out);
    RUN_TEST(test_tcp_listen_connect_on_loopback);
    RUN_TEST(test_connect_to_closed_port_fails);
    RUN_TEST(test_invalid_arguments);
    return TEST_SUMMARY();
}
