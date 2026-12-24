// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
// See setmenu.h.
#include "setmenu.h"

#include "gameaddrs.h"
#include "guesthook.h"
#include "log.h"
#include "plat.h"

#include <stdlib.h>
#include <string.h>

enum { VOLUMES = 6 };
static const int kVolumes[VOLUMES] = {100, 80, 60, 40, 20, 0};

int setmenu_volume_percent(int index) { return kVolumes[index < 0 ? 0 : index >= VOLUMES ? VOLUMES - 1 : index]; }
int setmenu_volume_count(void) { return VOLUMES; }
int setmenu_volume_index(int percent) {
    int best = 0;
    for (int i = 1; i < VOLUMES; i++)
        if (abs(kVolumes[i] - percent) < abs(kVolumes[best] - percent)) best = i;
    return best;
}

// ---- the message file ("msbt"): LBL1 (labels by hash), TXT2 (texts), ATR1 and TSY1 (something for each text)
static uint32_t rd(const uint8_t *p) {
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}
static void wr(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }

static uint32_t hash_of(const char *s, uint32_t groups) {
    uint32_t h = 0;
    for (; *s; s++) h = h * 0x492u + (uint8_t)*s;
    return h % groups;
}

static size_t to_utf16(const char *s, uint8_t *out) {   // little endian, with its end; the bytes (out may be NULL)
    size_t n = 0;
    const uint8_t *p = (const uint8_t *)s;
    while (*p) {
        uint32_t c = *p++;
        int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
        c &= more == 3 ? 7 : more == 2 ? 15 : more == 1 ? 31 : 127;
        while (more-- && (*p & 0xC0) == 0x80) c = c << 6 | (*p++ & 63);
        uint16_t u[2] = {(uint16_t)c, 0};
        int k = 1;
        if (c >= 0x10000) c -= 0x10000, u[0] = (uint16_t)(0xD800 | c >> 10), u[1] = (uint16_t)(0xDC00 | (c & 1023)), k = 2;
        if (out) memcpy(out + n, u, 2u * (size_t)k);
        n += 2u * (size_t)k;
    }
    if (out) out[n] = out[n + 1] = 0;
    return n + 2;
}

static int labels(const SetmenuBlock *in, uint32_t count, const SetmenuText *t, int n, SetmenuBlock *out) {
    const uint8_t *d = in->data;
    if (in->size < 4) return 0;
    uint32_t groups = rd(d);
    if (!groups || groups > 4096 || in->size < 4 + 8 * (uint64_t)groups) return 0;
    size_t add = 0;
    for (int i = 0; i < n; i++) add += 5 + strlen(t[i].label);
    uint8_t *o = calloc(1, in->size + add);
    if (!o) return 0;
    size_t at = 4 + 8 * (size_t)groups;
    wr(o, groups);
    for (uint32_t g = 0; g < groups; g++) {
        uint32_t have = rd(d + 4 + 8 * g), from = rd(d + 8 + 8 * g);
        size_t start = at;
        for (uint32_t i = 0; i < have; i++) {
            if (from >= in->size || from + 5u + d[from] > in->size) return free(o), 0;
            size_t len = 5u + d[from];
            if (at + len > in->size + add) return free(o), 0;
            for (int k = 0; k < n; k++)      // (there already: not a file of the game's)
                if (d[from] == strlen(t[k].label) && !memcmp(d + from + 1, t[k].label, d[from])) return free(o), 0;
            memcpy(o + at, d + from, len);
            at += len, from += (uint32_t)len;
        }
        for (int i = 0; i < n; i++) {
            if (hash_of(t[i].label, groups) != g) continue;
            size_t len = strlen(t[i].label);
            if (at + len + 5 > in->size + add) return free(o), 0;
            o[at] = (uint8_t)len;
            memcpy(o + at + 1, t[i].label, len);
            wr(o + at + 1 + len, count + (uint32_t)i);
            at += 5 + len, have++;
        }
        wr(o + 4 + 8 * g, have);
        wr(o + 8 + 8 * g, (uint32_t)start);
    }
    *out = (SetmenuBlock){.data = o, .size = (uint32_t)at};
    return 1;
}

static int texts(const SetmenuBlock *in, uint32_t count, const SetmenuText *t, int n, SetmenuBlock *out) {
    const uint8_t *d = in->data;
    if (in->size < 4 || rd(d) != count || in->size < 4 + 4 * (uint64_t)count) return 0;
    uint32_t shift = 4 * (uint32_t)n;
    size_t size = in->size + shift, at;
    size = (size + 1) & ~(size_t)1;
    at = size;
    for (int i = 0; i < n; i++) size += to_utf16(t[i].utf8, NULL);
    uint8_t *o = calloc(1, size);
    if (!o) return 0;
    wr(o, count + (uint32_t)n);
    for (uint32_t i = 0; i < count; i++) wr(o + 4 + 4 * i, rd(d + 4 + 4 * i) + shift);
    size_t head = 4 + 4 * (size_t)count;
    memcpy(o + head + shift, d + head, in->size - head);
    for (int i = 0; i < n; i++) {
        wr(o + head + 4 * (size_t)i, (uint32_t)at);
        at += to_utf16(t[i].utf8, o + at);
    }
    *out = (SetmenuBlock){.data = o, .size = (uint32_t)size};
    return 1;
}

// One entry of `each` bytes for every text, behind `head` bytes: ours get what the first text has.
static int entries(const SetmenuBlock *in, uint32_t count, int n, size_t head, size_t each, SetmenuBlock *out) {
    size_t old = head + each * count, add = each * (size_t)n;
    if (in->size < old) return 0;
    uint8_t *o = calloc(1, old + add);
    if (!o) return 0;
    memcpy(o, in->data, old);
    for (int i = 0; i < n && count; i++) memcpy(o + old + each * (size_t)i, (const uint8_t *)in->data + head, each);
    *out = (SetmenuBlock){.data = o, .size = (uint32_t)(old + add)};
    return 1;
}

void setmenu_free(SetmenuBlock *out, int blocks) {
    for (int i = 0; i < blocks; i++) free((void *)(uintptr_t)out[i].data), out[i].data = NULL;
}

int setmenu_msbt(const SetmenuBlock *in, int blocks, uint32_t count, const SetmenuText *t, int n, SetmenuBlock *out) {
    int lbl = 0, txt = 0, ok = count > 0 && count < 65536 && n > 0;
    memset(out, 0, sizeof *out * (size_t)blocks);
    for (int i = 0; ok && i < blocks; i++) {
        const uint8_t *d = in[i].data;
        if (!d) continue;
        if (!memcmp(in[i].magic, "LBL1", 4)) ok = labels(&in[i], count, t, n, &out[i]), lbl++;
        else if (!memcmp(in[i].magic, "TXT2", 4)) ok = texts(&in[i], count, t, n, &out[i]), txt++;
        else if (!memcmp(in[i].magic, "TSY1", 4)) ok = entries(&in[i], count, n, 0, 4, &out[i]);
        else if (!memcmp(in[i].magic, "RMT1", 4)) ok = entries(&in[i], count, n, 0, 1, &out[i]);
        else if (!memcmp(in[i].magic, "ATR1", 4)) {
            // (attributes with texts of their own behind the entries are at offsets in the block: such a file is left alone)
            uint32_t each = in[i].size >= 8 ? rd(d + 4) : 99;
            size_t used = 8 + (size_t)each * count;
            if (in[i].size < 8 || rd(d) != count || each > 64 || in[i].size > used + 16) ok = 0;
            else {
                ok = entries(&in[i], count, n, 8, each, &out[i]);
                if (ok) wr((uint8_t *)(uintptr_t)out[i].data, count + (uint32_t)n);
            }
        }
        if (ok) memcpy(out[i].magic, in[i].magic, 4);
    }
    if (ok && lbl == 1 && txt == 1) return 1;
    setmenu_free(out, blocks);
    return 0;
}

// ---- the hooks
// The game's rows: a list of {kind, value} for each player, filled at every opening, copied by the page, and written
// from the chosen options when the window closes. One player only: a split screen's small windows stay the game's.
enum { KIND_VOICE = 0x100, KIND_VOLUME = 0x101, LIST = 0x68, PLAYERS = 0x3ec, ROWS_MAX = 10, BLOCKS_MAX = 8 };
enum { T_VOICE, T_VOLUME, T_FIRST_VOLUME, TEXTS = T_FIRST_VOLUME + VOLUMES };

typedef struct Pair {     // how the game names a text; it keeps the pointers, so these are never freed
    const char *label, *file;
} Pair;
typedef struct Row {      // what a row's function takes
    Pair name;
    uint8_t one, pad[3];
    int32_t chosen, n, cap;
    uint64_t options, unused;
} Row;
_Static_assert(offsetof(Row, one) == 0x10 && offsetof(Row, chosen) == 0x14 && offsetof(Row, n) == 0x18 &&
               offsetof(Row, options) == 0x20, "the game's layout");

static const char kFile[] = "Race";
static const Pair kOnOff[2] = {{"9223", kFile}, {"9224", kFile}};   // the game's own On and Off
static const Pair kOurs[TEXTS] = {{"mkwmp_voice", kFile}, {"mkwmp_volume", kFile}, {"mkwmp_v0", kFile},
                                  {"mkwmp_v1", kFile}, {"mkwmp_v2", kFile}, {"mkwmp_v3", kFile}, {"mkwmp_v4", kFile},
                                  {"mkwmp_v5", kFile}};
static const struct game_addrs *g_a;
static uint64_t g_orig_open, g_orig_row, g_orig_close[2];
static int g_shown_on, g_shown_volume;   // what the rows said when the page opened

static uint64_t rd64(uint64_t at) {      // 0: not there
    uint64_t v = 0;
    if (at && !(at & 7) && plat_mem_readable((const void *)(uintptr_t)at) >= 8) memcpy(&v, (const void *)(uintptr_t)at, 8);
    return v;
}
static int32_t rd32at(uint64_t at) {
    int32_t v = 0;
    if (at && plat_mem_readable((const void *)(uintptr_t)at) >= 4) memcpy(&v, (const void *)(uintptr_t)at, 4);
    return v;
}
static void wr32at(uint64_t at, int32_t v) { memcpy((void *)(uintptr_t)at, &v, 4); }
static void wr64at(uint64_t at, uint64_t v) { memcpy((void *)(uintptr_t)at, &v, 8); }

// The first player's list; 0 when there is none, or more than one player.
static uint64_t list_of(void) {
    uint64_t g = rd64(g_a->sm_root), last = g ? rd64(g + 0xe0) : 0;
    if (!last || last == g + 0xd8) return 0;
    uint64_t o = rd64(last - (uint64_t)(int64_t)rd32at(g + 0xec) + 0x20), mgr = o ? rd64(o + 0x500) : 0;
    if (!mgr || rd32at(mgr + PLAYERS) != 1) return 0;
    uint64_t list = mgr + LIST;
    int32_t n = rd32at(list), cap = rd32at(list + 4);
    return n > 0 && n <= cap && cap <= 64 && rd64(list + 8) ? list : 0;
}

static uint64_t entry_of(uint64_t list, int kind) {
    int32_t n = rd32at(list);
    for (int i = 0; i < n; i++) {
        uint64_t e = rd64(rd64(list + 8) + 8 * (uint64_t)i);
        if (e && rd32at(e) == kind) return e;
    }
    return 0;
}

static int add_rows(uint64_t list, int on, int volume) {
    int32_t n = rd32at(list), cap = rd32at(list + 4);
    uint64_t a = rd64(list + 0x10), b = a ? rd64(a) : 0;   // the free entries, one linked to the next
    if (n + 2 > cap || n + 2 > ROWS_MAX || !a || !b) return 0;
    uint64_t rest = rd64(b), items = rd64(list + 8);
    wr32at(a, KIND_VOICE), wr32at(a + 4, on ? 0 : 1);
    wr32at(b, KIND_VOLUME), wr32at(b + 4, setmenu_volume_index(volume));
    wr64at(items + 8 * (uint64_t)n, a), wr64at(items + 8 * (uint64_t)n + 8, b);
    wr64at(list + 0x10, rest);
    wr32at(list, n + 2);
    return 1;
}

// Our texts in the loaded message file: its blocks replaced by copies with ours at the end. Again whenever the game has
// loaded the file anew (another language). The copies stay: texts on screen may point into them.
static int texts_in(uint64_t file) {
    static int made;
    uint64_t head = rd64(file + 0x20), table = head ? rd64(head + 0x18) : 0;
    uint32_t count = (uint32_t)rd32at(file + 0x28);
    int n = head ? (int)((uint32_t)rd32at(head + 0x10) >> 16) : 0;   // (the block count: 16 bits at 0x12)
    int lbl = rd32at(head + 0x20);
    if (!table || n < 2 || n > BLOCKS_MAX || lbl < 0 || lbl >= n) return 0;
    SetmenuBlock in[BLOCKS_MAX], out[BLOCKS_MAX];
    for (int i = 0; i < n; i++) {
        uint64_t b = table + 0x18 * (uint64_t)i;
        int32_t magic = rd32at(b + 8);
        in[i].data = (const void *)(uintptr_t)rd64(b);
        memcpy(in[i].magic, &magic, 4);
        in[i].size = (uint32_t)rd32at(b + 0xc);
        if (!in[i].data || plat_mem_readable(in[i].data) < in[i].size) return 0;
    }
    static const void *ours;
    if (in[lbl].data == ours) return 1;
    if (made >= 64) return 0;
    char volume[VOLUMES][8];
    const char *names[2];
    setmenu_voice_names(names);
    SetmenuText t[TEXTS] = {{kOurs[T_VOICE].label, names[0]},
                            {kOurs[T_VOLUME].label, names[1]}};
    for (int i = 0; i < VOLUMES; i++) {
        int v = kVolumes[i], k = 0;
        if (v >= 100) volume[i][k++] = '1';
        if (v) volume[i][k++] = (char)('0' + v / 10 % 10);
        volume[i][k++] = '0', volume[i][k++] = '%', volume[i][k] = 0;
        t[T_FIRST_VOLUME + i] = (SetmenuText){kOurs[T_FIRST_VOLUME + i].label, volume[i]};
    }
    if (!setmenu_msbt(in, n, count, t, TEXTS, out)) return 0;
    made++;
    // the labels last: until then nothing leads to the new texts
    for (int k = 0; k <= n; k++) {
        int i = k < n ? k : lbl;
        if ((k < n && i == lbl) || !out[i].data) continue;
        uint64_t b = table + 0x18 * (uint64_t)i;
        wr64at(b, (uint64_t)(uintptr_t)out[i].data), wr32at(b + 0xc, (int32_t)out[i].size);
    }
    wr32at(file + 0x28, (int32_t)count + TEXTS);
    ours = out[lbl].data;
    return 1;
}

static void hook_open(Cpu *c) {
    uint64_t list = list_of();
    if (list && !entry_of(list, KIND_VOICE) && !entry_of(list, KIND_VOLUME)) {
        Cpu was = {.pc = c->pc, .sp = c->sp};   // (the original needs its registers and pc as they came)
        memcpy(was.x, c->x, sizeof was.x);
        uint64_t sp, texts = rd64(rd64(g_a->sm_texts) + 0xb8), file = 0;
        const char **name = guest_scratch(c, 16, &sp);
        *name = kFile;
        if (texts) file = guest_call(c, g_a->sm_find, 2, texts + 0x158, (uint64_t)(uintptr_t)name, 0, 0);
        guest_scratch_end(c, sp);
        memcpy(c->x, was.x, sizeof was.x);
        c->pc = was.pc;
        int on = 1, volume = 100, ok = file && texts_in(file);
        if (ok) {
            setmenu_voice_get(&on, &volume);
            g_shown_on = on, g_shown_volume = setmenu_volume_index(volume);
            ok = add_rows(list, on, volume);
        }
        static int said;
        if (said != 1 + ok) mkwmp_log("settings menu: %s", ok ? "voice rows added" : "no room or no texts: the game's rows only");
        said = 1 + ok;
    }
    c->x[0] = guesthook_original(c, g_orig_open);
}

static void hook_row(Cpu *c) {
    uint64_t window = rd64(c->x[0] + 8), event = c->x[1];
    int32_t index = rd32at(event + 4);
    if (window && event && !rd32at(event) && index >= 0 && index < rd32at(window + 0x7e0)) {
        uint64_t e = rd64(rd64(window + 0x7e8) + 8 * (uint64_t)index), row = rd64(event + 8);
        int kind = e ? rd32at(e) : 0;
        if (row && (kind == KIND_VOICE || kind == KIND_VOLUME)) {
            const Pair *first = kind == KIND_VOICE ? kOnOff : &kOurs[T_FIRST_VOLUME];
            int n = kind == KIND_VOICE ? 2 : VOLUMES, chosen = rd32at(e + 4);
            uint64_t sp;
            struct { Row r; uint64_t o[VOLUMES]; } *d = guest_scratch(c, sizeof *d, &sp);
            memset(d, 0, sizeof *d);
            d->r = (Row){.name = kOurs[kind == KIND_VOICE ? T_VOICE : T_VOLUME], .one = 1,
                         .chosen = chosen < 0 || chosen >= n ? 0 : chosen, .n = n, .cap = VOLUMES,
                         .options = (uint64_t)(uintptr_t)d->o};
            for (int i = 0; i < n; i++) d->o[i] = (uint64_t)(uintptr_t)&first[i];
            guest_call(c, g_a->sm_set, 2, row, (uint64_t)(uintptr_t)d, 0, 0);
            guest_call(c, g_a->sm_enable, 2, row, 1, 0, 0);
            guest_scratch_end(c, sp);
            return;
        }
    }
    c->x[0] = guesthook_original(c, g_orig_row);
}

static void closed(Cpu *c, uint64_t original) {
    c->x[0] = guesthook_original(c, original);
    uint64_t list = list_of(), v = list ? entry_of(list, KIND_VOICE) : 0, w = list ? entry_of(list, KIND_VOLUME) : 0;
    if (!v || !w) return;
    int on = rd32at(v + 4) == 0, volume = rd32at(w + 4);
    int changed = (on != g_shown_on ? SETMENU_VOICE : 0) | (volume != g_shown_volume ? SETMENU_VOLUME : 0);
    if (!changed) return;   // (a volume between two options stays as it is until it is touched)
    g_shown_on = on, g_shown_volume = volume;
    setmenu_voice_set(changed, on, setmenu_volume_percent(volume));
    mkwmp_log("settings menu: voice %s, friends' volume %d%%", on ? "on" : "off", setmenu_volume_percent(volume));
}
static void hook_close0(Cpu *c) { closed(c, g_orig_close[0]); }
static void hook_close1(Cpu *c) { closed(c, g_orig_close[1]); }

int setmenu_install(const struct game_addrs *a) {
    if (g_a) return 1;
    if (!a || !a->sm_open_slot) return 0;
    if (!g_rt.call || (!g_rt.host_fn_at && !g_rt.call_original) || !game_guard_setmenu(a)) {
        mkwmp_log("settings menu: guard mismatch: off");
        return 0;
    }
    g_a = a;
    // the row's first: without it a kind the game does not know would reach its own code
    int ok = guesthook_vtable(a->sm_row_slot, 0, hook_row, &g_orig_row) &&
             guesthook_vtable(a->sm_close_slot[0], 0, hook_close0, &g_orig_close[0]) &&
             guesthook_vtable(a->sm_close_slot[1], 0, hook_close1, &g_orig_close[1]) &&
             guesthook_vtable(a->sm_open_slot, 0, hook_open, &g_orig_open);
    mkwmp_log("settings menu: voice rows %s", ok ? "on" : "off (a hook did not go in)");
    return ok;
}
