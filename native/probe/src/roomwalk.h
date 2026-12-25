// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
// One press into a friend room. The game's room lobby is free roam already, but it is six menus away: this walks them,
// from wherever the player is, with the game's own steps and nothing of its own: "return to title" by the game's own
// command, Online Play, then Create Room or the friend's card, the driver and kart of last time. The server decides who
// may enter a room as it always does (a friend of a member); a full room or an error is the game's own message.
// While it walks the pad is not the game's; B stops it. Game 1.0.0, native mode.
#ifndef MKWMP_ROOMWALK_H
#define MKWMP_ROOMWALK_H

#include "gameaddrs.h"
#include "mkw_plugin.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { WALK_NONE, WALK_HOST, WALK_JOIN, WALK_JOIN_NEW };       // NEW: the friend is only now opening that room
enum { WALK_IDLE, WALK_WAITING, WALK_GOING, WALK_THERE, WALK_STOPPED, WALK_NO_ROOM, WALK_FAILED };

int roomwalk_install(const struct game_addrs *a);              // while the game loads; 1: it can walk
void roomwalk_init(int (*in_room)(void), int (*racing)(void), void (*ready)(void));   // from mkw_plugin_init; ready: called once it can walk
// Any thread. JOIN: the friend's gamertag. The last asked wins. 0: not possible (no hooks, no name).
int roomwalk_go(int what, const char *tag);
void roomwalk_opened(void);                                    // JOIN_NEW: the friend's PC says their room is there now
void roomwalk_stop(void);
int roomwalk_state(int *what);                                 // WALK_IDLE..: of the last walk
// 1 when a room can be opened under the player without taking anything from them: the title or online menu, or free roam alone.
int roomwalk_free(void);
int roomwalk_arriving(void);                                   // 1: in the choice of driver and kart, not on the road yet
void roomwalk_pad(MkwPad *pad);                                // the input filter, player 1

// ---- pure, for the tests
// The way from one row to another in a menu that wraps nowhere it matters: -1 up, 1 down, 0 there.
int roomwalk_toward(int at, int want);
// A game text (UTF-16, up to max units) is this gamertag, whatever the case.
int roomwalk_name_is(const uint16_t *text, int max, const char *tag);

#ifdef __cplusplus
}
#endif
#endif
