// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 mainandmeasure and contributors. See LICENSE and NOTICE.
// See romfsfix.h. mkw.ini is read as mkw-recomp reads it (runtime/core/base/cfg.c): a line "romfs = value" with or
// without the MKW_ prefix, any case, outer quotes dropped, the last one that is not empty wins, relative to the
// game's folder.
#include "romfsfix.h"

#include "plat.h"
#include "plat_files.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { INI_MAX = 1 << 20 };
#ifdef _WIN32
#define SEP '\\'
#else
#define SEP '/'
#endif

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int same(const char *a, size_t n, const char *b) {
    size_t i = 0;
    for (; i < n && b[i]; i++)
        if (lower((unsigned char)a[i]) != b[i]) return 0;
    return i == n && !b[i];
}
static int blank(char c) { return c == ' ' || c == '\t' || c == '\r'; }
static int absolute(const char *p) { return p[0] == '/' || p[0] == '\\' || (p[0] && p[1] == ':'); }

static int is_dir(const char *path) {
    PlatDirEntry one;
    return plat_list_dir(path, &one, 1) >= 0;
}
static int is_there(const char *path) {
    uint64_t ms, size;
    return plat_file_stamp(path, &ms, &size) == 1;
}

int romfsfix_is_game(const char *dir) {
    static const char *const want[] = {"staffghost", "rsdb", "system", "gamedata", "model", "layout", "sound"};
    PlatDirEntry *e = malloc(256 * sizeof *e);
    int n = e ? plat_list_dir(dir, e, 256) : -1, hits = 0;
    for (size_t k = 0; k < sizeof want / sizeof *want; k++)
        for (int i = 0; i < n; i++)
            if (e[i].dir && same(e[i].name, strlen(e[i].name), want[k])) {
                hits++;
                break;
            }
    free(e);
    char rsdb[ROMFS_PATH + 8];
    PlatDirEntry some[2];
    return hits == (int)(sizeof want / sizeof *want) && snprintf(rsdb, sizeof rsdb, "%s/RSDB", dir) < (int)sizeof rsdb &&
           plat_list_dir(rsdb, some, 2) > 0;   // not a skeleton of empty folders
}

// dir without its last part. 0 when there is none left.
static int parent(char *dir) {
    size_t n = strlen(dir);
    while (n && (dir[n - 1] == '/' || dir[n - 1] == '\\')) n--;
    while (n && dir[n - 1] != '/' && dir[n - 1] != '\\') n--;
    while (n && (dir[n - 1] == '/' || dir[n - 1] == '\\')) n--;
    dir[n] = 0;
    return n > 0;
}
static int game_dir(const char *mod_dir, char game[ROMFS_PATH]) {
    return mod_dir && absolute(mod_dir) && snprintf(game, ROMFS_PATH, "%s", mod_dir) < ROMFS_PATH && parent(game) && parent(game);
}

// The whole of mkw.ini, with a NUL after it; NULL when it is not there, too large, or not the text the game reads.
static char *ini_read(const char *path, size_t *size) {
    char *text = malloc(INI_MAX + 1);
    long n = text ? plat_read_file(path, text, INI_MAX) : -1;
    if (n < 0 || n == INI_MAX || memchr(text, 0, (size_t)n)) return free(text), NULL;   // (a NUL: UTF-16)
    text[n] = 0, *size = (size_t)n;
    return text;
}
// The value the game takes: its place in text. 0 when no line has one.
static int value_find(const char *text, size_t *at, size_t *len) {
    int found = 0;
    const char *p = text;
    if (!strncmp(p, "\xEF\xBB\xBF", 3)) p += 3;
    while (*p) {
        const char *end = strchr(p, '\n'), *next = end ? end + 1 : p + strlen(p);
        if (!end) end = next;
        const char *s = p, *eq = memchr(p, '=', (size_t)(end - p));
        p = next;
        while (s < end && blank(*s)) s++;
        if (!eq || s >= eq || *s == '#' || *s == ';' || *s == '[') continue;
        const char *k = eq, *v = eq + 1;
        while (k > s && blank(k[-1])) k--;
        if (!same(s, (size_t)(k - s), "romfs") && !same(s, (size_t)(k - s), "mkw_romfs")) continue;
        while (v < end && blank(*v)) v++;
        while (end > v && blank(end[-1])) end--;
        if (end == v || (end - v == 2 && v[0] == '"' && v[1] == '"')) continue;   // "romfs =" sets nothing
        *at = (size_t)(v - text), *len = (size_t)(end - v), found = 1;
    }
    return found;
}

RomfsFix romfsfix_check(const char *mod_dir, char old[ROMFS_PATH], char found[ROMFS_FOUND][ROMFS_PATH]) {
    char game[ROMFS_PATH], up[ROMFS_PATH], path[ROMFS_PATH + 32], full[ROMFS_PATH * 2];
    size_t size = 0, at = 0, len = 0;
    old[0] = found[0][0] = found[1][0] = 0;
    if (plat_getenv("MKW_ROMFS", NULL, 0) || !game_dir(mod_dir, game)) return ROMFS_KEPT;   // it wins over mkw.ini
    snprintf(path, sizeof path, "%s/exefs/main.npdm", game);
    if (!is_there(path)) return ROMFS_KEPT;   // not set up here: the start screen's setup asks for the game
    snprintf(path, sizeof path, "%s/mkw.ini", game);
    char *text = ini_read(path, &size);
    if (!text) return ROMFS_KEPT;
    int set = value_find(text, &at, &len), exists = 0;
    if (set) {
        const char *v = text + at;
        if (len >= 2 && v[0] == '"' && v[len - 1] == '"') v++, len -= 2;
        if (len >= ROMFS_PATH) return free(text), ROMFS_KEPT;
        memcpy(old, v, len), old[len] = 0;
    }
    free(text);
    if (set) {
        snprintf(full, sizeof full, "%s%s%s", absolute(old) ? "" : game, absolute(old) ? "" : "/", old);
        exists = is_dir(full);
        if (exists ? romfsfix_is_game(full) : is_there(full)) return ROMFS_KEPT;   // a folder, or a package file
    }
    int n = 0;
    snprintf(up, sizeof up, "%s", game);
    if (parent(up) && snprintf(found[n], ROMFS_PATH, "%s%cromfs", up, SEP) < ROMFS_PATH && romfsfix_is_game(found[n])) n++;
    if (snprintf(found[n], ROMFS_PATH, "%s%cromfs", game, SEP) < ROMFS_PATH && romfsfix_is_game(found[n])) {
        if (!set) return ROMFS_KEPT;   // no line: the game takes this one by itself
        n++;
    }
    for (int i = n; i < ROMFS_FOUND; i++) found[i][0] = 0;
#ifdef _WIN32
    for (int i = 0; i < n; i++)
        for (char *p = found[i]; *p; p++)
            if (*p == '/') *p = '\\';
#endif
    if (n > 1) return ROMFS_MANY;
    if (n == 1) return romfsfix_set(mod_dir, found[0]) ? ROMFS_FIXED : ROMFS_FAILED;
    return set && !exists ? ROMFS_NONE : ROMFS_KEPT;   // (a folder that is there is the player's own business)
}

int romfsfix_set(const char *mod_dir, const char *value) {
    char game[ROMFS_PATH], path[ROMFS_PATH + 32], keep[ROMFS_PATH + 80];
    size_t size = 0, at = 0, len = 0, n = strlen(value);
    if (!game_dir(mod_dir, game)) return 0;
    snprintf(path, sizeof path, "%s/mkw.ini", game);
    char *text = ini_read(path, &size), *out = text ? malloc(size + n + 16) : NULL, *back = NULL;
    size_t total = 0, got = 0;
    int ok = 0;
    if (!out) return free(text), 0;
    if (value_find(text, &at, &len)) {   // the value alone; every other byte as it was
        memcpy(out, text, at), memcpy(out + at, value, n), memcpy(out + at + n, text + at + len, size - at - len);
        total = size - len + n;
    } else {
        const char *nl = strstr(text, "\r\n") || !strchr(text, '\n') ? "\r\n" : "\n";
        at = !strncmp(text, "\xEF\xBB\xBF", 3) ? 3 : 0;
        memcpy(out, text, at);
        total = at + (size_t)sprintf(out + at, "romfs = %s%s", value, nl);
        memcpy(out + total, text + at, size - at);
        total += size - at;
    }
    int64_t t[2];
    plat_realtime(t);
    int free_name = 0;
    for (int i = 0; i < 100 && !free_name; i++) {
        snprintf(keep, sizeof keep, "%s.before-path-fix-%lld-%d.bak", path, (long long)t[0], i);
        free_name = !is_there(keep);
    }
    if (free_name && plat_write_private(keep, text, size) && (back = ini_read(keep, &got)) && got == size && !memcmp(back, text, size)) {
        ok = plat_write_private(path, out, total);   // written beside it, flushed, then one replace
        if (!ok) plat_remove(keep);                   // the file is as it was: no copy needed
    }
    free(back), free(text), free(out);
    return ok;
}
