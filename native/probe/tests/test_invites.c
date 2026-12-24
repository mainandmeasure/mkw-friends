// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
// The Friends app's friends and invites in the game: online/appbridge.c and ui/invites.c against the fake "ui"
// extension, with the test in the app's place (its files in an empty folder, MKWMP_FRIENDS_DIR: never the user's own).
//
//   python native/probe/build_plugin.py --test-ui
#undef NDEBUG
#include "fake_ui.h"

#include "../src/online/appbridge.h"
#include "../src/online/lobby.h"
#include "../src/online/core.h"
#include "../src/online/datadir.h"
#include "../src/online/friendsvc.h"
#include "../src/plat.h"
#include "../src/seatapi.h"
#include "../src/plat_http.h"
#include "../src/ui/invites.h"
#include "../src/ui/ui.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char g_text[65536], g_dir[900];
static int32_t g_room, g_race;

#define WAIT(cond)                                                                   \
    do {                                                                             \
        uint64_t until_ = plat_ms() + 15000;                                         \
        while (!(cond)) {                                                            \
            if (plat_ms() > until_) {                                                \
                fprintf(stderr, "%s:%d: waited for %s\n%s\n", __FILE__, __LINE__, #cond, g_text); \
                assert(!"waited too long");                                          \
            }                                                                        \
            plat_sleep_ms(10);                                                       \
        }                                                                            \
    } while (0)

static int in_room(void) { return plat_load(&g_room) != 0; }
static int racing(void) { return plat_load(&g_race) != 0; }

static long long now(void) {
    int64_t t[2];
    plat_realtime(t);
    return t[0];
}
static void put(const char *name, const char *text) {
    char path[1000];
    snprintf(path, sizeof path, "%s%s", g_dir, name);
    assert(plat_write_private(path, text, strlen(text)));
}
static int get(const char *name, char *out, size_t cap) {
    char path[1000];
    snprintf(path, sizeof path, "%s%s", g_dir, name);
    long n = plat_read_file(path, out, cap - 1);
    out[n > 0 ? n : 0] = 0;
    return n > 0;
}
static int page(void) { return fake_ui_build(MKW_UI_PAGE, "friends", 0, g_text, sizeof g_text); }
static int shows(const char *what) { return page(), strstr(g_text, what) != NULL; }
static int toast(const char *what) { return fake_ui_dump(g_text, sizeof g_text), strstr(g_text, what) != NULL; }
static void friends(int reachable) {
    char text[1200];
    snprintf(text, sizeof text,
             "KART1\ntime=%lld\nfriend=3333333333333333|1|0|0||Cy\nfriend=6666666666666666|1|0|0||Fa\n"
             "friend=00000000000000AA|%d|1|1|Ana|Ana from Smash\nfriend=short|1|0|0||Broken\n"
             "friend=00000000000000bb|0|0|0||Bo\x01|x\nnonsense\nother=1\n", now(), reachable);
    put("kart/friends.txt", text);
}

static void seat(const char *server, const char *json) {
    char url[300], out[512];
    snprintf(url, sizeof url, "%s/test/v1/friends", server);
    assert(plat_http("POST", url, NULL, json, out, sizeof out, 5000).status == 204);
}
static FriendsvcView g_v;
static const FriendsvcView *view(void) { return friendsvc_view(&g_v), &g_v; }
static int named(const SeatApiFriend *f, int n, const char *name) {
    for (int i = 0; i < n; i++) if (!strcmp(f[i].name, name)) return 1;
    return 0;
}
static int is_friend(const char *name) { return view(), named(g_v.list.friends, g_v.list.nfriends, name); }
static int is_asked(const char *name) { return view(), named(g_v.list.outgoing, g_v.list.noutgoing, name); }
static void tags(const char *lines) {
    char text[1200];
    snprintf(text, sizeof text, "KART1\ntime=%lld\nfriend=00000000000000AA|1|1|0||Ana from Smash\n%s", now(), lines);
    put("kart/friends.txt", text);
}
static void befriend_start(const char *server) {
    fake_ui_reset(MKW_UI_HOST_GAME, NULL);
    fake_ui_setting("play_on", "mkwmp");
    fake_ui_setting("server", server);
    fake_ui_setting("pin_name", "Luz");
    fake_ui_setting("pin", "333333");
    fake_ui_setting("consent18", "1");
    assert(mkwmp_ui_start(fake_ui_api(), "test"));
    WAIT(view()->loaded);
}
static void test_befriend(const char *server) {
    char pin[SEATAPI_PIN_LEN + 1], text[4096], lines[900], host[200] = "";
    const char *const names[] = {"Ana", "Bia", "Dan", "Eva"};
    for (int i = 0; i < 4; i++) assert(seatapi_register_with(server, names[i], "111111", pin).status == 201);
    seat(server, "{\"accept\":[\"Luz\"],\"requests\":[[\"Dan\",\"Luz\"],[\"Eva\",\"Luz\"]]}");
    friendsvc_set_pace(20, 100);
    befriend_start(server);
    WAIT(get("kart/game.txt", text, sizeof text) && strstr(text, "\nserver=") && sscanf(strstr(text, "\nserver="), "\nserver=%199[^\n]", host) == 1);
    // Ana is asked, Dan's request is taken; not Bia (another server), Eva (the app does not know her), Nobody, nor a damaged line
    snprintf(lines, sizeof lines, "tag=00000000000000AA|%s|ana\ntag=00000000000000AB|%s|Dan\ntag=00000000000000AC|other.example.net|Bia\n"
             "tag=00000000000000AD|%s|Luz\ntag=x|%s|Bia\ntag=00000000000000AE|%s\n", host, host, host, host, host);
    WAIT((tags(lines), is_friend("Dan") && is_asked("Ana")));
    for (int i = 0; i < 4; i++) tags(lines), plat_sleep_ms(500);
    view();
    assert(!is_friend("Bia") && !is_asked("Bia") && !is_friend("Eva") && g_v.list.nincoming == 1 && !friends_note_failed(g_v.note));
    // removed and taken back by the player: never again, also after the next start
    assert(friendsvc_act(FRIENDS_REMOVE, "Dan"));
    WAIT(!view()->busy && !is_friend("Dan"));
    WAIT(friendsvc_act(FRIENDS_CANCEL, "Ana"));
    WAIT(!view()->busy && !is_asked("Ana"));
    for (int i = 0; i < 4; i++) tags(lines), plat_sleep_ms(500);
    assert(!is_friend("Dan") && !is_asked("Dan") && !is_asked("Ana"));
    assert(fake_ui_close() == 1);
    befriend_start(server);
    for (int i = 0; i < 4; i++) tags(lines), plat_sleep_ms(500);
    assert(!is_friend("Dan") && !is_asked("Dan") && !is_asked("Ana"));
    // ... but her own request is a yes from both
    seat(server, "{\"requests\":[[\"Ana\",\"Luz\"]]}");
    WAIT((tags(lines), is_friend("Ana")));
    // a name nobody has: no error for the player to read
    snprintf(lines, sizeof lines, "tag=00000000000000AF|%s|Nobody\n", host);
    for (int i = 0; i < 4; i++) tags(lines), plat_sleep_ms(500);
    WAIT(!view()->busy);
    assert(!friends_note_failed(view()->note));
    assert(fake_ui_close() == 1);
    printf("invites: friends of the app become friends by themselves, once\n");
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    char text[4096], n[17], line[1024];
    assert(argc == 3);
    mkwmp_data_dir_set(argv[2]);
    assert(plat_getenv("MKWMP_FRIENDS_DIR", g_dir, sizeof g_dir) && strstr(g_dir, "env-friends"));
    mkwmp_invites_game("1.0.0", in_room, racing);

    // ---- without the app: nothing is written, nothing is shown
    fake_ui_reset(MKW_UI_HOST_GAME, NULL);
    assert(mkwmp_ui_start(fake_ui_api(), "test"));
    plat_sleep_ms(800);
    assert(!get("kart/game.txt", text, sizeof text) && !shows("OpenSmash Friends"));
    assert(fake_ui_close() == 1);
    // ---- the start screen is not the game: nothing either
    assert(plat_mkdirs(g_dir));
    put("friends.json", "{}");
    fake_ui_reset(MKW_UI_HOST_LAUNCHER, NULL);
    assert(mkwmp_ui_start(fake_ui_api(), "test"));
    plat_sleep_ms(800);
    assert(!get("kart/game.txt", text, sizeof text));
    assert(fake_ui_close() == 1);
    printf("invites: silent without the app and in the start screen\n");

    // ---- the game, with the app
    fake_ui_reset(MKW_UI_HOST_GAME, NULL);
    fake_ui_setting("server", argv[1]);                     // (no consent: nothing is sent to it)
    assert(mkwmp_ui_start(fake_ui_api(), "test"));
    WAIT(get("kart/game.txt", text, sizeof text));
    assert(!strncmp(text, "KART1\ntime=", 11) && strstr(text, "\ngame=1.0.0\n") && strstr(text, "\nroom=0\n") && strstr(text, "mkw.exe\n"));
    assert(!shows("OpenSmash Friends"));                    // the app does not run yet
    put("kart/friends.txt", "KART2\ntime=1\n");
    plat_sleep_ms(700);
    assert(!shows("OpenSmash Friends"));                    // another format
    friends(1);
    WAIT(shows("section \"Invite from OpenSmash Friends\""));
    assert(strstr(g_text, "Open a private room to invite") && strstr(g_text, "\"Ana from Smash\" \"In a private room\""));
    assert(!strstr(g_text, "Broken") && !strstr(g_text, "[Invite]"));
    assert(!appbridge_invite("00000000000000AA"));          // no room: none goes out
    // in a private room
    plat_store(&g_room, 7);
    WAIT((friends(1), shows("[Invite]")));
    WAIT(get("kart/game.txt", text, sizeof text) && strstr(text, "\nroom=1\n"));
    assert(!strstr(g_text, "Open a private room"));
    assert(!appbridge_invite("00000000000000bb"));          // not reachable
    fake_ui_press_action("inv.00000000000000AA", 0);
    page();
    WAIT(get("kart/ask.txt", text, sizeof text));
    assert(strstr(text, "\nto=00000000000000AA\n") && sscanf(strstr(text, "\nn=") + 3, "%16[0-9a-f]", n) == 1 && strlen(n) == 16);
    assert(shows("\"Inviting...\"") && !strstr(g_text, "[Invite]"));
    snprintf(line, sizeof line, "KART1\nsaid=ffffffffffffffff|old\nsaid=%s|shown\n", n);
    put("kart/told.txt", line);
    WAIT((friends(1), shows("\"Invite shown\"")));
    assert(strstr(g_text, "[Invite]"));                     // and once more is possible
    printf("invites: sent only from a private room, answered by its own number\n");

    // ---- the players of a lobby without the server's voice, for the app: marks, never an id
    assert(!strstr(text, "\nme="));                         // (in a friend room)
    const LobbyRow rows[] = {{"uid-of-mine", "Me", 1}, {"uid-of-ana", "Ana", 0}, {"uid-of-bo", "Bo", 0}};
    lobby_apply(LOBBY_EV_CHANGE, rows, 3, "x", NULL);
    plat_sleep_ms(2600);
    assert(get("kart/game.txt", text, sizeof text) && !strstr(text, "\nme="));
    plat_store(&g_room, 0);
    WAIT(get("kart/game.txt", text, sizeof text) && strstr(text, "\nroom=0\n"));
    {
        assert(!strstr(text, "\nserver=\n"));
        char me[17], with[40];
        assert(sscanf(strstr(text, "\nme="), "\nme=%16[0-9A-F]\nwith=%33[0-9A-F,]", me, with) == 2 && strlen(me) == 16 && strlen(with) == 33);
        assert(!strstr(text, "uid-") && !strstr(with, me) && strstr(text, "\nvolume=100\n"));
        const LobbyRow theirs[] = {{"uid-of-ana", "Ana", 1}, {"uid-of-mine", "Me", 0}};   // what Ana's PC writes
        lobby_apply(LOBBY_EV_CHANGE, theirs, 2, "x", NULL);
        char back[17];
        WAIT(get("kart/game.txt", text, sizeof text) && strstr(text, "\nme=") && sscanf(strstr(text, "\nme="), "\nme=%16[0-9A-F]", back) == 1 && strcmp(back, me));
        assert(!strncmp(back, with, 16) && strstr(strstr(text, "\nwith="), me));
        lobby_apply(LOBBY_EV_LEFT, NULL, 0, "x", NULL);
        WAIT(get("kart/game.txt", text, sizeof text) && !strstr(text, "\nme="));
        printf("invites: who shares a lobby, told by marks that two PCs make alike\n");
    }
    lobby_apply(LOBBY_EV_LEFT, NULL, 0, "x", NULL);

    // ---- an invite that arrives: once, not when it ended, and only what can be read
    int toasts = fake_ui_count(MKW_UI_TOAST);
    snprintf(line, sizeof line,
             "KART1\ninvite=1111111111111111|%lld|Old||1.0.0|Too Late\ninvite=22|%lld|x|x|x|Short\ninvite=3333333333333333|%lld|Cy||1.0.0|C\x02y\n",
             now() - 5, now() + 60, now() + 600);
    friends(1);
    plat_store(&g_race, 1);                                 // not in a race: after it
    put("kart/told.txt", line);
    plat_sleep_ms(1300);
    assert(fake_ui_count(MKW_UI_TOAST) == toasts);
    plat_store(&g_race, 0);
    WAIT(toast("\"Cy invites you to race\" \"Online Play, Friends, then join Cy.\""));
    assert(!strstr(g_text, "Too Late") && !strstr(g_text, "Short"));
    plat_sleep_ms(1300);
    assert(fake_ui_count(MKW_UI_TOAST) == toasts + 1);
    snprintf(line, sizeof line, "KART1\ninvite=7777777777777777|%lld|Gone||1.0.0|Gone\ninvite=3333333333333333|%lld|Di||1.9.0|Di\n", now() + 700, now() + 700);   // the same friend once more
    put("kart/told.txt", line);
    WAIT(toast("\"Di invites you to race\" \"They have game version 1.9.0, you have another one.\""));
    assert(!strstr(g_text, "Gone"));                        // no friend (any more)
    friends(1);
    snprintf(line, sizeof line, "KART1\nopened=3333333333333333|%lld|Ed|Ed\nopened=6666666666666666|%lld|Fa|Fa\n", now(), now() - 500);
    put("kart/told.txt", line);
    WAIT(toast("\"Ed opened a private room\""));
    assert(!strstr(g_text, "Fa opened"));
    // damaged files are nothing
    memset(text, 'x', sizeof text - 1), text[sizeof text - 1] = 0;
    put("kart/told.txt", text), put("kart/friends.txt", "KART1");
    WAIT(!shows("OpenSmash Friends"));
    assert(fake_ui_close() == 1);
    assert(!get("kart/game.txt", text, sizeof text));       // the game closed: it says so
    printf("invites: a notice each, once, and none that ended\n");

    // ---- friends of the app become friends here by themselves
    test_befriend(argv[1]);

    // ---- with the real app's own side, when there is one: MKWMP_TEST_APP is the command that runs it on a folder
    char app[1000];
    if (plat_getenv("MKWMP_TEST_APP", app, sizeof app) && app[0]) {
        static char command[2100];
        plat_store(&g_room, 0);
        fake_ui_reset(MKW_UI_HOST_GAME, NULL);
        assert(mkwmp_ui_start(fake_ui_api(), "test"));
        snprintf(command, sizeof command, "start /b \"\" %s \"%skart\"", app, g_dir);
        assert(system(command) == 0);
        WAIT(shows("\"Gil from Smash\" \"In a private room\""));
        plat_store(&g_room, 7);
        WAIT(shows("[Invite]"));
        plat_sleep_ms(1500);                                // (the app sees the room too)
        fake_ui_press_action("inv.00000000000000AC", 0);
        page();
        WAIT(shows("\"Invite shown\""));
        WAIT(toast("\"Gil from Smash invites you to race\" \"Online Play, Friends, then join Gil.\""));
        WAIT(toast("\"Gil from Smash opened a private room\""));
        assert(fake_ui_close() == 1);
        printf("invites: the same with the real app's side\n");
    }
    printf("test_invites: OK\n");
    return 0;
}
