// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 mainandmeasure and contributors. See LICENSE and NOTICE.
// romfsfix.c and ui/romfs_ui.c on made-up game folders (no game file, never the user's own folders).
//
//   python native/probe/build_plugin.py --test-ui
//   test_romfsfix fix <mod folder>        one check, for a test from outside: prints the result
#undef NDEBUG
#include "fake_ui.h"

#include "../src/online/core.h"
#include "../src/online/datadir.h"
#include "../src/online/update.h"
#include "../src/plat.h"
#include "../src/plat_files.h"
#include "../src/ui/romfs_ui.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#define S "\\"
#else
#define S "/"
#endif

static char g_root[600], g_mod[900], g_old[ROMFS_PATH], g_found[ROMFS_FOUND][ROMFS_PATH];
static int g_case;

static const char *at(const char *rel) {
    static char p[4][1000];
    static int k;
    k = (k + 1) & 3;
    snprintf(p[k], sizeof p[k], "%s" S "case%d" S "Mario Kart \xC3\xA9\xE6\x97\xA5" S "%s", g_root, g_case, rel);
    return p[k];
}
static void put(const char *rel, const char *text) {
    char dir[1000];
    snprintf(dir, sizeof dir, "%s", at(rel));
    *strrchr(dir, S[0]) = 0;
    assert(plat_mkdirs(dir) && plat_write_private(at(rel), text, strlen(text)));
}
static void romfs(const char *rel) {
    static const char *const d[] = {"StaffGhost", "RSDB", "System", "GameData", "Model", "Layout", "Sound"};
    char p[200];
    for (int i = 0; i < 7; i++) snprintf(p, sizeof p, "%s" S "%s", rel, d[i]), assert(plat_mkdirs(at(p)));
    snprintf(p, sizeof p, "%s" S "RSDB" S "a.zs", rel), put(p, "x");
}
static void fresh(const char *ini) {
    g_case++;
    put("mkw-recomp" S "exefs" S "main.npdm", "n");
    put("mkw-recomp" S "profile" S "save.bin", "the save");
    put("mkw-recomp" S "profile" S "mod-settings" S "mkwmp.ini", "identity=1");
    put("mkw-recomp" S "mods" S "mkwmp" S "mod.json", "{}");
    put("mkw-recomp" S "mkw.ini", ini);
    snprintf(g_mod, sizeof g_mod, "%s", at("mkw-recomp/mods/mkwmp"));
}
static int is(const char *rel, const char *want) {
    char b[4000];
    long n = plat_read_file(at(rel), b, sizeof b - 1);
    b[n > 0 ? n : 0] = 0;
    if (!strcmp(b, want)) return 1;
    fprintf(stderr, "%s is\n%s\nwanted\n%s\n", rel, b, want);
    return 0;
}
static int ini(const char *want) {
    return is("mkw-recomp" S "mkw.ini", want) && is("mkw-recomp" S "profile" S "save.bin", "the save") &&
           is("mkw-recomp" S "profile" S "mod-settings" S "mkwmp.ini", "identity=1");
}
static int copies(const char *want) {   // the copies of mkw.ini; each must hold want
    static PlatDirEntry e[64];
    int k = 0, n = plat_list_dir(at("mkw-recomp"), e, 64);
    for (int i = 0; i < n; i++) {
        char rel[400];
        assert(!strstr(e[i].name, ".tmp"));
        if (!strstr(e[i].name, ".before-path-fix-")) continue;
        snprintf(rel, sizeof rel, "mkw-recomp" S "%s", e[i].name);
        assert(is(rel, want)), k++;
    }
    return k;
}
static RomfsFix check(void) { return romfsfix_check(g_mod, g_old, g_found); }
static char g_b[2][4000];
static const char *with(int k, const char *fmt, const char *path) { return snprintf(g_b[k], sizeof g_b[k], fmt, path), g_b[k]; }

#define OLD "D:\\Games\\Nowhere at all\\base\\romfs"
#define LF "romfs = %s\nfullscreen = 1\n# romfs = no\nmods = mkwmp\nhdr=auto\n"

static int g_spawned, g_asked, g_refuse;
static char g_args[300];
static MkwUiAsk g_ask;
static char g_answer[2][ROMFS_PATH];
static int spawn(const char *exe, const char *args) {
    (void)exe;
    snprintf(g_args, sizeof g_args, "%s", args);
    return plat_inc(&g_spawned), 1;
}
static int ask(void *ctx, const MkwUiAsk *a) {
    (void)ctx;
    g_ask = *a, g_asked++;
    for (int i = 0; i < 2; i++) snprintf(g_answer[i], ROMFS_PATH, "%s", i < (int)a->n_answers ? a->answers[i] : "");
    return !g_refuse;
}
static int toast(const char *what) {
    static char t[65536];
    return fake_ui_dump(t, sizeof t), strstr(t, what) != NULL;
}

int main(int argc, char **argv) {
    if (argc == 3 && !strcmp(argv[1], "fix")) {
        RomfsFix r = romfsfix_check(argv[2], g_old, g_found);
        return printf("%d %s\n", (int)r, g_found[0]), 0;
    }
    assert(argc == 3);
    snprintf(g_root, sizeof g_root, "%s", argv[2]);
#ifdef _WIN32
    for (char *p = g_root; *p; p++) if (*p == '/') *p = '\\';
#endif
    plat_setenv("MKW_ROMFS", NULL);

    // an old PC's path, the romfs beside the game's folder: that one line, a copy, and nothing the second time
    fresh(with(0, LF, OLD)), romfs("romfs");
    assert(check() == ROMFS_FIXED && !strcmp(g_old, OLD) && !strcmp(g_found[0], at("romfs")));
    assert(ini(with(1, LF, at("romfs"))) && copies(g_b[0]) == 1);
    for (int i = 0; i < 3; i++) assert(check() == ROMFS_KEPT && ini(g_b[1]) && copies(g_b[0]) == 1);
    printf("a sibling romfs, repeated\n");

    // the file as it is written: BOM, CRLF, quotes, prefix and case, bytes that are no UTF-8, no last newline, doubles
    fresh(with(0, "\xEF\xBB\xBF[x]\r\nromfs=first\r\n  Mkw_RomFS\t= \"%s\" \r\nromfs =\r\nname=\xE9\xFF\r\nlast=1", OLD)), romfs("romfs");
    assert(check() == ROMFS_FIXED && ini(with(1, "\xEF\xBB\xBF[x]\r\nromfs=first\r\n  Mkw_RomFS\t= %s \r\nromfs =\r\nname=\xE9\xFF\r\nlast=1", at("romfs"))));
    assert(check() == ROMFS_KEPT);
    fresh("a=1\r\nb=2\r\n"), romfs("romfs");   // no line
    assert(check() == ROMFS_FIXED && ini(with(1, "romfs = %s\r\na=1\r\nb=2\r\n", at("romfs"))) && check() == ROMFS_KEPT);
    fresh("a=1\n"), romfs("mkw-recomp" S "romfs");   // no line, and the game finds its own folder
    assert(check() == ROMFS_KEPT && ini("a=1\n") && !copies(""));
    fresh(with(0, LF, OLD)), romfs("mkw-recomp" S "romfs");
    assert(check() == ROMFS_FIXED && ini(with(1, LF, at("mkw-recomp" S "romfs"))));
    printf("encodings, line endings, doubled and missing lines\n");

    // a path that works stays, whatever is beside the game
    fresh(""), romfs("my own files"), romfs("romfs"), put("mkw-recomp" S "mkw.ini", with(0, LF, at("my own files")));
    assert(check() == ROMFS_KEPT && ini(g_b[0]) && !copies(""));
    fresh(with(0, LF, "../romfs")), romfs("romfs");
    assert(check() == ROMFS_KEPT && ini(g_b[0]));
    fresh(""), romfs("romfs"), put("game.nup", "package"), put("mkw-recomp" S "mkw.ini", with(0, LF, at("game.nup")));
    assert(check() == ROMFS_KEPT && ini(g_b[0]));
    plat_setenv("MKW_ROMFS", "x");   // the player's own variable wins over the file
    fresh(with(0, LF, OLD)), romfs("romfs");
    assert(check() == ROMFS_KEPT && ini(g_b[0]));
    plat_setenv("MKW_ROMFS", NULL);
    g_case++, put("mkw-recomp" S "mkw.ini", "a=1\n"), romfs("romfs"), snprintf(g_mod, sizeof g_mod, "%s", at("mkw-recomp/mods/mkwmp"));
    assert(check() == ROMFS_KEPT && is("mkw-recomp" S "mkw.ini", "a=1\n"));   // not set up
    printf("a working path is never touched\n");

    // nothing, or a folder that only looks like it
    fresh(with(0, LF, OLD));
    assert(check() == ROMFS_NONE && ini(g_b[0]) && !copies(""));
    put("romfs" S "System" S "a", "x");
    assert(check() == ROMFS_NONE && ini(g_b[0]) && !copies(""));
    // two that fit: neither is taken
    fresh(with(0, LF, OLD)), romfs("romfs"), romfs("mkw-recomp" S "romfs");
    assert(check() == ROMFS_MANY && ini(g_b[0]) && !copies("") && !strcmp(g_found[1], at("mkw-recomp" S "romfs")));
    assert(romfsfix_set(g_mod, g_found[1]) && ini(with(1, LF, g_found[1])) && copies(g_b[0]) == 1 && check() == ROMFS_KEPT);
    printf("missing, incomplete and ambiguous game files\n");

    // cut short before: a half-written file beside it; and a file nobody may write
    fresh(with(0, LF, OLD)), romfs("romfs"), put("mkw-recomp" S "mkw.ini.tmp", "romfs = D:\\Ga");
    assert(check() == ROMFS_FIXED && ini(with(1, LF, at("romfs"))) && copies(g_b[0]) == 1);
#ifdef _WIN32
    fresh(with(0, LF, OLD)), romfs("romfs");
    wchar_t w[1000];
    MultiByteToWideChar(CP_UTF8, 0, at("mkw-recomp" S "mkw.ini"), -1, w, 1000);
    HANDLE h = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    assert(h != INVALID_HANDLE_VALUE && check() == ROMFS_FAILED);
    CloseHandle(h);
    assert(ini(g_b[0]) && !copies(""));
    assert(check() == ROMFS_FIXED && copies(g_b[0]) == 1);
    fresh(with(0, LF, OLD)), romfs("romfs");
    MultiByteToWideChar(CP_UTF8, 0, at("mkw-recomp" S "mkw.ini"), -1, w, 1000);
    SetFileAttributesW(w, FILE_ATTRIBUTE_READONLY);
    assert(check() == ROMFS_FAILED && ini(g_b[0]) && !copies(""));
    SetFileAttributesW(w, FILE_ATTRIBUTE_NORMAL);
#endif
    printf("an interrupted and a refused write\n");

    // the start screen: repaired, said, opened again (its window is the runtime's, of class SDL_app)
    char data[700];
    snprintf(data, sizeof data, "%s" S "data", g_root);
    assert(plat_mkdirs(data));
    plat_setenv("MKWMP_DATA_DIR", data), plat_setenv("MKWMP_NO_ONLINE", "1");
    fresh(with(0, LF, OLD)), romfs("romfs");
    fake_ui_reset(MKW_UI_HOST_LAUNCHER, g_mod);
    MkwUiApi ui = *fake_ui_api();
    ui.size = sizeof ui, ui.ask = ask;
    ui.mod_dir = g_mod;
    update_set_spawn(spawn);
    assert(mkwmp_ui_start(&ui, "2.0.21+friends.3"));
    assert(mkwmp_romfs_start(&ui) == ROMFS_FIXED && ini(with(1, LF, at("romfs"))) && toast("Game files found"));
#ifdef _WIN32
    HWND win = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 1, 1, NULL, NULL, NULL, NULL);   // another program's look
    plat_sleep_ms(1200);
    assert(win && !plat_load(&g_spawned));
    DestroyWindow(win);
    WNDCLASSW wc = {.lpfnWndProc = DefWindowProcW, .hInstance = GetModuleHandleW(NULL), .lpszClassName = L"SDL_app"};
    RegisterClassW(&wc);
    win = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"SDL_app", L"", WS_POPUP, -5000, -5000, 1, 1, NULL, NULL, wc.hInstance, NULL);
    ShowWindow(win, SW_SHOWNOACTIVATE);
    MSG m;
    int closed = 0;
    for (int i = 0; i < 100 && !closed; i++, plat_sleep_ms(50))
        while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) closed |= m.message == WM_CLOSE, DispatchMessageW(&m);
    assert(closed && plat_load(&g_spawned) == 1 && !strncmp(g_args, "--relaunch --wait-pid ", 22));
#endif
    assert(mkwmp_romfs_start(&ui) == ROMFS_KEPT);

    fresh(with(0, LF, OLD)), romfs("romfs"), romfs("mkw-recomp" S "romfs"), ui.mod_dir = g_mod;
    assert(mkwmp_romfs_start(&ui) == ROMFS_MANY && g_asked == 1 && !strcmp(g_answer[1], at("mkw-recomp" S "romfs")));
    g_ask.answer(g_ask.user, "romfs", -1);
    assert(ini(g_b[0]) && !copies(""));
    g_ask.answer(g_ask.user, "romfs", 1);
    assert(ini(with(1, LF, at("mkw-recomp" S "romfs"))) && copies(g_b[0]) == 1);

    fresh(with(0, LF, OLD)), ui.mod_dir = g_mod;
#ifdef _WIN32
    assert(mkwmp_romfs_start(&ui) == ROMFS_NONE && ini(g_b[0]) && g_asked == 2 && !strcmp(g_answer[0], "Choose Folder") && !g_answer[1][0]);
    assert(!toast("Put the romfs folder beside"));
    g_ask.answer(g_ask.user, "romfs-none", -1);          // Cancel: nothing opens, nothing changes
    assert(ini(g_b[0]) && !copies(""));
#endif
    g_refuse = 1;                                        // a runtime that cannot ask: it is said
    assert(mkwmp_romfs_start(&ui) == ROMFS_NONE && ini(g_b[0]) && toast("Put the romfs folder beside"));
    mkwmp_ui_stop();
    printf("the start screen: repaired and opened again, asked, told\ntest_romfsfix: ALL PASS\n");
    return 0;
}
