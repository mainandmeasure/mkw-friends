// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
#include "voicefx.h"
#include "voicefx_rules.h"
#include "log.h"

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

enum {
    VX_PLAYERS = 24,
    VX_STEP_MS = 8,
    VX_ACTIVE_MS = 100,
    VX_SEARCH_MS = 500,
    VX_PAD_MS = 250,
};

int voicefx_flag(const char *value) {
    return !value || strcmp(value, "0") != 0;
}

struct vx_timer {
    uint64_t at;
    int set;
};

static int due(struct vx_timer *t, uint64_t now, uint64_t interval) {
    if (t->set && now >= t->at && now - t->at < interval) return 0;
    t->at = now;
    t->set = 1;
    return 1;
}

// The same reader for guest memory and the test image.
struct vx_reader {
    int (*read)(void *, uint64_t, void *, size_t);
    void *user;
};

struct vx_rx {
    const struct vx_reader *r;
    int ok;
};

static void get(struct vx_rx *x, uint64_t base, uint64_t off, void *dst, size_t n) {
    if (x->ok && base && off <= UINT64_MAX - base &&
        n <= UINT64_MAX - (base + off) &&
        x->r->read(x->r->user, base + off, dst, n))
        return;
    x->ok = 0;
    memset(dst, 0, n);
}

static uint64_t ptr(struct vx_rx *x, uint64_t base, uint64_t off) {
    uint64_t v;
    get(x, base, off, &v, sizeof v);
    if (!v) x->ok = 0;
    return v;
}

static int32_t i32(struct vx_rx *x, uint64_t base, uint64_t off) {
    int32_t v;
    get(x, base, off, &v, sizeof v);
    return v;
}

static uint32_t u32(struct vx_rx *x, uint64_t base, uint64_t off) {
    uint32_t v;
    get(x, base, off, &v, sizeof v);
    return v;
}

static uint8_t u8(struct vx_rx *x, uint64_t base, uint64_t off) {
    uint8_t v;
    get(x, base, off, &v, sizeof v);
    return v;
}

static float f32(struct vx_rx *x, uint64_t base, uint64_t off) {
    float v;
    get(x, base, off, &v, sizeof v);
    return v;
}

static int motion(struct vx_rx *x, uint64_t vm, uint16_t pos_off,
                  uint16_t vel_off, struct vfx_in *in) {
    uint64_t p = ptr(x, vm, pos_off);
    get(x, p, 0, in->pos, sizeof in->pos);
    get(x, vm, vel_off, in->vel, sizeof in->vel);
    if (!x->ok) return 0;
    for (int i = 0; i < 3; i++) {
        in->vel[i] *= 60.0f;
        if (!isfinite(in->pos[i]) || !isfinite(in->vel[i])) return 0;
    }
    return 1;
}

// 1.0.0: six loads, including the global itself.
static int local100(const struct vx_reader *r, uint64_t root) {
    static const uint16_t offsets[] = {0, 0xc0, 8, 0, 8, 0};
    struct vx_rx x = {r, 1};
    uint64_t hdr = root;
    for (size_t i = 0; i < sizeof offsets / sizeof offsets[0]; i++)
        hdr = ptr(&x, hdr, offsets[i]);
    uint32_t count = u32(&x, hdr, 8);
    uint64_t items = ptr(&x, hdr, 0x10);
    if (!x.ok || !count || count > VX_PLAYERS) return -1;

    int player = -1;
    int32_t best = -1;
    for (uint32_t i = 0; i < count; i++) {
        int32_t pad = i32(&x, items, (uint64_t)i * 0xd8 + 0x54);
        if (!x.ok) return -1;
        if (pad >= 0 && (best < 0 || pad < best)) {
            best = pad;
            player = (int)i;
        }
    }
    return player;
}

static int rescue100(const struct vx_reader *r, uint64_t root, int player) {
    if (player < 0 || player >= VX_PLAYERS) return 0;
    struct vx_rx x = {r, 1};
    uint64_t g = ptr(&x, root, 0);
    uint64_t list = ptr(&x, g, 0x1d0);
    uint64_t items = ptr(&x, list, 8);
    uint64_t entry = ptr(&x, items, (uint64_t)player * 8);
    uint32_t flags = u32(&x, entry, 8);
    return x.ok && (flags & (1u << 15)) != 0;
}

struct vx_local {
    uint64_t component, sample_ms, checked_ms;
    int player;
};

static int sample100(const struct vx_reader *r, uint64_t root,
                     struct vx_local *local, uint64_t component,
                     uint64_t now, struct vfx_in *out) {
    if (!component || !root) return 0;
    if (local->component &&
        (now < local->sample_ms || now - local->sample_ms >= VX_SEARCH_MS ||
         // however steadily it moves: the next race may give the same kart to somebody else
         now < local->checked_ms || now - local->checked_ms >= VX_SEARCH_MS))
        local->component = 0;
    if (local->component && component != local->component) return 0;

    struct vx_rx x = {r, 1};
    uint64_t kart = ptr(&x, component, 0x48);
    int32_t player = i32(&x, kart, 0x10);
    if (!x.ok || player < 0 || player >= VX_PLAYERS) return 0;
    if (local->component && player != local->player)
        local->component = 0;
    if (!local->component) {
        if (local100(r, root) != player) return 0;
        local->checked_ms = now;
    }

    struct vfx_in in = {.hit_type = -1, .scale = 1.0f};
    uint64_t vm = ptr(&x, kart, 0x88);
    if (!x.ok || !motion(&x, vm, 0x50, 0x58, &in)) return 0;

    struct vx_rx y = {r, 1};
    float scale = f32(&y, kart, 0x24);
    if (y.ok && isfinite(scale) && scale > 0) in.scale = scale;

    y.ok = 1;
    uint64_t reaction = ptr(&y, vm, 0x150);
    int32_t hit = i32(&y, reaction, 0x20);
    uint32_t flags = u32(&y, reaction, 0x24);
    if (y.ok) {
        in.hit_type = hit;
        in.stumbling = (flags & 0x1e77u) != 0;
    }

    y.ok = 1;
    uint64_t action = ptr(&y, vm, 0x158);
    uint8_t af = u8(&y, action, 0x40);
    if (y.ok) in.bullet = (af & 16u) != 0;

    y.ok = 1;
    uint8_t vf = u8(&y, vm, 0x190);
    if (y.ok) in.gliding = (vf & 2u) != 0;
    in.rescued = rescue100(r, root, player);
    in.kart_valid = 1;

    local->component = component;
    local->player = player;
    local->sample_ms = now;
    *out = in;
    return 1;
}

#ifndef VOICEFX_TEST

#include "kartrace.h"
#include "guesthook.h"
#include "plat.h"
#include "voice.h"

#include <stdatomic.h>

enum {
    OPT_PROX = 1,
    OPT_BUTTON = 2,
    OPT_HIT = 4,
    OPT_FUNNY = 8,
    OPT_DEFAULT = OPT_PROX | OPT_BUTTON | OPT_HIT | OPT_FUNNY,
};

static _Atomic(const MkwPluginApi *) g_api;
static atomic_int g_options = OPT_DEFAULT;
static atomic_int g_configured;
static atomic_int g_armed, g_sampling;
static atomic_int g_reset_pad;

static atomic_flag g_busy = ATOMIC_FLAG_INIT;
static atomic_flag g_pad_busy = ATOMIC_FLAG_INIT;
static struct vfx_pad g_pad;
static atomic_uint_fast64_t g_talk_until, g_pad_until;

static struct {
    struct vfx_state rules;
    struct vx_timer active_timer, step_timer, sample_timer;
    struct vx_local local;
    struct vfx_in pending;
    uint64_t room;
    int ready, have_sample;
} g;

static struct kart_rd g_rd = {.fn = plat_mem_readable};         // under g_busy
static struct kart_rd g_trace_rd = {.fn = plat_mem_readable};   // under trace_sample's own

struct vx_guest {
    struct kart_rd *rd;
    uint64_t now;
};

static int guest_read(void *user, uint64_t addr, void *dst, size_t n) {
    const struct vx_guest *g = user;
    const void *p = (const void *)(uintptr_t)addr;
    if (addr < 0x10000 || !kart_rd_ok(g->rd, p, n, g->now)) return 0;
    memcpy(dst, p, n);
    return 1;
}

static int sample_new(const struct game_addrs *a, const struct vx_reader *r,
                      uint64_t x0, int racing, uint64_t now, struct vfx_in *out) {
    uint64_t ctrl = kart_ctrl_of_entry(&g_rd, x0, racing, a->kart_racing, now);
    if (!ctrl) return 0;
    if (g.local.component && now >= g.local.sample_ms &&
        now - g.local.sample_ms < VX_SEARCH_MS && ctrl != g.local.component)
        return 0;

    struct kart_snap s;
    if (!kart_read(&a->kl, a->kart_path_g, a->kart_ptable_g, a->kart_pos_g,
                   &g_rd, ctrl, 1, now, &s) ||
        !s.kart_ok || !s.kart || !s.tbl_ok || !s.tbl_own || s.t_local < 0 ||
        s.player < 0 || s.player >= VX_PLAYERS)
        return 0;

    const struct ac_layout *l = &a->al;
    struct vx_rx x = {r, 1};
    struct vfx_in in = {.hit_type = -1, .scale = 1.0f};
    if (i32(&x, s.kart, l->k_player) != s.player || !x.ok) return 0;
    uint64_t vm = ptr(&x, s.kart, l->k_vm);
    if (!x.ok || !motion(&x, vm, l->vm_pos, l->vm_vel, &in)) return 0;

    x.ok = 1;
    uint8_t vf = u8(&x, vm, l->vm_flags);
    if (x.ok) in.gliding = (vf & 2u) != 0;

    x.ok = 1;
    uint64_t action = ptr(&x, vm, l->vm_action);
    uint8_t af = u8(&x, action, l->act_flags);
    if (x.ok) in.bullet = (af & 16u) != 0;
    x.ok = 1;
    int32_t star = i32(&x, action, l->act_star);
    if (x.ok) in.star = star > 0;

    x.ok = 1;
    int32_t state = i32(&x, s.actor, a->kl.a_state);
    if (x.ok) in.rescued = state >= 7 && state <= 11;

    in.kart_valid = 1;
    g.local.component = ctrl;
    g.local.sample_ms = now;
    g.local.player = s.player;
    *out = in;
    return 1;
}

// ---- settings: no settings access in a hook

static int option(const char *key) {
    char value[16] = "";
    if (!atomic_load(&g_api)->setting_get(key, value, sizeof value)) return 1;
    return voicefx_flag(value);
}

void voicefx_poll(void) {
    if (!g_api || !voice_fx_api()) return;
    char value[16] = "";
    int bits = 0;
    if (option("voice_prox")) bits |= OPT_PROX;
    if (option("voice_radio_btn")) bits |= OPT_BUTTON;
    if (option("voice_hit_radio")) bits |= OPT_HIT;
    if (option("voice_funny")) bits |= OPT_FUNNY;
    if (!atomic_load(&g_api)->setting_get("voice_distance", value, sizeof value)) value[0] = 0;
    voice_fx_hearing((bits & OPT_PROX) != 0, voicefx_distance(value));
    atomic_store(&g_options, bits);
    atomic_store(&g_configured, 1);
}

static void clear_state(void) {
    vfx_reset(&g.rules);
    memset(&g.local, 0, sizeof g.local);
    memset(&g.pending, 0, sizeof g.pending);
    g.have_sample = 0;
    g.step_timer.set = 0;
    g.sample_timer.set = 0;
    atomic_store(&g_talk_until, 0);
}

static void send_state(const struct vfx_out *out) {
    mkwmp_voice_fx_state s = {
        .size = (int32_t)sizeof s,
        .radio = out->radio,
        .cut = out->cut,
        .semitones = out->semitones,
        .wobble_hz = out->wobble_hz,
        .wobble = out->wobble,
        .has_kart = out->has_kart,
        .jumped = out->jumped,
    };
    memcpy(s.position, out->pos, sizeof s.position);
    memcpy(s.velocity, out->vel, sizeof s.velocity);
    voice_fx_send(&s);
}

// The pad and kart share one rules clock. A kart sample that arrives just
// after a pad tick is kept for the next tick.
static void tick(const struct game_addrs *a, uint64_t pc, uint64_t x0) {
    if (!g_api || !atomic_load(&g_configured) || (a && !atomic_load(&g_sampling))) return;
    if (atomic_flag_test_and_set_explicit(&g_busy, memory_order_acquire)) return;

    uint64_t now = plat_ms();
    int bits = atomic_load(&g_options);
    if (!a && due(&g.active_timer, now, VX_ACTIVE_MS)) {
        uint64_t room = voice_active() ? voice_fx_room() : 0;
        if (room != g.room) {
            if (g.ready) {
                struct vfx_out zero = {0};
                send_state(&zero);
            }
            clear_state();
            g.room = room;
            g.ready = room != 0;
            atomic_store(&g_reset_pad, 1);
        }
    }
    if (!a) {
        atomic_store(&g_sampling, g.ready);
        atomic_store(&g_pad_until, now + VX_PAD_MS);
        atomic_store(&g_armed, g.ready && (bits & OPT_BUTTON));
    }
    if (!g.ready) goto done;

    if (a && x0 && (!g.sample_timer.set || now < g.sample_timer.at ||
                    now - g.sample_timer.at >= VX_STEP_MS)) {
        struct vx_guest guest = {&g_rd, now};
        struct vx_reader r = {guest_read, &guest};
        struct vfx_in sample;
        int ok = 0;
        if (a->vx_update && pc == a->vx_update)
            ok = sample100(&r, a->vx_root, &g.local, x0, now, &sample);
        else if (a->kart_dispatch && (pc == a->kart_dispatch || pc == a->kart_racing))
            ok = sample_new(a, &r, x0, pc == a->kart_racing, now, &sample);
        if (ok) {
            g.pending = sample;
            g.have_sample = 1;
            g.sample_timer.at = now;
            g.sample_timer.set = 1;
        }
    }

    if (a || !due(&g.step_timer, now, VX_STEP_MS)) goto done;

    struct vfx_options opt = {
        .prox = (bits & OPT_PROX) != 0,
        .radio_button = (bits & OPT_BUTTON) != 0,
        .hit_radio = (bits & OPT_HIT) != 0,
        .funny = (bits & OPT_FUNNY) != 0,
    };
    struct vfx_in in = {.hit_type = -1, .scale = 1.0f};
    if (g.have_sample) {
        if (now >= g.sample_timer.at && now - g.sample_timer.at < VX_SEARCH_MS)
            in = g.pending;
        g.have_sample = 0;
    }
    in.ready = 1;
    in.l3_talk = opt.radio_button && !atomic_load(&g_reset_pad) && now < atomic_load(&g_talk_until);
    struct vfx_out out = {0};
    vfx_step(&g.rules, &opt, &in, now, &out);
    send_state(&out);

done:
    atomic_flag_clear_explicit(&g_busy, memory_order_release);
}

#ifdef MKWMP_DEV_PAD
// Never in a package (build_plugin.py does not define it): a test build's pad, "<buttons hex> <lx> <ly>" in the file
// MKWMP_DEV_PAD names, for two hidden copies of the game online on one PC.
#include <stdio.h>
#include <stdlib.h>
static void dev_shot(const uint8_t *rgba, int w, int h, int row, void *user) {   // the picture with every overlay
    FILE *f = fopen(user, "wb");
    if (!f) return;
    fprintf(f, "P7\nWIDTH %d\nHEIGHT %d\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n", w, h);
    for (int y = 0; y < h; y++) fwrite(rgba + (size_t)y * (size_t)row, 4, (size_t)w, f);
    fclose(f);
}
static void dev_pad(MkwPad *pad) {
    const char *path = getenv("MKWMP_DEV_PAD");
    FILE *f = path ? fopen(path, "r") : NULL;
    unsigned long long b;
    int x, y, shot = 0;
    static int shown;
    static char name[1024];
    if (!f) return;
    if (fscanf(f, "%llx %d %d %d", &b, &x, &y, &shot) >= 3) pad->buttons |= b, pad->lx = x, pad->ly = y;
    if (shot && shot != shown) {
        shown = shot;
        snprintf(name, sizeof name, "%s.%d.pam", path, shot);
        const MkwPluginApi *api = atomic_load(&g_api);
        if (api) api->frame_capture(1280, 720, dev_shot, name);
    }
    fclose(f);
}
#endif

static _Atomic(voicefx_pad_fn) g_first;
void voicefx_pad_first(voicefx_pad_fn fn) { atomic_store(&g_first, fn); }

static void filter(MkwPad *pad, void *user) {
    (void)user;
#ifdef MKWMP_DEV_PAD
    if (pad && pad->player == 0) dev_pad(pad);
#endif
    if (!pad || pad->player != 0) return;
    void (*first)(MkwPad *) = atomic_load(&g_first);
    if (first) first(pad);
    if (!atomic_load(&g_configured)) return;
    if (!atomic_flag_test_and_set_explicit(&g_pad_busy, memory_order_acquire)) {
        uint64_t now = plat_ms();
        // Disarm once across room changes. The pad state machine suppresses a captured L3
        // until release, and never treats a previously held button as a fresh press.
        int reset = atomic_exchange(&g_reset_pad, 0);
        int armed = !reset && atomic_load(&g_armed) && now < atomic_load(&g_pad_until);
        int talk = 0;
        uint32_t buttons = vfx_pad_step(&g_pad, (uint32_t)pad->buttons,
                                        armed, now, &talk);
        pad->buttons = (pad->buttons & UINT64_C(0xffffffff00000000)) | buttons;
        atomic_store(&g_talk_until, armed && talk ? now + VX_PAD_MS : 0);
        atomic_flag_clear_explicit(&g_pad_busy, memory_order_release);
    }
}

// Only the voice worker calls into the audio library. Pad and game callbacks never wait on it.
int voicefx_configured(void) { return atomic_load(&g_configured); }

void voicefx_deactivate(void) {
    // Voice worker only. Prevent new samples before draining the last in-flight one.
    atomic_store(&g_sampling, 0);
    atomic_store(&g_armed, 0);
    while (atomic_flag_test_and_set_explicit(&g_busy, memory_order_acquire))
        plat_sleep_ms(1);
    if (g.ready) {
        struct vfx_out zero = {0};
        send_state(&zero);
    }
    clear_state();
    g.ready = 0;
    g.room = 0;
    g.active_timer.set = 0;
    atomic_store(&g_reset_pad, 1);
    atomic_flag_clear_explicit(&g_busy, memory_order_release);
}

void voicefx_step(void) {
    tick(NULL, 0, 0);
}

void voicefx_init(const MkwPluginApi *api) {
    if (g_api || !api || api->version < 4 ||
        api->size < offsetof(MkwPluginApi, input_filter) + sizeof api->input_filter ||
        !api->input_filter || !api->setting_get) return;
    vfx_reset(&g.rules);
    if (api->input_filter(filter, NULL)) atomic_store(&g_api, api);
}

int voicefx_targets(const struct game_addrs *a, uint64_t out[2]) {
    static const uint32_t words[] = {
        0xd503237f, 0xd10243ff, 0xa9037bfd,
        0xa9046ffc, 0xa90567fa, 0xa9065ff8,
    };
    if (!atomic_load(&g_api) || !a || !out) return 0;
    if (a->build == GAME_100) {
        if (!a->vx_update) return 0;
        if (!a->vx_slot || !a->vx_root ||
            !game_guard_slot("voicefx vehicle", a->vx_slot, 0, a->vx_update) ||
            !game_guard_words("voicefx vehicle", a->vx_update, words, 6))
            return 0;
        out[0] = a->vx_update;
        return 1;
    }
    if (a->build != GAME_180 && a->build != GAME_190) return 0;
    if (!a->kart_dispatch || !a->kart_racing || !a->kart_ptable_g ||
        !game_guard_anticheat(a, 0)) return 0;
    out[0] = a->kart_dispatch;
    out[1] = a->kart_racing;
    return 2;
}

// MKWMP_TRACE_VOICE=1 (with MKWMP_TRACE_KART=1 offline): what is read from the game, twice a second and at every
// change. Diagnostics only; needs no room.
static void trace_sample(const struct game_addrs *a, uint64_t pc, uint64_t x0) {
    static int on = -1;
    static struct vx_local local;
    static struct vfx_in last;
    static struct vx_timer said, every;
    static atomic_flag busy = ATOMIC_FLAG_INIT;
    if (pc != a->vx_update || atomic_flag_test_and_set_explicit(&busy, memory_order_acquire)) return;
    if (on < 0) {
        char v[4] = "";
        on = plat_getenv("MKWMP_TRACE_VOICE", v, sizeof v) && v[0] == '1';
    }
    if (!on) {
        atomic_flag_clear_explicit(&busy, memory_order_release);
        return;
    }
    uint64_t now = plat_ms();
    struct vx_guest guest = {&g_trace_rd, now};
    struct vx_reader r = {guest_read, &guest};
    struct vfx_in in;
    static unsigned calls;
    calls++;
    if (sample100(&r, a->vx_root, &local, x0, now, &in)) {
        if (in.hit_type != last.hit_type || in.stumbling != last.stumbling || in.bullet != last.bullet ||
            in.gliding != last.gliding || in.rescued != last.rescued || in.scale != last.scale ||
            due(&said, now, 500))
            mkwmp_log("voicefx: player %d pos %.0f %.0f %.0f vel %.0f %.0f %.0f scale %.2f hit %d stumble %d bullet %d "
                      "glide %d rescued %d (%u updates)", local.player, in.pos[0], in.pos[1], in.pos[2], in.vel[0],
                      in.vel[1], in.vel[2], in.scale, in.hit_type, in.stumbling, in.bullet, in.gliding, in.rescued, calls);
        last = in;
    } else if (!local.component && due(&every, now, 2000)) {
        mkwmp_log("voicefx: no local kart yet: component %llx local player %d (%u updates)", (unsigned long long)x0,
                  local100(&r, a->vx_root), calls);
    }
    atomic_flag_clear_explicit(&busy, memory_order_release);
}

void voicefx_kart(const struct game_addrs *a, uint64_t pc, uint64_t x0) {
    if (!a || !pc) return;
    trace_sample(a, pc, x0);
    if (pc == a->vx_update || pc == a->kart_dispatch || pc == a->kart_racing)
        tick(a, pc, x0);
}

#endif
