// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 mainandmeasure and contributors. See LICENSE and NOTICE.
// The game's folder moved to another PC keeps the old PC's path to the game files in mkw.ini (romfs = D:\...): the
// start screen then says the files are gone. Looked at once per start screen: a path that works is never touched; a
// broken one is replaced by the romfs folder beside the game's folder or in it, when exactly one of them holds the
// game's files. Only the value of that one line changes, after a copy of the file. No game file is opened or moved.
#ifndef MKWMP_ROMFSFIX_H
#define MKWMP_ROMFSFIX_H

#include <stddef.h>

enum { ROMFS_PATH = 1024, ROMFS_FOUND = 2 };
typedef enum {
    ROMFS_KEPT,      // the path works, or it is not this code's to judge (MKW_ROMFS is set, the game is not set up)
    ROMFS_FIXED,     // found[0] is in mkw.ini now
    ROMFS_MANY,      // found[0..1] both fit: the player chooses (romfsfix_set); nothing was changed
    ROMFS_NONE,      // the path is broken and no folder fits: nothing was changed
    ROMFS_FAILED,    // mkw.ini could not be written: it is as it was
} RomfsFix;

// The game's files are in dir: folders no other game has together. Names only, no file is opened.
int romfsfix_is_game(const char *dir);
// mod_dir: the mod's folder, <game>/mods/<mod>; mkw.ini is in <game>. old: the path that was configured ("" for none).
RomfsFix romfsfix_check(const char *mod_dir, char old[ROMFS_PATH], char found[ROMFS_FOUND][ROMFS_PATH]);
// Writes path into mkw.ini (a copy of the file first, then one replace). 1 done, 0 with the file as it was.
int romfsfix_set(const char *mod_dir, const char *path);

#endif
