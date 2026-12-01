/**
 * @file main.c
 * @brief arena-server: command-line entry point for the game server.
 */
#include "common/args.h"
#include "common/log.h"
#include "server/server.h"

#include <getopt.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The only global: the signal handler needs to reach the server. It is
 * written once before handlers are installed and only read afterwards. */
static sa_server *g_server = NULL;

static void handle_stop_signal(int signum)
{
    (void)signum;
    sa_server_stop(g_server); /* async-signal-safe: one atomic store */
}

static void print_usage(const char *program)
{
    printf("Usage: %s [options]\n"
           "\n"
           "Run a Serpent Arena game server.\n"
           "\n"
           "Options:\n"
           "  -b, --bind HOST     address to listen on (default: all interfaces)\n"
           "  -p, --port PORT     TCP port (default: %d)\n"
           "  -t, --tick-ms MS    simulation period, %d..%d ms (default: %d)\n"
           "  -W, --width N       board width, %d..%d (default: 30)\n"
           "  -H, --height N      board height, %d..%d (default: 20)\n"
           "  -f, --food N        food items on the board, 0..%d (default: %d)\n"
           "  -s, --seed N        RNG seed for reproducible games (default: 0)\n"
           "  -v, --verbose       debug logging\n"
           "  -h, --help          show this help\n",
           program, SA_DEFAULT_PORT, SA_MIN_TICK_MS, SA_MAX_TICK_MS, SA_DEFAULT_TICK_MS,
           SA_MIN_BOARD_W, SA_MAX_BOARD_W, SA_MIN_BOARD_H, SA_MAX_BOARD_H, SA_MAX_FOOD,
           SA_DEFAULT_FOOD);
}

/* Parses one bounded numeric option, printing a helpful error on failure. */
static bool parse_bounded(const char *option, const char *text, unsigned long min,
                          unsigned long max, unsigned long *out)
{
    if (sa_parse_ulong(text, min, max, out) != SA_OK) {
        fprintf(stderr, "error: %s expects a number in %lu..%lu, got '%s'\n", option, min, max,
                text);
        return false;
    }
    return true;
}

/* Returns 0 on success, 1 on bad usage, 2 if --help was printed. */
static int parse_args(int argc, char **argv, sa_server_config *config)
{
    static const struct option options[] = {
        {"bind", required_argument, NULL, 'b'},  {"port", required_argument, NULL, 'p'},
        {"tick-ms", required_argument, NULL, 't'}, {"width", required_argument, NULL, 'W'},
        {"height", required_argument, NULL, 'H'}, {"food", required_argument, NULL, 'f'},
        {"seed", required_argument, NULL, 's'},  {"verbose", no_argument, NULL, 'v'},
        {"help", no_argument, NULL, 'h'},        {NULL, 0, NULL, 0}};

    int opt = 0;
    unsigned long value = 0;
    while ((opt = getopt_long(argc, argv, "b:p:t:W:H:f:s:vh", options, NULL)) != -1) {
        switch (opt) {
        case 'b':
            if (strlen(optarg) >= sizeof config->bind_host) {
                fprintf(stderr, "error: --bind address too long\n");
                return 1;
            }
            snprintf(config->bind_host, sizeof config->bind_host, "%s", optarg);
            break;
        case 'p':
            if (!parse_bounded("--port", optarg, 1, UINT16_MAX, &value)) {
                return 1;
            }
            config->port = (uint16_t)value;
            break;
        case 't':
            if (!parse_bounded("--tick-ms", optarg, SA_MIN_TICK_MS, SA_MAX_TICK_MS, &value)) {
                return 1;
            }
            config->tick_ms = (uint16_t)value;
            break;
        case 'W':
            if (!parse_bounded("--width", optarg, SA_MIN_BOARD_W, SA_MAX_BOARD_W, &value)) {
                return 1;
            }
            config->game.width = (uint8_t)value;
            break;
        case 'H':
            if (!parse_bounded("--height", optarg, SA_MIN_BOARD_H, SA_MAX_BOARD_H, &value)) {
                return 1;
            }
            config->game.height = (uint8_t)value;
            break;
        case 'f':
            if (!parse_bounded("--food", optarg, 0, SA_MAX_FOOD, &value)) {
                return 1;
            }
            config->game.food_count = (uint8_t)value;
            break;
        case 's':
            if (!parse_bounded("--seed", optarg, 0, UINT32_MAX, &value)) {
                return 1;
            }
            config->game.seed = (uint32_t)value;
            break;
        case 'v':
            sa_log_set_level(SA_LOG_LEVEL_DEBUG);
            break;
        case 'h':
            print_usage(argv[0]);
            return 2;
        default:
            print_usage(argv[0]);
            return 1;
        }
    }
    if (optind < argc) {
        fprintf(stderr, "error: unexpected argument '%s'\n", argv[optind]);
        return 1;
    }
    return 0;
}

static void install_signal_handlers(void)
{
    struct sigaction action;
    memset(&action, 0, sizeof action);
    action.sa_handler = handle_stop_signal;
    sigemptyset(&action.sa_mask);
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);

    /* Writing to a socket whose peer vanished must yield EPIPE, not kill us. */
    signal(SIGPIPE, SIG_IGN);
}

int main(int argc, char **argv)
{
    sa_server_config config;
    sa_server_default_config(&config);

    const int parsed = parse_args(argc, argv, &config);
    if (parsed != 0) {
        return parsed == 2 ? EXIT_SUCCESS : EXIT_FAILURE;
    }

    sa_status status = sa_server_create(&config, &g_server);
    if (status != SA_OK) {
        fprintf(stderr, "error: cannot start server on port %u: %s\n", (unsigned)config.port,
                sa_status_str(status));
        return EXIT_FAILURE;
    }

    install_signal_handlers();
    status = sa_server_run(g_server);
    sa_server_destroy(g_server);
    g_server = NULL;

    if (status != SA_OK) {
        fprintf(stderr, "error: server stopped: %s\n", sa_status_str(status));
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
