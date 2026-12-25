// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
// The Friends app's friends in the game (online/appbridge.h): the section on the page Friends that invites them to the
// player's private room, and the toasts for an invite or a room a friend opened. Only in the game, only with the app.
#ifndef MKWMP_UI_INVITES_H
#define MKWMP_UI_INVITES_H

#include "ui.h"

// Before the start: the game's version, and what says whether this player is in a private friend room (the game's own
// voice library, voice.c: the pages' copy of it, voicedev.h, is loaded by its page only). racing: a notice waits until the race is over; NULL: none waits.
void mkwmp_invites_game(const char *version, int (*in_room)(void), int (*racing)(void));
int mkwmp_invites_start(const char *dir);              // dir: NULL, or the app's folder in tests
void mkwmp_invites_build(const MkwUiBuilder *b);       // nothing without the app

// ---- playing together in one press. walk: what takes the player into a room (roomwalk.h), given before the start; without
// it an invite is a toast that says the way. Any thread for all of it.
enum { INVITES_GO_OPEN, INVITES_GO_JOIN, INVITES_GO_NEW };   // a room of one's own; a friend's; a friend's that is only being opened
typedef struct InvitesWalk {
    int (*go)(int where, const char *tag);             // INVITES_GO_*, tag: the friend's gamertag. 1: on the way
    int (*state)(void);                                // INVITES_WALK_*
    int (*open_now)(void);                             // 1: a room can be opened here without taking anything from the player
    int (*arriving)(void);                             // in a room, but still choosing the kart
    void (*opened)(void);                              // after INVITES_GO_NEW: that friend's room is there now
} InvitesWalk;
enum { INVITES_WALK_NONE, INVITES_WALK_ON, INVITES_WALK_NO_ROOM, INVITES_WALK_FAILED };
void mkwmp_invites_walk(const InvitesWalk *walk);
enum { INVITES_DO_NOTHING, INVITES_DO_INVITE, INVITES_DO_OPEN, INVITES_DO_JOIN };   // OPEN: a room first, then the invite
struct AppFriend;
int mkwmp_invites_does(const struct AppFriend *f, int in_room);   // what a press on that friend does
int mkwmp_invites_press(const char *id);                          // does it. 1: taken
typedef struct InvitesShow {
    int offer, left, whole;                            // someone asks: which offer (0 none), ms left of the whole time
    const char *join, *decline;
    char title[200], note[200];                        // note: one line of news, "" none
} InvitesShow;
int mkwmp_invites_show(InvitesShow *out);              // out may be NULL. 1: there is something to show
void mkwmp_invites_answer(int offer, int join);        // offer: as it was shown
#endif
