// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
// See invites.h.
#include "invites.h"

#include "../online/account.h"
#include "../online/appbridge.h"
#include "../online/core.h"
#include "../online/friendsvc.h"
#include "../online/lobby.h"
#include "../online/datadir.h"
#include "../plat.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const struct {
    const char *section, *open_room, *invite, *asking, *shown, *sent, *noanswer, *old, *refused, *in_room, *in_kart, *here, *away, *none;
    const char *invites_you, *opened, *how, *add_first, *server, *version;
} kInvEn = {
    .section = K("invite.section", "Invite from OpenSmash Friends"),
    .open_room = K("invite.open_room", "Open a private room to invite: Online Play, Friends, Create Room."),
    .invite = K("invite.invite", "Invite"),
    .asking = K("invite.asking", "Inviting..."),
    .shown = K("invite.shown", "Invite shown"),
    .sent = K("invite.sent", "Invite sent"),
    .noanswer = K("invite.noanswer", "No answer. Try again."),
    .old = K("invite.old", "Needs a newer Friends app"),
    .refused = K("invite.refused", "Not possible now"),
    .in_room = K("invite.in_room", "In a private room"),
    .in_kart = K("invite.in_kart", "Playing now"),
    .here = K("invite.here", "Reachable"),
    .away = K("invite.away", "Not reachable"),
    .none = K("invite.none", "No friends in the Friends app yet."),
    .invites_you = K("invite.invites_you", "%s invites you to race"),
    .opened = K("invite.opened", "%s opened a private room"),
    // (a toast's text is cut at 255 bytes, mkw_ui.h: short enough in every language)
    .how = K("invite.how", "Online Play, Friends, then join %s."),
    .add_first = K("invite.add_first", "Add %s as a friend first. Then join in Online Play, Friends."),
    .server = K("invite.server", "They play on another server: %s"),
    .version = K("invite.version", "They have game version %s, you have another one."),
};
MKWMP_STR_TABLE(kInv, kInvEn)
#define kInv (*kInv_get_())

static char g_version[16];

static int (*g_in_room)(void), (*g_racing)(void);

void mkwmp_invites_game(const char *version, int (*in_room)(void), int (*racing)(void)) {
    g_in_room = in_room, g_racing = racing;
    snprintf(g_version, sizeof g_version, "%s", version ? version : "");
    appbridge_game(version);
}

static int in_room(void) { return g_in_room && g_in_room(); }
static int racing(void) { return g_racing && g_racing(); }

static int friend_on_server(const char *tag) {
    static FriendsvcView v;   // the bridge's thread
    friendsvc_view(&v);
    if (!v.loaded) return 1;  // not known yet: nothing is claimed
    for (int i = 0; i < v.list.nfriends; i++)
        if (lobby_ci_equal(v.list.friends[i].name, tag)) return 1;
    return 0;
}

static void on_event(const AppEvent *e) {
    char title[200], text[240], host[200] = "";
    snprintf(title, sizeof title, e->opened ? kInv.opened : kInv.invites_you, e->name);
    OnlineSnapshot s;
    online_core_snapshot(&s);
    if (s.server[0]) account_server_host(s.server, host, sizeof host);
    const char *tag = e->tag[0] ? e->tag : e->name;
    if (e->server[0] && host[0] && strcmp(e->server, host)) snprintf(text, sizeof text, kInv.server, e->server);
    else if (e->game[0] && g_version[0] && strcmp(e->game, g_version)) snprintf(text, sizeof text, kInv.version, e->game);
    else if (e->tag[0] && !friend_on_server(e->tag)) snprintf(text, sizeof text, kInv.add_first, tag);
    else snprintf(text, sizeof text, kInv.how, tag);
    appbridge_sound(e->opened ? "opened" : "invite");
    char id[32];   // (one for each friend: a second friend's does not take the first one's place)
    snprintf(id, sizeof id, "invite-%s", e->id);
    ui_toast_page(MKW_UI_TONE_INFO, e->opened ? NULL : id, title, text, "friends", e->opened ? 0 : 12);
}

// ---- a friend in the Friends app is a friend here, without a name to type: both games ask, and the one that is asked says
// yes. Only for a confirmed friend of the app whose own PC told their gamertag on this very server, and once each: a
// friend the player removed, or a request they took back, is never made again. befriended.txt remembers: one line each,
// "asked|<server>|<gamertag>" or "friends|...".
enum { DONE_CAP = 32768, AGAIN_MS = 600000 };
static char g_done[DONE_CAP];
static size_t g_done_n;
static int g_done_read;

static int done_has(const char *line) {
    size_t n = strlen(line);
    for (const char *p = g_done; (p = strstr(p, line)) != NULL; p += n)
        if ((p == g_done || p[-1] == '\n') && p[n] == '\n') return 1;
    return 0;
}

static void done_add(const char *line) {
    char path[1200];
    size_t n = strlen(line);
    if (done_has(line) || g_done_n + n + 2 > DONE_CAP) return;
    memcpy(g_done + g_done_n, line, n);
    g_done_n += n;
    g_done[g_done_n++] = '\n', g_done[g_done_n] = 0;
    if (mkwmp_data_path(path, sizeof path, "befriended.txt")) plat_write_private(path, g_done, g_done_n);
}

static int named(const SeatApiFriend *f, int n, const char *tag) {
    for (int i = 0; i < n; i++)
        if (lobby_ci_equal(f[i].name, tag)) return 1;
    return 0;
}

static void befriend(const AppTag *t, int n) {            // the bridge's thread
    static FriendsvcView v;
    static char mine[SEATAPI_NAME_MAX + 1], path[1200];
    static uint64_t wait;
    if (!g_done_read) {
        g_done_read = 1;
        long k = mkwmp_data_path(path, sizeof path, "befriended.txt") ? plat_read_file(path, g_done, DONE_CAP - 1) : 0;
        g_done_n = k > 0 ? (size_t)k : 0;
        g_done[g_done_n] = 0;
        if (g_done_n && g_done[g_done_n - 1] != '\n' && g_done_n + 1 < DONE_CAP) g_done[g_done_n++] = '\n', g_done[g_done_n] = 0;
    }
    friendsvc_view(&v);
    if (!v.loaded || v.busy) return;
    if (mine[0]) {                                         // how the last one ended: a failure is not the player's to read
        if (friends_note_failed(v.note)) {
            if (lobby_ci_equal(v.note_name, mine)) friendsvc_note_clear();
            wait = plat_ms() + AGAIN_MS;
        }
        mine[0] = 0;
    }
    OnlineSnapshot s;
    char host[200] = "", low[SEATAPI_NAME_MAX + 1], asked[400], friends[400];
    online_core_snapshot(&s);
    if (s.server[0]) account_server_host(s.server, host, sizeof host);
    if (!host[0] || !s.consent || !lobby_ci_equal(s.name, v.name)) return;
    for (int i = 0; i < n; i++) {
        if (!seatapi_name_ok(t[i].tag) || !lobby_ci_equal(t[i].server, host) || lobby_ci_equal(t[i].tag, v.name)) continue;
        size_t k = 0;
        for (; t[i].tag[k] && k + 1 < sizeof low; k++) low[k] = t[i].tag[k] >= 'A' && t[i].tag[k] <= 'Z' ? (char)(t[i].tag[k] + 32) : t[i].tag[k];
        low[k] = 0;
        // (of this account: another one of the player's starts anew)
        snprintf(asked, sizeof asked, "asked|%s|%s|%s", host, v.name, low);
        snprintf(friends, sizeof friends, "friends|%s|%s|%s", host, v.name, low);
        if (named(v.list.friends, v.list.nfriends, low)) {
            done_add(friends);
            continue;
        }
        if (named(v.list.outgoing, v.list.noutgoing, low)) done_add(asked);
        if (done_has(friends) || plat_ms() < wait) continue;
        int action = named(v.list.incoming, v.list.nincoming, low) ? FRIENDS_ACCEPT
                   : done_has(asked) || named(v.list.outgoing, v.list.noutgoing, low) ? 0 : FRIENDS_ADD;
        if (!action || !friendsvc_act(action, t[i].tag)) continue;
        snprintf(mine, sizeof mine, "%s", t[i].tag);
        return;                                            // one at a time
    }
}

int mkwmp_invites_start(const char *dir) {
    static const AppbridgeHost kHost = {.event = on_event, .changed = ui_invalidate, .in_room = in_room, .busy = racing, .tags = befriend};
    char own[900];            // (a test copy of the game never reads or writes the player's own app: MKWMP_FRIENDS_DIR)
    if (!dir && plat_getenv("MKWMP_FRIENDS_DIR", own, sizeof own) && own[0]) {
        size_t n = strlen(own);   // (with the separator, as the app's own)
        if (n + 1 < sizeof own && own[n - 1] != '/' && own[n - 1] != '\\') own[n] = '/', own[n + 1] = 0;
        dir = own;
    }
    return appbridge_start(dir, &kHost);
}

void mkwmp_invites_build(const MkwUiBuilder *b) {
    static AppbridgeView v;   // the UI thread's
    appbridge_view(&v);
    if (!v.app) return;
    b->section(b, kInv.section);
    if (!v.n) {
        b->text(b, MKW_UI_TONE_DIM, kInv.none);
        return;
    }
    if (!v.in_room) b->text(b, MKW_UI_TONE_DIM, kInv.open_room);
    const char *const said[] = {NULL, kInv.asking, kInv.shown, kInv.sent, kInv.noanswer, kInv.old, kInv.refused};
    const char *const act[] = {kInv.invite};
    b->list_begin(b, "inv.list", NULL);
    for (int pass = 1; pass >= 0; pass--)          // those who can be reached first
        for (int i = 0; i < v.n; i++) {
            const AppFriend *f = &v.friends[i];
            if (f->reachable != pass) continue;
            char id[32];
            snprintf(id, sizeof id, "inv.%s", f->id);
            const char *state = !strcmp(v.asked, f->id) && said[v.said] ? said[v.said]
                              : f->room ? kInv.in_room : f->kart ? kInv.in_kart : f->reachable ? kInv.here : kInv.away;
            int can = v.in_room && f->reachable && v.said != APPBRIDGE_ASKING;
            if (ui_person_item(b, id, f->name, f->name, state, 0, f->reachable ? MKW_UI_TONE_OK : MKW_UI_TONE_DIM, act, can ? 1 : 0) == 2 &&
                appbridge_invite(f->id))
                ui_invalidate();
        }
    b->list_end(b);
}
