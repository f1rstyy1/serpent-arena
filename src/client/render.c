#include "client/render.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* ANSI escape sequences. */
#define ANSI_HOME "\x1b[H"
#define ANSI_RESET "\x1b[0m"
#define ANSI_CLEAR_LINE "\x1b[K"
#define ANSI_CLEAR_BELOW "\x1b[J"
#define ANSI_BOLD "\x1b[1m"
#define ANSI_FOOD "\x1b[1;33m"
#define ANSI_WALL "\x1b[2;37m"

enum { CELL_EMPTY = -1, CELL_FOOD = -2 };

/* Background colours for players 0..7 (bright variants keep them distinct). */
static const char *const k_player_bg[SA_MAX_PLAYERS] = {
    "\x1b[42m", "\x1b[44m", "\x1b[45m", "\x1b[46m",
    "\x1b[41m", "\x1b[102m", "\x1b[104m", "\x1b[105m",
};

/* Plain-ASCII glyphs per player when colours are off. */
static const char k_player_glyph[SA_MAX_PLAYERS] = {'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h'};

/* String builder with a sticky overflow flag (same idea as sa_writer). */
typedef struct builder {
    char *data;
    size_t capacity;
    size_t length;
    bool overflow;
} builder;

#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 2, 3)))
#endif
static void append(builder *b, const char *fmt, ...)
{
    if (b->overflow) {
        return;
    }
    va_list args;
    va_start(args, fmt);
    const int written = vsnprintf(b->data + b->length, b->capacity - b->length, fmt, args);
    va_end(args);
    if (written < 0 || (size_t)written >= b->capacity - b->length) {
        b->overflow = true;
        return;
    }
    b->length += (size_t)written;
}

typedef struct cell {
    int owner; /* player index in snapshot, CELL_EMPTY or CELL_FOOD */
    bool head;
} cell;

static void fill_grid(const sa_snapshot *snap, cell grid[SA_MAX_BOARD_H][SA_MAX_BOARD_W])
{
    for (size_t y = 0; y < SA_MAX_BOARD_H; ++y) {
        for (size_t x = 0; x < SA_MAX_BOARD_W; ++x) {
            grid[y][x].owner = CELL_EMPTY;
            grid[y][x].head = false;
        }
    }
    for (size_t i = 0; i < snap->food_count; ++i) {
        grid[snap->food[i].y][snap->food[i].x].owner = CELL_FOOD;
    }
    for (size_t p = 0; p < snap->player_count; ++p) {
        const sa_snapshot_player *player = &snap->players[p];
        if (!player->alive) {
            continue;
        }
        /* Draw tail first so the head wins if segments overlap. */
        for (size_t s = player->length; s-- > 0;) {
            cell *c = &grid[player->body[s].y][player->body[s].x];
            c->owner = (int)player->id;
            c->head = s == 0;
        }
    }
}

static void append_cell(builder *b, cell c, bool color)
{
    if (c.owner == CELL_EMPTY) {
        append(b, "  ");
    } else if (c.owner == CELL_FOOD) {
        append(b, color ? ANSI_FOOD "<>" ANSI_RESET : "<>");
    } else if (color) {
        append(b, "%s%s" ANSI_RESET, k_player_bg[c.owner], c.head ? ANSI_BOLD "()" : "  ");
    } else {
        const char glyph = c.head ? '@' : k_player_glyph[c.owner];
        append(b, "%c%c", glyph, glyph);
    }
}

static void append_border(builder *b, uint8_t width, bool color)
{
    append(b, "%s+", color ? ANSI_WALL : "");
    for (uint8_t x = 0; x < width; ++x) {
        append(b, "--");
    }
    append(b, "+%s" ANSI_CLEAR_LINE "\r\n", color ? ANSI_RESET : "");
}

static void append_scoreboard(builder *b, const sa_snapshot *snap,
                              const sa_render_options *options)
{
    append(b, " tick %-8lu players %u/%d" ANSI_CLEAR_LINE "\r\n", (unsigned long)snap->tick,
           (unsigned)snap->player_count, SA_MAX_PLAYERS);
    for (size_t p = 0; p < snap->player_count; ++p) {
        const sa_snapshot_player *player = &snap->players[p];
        const bool self = player->id == options->self_id;
        const char *swatch = options->use_color ? k_player_bg[player->id] : "";
        append(b, " %s %s  " ANSI_RESET " %-15s score %5u  len %3u  %s" ANSI_CLEAR_LINE "\r\n",
               self ? ">" : " ", swatch, player->name, (unsigned)player->score,
               (unsigned)player->length, player->alive ? "" : "(respawning)");
    }
    if (options->status_line != NULL) {
        append(b, " %s" ANSI_CLEAR_LINE "\r\n", options->status_line);
    }
    append(b, ANSI_CLEAR_BELOW);
}

size_t sa_render_snapshot(const sa_snapshot *snap, const sa_render_options *options, char *out,
                          size_t capacity)
{
    if (out == NULL || capacity == 0) {
        return 0;
    }
    out[0] = '\0';
    if (snap == NULL || options == NULL || snap->width > SA_MAX_BOARD_W ||
        snap->height > SA_MAX_BOARD_H) {
        return 0;
    }

    static _Thread_local cell grid[SA_MAX_BOARD_H][SA_MAX_BOARD_W];
    fill_grid(snap, grid);

    builder b = {out, capacity, 0, false};
    const bool color = options->use_color;
    append(&b, ANSI_HOME);
    append_border(&b, snap->width, color);
    for (uint8_t y = 0; y < snap->height; ++y) {
        append(&b, "%s|%s", color ? ANSI_WALL : "", color ? ANSI_RESET : "");
        for (uint8_t x = 0; x < snap->width; ++x) {
            append_cell(&b, grid[y][x], color);
        }
        append(&b, "%s|%s" ANSI_CLEAR_LINE "\r\n", color ? ANSI_WALL : "", color ? ANSI_RESET : "");
    }
    append_border(&b, snap->width, color);
    append_scoreboard(&b, snap, options);

    if (b.overflow) {
        out[0] = '\0';
        return 0;
    }
    return b.length;
}
