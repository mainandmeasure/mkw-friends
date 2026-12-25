// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 mainandmeasure and contributors. See LICENSE and NOTICE.
// See romfs_ui.h.
#include "romfs_ui.h"

#include "../online/update.h"
#include "../plat.h"

#include <stdio.h>
#ifdef _WIN32
#define COBJMACROS
#include <windows.h>
#include <shobjidl.h>
#endif
#include <string.h>

static const struct {
    const char *fixed, *fixed_text, *many, *many_text, *none, *none_text, *failed_text, *ask_text, *choose, *wrong_text;
} kFixEn = {
    .fixed = K("romfs.fixed", "Game files found"),
    .fixed_text = K("romfs.fixed_text", "The path was corrected. Open the game again if it does not reopen by itself."),
    .many = K("romfs.many", "Which game files belong here?"),
    .many_text = K("romfs.many_text", "The old path does not work on this PC, and two folders fit. Nothing changes until you choose."),
    .none = K("romfs.none", "Game files not found"),
    .none_text = K("romfs.none_text", "Put the romfs folder beside the game's folder, or choose it under Game files."),
    .failed_text = K("romfs.failed_text", "The path could not be saved. Close other programs that use mkw.ini and open the game again."),
    .ask_text = K("romfs.ask_text", "Choose the folder named romfs that holds the game files. You need to do this only once."),
    .choose = K("romfs.choose", "Choose Folder"),
    .wrong_text = K("romfs.wrong_text", "The game files are not in that folder. Choose the folder named romfs."),
};
MKWMP_STR_TABLE(kFix, kFixEn)
#define kFix (*kFix_get_())

static char g_mod[ROMFS_PATH], g_old[ROMFS_PATH], g_found[ROMFS_FOUND][ROMFS_PATH];

// The start screen's window comes up a moment after the mods load.
static void reopen(void *arg) {
    (void)arg;
    for (int i = 0; i < 60 && mkwmp_ui_running(); i++) {
        plat_sleep_ms(500);
        if (update_reopen_start_screen()) return;
    }
}
static void fixed(const MkwUiApi *ui, const char *path) {
    ui->log(ui->ctx, "game files: mkw.ini's romfs was %s, now %s", g_old[0] ? g_old : "not set", path);
    ui_toast_page(MKW_UI_TONE_OK, "romfs", kFix.fixed, kFix.fixed_text, NULL, 20);
    plat_thread_start(reopen, NULL);
}
static void failed(const MkwUiApi *ui) {
    ui->log(ui->ctx, "game files: mkw.ini could not be written: left as it was");
    ui_toast_page(MKW_UI_TONE_ERROR, "romfs", kFix.none, kFix.failed_text, NULL, 30);
}
static void answered(void *user, const char *id, int32_t i) {
    const MkwUiApi *ui = user;
    (void)id;
    if (i < 0 || i >= ROMFS_FOUND) return;
    if (romfsfix_is_game(g_found[i]) && romfsfix_set(g_mod, g_found[i])) fixed(ui, g_found[i]);
    else failed(ui);
}

// "Game files not found": the player shows the folder, once. The folder they choose may be romfs itself or the one it is in.
#ifdef _WIN32
static const MkwUiApi *g_ui;
static int ask_folder(const MkwUiApi *ui, const char *text);

static int pick_folder(char out[ROMFS_PATH]) {
    IFileOpenDialog *d = NULL;
    IShellItem *item = NULL;
    PWSTR path = NULL;
    wchar_t title[200] = L"";
    int got = 0;
    // (ole32 as it is needed: nothing of it is linked)
    const HMODULE ole = LoadLibraryExW(L"ole32.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    HRESULT(WINAPI * init)(LPVOID, DWORD) = ole ? (HRESULT(WINAPI *)(LPVOID, DWORD))(void *)GetProcAddress(ole, "CoInitializeEx") : NULL;
    HRESULT(WINAPI * make)(REFCLSID, LPUNKNOWN, DWORD, REFIID, LPVOID *) =
        ole ? (HRESULT(WINAPI *)(REFCLSID, LPUNKNOWN, DWORD, REFIID, LPVOID *))(void *)GetProcAddress(ole, "CoCreateInstance") : NULL;
    void(WINAPI * drop)(LPVOID) = ole ? (void(WINAPI *)(LPVOID))(void *)GetProcAddress(ole, "CoTaskMemFree") : NULL;
    void(WINAPI * done)(void) = ole ? (void(WINAPI *)(void))(void *)GetProcAddress(ole, "CoUninitialize") : NULL;
    if (!init || !make || !drop || !done) return 0;
    const HRESULT com = init(NULL, COINIT_APARTMENTTHREADED);
    if (SUCCEEDED(make(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileOpenDialog, (void **)&d))) {
        MultiByteToWideChar(CP_UTF8, 0, kFix.choose, -1, title, 200);
        d->lpVtbl->SetTitle(d, title);
        d->lpVtbl->SetOptions(d, FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR);
        if (SUCCEEDED(d->lpVtbl->Show(d, GetForegroundWindow())) && SUCCEEDED(d->lpVtbl->GetResult(d, &item)) &&
            SUCCEEDED(item->lpVtbl->GetDisplayName(item, SIGDN_FILESYSPATH, &path)))
            got = WideCharToMultiByte(CP_UTF8, 0, path, -1, out, ROMFS_PATH, NULL, NULL) > 0;
        drop(path);
        if (item) item->lpVtbl->Release(item);
        d->lpVtbl->Release(d);
    }
    if (SUCCEEDED(com)) done();
    return got;
}
static void choose(void *arg) {                            // a thread of its own: the window waits for the player
    (void)arg;
    char dir[ROMFS_PATH], in[ROMFS_PATH + 8];
    if (!pick_folder(dir)) return;
    snprintf(in, sizeof in, "%s\\romfs", dir);
    const char *good = romfsfix_is_game(dir) ? dir : strlen(in) < ROMFS_PATH && romfsfix_is_game(in) ? in : NULL;
    if (!good) ask_folder(g_ui, kFix.wrong_text);
    else if (romfsfix_set(g_mod, good)) fixed(g_ui, good);
    else failed(g_ui);
}
static void chosen(void *user, const char *id, int32_t i) {
    (void)user, (void)id;
    if (i == 0) plat_thread_start(choose, NULL);
}
static int ask_folder(const MkwUiApi *ui, const char *text) {
    g_ui = ui;
    const char *const answers[] = {kFix.choose};   // (the runtime adds its own Cancel)
    const MkwUiAsk ask = {.size = sizeof ask, .style = MKW_UI_BUTTON_PRIMARY, .id = "romfs-none", .title = kFix.none,
                          .text = text, .answers = answers, .n_answers = 1, .answer = chosen};
    return MKW_UI_HAS(ui, MkwUiApi, ask) && ui->ask && ui->ask(ui->ctx, &ask);
}
#else
static int ask_folder(const MkwUiApi *ui, const char *text) { return (void)ui, (void)text, 0; }
#endif

RomfsFix mkwmp_romfs_start(const MkwUiApi *ui) {
    snprintf(g_mod, sizeof g_mod, "%s", ui->mod_dir ? ui->mod_dir : "");
    const RomfsFix r = romfsfix_check(g_mod, g_old, g_found);
    if (r == ROMFS_FIXED) fixed(ui, g_found[0]);
    if (r == ROMFS_FAILED) failed(ui);
    if (r == ROMFS_NONE) {
        ui->log(ui->ctx, "game files: %s is not there and no romfs folder is beside the game: mkw.ini is unchanged", g_old);
        if (!ask_folder(ui, kFix.ask_text)) ui_toast_page(MKW_UI_TONE_WARN, "romfs", kFix.none, kFix.none_text, "core:setup", 30);
    }
    if (r == ROMFS_MANY) {
        ui->log(ui->ctx, "game files: %s does not work; both %s and %s fit: the player is asked", g_old, g_found[0], g_found[1]);
        const char *const answers[] = {g_found[0], g_found[1]};
        const MkwUiAsk ask = {.size = sizeof ask, .style = MKW_UI_BUTTON_NORMAL, .id = "romfs", .title = kFix.many,
                              .text = kFix.many_text, .answers = answers, .n_answers = 2, .answer = answered, .user = (void *)(uintptr_t)ui};
        if (!MKW_UI_HAS(ui, MkwUiApi, ask) || !ui->ask || !ui->ask(ui->ctx, &ask))
            ui_toast_page(MKW_UI_TONE_WARN, "romfs", kFix.none, kFix.none_text, "core:setup", 30);
    }
    return r;
}
