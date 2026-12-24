// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
// Voice in the game's own Settings (pause menu, Settings/Controller): two more rows under the game's, "Voice Chat" and
// "Friends' Volume", drawn, moved through and closed by the game's own code. The game keeps the rows as a list of
// {kind, value}; ours have kinds it does not know, which it skips when it saves its own. Nothing of the game's files or
// of its save is changed. 1.0.0 only (gameaddrs.h); any other build has the game's menu as it is.
#ifndef MKWMP_SETMENU_H
#define MKWMP_SETMENU_H

#include <stddef.h>
#include <stdint.h>

struct game_addrs;
int setmenu_install(const struct game_addrs *a);   // while the game loads (hooks are taken only then); 1 on

// The settings behind the rows (ui/page_voice.c). Any thread. changed: only what the player changed is written.
enum { SETMENU_VOICE = 1, SETMENU_VOLUME = 2 };
void setmenu_voice_get(int *on, int *volume);
void setmenu_voice_set(int changed, int on, int volume);
void setmenu_voice_names(const char *names[2]);   // the two rows, in the menu's language

// ---- pure, for the tests
typedef struct SetmenuText {
    const char *label, *utf8;
} SetmenuText;
typedef struct SetmenuBlock {        // one block of a message file, as the game keeps it in memory
    const void *data;                // behind the block's 16-byte head
    char magic[4];
    uint32_t size;
} SetmenuBlock;
// Copies of a message file's blocks with n texts more; from count on they are numbered. out[i] has the new data (to free
// with setmenu_free) or NULL where a block stays as it is. 1 done, 0 (nothing made) when the file is not as expected.
int setmenu_msbt(const SetmenuBlock *in, int blocks, uint32_t count, const SetmenuText *t, int n, SetmenuBlock *out);
void setmenu_free(SetmenuBlock *out, int blocks);
int setmenu_volume_index(int percent);      // the option nearest to it
int setmenu_volume_percent(int index);
int setmenu_volume_count(void);              // options, the loudest first

#endif
