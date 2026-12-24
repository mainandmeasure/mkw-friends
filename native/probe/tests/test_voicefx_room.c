// SPDX-License-Identifier: AGPL-3.0-or-later
// Native callbacks against a synthetic voice library, with no game, audio or network.
#include "../src/voicefx.c"
#include <assert.h>
#include <stdio.h>

static MkwPadFn on_pad;
static int allow, sent;
static uint64_t room;
static mkwmp_voice_fx_state last;

size_t plat_mem_readable(const void *p) { (void)p; return 0; }
int voice_fx_api(void) { return 1; }
int plat_getenv(const char *name, char *buf, size_t cap) { (void)name; if (cap) buf[0] = 0; return 0; }
void mkwmp_log(const char *fmt, ...) { (void)fmt; }
int voice_active(void) { return room != 0; }
uint64_t voice_fx_room(void) { return room; }
void voice_fx_send(const mkwmp_voice_fx_state *state) { last = *state; sent++; }
void voice_fx_hearing(int prox, int range) { assert(prox && range == 120); }
int game_guard_anticheat(const struct game_addrs *a, int owner) { return a != NULL && !owner && allow; }
int game_guard_words(const char *why, uint64_t a, const uint32_t *words, int n) {
    return why && a && words && n == 6 && allow;
}
int game_guard_slot(const char *why, uint64_t a, int slot, uint64_t expected) {
    return why && a && !slot && expected;
}
static int setting(const char *key, char *s, size_t cap) { (void)key; (void)s; (void)cap; return 0; }
static int install(MkwPadFn f, void *user) { assert(!user); on_pad = f; return 1; }
static uint64_t press(uint64_t buttons) {
    MkwPad pad = {.buttons = buttons};
    on_pad(&pad, NULL);
    return pad.buttons;
}

int main(void) {
    MkwPluginApi api = {.version = 4, .size = sizeof api, .input_filter = install, .setting_get = setting};
    struct game_addrs row = {.build = GAME_100, .vx_update = 1, .vx_slot = 2, .vx_root = 3};
    uint64_t targets[2];
    assert(!voicefx_targets(&row, targets));
    voicefx_init(&api);
    assert(on_pad && !voicefx_targets(&row, targets));
    allow = 1;
    assert(voicefx_targets(&row, targets) == 1 && targets[0] == 1);
    row.build = GAME_OTHER;
    assert(!voicefx_targets(&row, targets));
    row.build = GAME_190;
    row.kart_dispatch = 4; row.kart_racing = 5; row.kart_ptable_g = 6;
    assert(voicefx_targets(&row, targets) == 2 && targets[0] == 4 && targets[1] == 5);
    allow = 0;
    assert(!voicefx_targets(&row, targets));

    const uint64_t l3 = 1u << 4;
    voicefx_poll();
    voicefx_step();
    assert(!sent && press(l3) == l3);
    press(0);
    room = 1;
    g.active_timer.set = 0;
    voicefx_step();
    press(0);
    assert(g.ready && atomic_load(&g_armed) && !press(l3));
    g_pad.l3_ms -= 130;
    assert(!press(l3) && atomic_load(&g_talk_until));
    g.step_timer.set = 0;
    voicefx_step();
    assert(last.radio == MKWMP_VOICE_RADIO_HELD);
    voicefx_deactivate();
    assert(!g.ready && !last.radio && !atomic_load(&g_sampling));
    assert(!press(l3) && !atomic_load(&g_talk_until));
    press(0);
    assert(press(l3) == l3);
    room = 2;
    voicefx_step();
    assert(g.room == room && !last.radio && press(l3) == l3);
    press(0);
    room = 0;
    g.active_timer.set = 0;
    voicefx_step();
    assert(!g.ready && !atomic_load(&g_armed) && !last.radio);
    puts("test_voicefx_room: OK");
    return 0;
}
