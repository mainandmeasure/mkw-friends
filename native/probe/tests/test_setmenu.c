// Voice in the game's own Settings (setmenu.h): the message file with our texts read back the way the game reads it
// (every old text and label the same, ours found by their labels), damaged files left alone, and the page against a
// fake of the game's: opened, its rows filled, an option chosen, closed, saved; opened again; another language's file
// loaded; no room, two players, another build. Run twice, "host" and "plugin", like test_coursevote.c, and with the
// same command line, setmenu.c in place of coursevote.c.
//
//   test_setmenu.exe host|plugin <folder for its mkwmp.log> [a message file of the game's, unpacked, ...]
#undef NDEBUG
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/gameaddrs.h"
#include "../src/guesthook.h"
#include "../src/log.h"
#include "../src/plat.h"
#include "../src/setmenu.h"

RtApi g_rt;
void setmenu_voice_names(const char *names[2]) { names[0] = "Voice Chat", names[1] = "Friends' Volume"; }

static uint64_t host(const void *p) { return (uint64_t)(uintptr_t)p; }
static uint32_t r32(const void *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint64_t r64(const void *p) { uint64_t v; memcpy(&v, p, 8); return v; }
static void w32(void *p, uint32_t v) { memcpy(p, &v, 4); }
static void w64(void *p, uint64_t v) { memcpy(p, &v, 8); }

// ---- a message file, read the way the game does
static const SetmenuBlock *block(const SetmenuBlock *b, int n, const char *magic) {
    for (int i = 0; i < n; i++) if (b[i].data && !memcmp(b[i].magic, magic, 4)) return &b[i];
    return NULL;
}
static int find(const SetmenuBlock *b, int n, const char *label) {
    const SetmenuBlock *l = block(b, n, "LBL1");
    const uint8_t *d = l->data;
    uint32_t h = 0;
    for (const char *s = label; *s; s++) h = h * 0x492 + (uint8_t)*s;
    const uint8_t *g = d + 4 + 8 * (h % r32(d));
    uint32_t at = r32(g + 4);
    for (uint32_t i = 0; i < r32(g); i++) {
        assert(at + 5 + d[at] <= l->size);
        if (d[at] == strlen(label) && !memcmp(d + at + 1, label, d[at])) return (int)r32(d + at + 1 + d[at]);
        at += 5u + d[at];
    }
    return -1;
}
static const uint16_t *text(const SetmenuBlock *b, int n, int i, char *ascii) {
    const SetmenuBlock *t = block(b, n, "TXT2");
    const uint8_t *d = t->data;
    assert(i >= 0 && (uint32_t)i < r32(d));
    uint32_t at = r32(d + 4 + 4 * i);
    assert(!(at & 1) && at + 2 <= t->size);
    const uint16_t *u = (const uint16_t *)(const void *)(d + at);
    int k = 0;
    for (; ascii && k < 60 && u[k]; k++) ascii[k] = (char)u[k];
    if (ascii) ascii[k] = 0;
    return u;
}
static void same_as_before(const SetmenuBlock *in, const SetmenuBlock *b, int n, uint32_t count) {
    const uint8_t *d = block(in, n, "LBL1")->data;
    uint32_t seen = 0;
    for (uint32_t g = 0; g < r32(d); g++) {
        uint32_t at = r32(d + 8 + 8 * g);
        for (uint32_t i = 0; i < r32(d + 4 + 8 * g); i++, seen++) {
            char label[256] = "";
            memcpy(label, d + at + 1, d[at]);
            assert(find(b, n, label) == (int)r32(d + at + 1 + d[at]));
            at += 5u + d[at];
        }
    }
    const SetmenuBlock *was = block(in, n, "TXT2");
    for (uint32_t i = 0; i < count; i++) {
        uint32_t from = r32((const uint8_t *)was->data + 4 + 4 * i), to = i + 1 < count ? r32((const uint8_t *)was->data + 8 + 4 * i) : was->size;
        if (to < from) to = from + 2;
        assert(!memcmp(text(b, n, (int)i, NULL), (const uint8_t *)was->data + from, to - from));
    }
    assert(seen <= count);
}

// A small one: the labels 9223 On, 9224 Off and one with a tag inside; the attributes' and styles' blocks as the game's
static uint8_t g_lbl[2][256], g_txt[2][128], g_atr[2][16], g_tsy[2][16];
static int small(int k, const char *on, SetmenuBlock *b) {
    const char *names[3] = {"9223", "9224", "tag"};
    uint32_t at = 4 + 8 * 3, i = 0;
    w32(g_lbl[k], 3);
    for (uint32_t g = 0; g < 3; g++) {
        uint32_t have = 0;
        w32(g_lbl[k] + 8 + 8 * g, at);
        for (i = 0; i < 3; i++) {
            uint32_t h = 0;
            for (const char *s = names[i]; *s; s++) h = h * 0x492 + (uint8_t)*s;
            if (h % 3 != g) continue;
            size_t len = strlen(names[i]);
            g_lbl[k][at] = (uint8_t)len, memcpy(g_lbl[k] + at + 1, names[i], len), w32(g_lbl[k] + at + 1 + len, i);
            at += 5 + (uint32_t)len, have++;
        }
        w32(g_lbl[k] + 4 + 8 * g, have);
    }
    b[0] = (SetmenuBlock){g_lbl[k], {'L', 'B', 'L', '1'}, at};
    const uint16_t tag[] = {'a', 0xe, 0, 3, 2, 0, 'b', 0};
    uint32_t t = 16;
    w32(g_txt[k], 3);
    for (i = 0; i < 3; i++) {
        w32(g_txt[k] + 4 + 4 * i, t);
        if (i == 2) { memcpy(g_txt[k] + t, tag, sizeof tag), t += sizeof tag; break; }
        for (const char *s = i ? "Off" : on;; s++) { g_txt[k][t] = (uint8_t)*s, g_txt[k][t + 1] = 0, t += 2; if (!*s) break; }
    }
    b[1] = (SetmenuBlock){g_txt[k], {'T', 'X', 'T', '2'}, t};
    w32(g_atr[k], 3), w32(g_atr[k] + 4, 1), g_atr[k][8] = 7;
    b[2] = (SetmenuBlock){g_atr[k], {'A', 'T', 'R', '1'}, 11};
    w32(g_tsy[k], 5);
    b[3] = (SetmenuBlock){g_tsy[k], {'T', 'S', 'Y', '1'}, 12};
    return 4;
}

static const SetmenuText kTwo[2] = {{"mkwmp_voice", "Voice Chat"}, {"mkwmp_volume", "Lautst\xc3\xa4rke \xf0\x9f\x8e\xa4"}};
static void check_file(const SetmenuBlock *b, int n, uint32_t count) {
    SetmenuBlock out[16], now[16];
    char s[64];
    assert(setmenu_msbt(b, n, count, kTwo, 2, out));
    for (int i = 0; i < n; i++) now[i] = out[i].data ? out[i] : b[i];
    same_as_before(b, now, n, count);
    assert(find(now, n, "mkwmp_voice") == (int)count && find(now, n, "mkwmp_volume") == (int)count + 1);
    text(now, n, (int)count, s), assert(!strcmp(s, "Voice Chat"));
    const uint16_t *u = text(now, n, (int)count + 1, NULL);
    assert(u[6] == 0xe4 && u[11] == 0xd83c && u[12] == 0xdfa4 && !u[13]);
    const SetmenuBlock *a = block(now, n, "ATR1"), *y = block(now, n, "TSY1");
    if (a) assert(r32(a->data) == count + 2 && a->size == 8 + r32((const uint8_t *)a->data + 4) * (count + 2));
    if (y) assert(y->size == 4 * (count + 2) && r32((const uint8_t *)y->data + 4 * count) == r32(y->data));
    SetmenuBlock again[16];
    assert(!setmenu_msbt(now, n, count + 2, kTwo, 2, again));   // never twice
    setmenu_free(out, n);
}
static void test_files(int files, char **file) {
    SetmenuBlock b[16], out[16], bad[16];
    int n = small(0, "On", b);
    check_file(b, n, 3);
    assert(!setmenu_msbt(b, n, 4, kTwo, 2, out) && !setmenu_msbt(b, n, 0, kTwo, 2, out));
    assert(!setmenu_msbt(b, 1, 3, kTwo, 2, out) && !setmenu_msbt(b + 1, n - 1, 3, kTwo, 2, out));   // no texts, no labels
    for (int i = 0; i < n; i++) memcpy(bad, b, sizeof bad), bad[i].size = 3, assert(!setmenu_msbt(bad, n, 3, kTwo, 2, out));
    memcpy(bad, b, sizeof bad), bad[0].size -= 3, assert(!setmenu_msbt(bad, n, 3, kTwo, 2, out));     // the last label is cut off
    for (int f = 0; f < files; f++) {
        FILE *h = fopen(file[f], "rb");
        assert(h);
        static uint8_t all[1 << 21];
        size_t size = fread(all, 1, sizeof all, h), at = 0x20;
        fclose(h);
        assert(size > 0x20 && size < sizeof all && !memcmp(all, "MsgStdBn", 8));
        for (n = 0; at + 16 <= size && n < 16; n++) {
            b[n] = (SetmenuBlock){all + at + 16, "", r32(all + at + 4)};
            memcpy(b[n].magic, all + at, 4);
            at = (at + 16 + b[n].size + 15) & ~(size_t)15;
        }
        uint32_t count = r32(block(b, n, "TXT2")->data);
        check_file(b, n, count);
        printf("  %s: %u texts, all the same, ours found\n", strrchr(file[f], '/') ? strrchr(file[f], '/') + 1 : file[f], count);
    }
}

// ---- the game's page
enum { FN_OPEN = 0x71000, FN_ROW = 0x72000, FN_CLOSE0 = 0x73000, FN_CLOSE1 = 0x74000, FN_FIND = 0x75000, FN_SET = 0x76000, FN_ENABLE = 0x77000 };
static int g_plugin, g_hooks, g_on = 1, g_volume = 100, g_saved, g_enabled;
static struct { uint64_t at; GuestFn fn; } g_hook[8];
static uint64_t g_slots[4] = {FN_OPEN, FN_ROW, FN_CLOSE0, FN_CLOSE1};
static uint32_t g_word = 0xd503237f;
_Alignas(16) static uint8_t g_stack[4096], g_glob[0x200], g_obj[0x600], g_mgr[0x400], g_texts_root[0x400], g_window[0x800], g_file[0x40], g_head[0x40], g_table[16 * 0x18];
static uint64_t g_root, g_text_global, g_items[16], g_shown_items[16];
static struct { union { struct { uint32_t kind, value; } e; uint64_t next; } u; } g_entry[16], g_shown[16];
static char g_row_name[64], g_row_option[8][64];
static int g_row_n, g_row_chosen;

void setmenu_voice_get(int *on, int *volume) { *on = g_on, *volume = g_volume; }
void setmenu_voice_set(int changed, int on, int volume) {
    g_saved++;
    if (changed & SETMENU_VOICE) g_on = on;
    if (changed & SETMENU_VOLUME) g_volume = volume;
}

static uint8_t *list(void) { return g_mgr + 0x68; }
static void fill(int rows, int cap) {   // the game's own rows, at every opening
    w32(list(), (uint32_t)rows), w32(list() + 4, (uint32_t)cap), w64(list() + 8, host(g_items));
    for (int i = 0; i < rows; i++) g_entry[i].u.e.kind = (uint32_t)i, g_entry[i].u.e.value = 1, g_items[i] = host(&g_entry[i]);
    for (int i = rows; i < cap; i++) g_entry[i].u.next = i + 1 < cap ? host(&g_entry[i + 1]) : 0;
    w64(list() + 0x10, rows < cap ? host(&g_entry[rows]) : 0);
}
static void file_is(const SetmenuBlock *b, int n, uint32_t count) {
    memset(g_head, 0, sizeof g_head);
    g_head[0x12] = (uint8_t)n;
    w64(g_head + 0x18, host(g_table)), w32(g_head + 0x20, 0), w32(g_head + 0x24, 1);
    for (int i = 0; i < n; i++) w64(g_table + 0x18 * i, host(b[i].data)), memcpy(g_table + 0x18 * i + 8, b[i].magic, 4), w32(g_table + 0x18 * i + 12, b[i].size);
    w64(g_file + 0x20, host(g_head)), w32(g_file + 0x28, count);
}
static void name_of(uint64_t pair, char *out) {   // the text a pair of the game's stands for, as it is on the screen
    SetmenuBlock b[16];
    int n = g_head[0x12];
    assert(!strcmp((const char *)(uintptr_t)r64((void *)(uintptr_t)(pair + 8)), "Race"));
    for (int i = 0; i < n; i++) b[i].data = (void *)(uintptr_t)r64(g_table + 0x18 * i), memcpy(b[i].magic, g_table + 0x18 * i + 8, 4), b[i].size = r32(g_table + 0x18 * i + 12);
    int i = find(b, n, (const char *)(uintptr_t)r64((void *)(uintptr_t)pair));
    assert(i >= 0 && (uint32_t)i < r32(g_file + 0x28));
    text(b, n, i, out);
}

static int game_run(Cpu *c, uint64_t fn) {
    if (fn == FN_OPEN) {
        assert(c->x[0] == host(g_window) && c->x[1] == 0x1234 && c->x[19] == 0x1919 && c->pc == FN_OPEN);
        int n = (int)r32(list());
        w32(g_window + 0x7e0, (uint32_t)n), w64(g_window + 0x7e8, host(g_shown_items));
        for (int i = 0; i < n; i++) memcpy(&g_shown[i], (void *)(uintptr_t)g_items[i], 8), g_shown_items[i] = host(&g_shown[i]);
        c->x[0] = 0x77;
    } else if (fn == FN_ROW) {
        int i = (int)r32((void *)(uintptr_t)(c->x[1] + 4));
        assert(g_shown[i].u.e.kind < 8);      // the game's own code never sees ours
        strcpy(g_row_name, "game"), g_row_n = 0;
    } else if (fn == FN_CLOSE0 || fn == FN_CLOSE1) {
        for (uint32_t i = 0; i < r32(g_window + 0x7e0); i++)
            for (uint32_t k = 0; k < r32(list()); k++) {
                uint32_t *e = (void *)(uintptr_t)g_items[k];
                if (e[0] == g_shown[i].u.e.kind) e[1] = g_shown[i].u.e.value;
            }
    } else if (fn == FN_FIND) {
        assert(c->x[0] == host(g_texts_root) + 0x158 && !strcmp((const char *)(uintptr_t)r64((void *)(uintptr_t)c->x[1]), "Race"));
        c->x[0] = host(g_file);
    } else if (fn == FN_SET) {
        const uint8_t *d = (void *)(uintptr_t)c->x[1];
        assert(c->x[0] == 0x4444 && d[0x10] == 1);
        name_of(host(d), g_row_name);
        g_row_chosen = (int)r32(d + 0x14), g_row_n = (int)r32(d + 0x18);
        for (int i = 0; i < g_row_n; i++) name_of(r64((void *)(uintptr_t)(r64(d + 0x20) + 8 * (uint64_t)i)), g_row_option[i]);
    } else if (fn == FN_ENABLE) assert(c->x[0] == 0x4444 && c->x[1] == 1), g_enabled++;
    else return 0;
    return 1;
}
static uint64_t fake_call(Cpu *c, uint64_t fn, int n, ...) {
    int hooked = 0;
    va_list v;
    va_start(v, n);
    for (int i = 0; i < n; i++) c->x[i] = va_arg(v, uint64_t);
    va_end(v);
    c->pc = fn;
    for (int i = 0; i < g_hooks && !hooked; i++) if (g_hook[i].at == fn) g_hook[i].fn(c), hooked = 1;
    if (!hooked) assert(game_run(c, fn));
    uint64_t x0 = c->x[0];
    for (int i = 1; i < 18; i++) c->x[i] = 0xdead;   // a guest call leaves nothing of the caller-saved
    c->pc = 0xdead;
    return x0;
}
static int fake_host_fn_at(uint64_t at, GuestFn fn) { g_hook[g_hooks].at = at, g_hook[g_hooks++].fn = fn; return 1; }
static uint64_t fake_call_original(Cpu *c) { assert(game_run(c, c->pc)); return c->x[0]; }

static uint64_t slot(int s, uint64_t x0, uint64_t x1) {   // the game's own indirect call
    Cpu c;
    memset(&c, 0, sizeof c);
    c.x[0] = x0, c.x[1] = x1, c.x[19] = 0x1919, c.pc = g_slots[s], c.sp = host(g_stack + sizeof g_stack);
    int hooked = 0;
    for (int i = 0; i < g_hooks && !hooked; i++) if (g_hook[i].at == g_slots[s]) {
        if (!g_plugin) c.pc = g_slots[s];
        g_hook[i].fn(&c), hooked = 1;
    }
    if (!hooked) assert(game_run(&c, g_slots[s]));
    assert(c.sp == host(g_stack + sizeof g_stack) && c.x[19] == 0x1919);
    return c.x[0];
}
static void page_open(void) { assert(slot(0, host(g_window), 0x1234) == 0x77); }
static void row(int i) {
    _Alignas(8) uint8_t self[16], event[16];
    w64(self + 8, host(g_window)), w32(event, 0), w32(event + 4, (uint32_t)i), w64(event + 8, 0x4444);
    g_row_name[0] = 0, slot(1, host(self), host(event));
}
static int shown(void) { return (int)r32(g_window + 0x7e0); }

int main(int argc, char **argv) {
    assert(argc > 2 && (!strcmp(argv[1], "host") || !strcmp(argv[1], "plugin")));
    g_plugin = !strcmp(argv[1], "plugin");
    for (int i = 0; i <= 100; i++) assert(abs(setmenu_volume_percent(setmenu_volume_index(i)) - i) <= 10);
    assert(setmenu_volume_percent(-1) == 100 && setmenu_volume_percent(99) == 0);
    test_files(argc - 3, argv + 3);
    plat_set_home(argv[2]);
    log_init();

    static struct game_addrs a;
    a.sm_open_slot = host(&g_slots[0]), a.sm_open = FN_OPEN, a.sm_row_slot = host(&g_slots[1]), a.sm_row = FN_ROW;
    a.sm_close_slot[0] = host(&g_slots[2]), a.sm_close[0] = FN_CLOSE0, a.sm_close_slot[1] = host(&g_slots[3]), a.sm_close[1] = FN_CLOSE1;
    a.sm_root = host(&g_root), a.sm_texts = host(&g_text_global), a.sm_find = FN_FIND, a.sm_set = FN_SET, a.sm_enable = FN_ENABLE;
    a.sm_guard[0].at = host(&g_word), a.sm_guard[0].word = g_word;
    assert(!setmenu_install(&a));     // no runtime
    g_rt.call = fake_call;
    if (g_plugin) g_rt.override_address = fake_host_fn_at, g_rt.call_original = fake_call_original;
    else g_rt.host_fn_at = fake_host_fn_at;
    struct game_addrs other = a;
    other.sm_guard[0].word++;
    assert(!setmenu_install(&other) && !setmenu_install(NULL));
    other = a, other.sm_close[1]++;
    assert(!setmenu_install(&other) && !g_hooks);
    memset(&other, 0, sizeof other);
    assert(!setmenu_install(&other) && !g_hooks);     // a build without the row
    assert(setmenu_install(&a) && setmenu_install(&a) && g_hooks == 4);

    // where the lists hang: [root]+0xe0 a node, its object +0x500 the owner of the lists
    g_root = host(g_glob), w32(g_glob + 0xec, 0x40);
    static uint8_t node[0x80];
    w64(g_glob + 0xe0, host(node + 0x40)), w64(node + 0x20, host(g_obj)), w64(g_obj + 0x500, host(g_mgr)), w32(g_mgr + 0x3ec, 1);
    static uint8_t holder[0x100];
    g_text_global = host(holder), w64(holder + 0xb8, host(g_texts_root));
    SetmenuBlock b[4], c[4];
    file_is(b, small(0, "On", b), 3);

    fill(5, 14), page_open();
    assert(shown() == 7);
    row(0), assert(!strcmp(g_row_name, "game"));
    row(5), assert(!strcmp(g_row_name, "Voice Chat") && g_row_n == 2 && g_row_chosen == 0 && !strcmp(g_row_option[0], "On") && !strcmp(g_row_option[1], "Off"));
    row(6), assert(!strcmp(g_row_name, "Friends' Volume") && g_row_n == 6 && g_row_chosen == 0 && !strcmp(g_row_option[0], "100%") && !strcmp(g_row_option[4], "20%") && !strcmp(g_row_option[5], "0%") && g_enabled == 2);
    slot(2, 0, 0);
    assert(!g_saved);                                  // nothing touched, nothing written
    fill(5, 14), page_open(), g_shown[5].u.e.value = 1, slot(2, 0, 0);
    assert(g_saved == 1 && !g_on && g_volume == 100);
    slot(3, 0, 0), assert(g_saved == 1);
    g_volume = 55;                                     // (set in the mod's own page)
    fill(5, 14), page_open(), row(5), assert(g_row_chosen == 1);
    row(6), assert(g_row_chosen == 2);
    g_shown[5].u.e.value = 0, slot(3, 0, 0);
    assert(g_saved == 2 && g_on && g_volume == 55);    // the volume was not touched
    page_open(), assert(shown() == 7);                 // the same list again: not added twice
    g_shown[6].u.e.value = 3, slot(2, 0, 0), assert(g_saved == 3 && g_volume == 40);

    file_is(c, small(1, "An", c), 3);                  // another language's file
    fill(4, 14), page_open(), row(4), assert(shown() == 6 && !strcmp(g_row_name, "Voice Chat") && !strcmp(g_row_option[0], "An"));
    fill(5, 6), page_open(), assert(shown() == 5);     // no room
    slot(2, 0, 0), assert(g_saved == 3);
    fill(9, 14), page_open(), assert(shown() == 9);    // the page holds ten
    w32(g_mgr + 0x3ec, 2), fill(5, 14), page_open(), assert(shown() == 5);   // a split screen
    w32(g_mgr + 0x3ec, 1), w32(g_txt[1], 99);
    file_is(c, 4, 3), fill(5, 14), page_open(), assert(shown() == 5);        // a file that is not as expected
    g_text_global = 0, fill(5, 14), page_open(), assert(shown() == 5);
    g_root = 0, page_open(), slot(2, 0, 0), assert(g_saved == 3);
    printf("test_setmenu %s: OK\n", argv[1]);
    return 0;
}
