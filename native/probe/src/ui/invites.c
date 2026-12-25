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
    const char *join, *decline, *hop_how, *opening, *joining, *no_room, *failed, *coming, *press_open, *press_join;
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
    .join = K("invite.join", "Join"),
    .decline = K("invite.decline", "Decline"),
    .hop_how = K("invite.hop_how", "Hold Start (+), Play Together, then %s."),
    .opening = K("invite.opening", "Opening your room... B: stop"),
    .joining = K("invite.joining", "Joining %s... B: stop"),
    .no_room = K("invite.no_room", "%s has no room open right now"),
    .failed = K("invite.failed", "That did not work. Try again."),
    .coming = K("invite.coming", "%s is hopping in"),
    .press_open = K("invite.press_open", "Invite from here: your room opens by itself."),
    .press_join = K("invite.press_join", "Join"),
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

// ---- one press. An invite asks (Join or Decline), a friend who hops in is let in, a press on a friend goes to them.
enum { OFFER_MS = 20000, NOTE_MS = 6000, ASK_MS = 60000, LIST_MS = 6000 };   // LIST: the app writes its list at least every 5 s
static InvitesWalk g_walk_kept;
static int32_t g_walk_here;                              // 1: g_walk_kept is whole
static const InvitesWalk *walk(void) {
    static const InvitesWalk kNone;
    return plat_load(&g_walk_here) ? &g_walk_kept : &kNone;
}
static PlatLock g_one = PLAT_LOCK_INIT;                  // what follows
static AppEvent g_offer, g_hop;                          // id "": none
static char g_note[200], g_towards[APPBRIDGE_NAME], g_then[17], g_opens[17];   // whose room is being opened for us; whom the walk goes to; whom to invite once the room is there
static uint64_t g_offer_until, g_hop_until, g_note_until, g_then_until;
static int g_hop_told, g_shut;                           // g_opens' own game was told that we come; their room was seen closed since the press
static uint64_t g_hop_told_at;
static int g_offer_n = 1;                                // which offer it is
static int g_going;                                      // a walk of ours: 1 to a friend, 2 a room of the player's own

void mkwmp_invites_walk(const InvitesWalk *w) {           // once, when the hooks are in (a test: also away again)
    plat_store(&g_walk_here, 0);
    if (w->go) g_walk_kept = *w, plat_store(&g_walk_here, 1);
}

static void note(const char *format, const char *name) {  // under g_one
    snprintf(g_note, sizeof g_note, format, name);
    g_note_until = plat_ms() + NOTE_MS;
}

static int walk_to(int where, const char *tag, const char *name) {   // under g_one
    if (!walk()->go || !walk()->go(where, tag)) return 0;
    snprintf(g_towards, sizeof g_towards, "%s", name);
    g_opens[0] = g_then[0] = 0;                          // (whom to invite was for the walk before this one)
    g_going = where == INVITES_GO_OPEN ? 2 : 1, g_offer.id[0] = 0;
    return 1;
}

int mkwmp_invites_does(const AppFriend *f, int room) {
    if (!f->reachable) return INVITES_DO_NOTHING;
    if (room) return INVITES_DO_INVITE;
    if (!walk()->go) return INVITES_DO_NOTHING;
    return f->tag[0] && (f->room || f->kart) ? INVITES_DO_JOIN : INVITES_DO_OPEN;
}

// To a friend: into the room they have, or into the one their game opens for us now.
static int go_to(const char *id, const char *tag, const char *name, int has_room) {   // under g_one
    if (!walk_to(has_room ? INVITES_GO_JOIN : INVITES_GO_NEW, tag, name)) return 0;
    if (!has_room) {
        snprintf(g_opens, sizeof g_opens, "%s", id);
        g_shut = 0, g_hop_told_at = plat_ms();
        g_hop_told = appbridge_hop(id);                   // (0: an invite waits for its answer; one_press_tick says it then)
    }
    return 1;
}

int mkwmp_invites_press(const char *id) {
    static AppbridgeView v;                               // under g_one
    int done = 0;
    plat_lock(&g_one);
    appbridge_view(&v);
    for (int i = 0; v.app && i < v.n; i++) {
        const AppFriend *f = &v.friends[i];
        if (strcmp(f->id, id)) continue;
        int what = mkwmp_invites_does(f, v.in_room);
        if (what == INVITES_DO_INVITE) done = appbridge_invite(id);
        else if (what == INVITES_DO_JOIN) done = go_to(id, f->tag, f->name, f->room);
        else if (what == INVITES_DO_OPEN && (done = walk_to(INVITES_GO_OPEN, "", f->name))) {
            snprintf(g_then, sizeof g_then, "%s", id);
            g_then_until = plat_ms() + 2 * ASK_MS;
        }
        break;
    }
    plat_unlock(&g_one);
    return done;
}

int mkwmp_invites_show(InvitesShow *out) {
    uint64_t now = plat_ms();
    int any;
    if (out) memset(out, 0, sizeof *out);
    plat_lock(&g_one);
    int state = walk()->state ? walk()->state() : INVITES_WALK_NONE;
    if (g_offer.id[0] && now >= g_offer_until) g_offer.id[0] = 0;
    if (g_going && state != INVITES_WALK_ON) {
        if (state == INVITES_WALK_NO_ROOM) note(kInv.no_room, g_towards);
        else if (state == INVITES_WALK_FAILED) snprintf(g_note, sizeof g_note, "%s", kInv.failed), g_note_until = now + NOTE_MS;
        if (state != INVITES_WALK_NONE || !in_room()) g_then[0] = 0;
        g_going = 0;
    }
    int offer = g_offer.id[0] && !racing(), news = g_going || now < g_note_until;
    any = offer || news;
    if (out && offer) {
        out->offer = g_offer_n, out->left = (int)(g_offer_until - now), out->whole = OFFER_MS;
        out->join = kInv.join, out->decline = kInv.decline;
        snprintf(out->title, sizeof out->title, kInv.invites_you, g_offer.name);
    }
    if (out && g_going == 1) snprintf(out->note, sizeof out->note, kInv.joining, g_towards);
    else if (out && g_going && now >= g_note_until) snprintf(out->note, sizeof out->note, "%s", kInv.opening);
    else if (out && news) snprintf(out->note, sizeof out->note, "%s", g_note);
    plat_unlock(&g_one);
    return any;
}

void mkwmp_invites_answer(int offer, int join) {
    plat_lock(&g_one);
    if (offer == g_offer_n) {                             // (another's may have taken its place meanwhile: that one still asks)
        if (g_offer.id[0] && join && plat_ms() < g_offer_until) walk_to(INVITES_GO_JOIN, g_offer.tag, g_offer.name);
        g_offer.id[0] = 0;
    }
    plat_unlock(&g_one);
}

static void one_press_tick(void) {                        // the bridge's thread, twice a second
    uint64_t now = plat_ms();
    int room = in_room();
    plat_lock(&g_one);
    if (g_hop.id[0]) {
        if (room || now >= g_hop_until) g_hop.id[0] = 0;  // (in a room they see it themselves)
        else if (!racing() && !g_going && walk()->open_now && walk()->open_now() && walk_to(INVITES_GO_OPEN, "", g_hop.name)) {
            note(kInv.coming, g_hop.name);
            g_hop.id[0] = 0;
        }
    }
    if (g_opens[0] && !g_going) g_opens[0] = 0;
    if (g_opens[0]) {
        if (!g_hop_told) g_hop_told = appbridge_hop(g_opens), g_hop_told_at = now;
        static AppbridgeView v;                           // under g_one
        appbridge_view(&v);
        for (int i = 0; i < v.n; i++) {                   // (a room in a list from before we told them may be the one they left)
            if (strcmp(v.friends[i].id, g_opens)) continue;
            if (!v.friends[i].room) g_shut = 1;
            else if (g_hop_told && (g_shut || now - g_hop_told_at >= LIST_MS) && walk()->opened) walk()->opened(), g_opens[0] = 0;
            break;
        }
    }
    if (g_then[0] && now >= g_then_until) g_then[0] = 0;
    if (g_then[0] && room && !(walk()->arriving && walk()->arriving()) && appbridge_invite(g_then)) g_then[0] = 0;   // (0: the bridge has not seen the room yet)
    plat_unlock(&g_one);
}

// 1: taken care of here, no toast
static int one_press(const AppEvent *e, int possible) {
    if (!walk()->go || !possible || !e->tag[0]) return 0;
    plat_lock(&g_one);
    int64_t t[2];
    plat_realtime(t);
    int64_t left = (e->until - t[0]) * 1000 - t[1] / 1000000;
    if (e->opened == APPEVENT_INVITE) {
        g_offer = *e, g_offer_n++;
        g_offer_until = plat_ms() + (uint64_t)(left < 0 ? 0 : left < OFFER_MS ? left : OFFER_MS);
    }
    else if (e->opened == APPEVENT_HOP) g_hop = *e, g_hop_until = plat_ms() + (uint64_t)(left > 0 ? left : 0);
    else if (e->opened == APPEVENT_JOIN || e->opened == APPEVENT_JOIN_NEW) {                // (Join or Hop In in the app)
        static AppbridgeView v;                           // under g_one
        int without = e->opened == APPEVENT_JOIN_NEW;     // (the app knows it before the list here says so)
        appbridge_view(&v);
        for (int i = 0; i < v.n; i++) {
            if (strcmp(v.friends[i].id, e->id)) continue;
            without |= v.friends[i].kart && !v.friends[i].room;
        }
        go_to(e->id, e->tag, e->name[0] ? e->name : e->tag, !without);
    }
    plat_unlock(&g_one);
    return e->opened != APPEVENT_OPENED;
}

static void on_event(const AppEvent *e) {
    char title[200], text[240], host[200] = "";
    snprintf(title, sizeof title, e->opened == APPEVENT_OPENED ? kInv.opened : e->opened == APPEVENT_HOP ? kInv.coming : kInv.invites_you, e->name);
    OnlineSnapshot s;
    online_core_snapshot(&s);
    if (s.server[0]) account_server_host(s.server, host, sizeof host);
    const char *tag = e->tag[0] ? e->tag : e->name;
    const int same = !(e->server[0] && host[0] && strcmp(e->server, host)) && !(e->game[0] && g_version[0] && strcmp(e->game, g_version));
    if (one_press(e, same)) {
        if (e->opened != APPEVENT_JOIN && e->opened != APPEVENT_JOIN_NEW) appbridge_sound("invite");
        return;
    }
    if (e->opened == APPEVENT_HOP) return;                 // (they cannot come here, and their own game tells them)
    if (!same && e->server[0] && host[0] && strcmp(e->server, host)) snprintf(text, sizeof text, kInv.server, e->server);
    else if (e->game[0] && g_version[0] && strcmp(e->game, g_version)) snprintf(text, sizeof text, kInv.version, e->game);
    else if (walk()->go) snprintf(text, sizeof text, kInv.hop_how, e->name);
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
    one_press_tick();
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
    if (!v.in_room) b->text(b, MKW_UI_TONE_DIM, walk()->go ? kInv.press_open : kInv.open_room);
    const char *const said[] = {NULL, kInv.asking, kInv.shown, kInv.sent, kInv.noanswer, kInv.old, kInv.refused};
    b->list_begin(b, "inv.list", NULL);
    for (int pass = 1; pass >= 0; pass--)          // those who can be reached first
        for (int i = 0; i < v.n; i++) {
            const AppFriend *f = &v.friends[i];
            if (f->reachable != pass) continue;
            char id[32];
            snprintf(id, sizeof id, "inv.%s", f->id);
            const char *state = !strcmp(v.asked, f->id) && said[v.said] ? said[v.said]
                              : f->room ? kInv.in_room : f->kart ? kInv.in_kart : f->reachable ? kInv.here : kInv.away;
            int does = mkwmp_invites_does(f, v.in_room), can = does && v.said != APPBRIDGE_ASKING;
            const char *const act[] = {does == INVITES_DO_JOIN ? kInv.press_join : kInv.invite};
            if (ui_person_item(b, id, f->name, f->name, state, 0, f->reachable ? MKW_UI_TONE_OK : MKW_UI_TONE_DIM, act, can ? 1 : 0) == 2 &&
                mkwmp_invites_press(f->id))
                ui_invalidate();
        }
    b->list_end(b);
}
