// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
// See appbridge.h.
#include "appbridge.h"

#include "account.h"
#include "core.h"
#include "lobby.h"
#include "../voiceoff.h"
#include "../uuid5.h"
#include "../plat.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#endif

enum { LOOK_MS = 500, GAME_MS = 2000, APP_S = 15, ASK_S = 20, FILE_CAP = 16384, SEEN_MAX = 32 };

static PlatLock g_lock = PLAT_LOCK_INIT;
static AppbridgeView g_view;          // g_lock, as all below down to g_dir
static char g_want[17], g_asked_n[17], g_version[16];
static int g_want_hop;
static int64_t g_asked_at;
static char g_dir[1024];              // <the app's folder>, with the separator; written before the thread starts
static AppbridgeHost g_host;
static PlatThread *g_thread;
static PlatEvent *g_wake;
static int32_t g_quit, g_registered, g_sound;

static int64_t now_s(void) {
    int64_t t[2];
    plat_realtime(t);
    return t[0];
}

static int hex16(const char *s) { return strlen(s) == 16 && strspn(s, "0123456789abcdefABCDEF") == 16; }

// A name another player chose: control characters and the separator go, and it ends at a whole UTF-8 character.
static void clean(const char *in, char *out, size_t cap) {
    size_t k = 0;
    for (; *in; in++) {
        unsigned char c = (unsigned char)*in;
        if (c < 32 || c == 127 || c == '|') continue;
        if (k + 1 >= cap) {
            while (k && ((unsigned char)out[k - 1] & 0xC0) == 0x80) k--;
            if (k && ((unsigned char)out[k - 1] & 0x80)) k--;
            break;
        }
        out[k++] = (char)c;
    }
    out[k] = 0;
}

// A file of the app's: 1 when it is one. The text is cut into lines by the caller.
static int read_text(const char *name, char *buf) {
    char path[1100];
    snprintf(path, sizeof path, "%skart/%s", g_dir, name);
    long n = plat_read_file(path, buf, FILE_CAP);
    if (n < 6 || n >= FILE_CAP) return 0;
    buf[n] = 0;
    return !strncmp(buf, "KART1", 5) && (buf[5] == '\n' || buf[5] == '\r');
}

static char *next_line(char **at) {
    char *s = *at;
    if (!s || !*s) return NULL;
    char *e = s + strcspn(s, "\r\n");
    *at = e + strspn(e, "\r\n");
    *e = 0;
    return s;
}

static int fields(char *s, char **out, int max) {
    int n = 0;
    while (n < max) {
        out[n++] = s;
        s = strchr(s, '|');
        if (!s) break;
        *s++ = 0;
    }
    return n;
}

static int write_text(const char *name, const char *text) {
    char path[1100];
    snprintf(path, sizeof path, "%skart/%s", g_dir, name);
    return plat_write_private(path, text, strlen(text));
}

static void drop(const char *name) {
    char path[1100];
    snprintf(path, sizeof path, "%skart/%s", g_dir, name);
    plat_remove(path);
}

static void read_friends(char *buf) {
    static AppFriend list[APPBRIDGE_FRIENDS_MAX];
    static AppTag tags[APPBRIDGE_FRIENDS_MAX];
    int n = 0, sound = 0, ntags = 0;
    int64_t time = 0;
    if (read_text("friends.txt", buf)) {
        char *at = buf;
        for (char *l; (l = next_line(&at));) {
            if (!strncmp(l, "time=", 5)) time = atoll(l + 5);
            if (!strcmp(l, "sound=1")) sound = 1;
            if (!strncmp(l, "tag=", 4) && ntags < APPBRIDGE_FRIENDS_MAX) {
                char *t[4];
                if (fields(l + 4, t, 4) != 3 || !hex16(t[0]) || !t[1][0] || !t[2][0] || strlen(t[1]) >= sizeof tags[0].server) continue;
                snprintf(tags[ntags].server, sizeof tags[0].server, "%s", t[1]);
                clean(t[2], tags[ntags].tag, sizeof tags[0].tag);
                ntags++;
                continue;
            }
            if (strncmp(l, "friend=", 7) || n == APPBRIDGE_FRIENDS_MAX) continue;
            char *f[6];
            if (fields(l + 7, f, 6) != 6 || !hex16(f[0])) continue;
            AppFriend *a = &list[n];
            memset(a, 0, sizeof *a);
            snprintf(a->id, sizeof a->id, "%s", f[0]);
            a->reachable = f[1][0] == '1', a->kart = f[2][0] == '1', a->room = f[3][0] == '1';
            clean(f[4], a->tag, sizeof a->tag);
            clean(f[5], a->name, sizeof a->name);
            if (a->name[0]) n++;
        }
    }
    int64_t age = now_s() - time;
    int app = age > -APP_S && age < APP_S;
    if (!app) n = 0;
    plat_store(&g_sound, app && sound);
    plat_lock(&g_lock);
    int moved = g_view.app != app || g_view.n != n || memcmp(g_view.friends, list, sizeof list[0] * (size_t)n);
    g_view.app = app, g_view.n = n;
    memcpy(g_view.friends, list, sizeof list[0] * (size_t)n);
    plat_unlock(&g_lock);
    if (moved && g_host.changed) g_host.changed();
    if (app && g_host.tags) g_host.tags(tags, ntags);
}

// The app's id is the friend's: with the kind and its time it is one notice.
static int seen(char kind, const char *friend_id, const char *time) {
    static char ids[SEEN_MAX][40];
    char id[40];
    snprintf(id, sizeof id, "%c%s%.20s", kind, friend_id, time);
    static int next;
    for (int i = 0; i < SEEN_MAX; i++)
        if (!strcmp(ids[i], id)) return 1;
    snprintf(ids[next], sizeof ids[next], "%s", id);
    next = (next + 1) % SEEN_MAX;
    return 0;
}

// Only a friend the app names now: one who was removed or blocked since is in its old lines still.
static int friend_now(const char *id) {
    int yes = 0;
    plat_lock_shared(&g_lock);
    for (int i = 0; g_view.app && i < g_view.n; i++) yes |= !strcmp(g_view.friends[i].id, id);
    plat_unlock_shared(&g_lock);
    return yes;
}

static void read_told(char *buf) {
    static const struct { const char *word; int said; } kSaid[] = {{"shown", APPBRIDGE_SHOWN}, {"sent", APPBRIDGE_SENT}, {"noanswer", APPBRIDGE_NOANSWER},
                                                                    {"old", APPBRIDGE_OLD}, {"refused", APPBRIDGE_REFUSED}};
    char asked[17];
    int said = APPBRIDGE_NONE;
    plat_lock_shared(&g_lock);
    memcpy(asked, g_asked_n, sizeof asked);
    int waiting = g_view.said == APPBRIDGE_ASKING, late = waiting && now_s() - g_asked_at > ASK_S;
    plat_unlock_shared(&g_lock);
    int64_t now = now_s();
    int busy = g_host.busy && g_host.busy();
    if (read_text("told.txt", buf)) {
        char *at = buf, *f[6];
        for (char *l; (l = next_line(&at));) {
            AppEvent e = {0};
            if (!strncmp(l, "said=", 5) && fields(l + 5, f, 2) == 2 && asked[0] && !strcmp(f[0], asked)) {
                for (size_t i = 0; i < sizeof kSaid / sizeof kSaid[0]; i++)
                    if (!strcmp(f[1], kSaid[i].word)) said = kSaid[i].said;
            } else if (busy) {
                continue;
            } else if (!strncmp(l, "invite=", 7) && fields(l + 7, f, 6) == 6 && hex16(f[0])) {
                int64_t end = atoll(f[1]);
                e.until = end;
                if (end <= now || end > now + 3600 || !friend_now(f[0]) || seen('i', f[0], f[1])) continue;
                snprintf(e.id, sizeof e.id, "%s", f[0]);
                clean(f[2], e.tag, sizeof e.tag);
                clean(f[3], e.server, sizeof e.server);
                clean(f[4], e.game, sizeof e.game);
                clean(f[5], e.name, sizeof e.name);
                if (e.name[0] && g_host.event) g_host.event(&e);
            } else if (!strncmp(l, "hop=", 4) && fields(l + 4, f, 6) == 6 && hex16(f[0])) {
                e.opened = APPEVENT_HOP, e.until = atoll(f[1]);
                if (e.until <= now || e.until > now + 600 || !friend_now(f[0]) || seen('h', f[0], f[1])) continue;
                snprintf(e.id, sizeof e.id, "%s", f[0]);
                clean(f[2], e.tag, sizeof e.tag);
                clean(f[3], e.server, sizeof e.server);
                clean(f[4], e.game, sizeof e.game);
                clean(f[5], e.name, sizeof e.name);
                if (e.name[0] && g_host.event) g_host.event(&e);
            } else if (!strncmp(l, "opened=", 7) && fields(l + 7, f, 4) == 4 && hex16(f[0])) {
                int64_t t = atoll(f[1]);
                if (t < now - 60 || t > now + 60 || !friend_now(f[0]) || seen('o', f[0], f[1])) continue;
                e.opened = APPEVENT_OPENED;
                snprintf(e.id, sizeof e.id, "%s", f[0]);
                clean(f[2], e.tag, sizeof e.tag);
                clean(f[3], e.name, sizeof e.name);
                if (e.name[0] && g_host.event) g_host.event(&e);
            }
        }
    }
    if (said == APPBRIDGE_NONE && late) said = APPBRIDGE_NOANSWER;
    if (said == APPBRIDGE_NONE) return;
    plat_lock(&g_lock);
    int moved = !strcmp(asked, g_asked_n) && g_view.said != said;
    if (moved) g_view.said = said;
    plat_unlock(&g_lock);
    if (moved && g_host.changed) g_host.changed();
}

// The player pressed Join in the app, maybe before the game ran: done once, and not when it is old.
static void take(const char *from, const char *to) {     // a rename over what is there; nothing when `from` is not
#ifdef _WIN32
    static wchar_t a[1100], b[1100];                      // the bridge's thread
    if (MultiByteToWideChar(CP_UTF8, 0, from, -1, a, 1100) && MultiByteToWideChar(CP_UTF8, 0, to, -1, b, 1100)) MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING);
#else
    (void)!rename(from, to);
#endif
}

static void read_go(char *buf) {
    if (g_host.busy && g_host.busy()) return;
    // (taken under a name of its own: one that the app writes meanwhile is read next, and the newest counts)
    char from[1100], to[1100];
    snprintf(from, sizeof from, "%skart/go.txt", g_dir), snprintf(to, sizeof to, "%skart/go.now", g_dir);
    take(from, to);
    if (!read_text("go.now", buf)) return;
    char *at = buf, *f[5];
    int64_t now = now_s();
    for (char *l; (l = next_line(&at));) {
        const int hop = !strncmp(l, "hop=", 4);             // (that friend had no room when it was pressed)
        if ((!hop && strncmp(l, "join=", 5)) || fields(l + (hop ? 4 : 5), f, 5) != 5 || !hex16(f[0])) continue;
        AppEvent e = {.opened = hop ? APPEVENT_JOIN_NEW : APPEVENT_JOIN, .until = atoll(f[1])};
        if (e.until <= now || e.until > now + 600) continue;
        if (!friend_now(f[0])) return;                      // (the list is not here yet: the file stays until it ends)
        snprintf(e.id, sizeof e.id, "%s", f[0]);
        clean(f[2], e.tag, sizeof e.tag);
        clean(f[3], e.server, sizeof e.server);
        clean(f[4], e.name, sizeof e.name);
        drop("go.now");
        if (e.tag[0] && g_host.event) g_host.event(&e);
        return;
    }
    drop("go.now");
}

// Who a player of the lobby is, for the app alone: 16 hex digits made of the server's host and the id the server gave them.
// Two PCs in one lobby make the same ones, and the id itself is in no file.
static void lobby_mark(const char *host, const char *uid, char out[17]) {
    static char line[256 + LOBBY_UID_CAP];   // the bridge's thread
    uint8_t h[20];
    int n = snprintf(line, sizeof line, "opensmash friends lobby 1|%s|%s", host, uid);
    sha1(line, n < 0 ? 0 : (size_t)n < sizeof line ? (size_t)n : sizeof line - 1, h);
    for (int i = 0; i < 8; i++) snprintf(out + 2 * i, 3, "%02X", h[i]);
}

// In a lobby the server gives no voice in (matchmade): "me" and "with", so that the app can let two friends of it talk.
// Nothing in a friend room (the server's own voice is there) or when the player turned voice off.
static size_t lobby_lines(int room, const char *host, char *out, size_t cap) {
    static LobbyView v;                       // the bridge's thread
    char on[8] = "", gain[8] = "", mark[17];
    out[0] = 0;
    if (room || !host[0] || voice_player_is_off()) return 0;
    if (online_core_setting_get("voice", on, sizeof on) && on[0] == '0') return 0;
    lobby_view(&v);
    if (!v.in_lobby || v.n < 2 || !v.members[0].local) return 0;
    size_t k = 0;
    lobby_mark(host, v.members[0].uid, mark);
    k += (size_t)snprintf(out, cap, "me=%s\nwith=", mark);
    for (int i = 1; i < v.n && k + 20 < cap; i++) {
        if (v.members[i].local) continue;
        lobby_mark(host, v.members[i].uid, mark);
        k += (size_t)snprintf(out + k, cap - k, "%s%s", out[k - 1] == '=' ? "" : ",", mark);
    }
    int volume = online_core_setting_get("voice_out_gain", gain, sizeof gain) ? atoi(gain) : 100;   // Friends' Volume: the app plays them
    k += (size_t)snprintf(out + k, cap - k, "\nvolume=%d\n", volume < 0 || volume > 100 ? 100 : volume);
    return k;
}

static void write_game(int room) {
    char lobby[LOBBY_MEMBERS_MAX * 17 + 60];
    char text[3072], exe[1024] = "", host[200] = "", version[16];
    OnlineSnapshot s;
    online_core_snapshot(&s);
    plat_exe_path(exe, sizeof exe, "mkw.exe");
    if (s.server[0]) account_server_host(s.server, host, sizeof host);
    lobby_lines(room, host, lobby, sizeof lobby);
    plat_lock_shared(&g_lock);
    memcpy(version, g_version, sizeof version);
    plat_unlock_shared(&g_lock);
    snprintf(text, sizeof text, "KART1\ntime=%lld\npid=%lu\nexe=%s\nname=%s\nserver=%s\ngame=%s\nroom=%d\n%s", (long long)now_s(),
             plat_process_id(), exe, s.consent ? s.name : "", host, version, room, lobby);
    write_text("game.txt", text);
}

static void send_ask(void) {
    char to[17], n[17], text[160];
    unsigned char r[8];
    plat_lock(&g_lock);
    memcpy(to, g_want, sizeof to);
    const int hop = g_want_hop;
    g_want[0] = 0, g_want_hop = 0;
    plat_unlock(&g_lock);
    if (!to[0]) return;
    int ok = plat_random(r, sizeof r);
    for (int i = 0; ok && i < 8; i++) snprintf(n + 2 * i, 3, "%02x", r[i]);
    if (ok) {
        snprintf(text, sizeof text, "KART1\ntime=%lld\nn=%s\nto=%s\n%s", (long long)now_s(), n, to, hop ? "kind=hop\n" : "");
        ok = write_text("ask.txt", text);
    }
    plat_lock(&g_lock);
    if (ok) snprintf(g_asked_n, sizeof g_asked_n, "%s", n), g_asked_at = now_s();
    else g_view.said = APPBRIDGE_NOANSWER;
    plat_unlock(&g_lock);
    if (!ok && g_host.changed) g_host.changed();
}

static void bridge(void *arg) {
    (void)arg;
    static char buf[FILE_CAP + 1];
    uint64_t wrote = 0;
    int was_room = -1, ready = 0;
    while (!plat_load(&g_quit)) {
        uint64_t stamp, size;
        char path[1100];
        // the app keeps its list in its folder: without it the app is not on this PC
        snprintf(path, sizeof path, "%sfriends.json", g_dir);
        if (!ready) {
            if (!plat_file_stamp(path, &stamp, &size)) {
                plat_event_wait(g_wake, 30000);
                continue;
            }
            snprintf(path, sizeof path, "%skart", g_dir);
            if (!(ready = plat_mkdirs(path))) {
                plat_event_wait(g_wake, 30000);
                continue;
            }
        }
        int room = g_host.in_room ? g_host.in_room() : 0;
        uint64_t t = plat_ms();
        if (room != was_room || t - wrote >= GAME_MS) {
            write_game(room);
            wrote = t;
        }
        if (room != was_room) {
            plat_lock(&g_lock);
            g_view.in_room = room;
            plat_unlock(&g_lock);
            if (g_host.changed) g_host.changed();
        }
        was_room = room;
        read_friends(buf);
        send_ask();
        read_told(buf);
        read_go(buf);
        plat_event_wait(g_wake, LOOK_MS);
    }
    if (ready) drop("game.txt"), drop("ask.txt");
}

void appbridge_stop(void) {
    PlatThread *t = g_thread;
    if (!t) return;
    plat_store(&g_quit, 1);
    plat_event_set(g_wake);
    plat_thread_join(t);
    g_thread = NULL;
    plat_lock(&g_lock);
    memset(&g_view, 0, sizeof g_view);
    g_want[0] = g_asked_n[0] = 0;
    plat_unlock(&g_lock);
}

int appbridge_start(const char *dir, const AppbridgeHost *host) {
    if (g_thread || !host) return 0;
    if (dir) snprintf(g_dir, sizeof g_dir, "%s", dir);
    else if (!plat_user_data_dir(g_dir, sizeof g_dir, "OpenSmashFriends")) return 0;
    if (!g_wake && !(g_wake = plat_event_new(0))) return 0;
    if (!plat_load(&g_registered)) {
        if (!online_core_on_stop(appbridge_stop)) return 0;
        plat_store(&g_registered, 1);
    }
    g_host = *host;
    plat_store(&g_quit, 0);
    g_thread = plat_thread_new(bridge, NULL);
    return g_thread != NULL;
}

void appbridge_game(const char *version) {
    plat_lock(&g_lock);
    snprintf(g_version, sizeof g_version, "%s", version ? version : "");
    plat_unlock(&g_lock);
}

void appbridge_view(AppbridgeView *out) {
    plat_lock_shared(&g_lock);
    *out = g_view;
    plat_unlock_shared(&g_lock);
}

void appbridge_sound(const char *name) {
#ifdef _WIN32
    typedef BOOL(WINAPI * PlayFn)(LPCWSTR, HMODULE, DWORD);
    static PlayFn play;
    if (!plat_load(&g_sound)) return;
    if (!play) {
        HMODULE m = LoadLibraryExW(L"winmm.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
        play = m ? (PlayFn)(void *)GetProcAddress(m, "PlaySoundW") : NULL;
    }
    char path[1100];
    wchar_t w[1100];
    snprintf(path, sizeof path, "%skart/sounds/%s.wav", g_dir, name);
    if (play && MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1100))
        play(w, NULL, 0x20000 | 0x2 | 0x1);   // a file, no other sound without it, and do not wait
#else
    (void)name;
#endif
}

static int ask(const char *id, int hop) {
    int ok = 0;
    plat_lock(&g_lock);
    for (int i = 0; i < g_view.n; i++) ok |= g_view.friends[i].reachable && !strcmp(g_view.friends[i].id, id);
    ok = ok && g_view.app && (hop || g_view.in_room) && g_view.said != APPBRIDGE_ASKING;
    if (ok) {
        snprintf(g_want, sizeof g_want, "%s", id), g_want_hop = hop;
        snprintf(g_view.asked, sizeof g_view.asked, "%s", id);
        g_view.said = APPBRIDGE_ASKING, g_asked_at = now_s(), g_asked_n[0] = 0;
    }
    plat_unlock(&g_lock);
    if (ok && g_wake) plat_event_set(g_wake);
    return ok;
}

int appbridge_invite(const char *id) { return ask(id, 0); }
int appbridge_hop(const char *id) { return ask(id, 1); }
