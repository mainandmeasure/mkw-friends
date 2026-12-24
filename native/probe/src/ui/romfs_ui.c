// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 mainandmeasure and contributors. See LICENSE and NOTICE.
// See romfs_ui.h.
#include "romfs_ui.h"

#include "../online/update.h"
#include "../plat.h"

#include <stdio.h>
#include <string.h>

static const struct {
    const char *fixed, *fixed_text, *many, *many_text, *none, *none_text, *failed_text;
} kFixEn = {
    .fixed = K("romfs.fixed", "Game files found"),
    .fixed_text = K("romfs.fixed_text", "The path was corrected. Open the game again if it does not reopen by itself."),
    .many = K("romfs.many", "Which game files belong here?"),
    .many_text = K("romfs.many_text", "The old path does not work on this PC, and two folders fit. Nothing changes until you choose."),
    .none = K("romfs.none", "Game files not found"),
    .none_text = K("romfs.none_text", "Put the romfs folder beside the game's folder, or choose it under Game files."),
    .failed_text = K("romfs.failed_text", "The path could not be saved. Close other programs that use mkw.ini and open the game again."),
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

RomfsFix mkwmp_romfs_start(const MkwUiApi *ui) {
    snprintf(g_mod, sizeof g_mod, "%s", ui->mod_dir ? ui->mod_dir : "");
    const RomfsFix r = romfsfix_check(g_mod, g_old, g_found);
    if (r == ROMFS_FIXED) fixed(ui, g_found[0]);
    if (r == ROMFS_FAILED) failed(ui);
    if (r == ROMFS_NONE) {
        ui->log(ui->ctx, "game files: %s is not there and no romfs folder is beside the game: mkw.ini is unchanged", g_old);
        ui_toast_page(MKW_UI_TONE_WARN, "romfs", kFix.none, kFix.none_text, "core:setup", 30);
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
