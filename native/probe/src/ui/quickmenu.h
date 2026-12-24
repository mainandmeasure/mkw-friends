// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
// The quick menu: Start (+) held for two seconds opens five rows, the same everywhere in the game: My Mic, Friends'
// Volume, Funny Voices, Hear Friends, Play Together. Up and down choose, left and right change, Start closes. It works
// on the pad before the game reads it (plugin API 4 input_filter), so nothing of it reaches the game or the network
// play; a short Start is given to the game on its release. In an online race the kart stays the player's: only the
// D-pad and Start are the menu's then. The drawing is ingame/quick.cpp's (plugin API 5). Native mode only.
#ifndef MKWMP_QUICKMENU_H
#define MKWMP_QUICKMENU_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { QM_MIC, QM_VOLUME, QM_FUNNY, QM_HEAR, QM_PEOPLE, QM_ROWS };
enum { QM_HOLD_MS = 2000, QM_SHOW_MS = 400, QM_REPLAY_MS = 60, QM_SEEN = 5, QM_FRIENDS = 24 };
enum { QM_KEY_NONE, QM_KEY_UP, QM_KEY_DOWN, QM_KEY_LEFT, QM_KEY_RIGHT, QM_KEY_YES, QM_KEY_BACK, QM_KEY_CLOSE };

// ---- pure, for the tests (tests/test_quickmenu.c)
typedef struct QmPad {
    uint64_t buttons;            // 1 << MKW_PAD_*
    int32_t lx, ly, rx, ry;
    int guide;
} QmPad;
typedef struct QmGate {
    int held, with, fired;       // Start is down; Minus came with it (the runtime's own shortcut); it opened the menu
    int open, primed, idle;      // idle: closed, and the game reads nothing until every button is up
    uint64_t since, replay_until, was, eat, repeat_at;
    int dir;
} QmGate;
// One reading of the pad. ready: the menu can be shown. race: the kart stays the player's. Edits *p to what the game may
// see. Returns the key of the menu's, QM_KEY_NONE for none. g->open says whether the menu is open.
int qm_gate(QmGate *g, QmPad *p, uint64_t now, int ready, int race);
int qm_held(const QmGate *g, uint64_t now);   // for how long Start is held, ms (0: not, or not for this)

typedef struct QmRows {
    int at, people, person, first;
} QmRows;
typedef struct QmDo {            // what a key asks for
    int row;                     // QM_*, -1 none
    int value;                   // on / the volume's step / the friend's number
    int close;
} QmDo;
typedef struct QmNow {
    int mic, volume, volumes, funny, near_me, race, friends;
} QmNow;
QmDo qm_press(QmRows *r, const QmNow *now, int key);

// ---- what the drawing shows (any thread: a copy)
typedef struct QmFriend {
    char name[97], line[64];
    int here;
} QmFriend;
typedef struct QmView {
    int open, held, teach;       // held: ms
    QmRows rows;
    QmNow now;
    QmFriend friends[QM_FRIENDS];
    const char *title, *label[QM_ROWS], *who, *near_me, *always, *later, *nobody, *foot, *foot_race, *foot_people, *on, *off, *hint;
    char who_text[64];
} QmView;
void quickmenu_view(QmView *out);

struct MkwPluginApi;
void quickmenu_init(const struct MkwPluginApi *api, int (*racing)(void));   // from mkw_plugin_init

#ifdef __cplusplus
}
#endif
#endif
