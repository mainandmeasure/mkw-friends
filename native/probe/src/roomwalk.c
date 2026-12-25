// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
// See roomwalk.h.
#include "roomwalk.h"

#include <string.h>

int roomwalk_toward(int at, int want) { return at < want ? 1 : at > want ? -1 : 0; }

static int low(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

int roomwalk_name_is(const uint16_t *text, int max, const char *tag) {
    int i = 0;
    if (!tag[0]) return 0;
    for (; i < max && text[i] && tag[i]; i++)
        if (text[i] > 127 || low(text[i]) != low((unsigned char)tag[i])) return 0;
    return !tag[i] && (i == max || !text[i]);
}

#ifndef ROOMWALK_TEST

#include "guesthook.h"
#include "log.h"
#include "plat.h"
#include "rtapi.h"

#include <stdio.h>

// The menus are nodes of the game's sequence. A node: its table (NAME_AT bytes before the slot of its name), +0x18 its state (bit 0:
// it runs). Table slots after the name's: 10 enter, 11 every frame.
enum { NAME_AT = 0x90, STATE = 0x18, RUNS = 1, ENTER = 10, FRAME = 11 };
enum { N_TITLE_WAIT, N_TITLE, N_LOBBY, N_TARGET, N_CREATE, N_PARTS, N_FREE_RUN, N_RACE, N_COUNT };
typedef struct Node {
    const char *name;
    uint32_t slot, enter;            // main+: the slot with the name's function; what the enter slot holds
} Node;
static const Node kNode[N_COUNT] = {
    {"TitleWait", 0x3175058, 0xccb794},
    {"TitleMenuMain", 0x3174f08, 0xc7e84c},
    {"LobbyMain", 0x316b720, 0x1a4c20c},
    {"LobbySelectTarget", 0x316b8a8, 0x1a4e140},
    {"CreateSessionSelectSeq", 0x31679b8, 0x1a3e6b4},
    {"PartsSelectEx", 0x316cf10, 0xb82c94},
    {"ReadyFreeRun", 0x316e100, 0x1a5c780},
    {"ReadyRace", 0x316e2a0, 0xbf2330},
};
static const uint32_t kCommandSlot = 0x3166280, kCommandFrame = 0x1a3a1c0;   // CheckReturnToTitleCommand: runs all the time
enum { COMMAND_GO = 0x28 };          // a byte: "return to title" was asked (the message the game's own menus send sets it)
// LobbyMain's answer, as its pages leave it: what was chosen, the friend's place in the list, "chosen", "the page is closed"
enum { LOBBY_DO = 0x28, LOBBY_READY = 0x2c, LOBBY_TARGET = 0x30, LOBBY_CLOSED = 0x13c, DO_CREATE = 0, DO_JOIN = 2 };
// The data the pages show: [[main+UI] ...] (setmenu.c reads the same manager), then the title's and the online menu's
static const uint32_t kUi = 0x33d6b28;
enum { UI_LIST = 0xe0, UI_LINK = 0xec, UI_SELF = 0x20, UI_ONLINE = 0x218, UI_TITLE = 0x368 };
enum { TITLE_ROW = 0x68, ROW_ONLINE = 2, FRIENDS_N = 0x128, FRIENDS_CAP = 0x12c, FRIENDS = 0x130 };
enum { CARD_NAME = 0x18, CARD_NAME_CAP = 0x20, CARD_PLAYERS = 0x98 };
enum { PRESS_MS = 90, SETTLE_MS = 450, LIMIT_MS = 120000, ROOM_MS = 45000, RETURN_MS = 15000, BETWEEN_MS = 1500, OPENING_MS = 7000,
       ERROR_MS = 4000, TRIES = 4,
       LOOK_MS = 2500, LOOK_MORE_MS = 6500, UNTOLD_MS = 25000 };   // the game asks for the friends' rooms every 5 s, a moment after the menu came; before that a join fails

static int (*g_in_room)(void), (*g_racing)(void);
static void (*g_ready)(void);
static uint64_t g_orig[N_COUNT], g_orig_frame;
static volatile uint64_t g_at[N_COUNT], g_since[N_COUNT];   // the node that was entered last, and when
static int32_t g_on;
static int32_t g_is_free, g_is_arriving;                    // for the other threads: only the game's own reads its nodes

static PlatLock g_lock = PLAT_LOCK_INIT;                    // what follows
static int g_what, g_state, g_returned, g_chosen, g_warned, g_tries, g_new;
static char g_tag[64];
static uint64_t g_start, g_returned_at, g_chosen_at, g_lobby_at, g_menu_at, g_appeared, g_told_at, g_press, g_press_until, g_press_next;

static int ok(uint64_t p, size_t n) { return p > 0xffff && p < GUEST_ADDRESS_LIMIT && plat_mem_readable((const void *)(uintptr_t)p) >= n; }
static uint64_t rd64(uint64_t p) {
    uint64_t v = 0;
    if (ok(p, 8)) memcpy(&v, (const void *)(uintptr_t)p, 8);
    return v;
}
static uint32_t rd32(uint64_t p) {
    uint32_t v = 0;
    if (ok(p, 4)) memcpy(&v, (const void *)(uintptr_t)p, 4);
    return v;
}
static void put(uint64_t p, const void *v, size_t n) { if (ok(p, n)) memcpy((void *)(uintptr_t)p, v, n); }

static int runs(int i) {
    uint64_t n = g_at[i];
    return n && rd64(n) == GUEST_MAIN(kNode[i].slot - NAME_AT) && (rd32(n + STATE) & RUNS);
}

static uint64_t ui_info(uint32_t which) {
    uint64_t g = rd64(GUEST_MAIN(kUi)), n = rd64(g + UI_LIST);
    if (!g || !n || n == g + UI_LIST - 8) return 0;
    uint64_t u = rd64(n - (uint64_t)(int64_t)(int32_t)rd32(g + UI_LINK) + UI_SELF);
    return u ? rd64(u + which) : 0;
}

static void press(int button, uint64_t now, int gap) {
    if (now < g_press_next) return;
    g_press = UINT64_C(1) << button, g_press_until = now + PRESS_MS, g_press_next = now + PRESS_MS + (uint64_t)gap;
}

static void end(int state, const char *why) {
    mkwmp_log("room walk: %s", why);
    g_state = state, g_what = WALK_NONE, g_press = 0;
}

static int find_friend(uint64_t info, int *players) {
    uint32_t n = rd32(info + FRIENDS_N), cap = rd32(info + FRIENDS_CAP);
    uint64_t list = rd64(info + FRIENDS);
    if (!list || n > cap || cap > 1000) return -1;
    for (uint32_t i = 0; i < n; i++) {
        uint64_t card = rd64(list + 8ull * i), name = rd64(card + CARD_NAME);
        uint32_t max = rd32(card + CARD_NAME_CAP);
        if (!card || !max || max > 128 || !ok(name, 2ull * max)) continue;
        if (!roomwalk_name_is((const uint16_t *)(uintptr_t)name, (int)max, g_tag)) continue;
        *players = (int)rd32(card + CARD_PLAYERS);
        return (int)i;
    }
    return -1;
}

static void choose(uint64_t node, int what, int target) {
    int64_t t = target;
    uint32_t w = (uint32_t)what;
    uint8_t one = 1;
    if (target >= 0) put(node + LOBBY_TARGET, &t, 8);
    put(node + LOBBY_DO, &w, 4), put(node + LOBBY_READY, &one, 1), put(node + LOBBY_CLOSED, &one, 1);
}

// One look at where the game is, on its own thread (the frame of a node that always runs).
static void step(uint64_t command, uint64_t now) {
    if (g_state == WALK_WAITING) {
        if (g_racing && g_racing()) { g_start = now; return; }
        g_state = WALK_GOING, g_start = now;
    }
    const int in = g_in_room && g_in_room();
    if (now - g_start > LIMIT_MS) { end(WALK_FAILED, "gave up: the room did not come"); return; }
    if (in && !g_chosen && g_what == WALK_HOST) { end(WALK_THERE, "in a room already"); return; }
    if (in && g_chosen && g_since[N_PARTS] > g_chosen_at && !runs(N_PARTS)) { end(WALK_THERE, "in the room"); return; }
    int menu = 0;
    // (the choice of driver of a cup, or a room's settings the player was at: left as anything else is, not a menu of the walk)
    for (int i = 0; i < N_FREE_RUN; i++) menu |= (g_chosen || (i != N_PARTS && i != N_TARGET && i != N_CREATE)) && runs(i);
    if (menu || !g_menu_at) g_menu_at = now;
    if (g_chosen && runs(N_PARTS)) {
        if (now - g_since[N_PARTS] > SETTLE_MS) press(MKW_PAD_A, now, 700);
        return;
    }
    if (g_chosen && (runs(N_TARGET) || runs(N_CREATE))) {
        int i = runs(N_TARGET) ? N_TARGET : N_CREATE;
        if (now - g_since[i] > SETTLE_MS) press(MKW_PAD_A, now, 700);
        return;
    }
    if (runs(N_LOBBY)) {
        uint64_t node = g_at[N_LOBBY], info = ui_info(UI_ONLINE);
        if (!g_lobby_at) g_lobby_at = now;
        if (now - g_since[N_LOBBY] < SETTLE_MS || !info || (g_chosen && now - g_chosen_at < 3000)) return;
        if (g_tries >= TRIES) { end(WALK_FAILED, "the room could not be entered"); return; }
        if (g_what == WALK_HOST) {
            choose(node, DO_CREATE, -1);
            mkwmp_log("room walk: Create Room");
        } else {
            int players = 0, i = find_friend(info, &players);
            if (i < 0 || players < 1) {
                if (!g_warned) g_warned = 1, mkwmp_log("room walk: %u friend(s) listed, %s", rd32(info + FRIENDS_N), i < 0 ? "not this one yet" : "this one is in no room yet");
                g_appeared = now;
                if (now - g_lobby_at > ROOM_MS) end(WALK_NO_ROOM, "that friend has no room open");
                return;
            }
            if (now - g_since[N_LOBBY] < (g_new || g_tries ? LOOK_MORE_MS : LOOK_MS)) return;
            if (g_new && !g_tries && (g_told_at ? now - g_told_at < LOOK_MORE_MS : now - g_lobby_at < UNTOLD_MS)) return;
            if (g_warned && now - g_appeared < OPENING_MS) return;   // just made: its owner is still on the way into it
            choose(node, DO_JOIN, i);
            mkwmp_log("room walk: join, place %d, %d in the room", i, players);
        }
        g_chosen = 1, g_chosen_at = now, g_tries++;
        return;
    }
    // chosen, and no menu came of it: the game says why it did not work. Its one button leads back, to try again.
    if (g_chosen && !menu && g_since[N_PARTS] < g_chosen_at && now - g_chosen_at > ERROR_MS) {
        press(MKW_PAD_A, now, 1500);
        return;
    }
    if (runs(N_TITLE)) {
        uint64_t info = ui_info(UI_TITLE);
        if (now - g_since[N_TITLE] < SETTLE_MS || !info) return;
        int way = roomwalk_toward((int)rd32(info + TITLE_ROW), ROW_ONLINE);
        press(way < 0 ? MKW_PAD_UP : way > 0 ? MKW_PAD_DOWN : MKW_PAD_A, now, way ? 130 : 1200);
        return;
    }
    if (runs(N_TITLE_WAIT)) {
        if (now - g_since[N_TITLE_WAIT] > SETTLE_MS) press(MKW_PAD_A, now, 700);
        return;
    }
    // (never while the game starts: its first title is still being made then, and it would wait for ever)
    if (!g_since[N_TITLE_WAIT] && !g_since[N_TITLE]) return;
    if (now - g_menu_at < BETWEEN_MS) return;   // (between two menus nothing runs either)
    if (!g_chosen && (!g_returned || (g_returned < 3 && now - g_returned_at > RETURN_MS))) {
        uint8_t one = 1;
        put(command + COMMAND_GO, &one, 1);
        g_returned++, g_returned_at = now;
        mkwmp_log("room walk: to the title");
    }
}

static void entered(int i, Cpu *c) {
    uint64_t node = c->x[0];
    guesthook_original(c, g_orig[i]);
    if (rd64(node) != GUEST_MAIN(kNode[i].slot - NAME_AT)) return;
    g_since[i] = plat_ms();
    g_at[i] = node;
}
static void enter0(Cpu *c) { entered(0, c); }
static void enter1(Cpu *c) { entered(1, c); }
static void enter2(Cpu *c) { entered(2, c); }
static void enter3(Cpu *c) { entered(3, c); }
static void enter4(Cpu *c) { entered(4, c); }
static void enter5(Cpu *c) { entered(5, c); }
static void enter6(Cpu *c) { entered(6, c); }
static void enter7(Cpu *c) { entered(7, c); }
static const GuestFn kEnter[N_COUNT] = {enter0, enter1, enter2, enter3, enter4, enter5, enter6, enter7};

static int free_now(void);
static void hook_frame(Cpu *c) {
    static uint64_t told;
    uint64_t node = c->x[0];
    if (plat_load(&g_on) == 1 && rd64(node) == GUEST_MAIN(kCommandSlot - NAME_AT)) {
        const uint64_t now = plat_ms();
        if (now - told >= 100) told = now, plat_store(&g_is_free, free_now()), plat_store(&g_is_arriving, runs(N_PARTS));
        plat_lock(&g_lock);
        if (g_what) step(node, plat_ms());                 // (under the lock: never before a time that was noted under it)
        plat_unlock(&g_lock);
    }
    guesthook_original(c, g_orig_frame);
}

// The runtime follows some of these nodes itself (its core/boot/race_scene.c): its own function is in their enter slot then,
// past the game's code, and it calls the game's: the hook goes on the game's own function, never on that one.
static int guard(const Node *n) {
    uint64_t held = rd64(GUEST_MAIN(n->slot + 8 * ENTER));
    if (held > GUEST_MAIN(0x3400000) && held < GUEST_MAIN(0x4000000)) return 1;
    return game_guard_slot(n->name, GUEST_MAIN(n->slot), ENTER, GUEST_MAIN(n->enter));
}

int roomwalk_install(const struct game_addrs *a) {
    if (!a || a->build != GAME_100 || !g_rt.call_original || !g_rt.override_address || plat_load(&g_on)) return 0;
    if (!game_guard_slot("room walk", GUEST_MAIN(kCommandSlot), FRAME, GUEST_MAIN(kCommandFrame))) return 0;
    for (int i = 0; i < N_COUNT; i++)
        if (!guard(&kNode[i])) return 0;
    int all = 1;
    for (int i = 0; i < N_COUNT; i++)
        g_orig[i] = GUEST_MAIN(kNode[i].enter), all &= g_rt.override_address(g_orig[i], kEnter[i]);
    all = all && guesthook_vtable(GUEST_MAIN(kCommandSlot), FRAME, hook_frame, &g_orig_frame);
    plat_store(&g_on, all ? 1 : -1);
    mkwmp_log("room walk: %s", all ? "on" : "off (a hook did not go in)");
    if (all && g_ready) g_ready();
    return all;
}

void roomwalk_init(int (*in_room)(void), int (*racing)(void), void (*ready)(void)) { g_in_room = in_room, g_racing = racing, g_ready = ready; }

int roomwalk_go(int what, const char *tag) {
    if (plat_load(&g_on) != 1 || (what != WALK_HOST && what != WALK_JOIN && what != WALK_JOIN_NEW) || (what != WALK_HOST && (!tag || !tag[0]))) return 0;
    plat_lock(&g_lock);
    g_new = what == WALK_JOIN_NEW;
    g_what = g_new ? WALK_JOIN : what, g_state = WALK_WAITING;
    snprintf(g_tag, sizeof g_tag, "%s", tag ? tag : "");
    g_returned = g_chosen = g_warned = g_tries = 0;
    g_start = plat_ms(), g_told_at = g_lobby_at = g_menu_at = g_press = g_press_until = g_press_next = 0;
    plat_unlock(&g_lock);
    mkwmp_log("room walk: %s", what == WALK_HOST ? "open a room" : "into a friend's room");
    return 1;
}

void roomwalk_opened(void) {
    plat_lock(&g_lock);
    if (!g_told_at) g_told_at = plat_ms();
    plat_unlock(&g_lock);
}

void roomwalk_stop(void) {
    plat_lock(&g_lock);
    if (g_what) end(WALK_STOPPED, "stopped");
    plat_unlock(&g_lock);
}

int roomwalk_state(int *what) {
    plat_lock_shared(&g_lock);
    int s = g_state;
    if (what) *what = g_what;
    plat_unlock_shared(&g_lock);
    return s;
}

int roomwalk_arriving(void) { return plat_load(&g_is_arriving); }
int roomwalk_free(void) { return plat_load(&g_is_free); }

static int free_now(void) {                                // the game's thread
    if (runs(N_TITLE) || runs(N_TITLE_WAIT) || runs(N_LOBBY)) return 1;
    // free roam alone goes on straight from the title menu; every cup, race and battle has its choice of driver in between, and
    // a room was in the online menu (its waiting room is free roam too)
    uint64_t title = g_since[N_TITLE] > g_since[N_TITLE_WAIT] ? g_since[N_TITLE] : g_since[N_TITLE_WAIT];
    return title && title > g_since[N_PARTS] && title > g_since[N_LOBBY] && title > g_since[N_RACE] && !(g_in_room && g_in_room());
}

#ifdef MKWMP_DEV_PAD
#include <stdlib.h>
static void dev_walk(void) {        // a test build's request: "host", "join <gamertag>" or "stop" in <the pad file>.walk
    char path[1024], text[80] = "";
    const char *p = getenv("MKWMP_DEV_PAD");
    if (!p) return;
    snprintf(path, sizeof path, "%s.walk", p);
    FILE *f = fopen(path, "r");
    if (!f) return;
    if (!fgets(text, sizeof text, f)) text[0] = 0;
    fclose(f);
    remove(path);
    text[strcspn(text, "\r\n")] = 0;
    if (!strcmp(text, "stop")) roomwalk_stop();
    else if (!strncmp(text, "join ", 5)) roomwalk_go(WALK_JOIN, text + 5);
    else if (!strcmp(text, "host")) roomwalk_go(WALK_HOST, "");
}
#endif

void roomwalk_pad(MkwPad *pad) {
#ifdef MKWMP_DEV_PAD
    dev_walk();
#endif
    static uint64_t was;
    uint64_t down = pad->buttons & ~was, now = plat_ms();
    was = pad->buttons;
    plat_lock(&g_lock);
    if (g_what && g_state == WALK_GOING) {
        if (down & (UINT64_C(1) << MKW_PAD_B)) end(WALK_STOPPED, "stopped by the player");
        pad->buttons = now < g_press_until ? g_press : 0;
        pad->lx = pad->ly = pad->rx = pad->ry = 0;
    }
    plat_unlock(&g_lock);
}

#endif
