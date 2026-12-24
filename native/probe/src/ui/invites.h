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
#endif
