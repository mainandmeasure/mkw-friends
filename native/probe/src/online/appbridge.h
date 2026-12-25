// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
// The Friends app (OpenSmash Friends) on the same PC: its friends list and its invites, here in the game. The two talk
// through small files in the app's own data folder, <local app data>/OpenSmashFriends/kart: game.txt and ask.txt are
// written here, friends.txt and told.txt by the app. No address, room id, PIN or token is in any of them. Without the
// app (no such folder) nothing is written and nothing is shown. In the game's process only.
//
// An invite never joins by itself: the player says yes to it. Hopping in on a friend needs no yes: confirmed friends of
// the app only. The server lets nobody into a room who is no friend of someone in it.
#ifndef MKWMP_ONLINE_APPBRIDGE_H
#define MKWMP_ONLINE_APPBRIDGE_H

#include <stdint.h>

enum { APPBRIDGE_FRIENDS_MAX = 64, APPBRIDGE_NAME = 97, APPBRIDGE_TAG = 33 };
enum { APPBRIDGE_NONE, APPBRIDGE_ASKING, APPBRIDGE_SHOWN, APPBRIDGE_SENT, APPBRIDGE_NOANSWER, APPBRIDGE_OLD, APPBRIDGE_REFUSED };

typedef struct AppFriend {
    char id[17], tag[APPBRIDGE_TAG], name[APPBRIDGE_NAME];
    int reachable, kart, room;
} AppFriend;

typedef struct AppbridgeView {
    int app;             // the app runs (its list is fresh)
    int in_room;         // this player is in a private friend room: only then an invite can go out
    int n;
    AppFriend friends[APPBRIDGE_FRIENDS_MAX];
    char asked[17];      // the friend the last invite went to
    int said;            // APPBRIDGE_*: what became of it
} AppbridgeView;

// Who a friend is on a server, as their own PC told the app.
typedef struct AppTag {
    char server[128], tag[APPBRIDGE_TAG];
} AppTag;

enum { APPEVENT_INVITE, APPEVENT_OPENED, APPEVENT_HOP, APPEVENT_JOIN, APPEVENT_JOIN_NEW };   // a friend wants to hop in; the player pressed Join in the app
typedef struct AppEvent {
    int opened;          // APPEVENT_*
    int64_t until;       // Unix seconds: it ends then (an invite, a hop, a join)
    char id[17], tag[APPBRIDGE_TAG], name[APPBRIDGE_NAME], server[128], game[16];
} AppEvent;

typedef struct AppbridgeHost {
    void (*event)(const AppEvent *e);   // the bridge's thread
    void (*changed)(void);              // the view changed (any page that shows it is stale)
    int (*in_room)(void);
    int (*busy)(void);                  // 1: an event waits (it is told later, if it still counts then)
    void (*tags)(const AppTag *t, int n);   // the bridge's thread, at each look while the app runs
} AppbridgeHost;

// dir: the app's data folder, NULL for this user's own. The online core must run; its stop ends the bridge. 1 started.
int appbridge_start(const char *dir, const AppbridgeHost *host);
void appbridge_stop(void);
void appbridge_game(const char *version);        // "1.0.0": any time
void appbridge_view(AppbridgeView *out);         // any thread: a copy
// "invite", "opened", "online", "request" or "message": the game's own sound for it, a file the app made from the
// player's own copy of the game. Nothing without the file, or when the app's sounds are off. Any thread, does not wait.
void appbridge_sound(const char *name);
int appbridge_invite(const char *id);            // any thread: 1 taken (one at a time)
int appbridge_hop(const char *id);               // the same, from outside a room: "I am on my way, open one"
#endif
