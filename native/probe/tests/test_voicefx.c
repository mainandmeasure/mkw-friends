// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
// Standalone: zig cc -std=c11 -Wall -Wextra -Werror tests/test_voicefx.c -o test_voicefx.exe
#define VOICEFX_TEST
#include "../src/voicefx.c"

#include <assert.h>
#include <stdio.h>

enum {
    ROOT = 0x100,
    GLOBAL = 0x200,
    P1 = 0x500,
    P2 = 0x600,
    P3 = 0x700,
    P4 = 0x800,
    HDR = 0x900,
    ITEMS = 0x1000,
    COMP = 0x3000,
    COMP2 = 0x3100,
    KART = 0x3400,
    KART2 = 0x3600,
    VM = 0x4000,
    POS = 0x4500,
    REACTION = 0x4600,
    ACTION = 0x4700,
    RESCUE = 0x4800,
    RESCUE_ITEMS = 0x4900,
    RESCUE_ENTRY = 0x4a00,
    IMAGE_SIZE = 0x5000,
};

static unsigned char image[IMAGE_SIZE];
static uint64_t denied;
static int reads;

static int image_read(void *user, uint64_t addr, void *dst, size_t n) {
    const unsigned char *mem = user;
    reads++;
    if (!addr || addr >= IMAGE_SIZE || n > IMAGE_SIZE - addr) return 0;
    if (denied && addr <= denied && denied - addr < n) return 0;
    memcpy(dst, mem + (size_t)addr, n);
    return 1;
}

static const struct vx_reader reader = {image_read, image};

static void put64(size_t a, uint64_t v) {
    assert(a <= sizeof image - sizeof v);
    memcpy(image + a, &v, sizeof v);
}

static void put32(size_t a, int32_t v) {
    assert(a <= sizeof image - sizeof v);
    memcpy(image + a, &v, sizeof v);
}

static void putf(size_t a, float v) {
    assert(a <= sizeof image - sizeof v);
    memcpy(image + a, &v, sizeof v);
}

static void pad_of(int player, int pad) {
    assert(player >= 0 && player < VX_PLAYERS);
    put32(ITEMS + (size_t)player * 0xd8 + 0x54, pad);
}

static void setup(void) {
    memset(image, 0, sizeof image);
    denied = 0;
    reads = 0;
    put64(ROOT, GLOBAL);
    put64(GLOBAL + 0xc0, P1);
    put64(P1 + 8, P2);
    put64(P2, P3);
    put64(P3 + 8, P4);
    put64(P4, HDR);
    put32(HDR + 8, 4);
    put64(HDR + 0x10, ITEMS);
    pad_of(0, -1);
    pad_of(1, 2);
    pad_of(2, 0);
    pad_of(3, -1);

    put64(COMP + 0x48, KART);
    put64(COMP2 + 0x48, KART2);
    put32(KART + 0x10, 2);
    put32(KART2 + 0x10, 1);
    putf(KART + 0x24, 0.75f);
    putf(KART2 + 0x24, 1.0f);
    put64(KART + 0x88, VM);
    put64(KART2 + 0x88, VM);
    put64(VM + 0x50, POS);
    putf(POS, 10.0f);
    putf(POS + 4, -3.0f);
    putf(POS + 8, 42.0f);
    putf(VM + 0x58, 0.5f);
    putf(VM + 0x5c, -0.25f);
    putf(VM + 0x60, 2.0f);
    put64(VM + 0x150, REACTION);
    put64(VM + 0x158, ACTION);
    put32(REACTION + 0x20, 3);
    put32(REACTION + 0x24, 0x1000);
    put32(ACTION + 0x40, 16);
    put32(VM + 0x190, 2);

    put64(GLOBAL + 0x1d0, RESCUE);
    put64(RESCUE + 8, RESCUE_ITEMS);
    put64(RESCUE_ITEMS + 2 * 8, RESCUE_ENTRY);
    put32(RESCUE_ENTRY + 8, 1 << 15);
}

static void settings(void) {
    assert(voicefx_flag(NULL) == 1);
    assert(voicefx_flag("") == 1);
    assert(voicefx_flag("1") == 1);
    assert(voicefx_flag("0") == 0);
    assert(voicefx_flag("false") == 1);
    assert(voicefx_distance(NULL) == 120);
    assert(voicefx_distance("") == 120);
    assert(voicefx_distance("60") == 60);
    assert(voicefx_distance("120") == 120);
    assert(voicefx_distance("240") == 240);
    assert(voicefx_distance("60x") == 120);
    assert(voicefx_distance("-60") == 120);
    assert(voicefx_distance("1000") == 120);
}

static void throttle(void) {
    struct vx_timer t = {0};
    assert(due(&t, 0, 8));
    assert(!due(&t, 0, 8));
    assert(!due(&t, 7, 8));
    assert(due(&t, 8, 8));
    assert(!due(&t, 15, 8));
    assert(due(&t, 16, 8));
    assert(due(&t, 1500, 8));
    assert(due(&t, 1, 8));

    struct vx_timer active = {0};
    assert(due(&active, 10, VX_ACTIVE_MS));
    assert(!due(&active, 109, VX_ACTIVE_MS));
    assert(due(&active, 110, VX_ACTIVE_MS));
}

static void local_search(void) {
    setup();
    assert(local100(&reader, ROOT) == 2);
    pad_of(2, 4);
    assert(local100(&reader, ROOT) == 1);
    pad_of(1, -1);
    pad_of(2, -1);
    assert(local100(&reader, ROOT) == -1);
    pad_of(3, 0);
    assert(local100(&reader, ROOT) == 3);
    put32(HDR + 8, 0);
    assert(local100(&reader, ROOT) == -1);
    put32(HDR + 8, 25);
    assert(local100(&reader, ROOT) == -1);

    setup();
    const uint64_t chain[] = {
        ROOT, GLOBAL + 0xc0, P1 + 8, P2, P3 + 8, P4,
        HDR + 8, HDR + 0x10, ITEMS + 0x54,
    };
    for (size_t i = 0; i < sizeof chain / sizeof chain[0]; i++) {
        denied = chain[i];
        assert(local100(&reader, ROOT) == -1);
    }
    denied = 0;
    put64(P2, 0);
    assert(local100(&reader, ROOT) == -1);
    put64(P2, UINT64_MAX - 3);
    assert(local100(&reader, ROOT) == -1);
}

static void sample(void) {
    setup();
    struct vx_local local = {0};
    struct vfx_in in = {0};
    assert(!sample100(&reader, ROOT, &local, COMP2, 100, &in));
    assert(!local.component);
    assert(sample100(&reader, ROOT, &local, COMP, 100, &in));
    assert(local.component == COMP && local.player == 2);
    assert(in.kart_valid);
    assert(in.pos[0] == 10.0f && in.pos[1] == -3.0f && in.pos[2] == 42.0f);
    assert(in.vel[0] == 30.0f && in.vel[1] == -15.0f && in.vel[2] == 120.0f);
    assert(in.scale == 0.75f);
    assert(in.hit_type == 3 && in.stumbling);
    assert(in.gliding && in.bullet && in.rescued);
    assert(!in.star);

    put32(REACTION + 0x20, -1);
    put32(REACTION + 0x24, 8);
    put32(ACTION + 0x40, 1);
    put32(VM + 0x190, 1);
    put32(RESCUE_ENTRY + 8, 1 << 14);
    assert(sample100(&reader, ROOT, &local, COMP, 110, &in));
    assert(in.hit_type == -1 && !in.stumbling);
    assert(!in.gliding && !in.bullet && !in.rescued);

    denied = REACTION + 0x20;
    assert(sample100(&reader, ROOT, &local, COMP, 120, &in));
    assert(in.hit_type == -1 && !in.stumbling);
    denied = 0;
    put64(VM + 0x150, 0);
    put64(VM + 0x158, 0);
    assert(sample100(&reader, ROOT, &local, COMP, 130, &in));
    assert(in.hit_type == -1 && !in.bullet);
}

static void rediscover(void) {
    setup();
    struct vx_local local = {0};
    struct vfx_in in = {0};
    assert(sample100(&reader, ROOT, &local, COMP, 1000, &in));
    pad_of(2, -1);
    pad_of(1, 0);
    reads = 0;
    assert(!sample100(&reader, ROOT, &local, COMP2, 1499, &in));
    assert(reads == 0);
    assert(sample100(&reader, ROOT, &local, COMP2, 1500, &in));
    assert(local.component == COMP2 && local.player == 1);

    setup();
    local = (struct vx_local){0};
    assert(sample100(&reader, ROOT, &local, COMP, 1000, &in));
    denied = POS;
    assert(!sample100(&reader, ROOT, &local, COMP, 1400, &in));
    assert(local.sample_ms == 1000);
    denied = 0;
    pad_of(2, -1);
    pad_of(1, 0);
    assert(sample100(&reader, ROOT, &local, COMP2, 1500, &in));
}

static void bad_reads(void) {
    struct vfx_in in = {0};
    const uint64_t required[] = {
        COMP + 0x48, KART + 0x10, KART + 0x88,
        VM + 0x50, POS, POS + 11, VM + 0x58, VM + 0x63,
    };
    for (size_t i = 0; i < sizeof required / sizeof required[0]; i++) {
        setup();
        struct vx_local local = {0};
        denied = required[i];
        assert(!sample100(&reader, ROOT, &local, COMP, 10, &in));
        assert(!local.component);
    }
    setup();
    struct vx_local local = {0};
    put32(KART + 0x10, -1);
    assert(!sample100(&reader, ROOT, &local, COMP, 10, &in));
    put32(KART + 0x10, 24);
    assert(!sample100(&reader, ROOT, &local, COMP, 10, &in));
    put32(KART + 0x10, 2);
    put64(VM + 0x50, 0);
    assert(!sample100(&reader, ROOT, &local, COMP, 10, &in));
    put64(VM + 0x50, IMAGE_SIZE - 4);
    assert(!sample100(&reader, ROOT, &local, COMP, 10, &in));
    put64(VM + 0x50, POS);
    putf(POS, NAN);
    assert(!sample100(&reader, ROOT, &local, COMP, 10, &in));
    putf(POS, 1.0f);
    putf(VM + 0x58, INFINITY);
    assert(!sample100(&reader, ROOT, &local, COMP, 10, &in));
    assert(!rescue100(&reader, ROOT, -1));
    assert(!rescue100(&reader, ROOT, VX_PLAYERS));
}

int main(void) {
    settings();
    throttle();
    local_search();
    sample();
    rediscover();
    bad_reads();
    puts("test_voicefx: OK");
    return 0;
}
