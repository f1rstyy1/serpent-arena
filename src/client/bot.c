#include "client/bot.h"

#include <limits.h>
#include <stdlib.h>

static const sa_snapshot_player *find_player(const sa_snapshot *snap, uint8_t id)
{
    for (size_t i = 0; i < snap->player_count; ++i) {
        if (snap->players[i].id == id) {
            return &snap->players[i];
        }
    }
    return NULL;
}

static bool next_cell(const sa_snapshot *snap, sa_point from, sa_direction dir, sa_point *out)
{
    static const int dx[SA_DIR_COUNT] = {0, 1, 0, -1}; /* UP RIGHT DOWN LEFT */
    static const int dy[SA_DIR_COUNT] = {-1, 0, 1, 0};
    const int x = from.x + dx[dir];
    const int y = from.y + dy[dir];
    if (x < 0 || y < 0 || x >= snap->width || y >= snap->height) {
        return false;
    }
    out->x = (uint8_t)x;
    out->y = (uint8_t)y;
    return true;
}

static bool is_blocked(const sa_snapshot *snap, sa_point cell)
{
    for (size_t p = 0; p < snap->player_count; ++p) {
        const sa_snapshot_player *player = &snap->players[p];
        if (!player->alive) {
            continue;
        }
        for (size_t s = 0; s < player->length; ++s) {
            if (sa_point_eq(player->body[s], cell)) {
                return true;
            }
        }
    }
    return false;
}

static int distance_to_nearest_food(const sa_snapshot *snap, sa_point cell)
{
    int best = INT_MAX;
    for (size_t i = 0; i < snap->food_count; ++i) {
        const int d = abs((int)snap->food[i].x - (int)cell.x) + abs((int)snap->food[i].y - (int)cell.y);
        if (d < best) {
            best = d;
        }
    }
    return best == INT_MAX ? 0 : best;
}

sa_direction sa_bot_choose(const sa_snapshot *snap, uint8_t self_id, sa_direction current)
{
    if (snap == NULL || !sa_direction_is_valid((int)current)) {
        return SA_DIR_UP;
    }
    const sa_snapshot_player *self = find_player(snap, self_id);
    if (self == NULL || !self->alive || self->length == 0) {
        return current;
    }

    sa_direction best_dir = current;
    int best_score = INT_MAX;
    /* Evaluate `current` first so it wins ties. */
    for (int k = 0; k < SA_DIR_COUNT; ++k) {
        const sa_direction dir = (sa_direction)(((int)current + k) % SA_DIR_COUNT);
        sa_point target;
        if (!next_cell(snap, self->body[0], dir, &target) || is_blocked(snap, target)) {
            continue;
        }
        const int score = distance_to_nearest_food(snap, target);
        if (score < best_score) {
            best_score = score;
            best_dir = dir;
        }
    }
    return best_dir;
}
