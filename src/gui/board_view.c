#include "gui/board_view.h"

#include "gui/ui.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

enum { SEGMENTS = 8, LINE_BUF = 64 };

static const float SEGMENT_INSET = 0.12f; /* fraction of a cell left as gap */

const sa_snapshot_player *board_view_find(const sa_snapshot *snap, uint8_t player_id)
{
    for (size_t i = 0; snap != NULL && i < snap->player_count; ++i) {
        if (snap->players[i].id == player_id) {
            return &snap->players[i];
        }
    }
    return NULL;
}

typedef struct board_geometry {
    float x, y, cell;
} board_geometry;

static Rectangle cell_rect(board_geometry geo, sa_point p, float inset)
{
    const float pad = geo.cell * inset;
    return (Rectangle){geo.x + (float)p.x * geo.cell + pad, geo.y + (float)p.y * geo.cell + pad,
                       geo.cell - 2.0f * pad, geo.cell - 2.0f * pad};
}

static Vector2 cell_center(board_geometry geo, sa_point p)
{
    return (Vector2){geo.x + ((float)p.x + 0.5f) * geo.cell, geo.y + ((float)p.y + 0.5f) * geo.cell};
}

/* Fills the gap between two adjacent segments so the snake looks continuous. */
static void draw_joint(board_geometry geo, sa_point a, sa_point b, Color color)
{
    const Vector2 ca = cell_center(geo, a);
    const Vector2 cb = cell_center(geo, b);
    const float half = geo.cell * (0.5f - SEGMENT_INSET);
    const Rectangle joint = {fminf(ca.x, cb.x) - half, fminf(ca.y, cb.y) - half,
                             fabsf(ca.x - cb.x) + 2.0f * half, fabsf(ca.y - cb.y) + 2.0f * half};
    DrawRectangleRec(joint, color);
}

static void draw_eyes(board_geometry geo, const sa_snapshot_player *player)
{
    const sa_point head = player->body[0];
    float dx = 1.0f;
    float dy = 0.0f;
    if (player->length > 1) {
        dx = (float)((int)head.x - (int)player->body[1].x);
        dy = (float)((int)head.y - (int)player->body[1].y);
    }
    const Vector2 c = cell_center(geo, head);
    const float fwd = geo.cell * 0.15f;
    const float side = geo.cell * 0.2f;
    const float r = fmaxf(1.5f, geo.cell * 0.1f);
    for (int s = -1; s <= 1; s += 2) {
        const Vector2 eye = {c.x + dx * fwd - dy * side * (float)s,
                             c.y + dy * fwd + dx * side * (float)s};
        DrawCircleV(eye, r, RAYWHITE);
        DrawCircleV((Vector2){eye.x + dx * r * 0.4f, eye.y + dy * r * 0.4f}, r * 0.55f, UI_BG);
    }
}

static void draw_snake(board_geometry geo, const sa_snapshot_player *player, bool is_self)
{
    if (player->length == 0) {
        return;
    }
    Color base = ui_player_color(player->id);
    if (!player->alive) {
        base = Fade(UI_MUTED, 0.35f);
    }
    /* Body from tail to head so the head is drawn on top. */
    for (size_t i = player->length; i-- > 0;) {
        const float t = player->length > 1 ? (float)i / (float)(player->length - 1) : 0.0f;
        const Color color = ColorBrightness(base, -0.35f * t);
        if (i + 1 < player->length) {
            draw_joint(geo, player->body[i], player->body[i + 1], color);
        }
        DrawRectangleRounded(cell_rect(geo, player->body[i], SEGMENT_INSET), 0.45f, SEGMENTS,
                             color);
    }
    if (!player->alive) {
        return;
    }
    const Rectangle head = cell_rect(geo, player->body[0], SEGMENT_INSET * 0.5f);
    DrawRectangleRounded(head, 0.5f, SEGMENTS, ColorBrightness(base, 0.15f));
    draw_eyes(geo, player);

    /* Label your own snake so you can always find it. */
    const float size = fmaxf(12.0f, geo.cell * 0.55f);
    const char *label = is_self ? "YOU" : player->name;
    const Vector2 extent = ui_measure(label, size, true);
    const Vector2 c = cell_center(geo, player->body[0]);
    const float lx = c.x - extent.x / 2.0f;
    const float ly = head.y - extent.y - 4.0f;
    DrawRectangleRounded((Rectangle){lx - 6.0f, ly - 2.0f, extent.x + 12.0f, extent.y + 4.0f},
                         0.5f, SEGMENTS, Fade(UI_BG, is_self ? 0.85f : 0.6f));
    ui_text(label, lx, ly, size, is_self ? base : Fade(base, 0.85f), true);
}

static void draw_food(board_geometry geo, sa_point food)
{
    const Vector2 c = cell_center(geo, food);
    const float pulse = 1.0f + 0.07f * sinf((float)GetTime() * 5.0f + (float)(food.x + food.y));
    const float r = geo.cell * 0.32f * pulse;
    DrawCircleV(c, r * 1.6f, Fade(UI_FOOD, 0.15f));
    DrawCircleV(c, r, UI_FOOD);
    DrawCircleV((Vector2){c.x - r * 0.35f, c.y - r * 0.35f}, r * 0.28f, Fade(WHITE, 0.6f));
    DrawRectangleRec((Rectangle){c.x - 1.0f, c.y - r - geo.cell * 0.12f, 2.0f, geo.cell * 0.14f},
                     UI_ACCENT);
}

void board_view_draw(const sa_snapshot *snap, uint8_t self_id, Rectangle area)
{
    if (snap == NULL || snap->width == 0 || snap->height == 0) {
        return;
    }
    const float cell =
        floorf(fminf(area.width / (float)snap->width, area.height / (float)snap->height));
    const float w = cell * (float)snap->width;
    const float h = cell * (float)snap->height;
    const board_geometry geo = {area.x + (area.width - w) / 2.0f, area.y + (area.height - h) / 2.0f,
                                cell};

    /* Frame + checkerboard floor. */
    const Rectangle frame = {geo.x - 6.0f, geo.y - 6.0f, w + 12.0f, h + 12.0f};
    DrawRectangleRounded(frame, 12.0f / fminf(frame.width, frame.height), SEGMENTS, UI_PANEL_EDGE);
    DrawRectangleRec((Rectangle){geo.x, geo.y, w, h}, (Color){17, 23, 36, 255});
    for (uint8_t y = 0; y < snap->height; ++y) {
        for (uint8_t x = 0; x < snap->width; ++x) {
            if ((x + y) % 2 == 0) {
                DrawRectangleRec(cell_rect(geo, (sa_point){x, y}, 0.0f), (Color){20, 27, 42, 255});
            }
        }
    }

    for (size_t i = 0; i < snap->food_count; ++i) {
        draw_food(geo, snap->food[i]);
    }
    /* Others first, yourself on top. */
    for (size_t i = 0; i < snap->player_count; ++i) {
        if (snap->players[i].id != self_id) {
            draw_snake(geo, &snap->players[i], false);
        }
    }
    const sa_snapshot_player *self = board_view_find(snap, self_id);
    if (self != NULL) {
        draw_snake(geo, self, true);
    }
}

static int by_score_desc(const void *a, const void *b)
{
    const sa_snapshot_player *pa = *(const sa_snapshot_player *const *)a;
    const sa_snapshot_player *pb = *(const sa_snapshot_player *const *)b;
    if (pa->score != pb->score) {
        return pa->score < pb->score ? 1 : -1;
    }
    return pa->id < pb->id ? -1 : (pa->id > pb->id ? 1 : 0);
}

float board_view_scoreboard(const sa_snapshot *snap, uint8_t self_id, Rectangle area)
{
    const sa_snapshot_player *order[SA_MAX_PLAYERS];
    size_t count = 0;
    for (size_t i = 0; snap != NULL && i < snap->player_count && count < SA_MAX_PLAYERS; ++i) {
        order[count++] = &snap->players[i];
    }
    qsort(order, count, sizeof order[0], by_score_desc);

    const float row = 34.0f;
    float y = area.y;
    for (size_t i = 0; i < count; ++i) {
        const sa_snapshot_player *p = order[i];
        const bool is_self = p->id == self_id;
        const Rectangle line = {area.x, y, area.width, row - 4.0f};
        if (is_self) {
            DrawRectangleRounded(line, 0.4f, SEGMENTS, Fade(ui_player_color(p->id), 0.14f));
        }
        const Color color = p->alive ? ui_player_color(p->id) : UI_MUTED;
        DrawRectangleRounded((Rectangle){line.x + 8.0f, y + 8.0f, 14.0f, 14.0f}, 0.4f, SEGMENTS,
                             color);

        char rank[8];
        snprintf(rank, sizeof rank, "%zu.", i + 1);
        ui_text(rank, line.x + 30.0f, y + 5.0f, 18.0f, UI_MUTED, false);

        char name[LINE_BUF];
        snprintf(name, sizeof name, "%s%s", p->name, is_self ? " (you)" : "");
        ui_text(name, line.x + 58.0f, y + 5.0f, 18.0f, p->alive ? UI_TEXT : UI_MUTED, is_self);

        char score[16];
        snprintf(score, sizeof score, "%u", (unsigned)p->score);
        const Vector2 extent = ui_measure(score, 20.0f, true);
        ui_text(score, line.x + line.width - extent.x - 10.0f, y + 4.0f, 20.0f, color, true);
        y += row;
    }
    if (count == 0) {
        ui_text("No players yet", area.x + 8.0f, y, 18.0f, UI_MUTED, false);
        y += row;
    }
    return y;
}
