/**
 * @file main.c
 * @brief arena-client: command-line entry point for the game client.
 */
#include "client/client.h"
#include "common/args.h"
#include "common/protocol.h"

#include <getopt.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { DEFAULT_PORT = 5555 };

static volatile sig_atomic_t g_stop = 0;

static void handle_stop_signal(int signum)
{
    (void)signum;
    g_stop = 1;
}

static void print_usage(const char *program)
{
    printf("Usage: %s [options]\n"
           "\n"
           "Join a Serpent Arena game server.\n"
           "\n"
           "Options:\n"
           "  -c, --connect HOST  server address (default: 127.0.0.1)\n"
           "  -p, --port PORT     server port (default: %d)\n"
           "  -n, --name NAME     player name, 1..%d printable chars (default: $USER)\n"
           "  -b, --bot           let the autopilot play\n"
           "      --no-color      plain ASCII rendering\n"
           "      --headless      do not render (useful with --bot)\n"
           "      --frames N      exit after N snapshots (0 = never)\n"
           "  -h, --help          show this help\n"
           "\n"
           "Controls: WASD, arrow keys or hjkl to steer, q to quit.\n",
           program, DEFAULT_PORT, SA_MAX_NAME_LEN);
}

static void default_name(char out[SA_NAME_BUF])
{
    const char *user = getenv("USER");
    if (user == NULL || sa_sanitize_name(user, strnlen(user, SA_MAX_NAME_LEN), out) != SA_OK) {
        snprintf(out, SA_NAME_BUF, "player");
    }
}

enum { OPT_NO_COLOR = 1000, OPT_HEADLESS, OPT_FRAMES };

/* Returns 0 on success, 1 on bad usage, 2 if --help was printed. */
static int parse_args(int argc, char **argv, sa_client_config *config)
{
    static const struct option options[] = {
        {"connect", required_argument, NULL, 'c'}, {"port", required_argument, NULL, 'p'},
        {"name", required_argument, NULL, 'n'},    {"bot", no_argument, NULL, 'b'},
        {"no-color", no_argument, NULL, OPT_NO_COLOR}, {"headless", no_argument, NULL, OPT_HEADLESS},
        {"frames", required_argument, NULL, OPT_FRAMES}, {"help", no_argument, NULL, 'h'},
        {NULL, 0, NULL, 0}};

    int opt = 0;
    unsigned long value = 0;
    while ((opt = getopt_long(argc, argv, "c:p:n:bh", options, NULL)) != -1) {
        switch (opt) {
        case 'c':
            config->host = optarg;
            break;
        case 'p':
            if (sa_parse_port(optarg, &config->port) != SA_OK) {
                fprintf(stderr, "error: --port expects 1..65535, got '%s'\n", optarg);
                return 1;
            }
            break;
        case 'n':
            if (sa_sanitize_name(optarg, strlen(optarg), config->name) != SA_OK) {
                fprintf(stderr, "error: --name must be 1..%d characters\n", SA_MAX_NAME_LEN);
                return 1;
            }
            break;
        case 'b':
            config->bot = true;
            break;
        case OPT_NO_COLOR:
            config->use_color = false;
            break;
        case OPT_HEADLESS:
            config->render = false;
            break;
        case OPT_FRAMES:
            if (sa_parse_ulong(optarg, 0, UINT32_MAX, &value) != SA_OK) {
                fprintf(stderr, "error: --frames expects a non-negative number\n");
                return 1;
            }
            config->max_frames = (uint32_t)value;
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

int main(int argc, char **argv)
{
    sa_client_config config;
    memset(&config, 0, sizeof config);
    config.host = "127.0.0.1";
    config.port = DEFAULT_PORT;
    config.render = true;
    config.use_color = true;
    config.stop_flag = &g_stop;
    default_name(config.name);

    const int parsed = parse_args(argc, argv, &config);
    if (parsed != 0) {
        return parsed == 2 ? EXIT_SUCCESS : EXIT_FAILURE;
    }

    struct sigaction action;
    memset(&action, 0, sizeof action);
    action.sa_handler = handle_stop_signal;
    sigemptyset(&action.sa_mask);
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);
    signal(SIGPIPE, SIG_IGN);

    sa_client_result result;
    memset(&result, 0, sizeof result);
    const sa_status status = sa_client_run(&config, &result);
    if (status == SA_ERR_INTERRUPTED && g_stop) {
        return EXIT_FAILURE; /* user pressed Ctrl-C while connecting */
    }
    if (status != SA_OK) {
        fprintf(stderr, "error: %s:%u: %s\n", config.host, (unsigned)config.port,
                sa_status_str(status));
        return EXIT_FAILURE;
    }
    printf("Thanks for playing, %s! Final score: %u\n", config.name,
           (unsigned)result.final_score);
    return EXIT_SUCCESS;
}
