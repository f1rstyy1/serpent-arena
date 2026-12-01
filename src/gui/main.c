/**
 * @file main.c
 * @brief arena-gui: graphical Serpent Arena client (raylib).
 *
 * Three screens form a small state machine:
 *
 *     MENU --Join--> CONNECTING --WELCOME--> GAME
 *       ^   --Host--> (start server) ---^      |
 *       +-------- error / Esc / host left -----+
 *
 * All networking happens on background threads (session.h, host.h); the
 * main thread only polls them, so the window never freezes.
 */
#include "client/session.h"
#include "common/args.h"
#include "common/protocol.h"
#include "gui/board_view.h"
#include "gui/host.h"
#include "gui/ui.h"

#include <getopt.h>
#include <math.h>
#include <raylib.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    WINDOW_W = 1200,
    WINDOW_H = 760,
    WINDOW_MIN_W = 960,
    WINDOW_MIN_H = 640,
    TARGET_FPS = 60,
    DEFAULT_PORT = 5555,
    MAX_LAN = 4,
    MESSAGE_BUF = 256,
    LINE_BUF = 160,
    FIELD_COUNT = 3
};

typedef enum screen { SCREEN_MENU, SCREEN_CONNECTING, SCREEN_GAME } screen;
typedef enum field_id { FIELD_NAME, FIELD_ADDRESS, FIELD_PORT } field_id;

typedef struct app {
    screen screen;
    ui_field fields[FIELD_COUNT];
    field_id focus;
    char message[MESSAGE_BUF];
    bool message_is_error;

    sa_session *session;
    sa_session_info info;
    sa_snapshot snapshot;
    uint32_t snapshot_seq;
    bool have_snapshot;
    char server_label[LINE_BUF]; /* "192.168.1.5:5555" */
    double connect_started;

    sa_host *host; /* non-NULL while this window hosts the game */
    char lan[MAX_LAN][SA_ADDR_BUF];
    size_t lan_count;
} app;

/* ------------------------------------------------------------------------ */
/* State transitions                                                         */
/* ------------------------------------------------------------------------ */

static void set_message(app *a, bool is_error, const char *text)
{
    snprintf(a->message, sizeof a->message, "%s", text);
    a->message_is_error = is_error;
}

static void leave_game(app *a)
{
    sa_session_close(a->session); /* never blocks */
    a->session = NULL;
    sa_host_stop(a->host); /* waits ~0.1 s for bots + server threads */
    a->host = NULL;
    a->have_snapshot = false;
    a->snapshot_seq = 0;
    a->screen = SCREEN_MENU;
}

static bool read_form(app *a, char name[SA_NAME_BUF], uint16_t *port)
{
    const char *raw_name = a->fields[FIELD_NAME].text;
    if (sa_sanitize_name(raw_name, strlen(raw_name), name) != SA_OK) {
        set_message(a, true, "Please enter a name (1-15 characters).");
        a->focus = FIELD_NAME;
        return false;
    }
    if (sa_parse_port(a->fields[FIELD_PORT].text, port) != SA_OK) {
        set_message(a, true, "The port must be a number from 1 to 65535 (default 5555).");
        a->focus = FIELD_PORT;
        return false;
    }
    return true;
}

static void begin_session(app *a, const char *host, uint16_t port, const char *name)
{
    if (sa_session_start(host, port, name, &a->session) != SA_OK) {
        set_message(a, true, "Could not start the connection. Check the address and name.");
        sa_host_stop(a->host);
        a->host = NULL;
        return;
    }
    snprintf(a->server_label, sizeof a->server_label, "%s:%u", host, (unsigned)port);
    a->connect_started = GetTime();
    a->message[0] = '\0';
    a->screen = SCREEN_CONNECTING;
}

static void action_join(app *a)
{
    char name[SA_NAME_BUF];
    uint16_t port = 0;
    if (!read_form(a, name, &port)) {
        return;
    }
    if (a->fields[FIELD_ADDRESS].text[0] == '\0') {
        set_message(a, true, "Type the host's address (shown on the host's screen), e.g. 192.168.1.23.");
        a->focus = FIELD_ADDRESS;
        return;
    }
    begin_session(a, a->fields[FIELD_ADDRESS].text, port, name);
}

static void action_host(app *a)
{
    char name[SA_NAME_BUF];
    uint16_t port = 0;
    if (!read_form(a, name, &port)) {
        return;
    }
    const sa_status status = sa_host_start(port, &a->host);
    if (status != SA_OK) {
        char text[MESSAGE_BUF];
        snprintf(text, sizeof text,
                 "Cannot host on port %u (%s). Is a game already hosted on this computer? "
                 "Join it, or pick another port.",
                 (unsigned)port, sa_status_str(status));
        set_message(a, true, text);
        a->host = NULL;
        return;
    }
    a->lan_count = sa_lan_addresses(a->lan, MAX_LAN);
    begin_session(a, "127.0.0.1", sa_host_port(a->host), name);
}

/* ------------------------------------------------------------------------ */
/* Screens                                                                   */
/* ------------------------------------------------------------------------ */

static void draw_title(float center_x, float y)
{
    ui_text_centered("SERPENT ARENA", center_x, y, 54.0f, UI_ACCENT, true);
    ui_text_centered("Real-time multiplayer snake over TCP", center_x, y + 62.0f, 20.0f, UI_MUTED,
                     false);
}

static float draw_step(float x, float y, float width, const char *number, const char *text)
{
    DrawCircleV((Vector2){x + 14.0f, y + 13.0f}, 14.0f, UI_ACCENT_2);
    ui_text_centered(number, x + 14.0f, y + 3.0f, 18.0f, UI_BG, true);
    return ui_text_wrapped(text, x + 40.0f, y + 2.0f, width - 40.0f, 18.0f, UI_TEXT) + 10.0f;
}

static void draw_menu_help(app *a, Rectangle box)
{
    ui_panel(box);
    const float x = box.x + 28.0f;
    const float w = box.width - 56.0f;
    float y = box.y + 24.0f;
    ui_text("Playing over the network", x, y, 24.0f, UI_TEXT, true);
    y += 44.0f;
    y += draw_step(x, y, w, "1",
                   "One player clicks \"Host game\". The game server starts inside their window.");
    y += draw_step(x, y, w, "2",
                   "The host's screen shows an address such as 192.168.1.23 : 5555. "
                   "They tell it to the others.");
    y += draw_step(x, y, w, "3",
                   "Everyone else types that address and port into the form and clicks "
                   "\"Join game\".");
    y += draw_step(x, y, w, "!",
                   "All computers must be on the same network (Wi-Fi / LAN). If nobody can "
                   "connect, allow arena-gui in the host's firewall.");

    y += 8.0f;
    DrawRectangleRec((Rectangle){x, y, w, 1.0f}, UI_PANEL_EDGE);
    y += 16.0f;
    ui_text("This computer's address:", x, y, 18.0f, UI_MUTED, false);
    y += 28.0f;
    if (a->lan_count == 0) {
        ui_text("no network connection found", x, y, 20.0f, UI_DANGER, true);
        y += 30.0f;
    }
    for (size_t i = 0; i < a->lan_count && i < 2; ++i) {
        ui_text(a->lan[i], x, y, 26.0f, UI_ACCENT, true);
        y += 34.0f;
    }

    y += 10.0f;
    ui_text("Controls", x, y, 18.0f, UI_MUTED, false);
    y += 28.0f;
    ui_text_wrapped("Arrow keys or W A S D to steer. Eat red food to grow. Don't hit walls or "
                    "snakes. Esc leaves the game.",
                    x, y, w, 18.0f, UI_TEXT);
}

static void screen_menu(app *a)
{
    const float sw = (float)GetScreenWidth();
    const float sh = (float)GetScreenHeight();
    draw_title(sw / 2.0f, sh * 0.06f);

    const float top = sh * 0.06f + 110.0f;
    const float gap = 28.0f;
    const float form_w = fminf(480.0f, (sw - 3.0f * gap) * 0.45f);
    const float help_w = fminf(600.0f, sw - form_w - 3.0f * gap);
    const float left = (sw - form_w - help_w - gap) / 2.0f;
    const float height = fminf(560.0f, sh - top - 30.0f);
    const Rectangle form = {left, top, form_w, height};
    ui_panel(form);

    const float x = form.x + 28.0f;
    const float w = form.width - 56.0f;
    float y = form.y + 24.0f;
    ui_text("Your player", x, y, 24.0f, UI_TEXT, true);
    y += 70.0f;

    static const char *const labels[FIELD_COUNT] = {"Name", "Server address (host's IP)", "Port"};
    const Rectangle rects[FIELD_COUNT] = {{x, y, w, 46.0f},
                                          {x, y + 88.0f, w * 0.68f, 46.0f},
                                          {x + w * 0.72f, y + 88.0f, w * 0.28f, 46.0f}};
    for (int i = 0; i < FIELD_COUNT; ++i) {
        if (ui_text_field(&a->fields[i], rects[i], labels[i], a->focus == (field_id)i)) {
            a->focus = (field_id)i;
        }
    }
    if (IsKeyPressed(KEY_TAB)) {
        a->focus = (field_id)((a->focus + 1) % FIELD_COUNT);
    }
    y += 160.0f;

    const bool join = ui_button((Rectangle){x, y, w, 50.0f}, "Join game", UI_ACCENT, true);
    y += 62.0f;
    ui_text_centered("or", x + w / 2.0f, y, 16.0f, UI_MUTED, false);
    y += 26.0f;
    const bool host =
        ui_button((Rectangle){x, y, w, 50.0f}, "Host game on this computer", UI_ACCENT_2, true);
    y += 66.0f;

    if (a->message[0] != '\0') {
        ui_text_wrapped(a->message, x, y, w, 17.0f, a->message_is_error ? UI_DANGER : UI_MUTED);
    }

    draw_menu_help(a, (Rectangle){form.x + form.width + gap, top, help_w, height});

    if (join || IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER)) {
        action_join(a);
    } else if (host) {
        action_host(a);
    }
}

static void screen_connecting(app *a)
{
    a->info = sa_session_poll(a->session);
    if (a->info.state == SA_SESSION_PLAYING) {
        a->screen = SCREEN_GAME;
        return;
    }
    if (a->info.state == SA_SESSION_ENDED) {
        const sa_session_info info = a->info;
        leave_game(a);
        set_message(a, true, sa_session_explain(&info));
        return;
    }

    const float cx = (float)GetScreenWidth() / 2.0f;
    const float cy = (float)GetScreenHeight() / 2.0f;
    const float angle = (float)GetTime() * 360.0f;
    DrawRing((Vector2){cx, cy - 60.0f}, 26.0f, 34.0f, angle, angle + 270.0f, 32, UI_ACCENT);
    char line[LINE_BUF];
    snprintf(line, sizeof line, "Connecting to %s ...", a->server_label);
    ui_text_centered(line, cx, cy, 26.0f, UI_TEXT, true);
    ui_text_centered(a->host != NULL ? "Starting your server" : "Waiting for the host to answer",
                     cx, cy + 40.0f, 18.0f, UI_MUTED, false);
    if (ui_button((Rectangle){cx - 90.0f, cy + 90.0f, 180.0f, 46.0f}, "Cancel", UI_MUTED, true) ||
        IsKeyPressed(KEY_ESCAPE)) {
        leave_game(a);
        set_message(a, false, "Cancelled.");
    }
}

static void handle_steering(app *a)
{
    static const struct {
        int key;
        sa_direction direction;
    } bindings[] = {
        {KEY_UP, SA_DIR_UP},     {KEY_W, SA_DIR_UP},    {KEY_K, SA_DIR_UP},
        {KEY_RIGHT, SA_DIR_RIGHT}, {KEY_D, SA_DIR_RIGHT}, {KEY_L, SA_DIR_RIGHT},
        {KEY_DOWN, SA_DIR_DOWN}, {KEY_S, SA_DIR_DOWN},  {KEY_J, SA_DIR_DOWN},
        {KEY_LEFT, SA_DIR_LEFT}, {KEY_A, SA_DIR_LEFT},  {KEY_H, SA_DIR_LEFT},
    };
    for (size_t i = 0; i < sizeof bindings / sizeof bindings[0]; ++i) {
        if (IsKeyPressed(bindings[i].key)) {
            SA_IGNORE(sa_session_steer(a->session, bindings[i].direction)); /* failure shows up in poll */
        }
    }
}

static float draw_sidebar_network(app *a, float x, float y, float w)
{
    ui_text("NETWORK", x, y, 16.0f, UI_MUTED, true);
    y += 28.0f;
    if (a->host != NULL) {
        ui_text("You are hosting. Friends join with:", x, y, 17.0f, UI_TEXT, false);
        y += 30.0f;
        char line[LINE_BUF];
        for (size_t i = 0; i < a->lan_count && i < 2; ++i) {
            snprintf(line, sizeof line, "%s : %u", a->lan[i], (unsigned)sa_host_port(a->host));
            ui_text(line, x, y, 24.0f, UI_ACCENT, true);
            y += 34.0f;
        }
        if (a->lan_count == 0) {
            ui_text("(no network found - local only)", x, y, 17.0f, UI_DANGER, false);
            y += 28.0f;
        }
        y += ui_text_wrapped("They open Serpent Arena, type this address and click \"Join game\".",
                             x, y, w, 15.0f, UI_MUTED);
    } else {
        ui_text("Connected to", x, y, 17.0f, UI_TEXT, false);
        y += 28.0f;
        ui_text(a->server_label, x, y, 22.0f, UI_ACCENT_2, true);
        y += 34.0f;
    }
    return y;
}

static void draw_sidebar(app *a, Rectangle box)
{
    ui_panel(box);
    const float x = box.x + 22.0f;
    const float w = box.width - 44.0f;
    float y = box.y + 20.0f;

    char line[LINE_BUF];
    snprintf(line, sizeof line, "PLAYERS  %u/%d", (unsigned)a->snapshot.player_count,
             SA_MAX_PLAYERS);
    ui_text(line, x, y, 16.0f, UI_MUTED, true);
    y += 30.0f;
    y = board_view_scoreboard(&a->snapshot, a->info.player_id, (Rectangle){x - 8.0f, y, w + 16.0f, 0});
    y += 16.0f;
    DrawRectangleRec((Rectangle){x, y, w, 1.0f}, UI_PANEL_EDGE);
    y += 18.0f;

    y = draw_sidebar_network(a, x, y, w);
    y += 16.0f;
    DrawRectangleRec((Rectangle){x, y, w, 1.0f}, UI_PANEL_EDGE);
    y += 18.0f;

    ui_text("CONTROLS", x, y, 16.0f, UI_MUTED, true);
    y += 28.0f;
    ui_text("Arrows / WASD  steer", x, y, 17.0f, UI_TEXT, false);
    y += 26.0f;
    if (a->host != NULL) {
        snprintf(line, sizeof line, "B  add a bot  (%zu/%d)", sa_host_bot_count(a->host),
                 SA_HOST_MAX_BOTS);
        ui_text(line, x, y, 17.0f, UI_TEXT, false);
        y += 26.0f;
    }
    ui_text("Esc  leave game", x, y, 17.0f, UI_TEXT, false);
}

static void screen_game(app *a)
{
    a->info = sa_session_poll(a->session);
    if (a->info.state == SA_SESSION_ENDED) {
        const sa_session_info info = a->info;
        leave_game(a);
        set_message(a, true, sa_session_explain(&info));
        return;
    }
    if (sa_session_latest(a->session, &a->snapshot, &a->snapshot_seq)) {
        a->have_snapshot = true;
    }
    handle_steering(a);
    if (a->host != NULL && IsKeyPressed(KEY_B)) {
        SA_IGNORE(sa_host_add_bot(a->host)); /* SA_ERR_FULL simply means "no more bots" */
    }
    if (IsKeyPressed(KEY_ESCAPE)) {
        leave_game(a);
        set_message(a, false, "You left the game.");
        return;
    }

    const float sw = (float)GetScreenWidth();
    const float sh = (float)GetScreenHeight();
    const float side_w = 340.0f;
    const Rectangle board = {24.0f, 24.0f, sw - side_w - 72.0f, sh - 48.0f};
    draw_sidebar(a, (Rectangle){sw - side_w - 24.0f, 24.0f, side_w, sh - 48.0f});

    if (!a->have_snapshot) {
        ui_text_centered("Waiting for the first game update...", board.x + board.width / 2.0f,
                         board.y + board.height / 2.0f, 22.0f, UI_MUTED, false);
        return;
    }
    board_view_draw(&a->snapshot, a->info.player_id, board);

    const sa_snapshot_player *self = board_view_find(&a->snapshot, a->info.player_id);
    if (self != NULL && !self->alive) {
        const float cx = board.x + board.width / 2.0f;
        const float cy = board.y + board.height / 2.0f;
        DrawRectangleRounded((Rectangle){cx - 210.0f, cy - 60.0f, 420.0f, 120.0f}, 0.25f, 8,
                             Fade(UI_BG, 0.88f));
        ui_text_centered("You crashed!", cx, cy - 40.0f, 36.0f, UI_DANGER, true);
        ui_text_centered("Respawning in a moment - your score is kept", cx, cy + 12.0f, 17.0f,
                         UI_TEXT, false);
    }
}

/* ------------------------------------------------------------------------ */
/* Entry point                                                               */
/* ------------------------------------------------------------------------ */

static void init_fields(app *a)
{
    const char *user = getenv("USER");
    char name[SA_NAME_BUF] = "player";
    if (user != NULL && sa_sanitize_name(user, strnlen(user, SA_MAX_NAME_LEN), name) != SA_OK) {
        snprintf(name, sizeof name, "player");
    }
    a->fields[FIELD_NAME] = (ui_field){.max_len = SA_MAX_NAME_LEN};
    snprintf(a->fields[FIELD_NAME].text, UI_FIELD_CAP, "%s", name);
    a->fields[FIELD_ADDRESS] = (ui_field){.max_len = UI_FIELD_CAP - 1};
    snprintf(a->fields[FIELD_ADDRESS].text, UI_FIELD_CAP, "127.0.0.1");
    a->fields[FIELD_PORT] = (ui_field){.max_len = 5, .digits_only = true};
    snprintf(a->fields[FIELD_PORT].text, UI_FIELD_CAP, "%d", DEFAULT_PORT);
    a->focus = FIELD_ADDRESS;
}

typedef struct launch_options {
    bool host;            /* --host: start hosting right away */
    bool join;            /* --connect given: join right away */
    unsigned long bots;   /* --bots N (with --host) */
} launch_options;

static void print_usage(const char *program)
{
    printf("Usage: %s [options]\n"
           "\n"
           "Graphical Serpent Arena client. Without options it opens the main menu.\n"
           "\n"
           "Options (all optional, they pre-fill the menu or skip it):\n"
           "  -n, --name NAME     player name\n"
           "  -p, --port PORT     port to host on / connect to (default: %d)\n"
           "  -c, --connect HOST  join the game at HOST immediately\n"
           "      --host          host a game immediately\n"
           "      --bots N        with --host: add N bots (0..%d)\n"
           "  -h, --help          show this help\n",
           program, DEFAULT_PORT, SA_HOST_MAX_BOTS);
}

/* Returns 0 on success, 1 on bad usage, 2 if --help was printed. */
static int parse_args(int argc, char **argv, app *a, launch_options *launch)
{
    enum { OPT_HOST = 1000, OPT_BOTS };
    static const struct option options[] = {
        {"name", required_argument, NULL, 'n'}, {"port", required_argument, NULL, 'p'},
        {"connect", required_argument, NULL, 'c'}, {"host", no_argument, NULL, OPT_HOST},
        {"bots", required_argument, NULL, OPT_BOTS}, {"help", no_argument, NULL, 'h'},
        {NULL, 0, NULL, 0}};
    int opt = 0;
    while ((opt = getopt_long(argc, argv, "n:p:c:h", options, NULL)) != -1) {
        switch (opt) {
        case 'n':
            snprintf(a->fields[FIELD_NAME].text, UI_FIELD_CAP, "%.*s", SA_MAX_NAME_LEN, optarg);
            break;
        case 'p':
            snprintf(a->fields[FIELD_PORT].text, UI_FIELD_CAP, "%.5s", optarg);
            break;
        case 'c':
            snprintf(a->fields[FIELD_ADDRESS].text, UI_FIELD_CAP, "%s", optarg);
            launch->join = true;
            break;
        case OPT_HOST:
            launch->host = true;
            break;
        case OPT_BOTS:
            if (sa_parse_ulong(optarg, 0, SA_HOST_MAX_BOTS, &launch->bots) != SA_OK) {
                fprintf(stderr, "error: --bots expects 0..%d\n", SA_HOST_MAX_BOTS);
                return 1;
            }
            break;
        case 'h':
            print_usage(argv[0]);
            return 2;
        default:
            print_usage(argv[0]);
            return 1;
        }
    }
    if (launch->host && launch->join) {
        fprintf(stderr, "error: use either --host or --connect, not both\n");
        return 1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    signal(SIGPIPE, SIG_IGN); /* a vanished peer must yield EPIPE, not kill the window */

    static app a; /* large (snapshots); static storage instead of the stack */
    init_fields(&a);
    a.lan_count = sa_lan_addresses(a.lan, MAX_LAN);

    launch_options launch = {false, false, 0};
    const int parsed = parse_args(argc, argv, &a, &launch);
    if (parsed != 0) {
        return parsed == 2 ? EXIT_SUCCESS : EXIT_FAILURE;
    }

    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT | FLAG_VSYNC_HINT |
                   FLAG_WINDOW_HIGHDPI);
    InitWindow(WINDOW_W, WINDOW_H, "Serpent Arena");
    SetWindowMinSize(WINDOW_MIN_W, WINDOW_MIN_H);
    SetExitKey(KEY_NULL); /* Esc means "leave game", not "quit app" */
    SetTargetFPS(TARGET_FPS);
    ui_init();

    if (launch.host) {
        action_host(&a);
        for (unsigned long i = 0; a.host != NULL && i < launch.bots; ++i) {
            SA_IGNORE(sa_host_add_bot(a.host)); /* bounded by --bots validation */
        }
    } else if (launch.join) {
        action_join(&a);
    }

    while (!WindowShouldClose()) {
        SetMouseCursor(MOUSE_CURSOR_DEFAULT);
        BeginDrawing();
        ClearBackground(UI_BG);
        switch (a.screen) {
        case SCREEN_MENU:
            screen_menu(&a);
            break;
        case SCREEN_CONNECTING:
            screen_connecting(&a);
            break;
        case SCREEN_GAME:
            screen_game(&a);
            break;
        }
        EndDrawing();
    }

    leave_game(&a);
    ui_shutdown();
    CloseWindow();
    return EXIT_SUCCESS;
}
