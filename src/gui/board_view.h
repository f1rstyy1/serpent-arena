/**
 * @file board_view.h
 * @brief Draws a world snapshot (board, snakes, food) and the scoreboard.
 *
 * Pure presentation: it only reads the snapshot the server sent, exactly
 * like the terminal renderer (render.h), but with raylib primitives.
 */
#ifndef SA_GUI_BOARD_VIEW_H
#define SA_GUI_BOARD_VIEW_H

#include "common/protocol.h"

#include <raylib.h>
#include <stdint.h>

/** Draws the board scaled to fit (and centred in) @p area. */
void board_view_draw(const sa_snapshot *snap, uint8_t self_id, Rectangle area);

/** Draws the player list into @p area; returns the y coordinate below it. */
float board_view_scoreboard(const sa_snapshot *snap, uint8_t self_id, Rectangle area);

/** The local player in @p snap, or NULL if absent. */
const sa_snapshot_player *board_view_find(const sa_snapshot *snap, uint8_t player_id);

#endif /* SA_GUI_BOARD_VIEW_H */
