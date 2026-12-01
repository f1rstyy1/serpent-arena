/**
 * @file bot.h
 * @brief A simple greedy autopilot (handy for demos and end-to-end tests).
 */
#ifndef SA_CLIENT_BOT_H
#define SA_CLIENT_BOT_H

#include "common/protocol.h"

#include <stdint.h>

/**
 * Picks a direction for player @p self_id: among the moves that do not hit
 * a wall or a snake on the next tick, the one that gets closest (Manhattan
 * distance) to the nearest food. Ties prefer @p current to avoid zig-zags.
 * Returns @p current if the player is dead/absent or every move is fatal.
 */
sa_direction sa_bot_choose(const sa_snapshot *snap, uint8_t self_id, sa_direction current);

#endif /* SA_CLIENT_BOT_H */
