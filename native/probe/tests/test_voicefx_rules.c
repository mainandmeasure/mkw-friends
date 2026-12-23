#include "../src/voicefx_rules.h"

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(expr) do {                                             \
    if (!(expr)) {                                                   \
        fprintf(stderr, "test_voicefx_rules:%d: %s\n",               \
                __LINE__, #expr);                                    \
        exit(1);                                                     \
    }                                                                \
} while (0)

#define NEAR(a, b) CHECK(fabsf((a) - (b)) < 0.0002f)

#define L3 (UINT32_C(1) << 4)
#define R3 (UINT32_C(1) << 5)
#define OTHER UINT32_C(0x80000103)

static struct vfx_state state;
static struct vfx_options opt;
static struct vfx_in in;
static struct vfx_out out;

static void setup(void)
{
    vfx_reset(&state);
    opt = (struct vfx_options){1, 1, 1, 1};
    in = (struct vfx_in){
        .ready = 1,
        .kart_valid = 1,
        .scale = 1.0f,
        .hit_type = -1
    };
    out = (struct vfx_out){0};
}

static void check_silent(const struct vfx_out *o)
{
    CHECK(o->radio == 0);
    CHECK(o->has_kart == 0);
    CHECK(o->jumped == 0);
    CHECK(o->semitones == 0.0f);
    CHECK(o->wobble_hz == 0.0f);
    CHECK(o->wobble == 0.0f);

    for (int i = 0; i < 3; ++i) {
        CHECK(o->pos[i] == 0.0f);
        CHECK(o->vel[i] == 0.0f);
    }
}

static void check_output(const struct vfx_out *o)
{
    CHECK(o->radio >= 0 && o->radio <= 2);
    CHECK(o->cut == 0 || o->cut == 1);
    CHECK(o->has_kart == 0 || o->has_kart == 1);
    CHECK(o->jumped == 0 || o->jumped == 1);
    CHECK(!o->jumped || o->has_kart);

    CHECK(isfinite(o->semitones));
    CHECK(isfinite(o->wobble_hz));
    CHECK(isfinite(o->wobble));
    CHECK(fabsf(o->semitones) <= 12.0f);
    CHECK(o->wobble >= 0.0f && o->wobble <= 1.0f);
    CHECK(o->wobble_hz >= 0.0f && o->wobble_hz <= 12.0f);

    for (int i = 0; i < 3; ++i) {
        CHECK(isfinite(o->pos[i]));
        CHECK(isfinite(o->vel[i]));
        CHECK(fabsf(o->pos[i]) <= 1e6f);
        CHECK(fabsf(o->vel[i]) <= 1000.0f);

        if (!o->has_kart) {
            CHECK(o->pos[i] == 0.0f);
            CHECK(o->vel[i] == 0.0f);
        }
    }

    if (o->cut)
        check_silent(o);
}

static void tick(uint64_t now)
{
    vfx_step(&state, &opt, &in, now, &out);
    check_output(&out);
}

static void test_presence(void)
{
    setup();
    in.kart_valid = 0;
    tick(0);
    check_silent(&out);

    in.l3_talk = 1;
    tick(1);
    CHECK(out.radio == 1);

    opt.radio_button = 0;
    tick(2);
    check_silent(&out);

    in.l3_talk = 0;
    in.kart_valid = 1;
    in.vel[0] = 1000.0f;
    in.vel[1] = -1000.0f;
    tick(10);
    CHECK(out.has_kart && out.jumped);
    CHECK(out.vel[0] == 1000.0f);
    CHECK(out.vel[1] == -1000.0f);

    tick(11);
    CHECK(!out.jumped);

    in.pos[0] = 12.0f;
    in.pos[1] = 16.0f;
    tick(12);
    CHECK(!out.jumped);

    in.pos[2] = 20.001f;
    tick(13);
    CHECK(out.jumped);

    tick(14);
    CHECK(!out.jumped);

    in.pos[0] = 1e6f;
    in.pos[1] = -1e6f;
    tick(20);
    CHECK(out.has_kart && out.jumped);
    CHECK(out.pos[0] == 1e6f && out.pos[1] == -1e6f);

    in.kart_valid = 0;
    in.pos[0] = 0.0f;
    in.vel[0] = 0.0f;
    tick(319);
    CHECK(out.has_kart && !out.jumped);
    CHECK(out.pos[0] == 1e6f);
    CHECK(out.vel[0] == 1000.0f);

    tick(320);
    CHECK(out.has_kart && !out.jumped);

    tick(321);
    check_silent(&out);

    in.kart_valid = 1;
    in.stumbling = 1;
    in.hit_type = 3;
    tick(322);
    CHECK(out.has_kart && out.jumped);
    CHECK(out.radio == 0);
    NEAR(out.semitones, 0.0f);
    NEAR(out.wobble_hz, 4.0f);

    opt.prox = 0;
    in.star = 1;
    tick(422);
    CHECK(!out.has_kart && !out.jumped);
    NEAR(out.semitones, 2.0f);
    NEAR(out.wobble, 0.8f);

    opt.prox = 1;
    tick(423);
    CHECK(out.has_kart && !out.jumped);
}

static void test_bad_samples(void)
{
    const float bad_pos[] = {NAN, INFINITY, -INFINITY, 1000001.0f, -1000001.0f};
    const float bad_vel[] = {NAN, INFINITY, -INFINITY, 1001.0f, -1001.0f};
    const float bad_scale[] = {NAN, INFINITY, -INFINITY, 0.0f, -1.0f};

    for (int axis = 0; axis < 3; ++axis) {
        for (int i = 0; i < 5; ++i) {
            setup();
            in.pos[axis] = 17.0f;
            tick(0);

            in.pos[axis] = bad_pos[i];
            in.stumbling = 1;
            tick(300);
            CHECK(out.has_kart && out.pos[axis] == 17.0f);
            CHECK(out.radio == 0 && out.wobble == 0.0f);

            tick(301);
            check_silent(&out);

            setup();
            in.vel[axis] = -7.0f;
            tick(0);

            in.vel[axis] = bad_vel[i];
            tick(300);
            CHECK(out.has_kart && out.vel[axis] == -7.0f);

            tick(301);
            check_silent(&out);
        }
    }

    for (int i = 0; i < 5; ++i) {
        setup();
        in.scale = bad_scale[i];
        tick(0);
        CHECK(out.has_kart && out.jumped);

        in.scale = 1.0f;
        tick(200);
        NEAR(out.semitones, 0.0f);

        in.scale = bad_scale[i];
        in.pos[0] = 8.0f;
        tick(400);
        CHECK(out.has_kart && out.pos[0] == 8.0f);
        NEAR(out.semitones, 0.0f);
    }

    setup();
    in.scale = FLT_MIN;
    tick(0);
    in.scale = FLT_MAX;
    tick(200);
    NEAR(out.semitones, -4.0f);

    setup();
    in.scale = FLT_MAX;
    tick(0);
    in.scale = FLT_MIN;
    tick(200);
    NEAR(out.semitones, 5.0f);

    setup();
    in.pos[0] = NAN;
    tick(0);
    check_silent(&out);
}

static void test_hit_edges(void)
{
    setup();
    in.stumbling = 1;
    in.hit_type = 2;
    tick(0);
    CHECK(out.radio == 0);

    in.hit_type = 3;
    tick(10);
    CHECK(out.radio == 0);

    in.hit_type = -1;
    tick(20);
    CHECK(out.radio == 0);

    in.hit_type = 4;
    tick(30);
    CHECK(out.radio == 2);
    NEAR(out.semitones, 7.0f);

    in.hit_type = 5;
    tick(130);
    NEAR(out.semitones, 6.0f);

    setup();
    in.hit_type = 2;
    tick(0);
    CHECK(out.radio == 0);

    in.stumbling = 1;
    tick(1);
    CHECK(out.radio == 2);

    setup();
    opt.hit_radio = 0;
    tick(0);

    in.stumbling = 1;
    tick(1);
    CHECK(out.radio == 0);
    NEAR(out.semitones, 7.0f);

    opt.hit_radio = 1;
    tick(2);
    CHECK(out.radio == 0);

    in.stumbling = 0;
    tick(3);
    in.stumbling = 1;
    tick(4);
    CHECK(out.radio == 2);
}

static void test_radio_timing(void)
{
    setup();
    tick(0);
    in.stumbling = 1;
    tick(100);
    CHECK(out.radio == 2);

    in.stumbling = 0;
    tick(101);
    CHECK(out.radio == 2);

    tick(3099);
    CHECK(out.radio == 2);

    tick(3100);
    CHECK(out.radio == 0);

    in.stumbling = 1;
    tick(5099);
    CHECK(out.radio == 0);

    tick(5100);
    CHECK(out.radio == 0);

    in.stumbling = 0;
    tick(5101);
    in.stumbling = 1;
    tick(5102);
    CHECK(out.radio == 2);

    setup();
    tick(0);
    in.stumbling = 1;
    tick(10);
    in.stumbling = 0;
    tick(11);
    tick(3010);
    CHECK(out.radio == 0);

    in.stumbling = 1;
    tick(5010);
    CHECK(out.radio == 2);

    setup();
    tick(0);
    in.stumbling = 1;
    tick(100);

    tick(3100);
    CHECK(out.radio == 2);

    tick(3599);
    CHECK(out.radio == 2);

    in.stumbling = 0;
    tick(3600);
    CHECK(out.radio == 0);

    in.stumbling = 1;
    tick(5599);
    CHECK(out.radio == 0);
    in.stumbling = 0;
    tick(5599);
    in.stumbling = 1;
    tick(5600);
    CHECK(out.radio == 2);

    setup();
    tick(0);
    in.stumbling = 1;
    tick(100);

    in.hit_type = 3;
    tick(2100);
    CHECK(out.radio == 2);

    tick(4099);
    CHECK(out.radio == 2);

    tick(4100);
    CHECK(out.radio == 0);

    tick(6100);
    CHECK(out.radio == 0);

    in.stumbling = 0;
    tick(6101);
    in.stumbling = 1;
    tick(6102);
    CHECK(out.radio == 2);

    /* A delayed poll must account for elapsed cooldown time. */
    setup();
    tick(0);
    in.stumbling = 1;
    tick(10);
    in.stumbling = 0;
    tick(20);
    in.stumbling = 1;
    tick(5010);
    CHECK(out.radio == 2);
}

static void test_radio_priority(void)
{
    setup();
    tick(0);
    in.stumbling = 1;
    in.l3_talk = 1;
    tick(10);
    CHECK(out.radio == 1);

    in.l3_talk = 0;
    tick(100);
    CHECK(out.radio == 2);

    in.l3_talk = 1;
    tick(200);
    CHECK(out.radio == 1);

    opt.radio_button = 0;
    tick(300);
    CHECK(out.radio == 2);

    opt.radio_button = 1;
    tick(4010);
    CHECK(out.radio == 1);

    in.l3_talk = 0;
    tick(4011);
    CHECK(out.radio == 0);

    setup();
    tick(0);
    in.stumbling = 1;
    tick(10);
    CHECK(out.radio == 2);

    opt.hit_radio = 0;
    tick(11);
    CHECK(out.radio == 0);

    opt.hit_radio = 1;
    tick(12);
    CHECK(out.radio == 0);

    setup();
    tick(0);
    in.stumbling = 1;
    tick(10);
    in.kart_valid = 0;
    tick(310);
    CHECK(out.radio == 2 && out.has_kart);

    tick(311);
    CHECK(out.radio == 0 && !out.has_kart);

    in.kart_valid = 1;
    tick(312);
    CHECK(out.radio == 0 && out.jumped);

    setup();
    tick(0);
    in.stumbling = 1;
    tick(10);
    in.l3_talk = 1;
    in.rescued = 1;
    in.star = 1;
    in.bullet = 1;
    in.pos[0] = 50.0f;
    tick(20);
    CHECK(out.cut);
    check_silent(&out);

    in.rescued = 0;
    tick(21);
    CHECK(!out.cut && out.radio == 1);

    in.l3_talk = 0;
    tick(22);
    CHECK(out.radio == 0);

    in.kart_valid = 0;
    in.rescued = 1;
    in.l3_talk = 1;
    tick(400);
    CHECK(out.cut);
    check_silent(&out);

    in.ready = 0;
    tick(401);
    CHECK(!out.cut);
    check_silent(&out);

    in.ready = 1;
    in.kart_valid = 1;
    in.rescued = 0;
    in.l3_talk = 0;
    in.star = 0;
    in.bullet = 0;
    tick(402);
    CHECK(out.jumped && out.radio == 0);
    NEAR(out.semitones, 0.0f);

    in.stumbling = 0;
    tick(403);
    in.stumbling = 1;
    tick(404);
    CHECK(out.radio == 2);

    vfx_reset(&state);
    tick(405);
    CHECK(out.jumped && out.radio == 0);
}

static void test_pitch(void)
{
    setup();
    in.scale = 2.0f;
    tick(0);

    in.scale = 1.8f;
    tick(100);
    NEAR(out.semitones, 0.0f);

    in.scale = 2.3f;
    tick(200);
    NEAR(out.semitones, 0.0f);

    in.scale = 1.79f;
    tick(225);
    NEAR(out.semitones, 1.0f);

    tick(325);
    NEAR(out.semitones, 5.0f);

    in.scale = 2.31f;
    tick(375);
    NEAR(out.semitones, 3.0f);

    tick(550);
    NEAR(out.semitones, -4.0f);

    in.scale = 2.0f;
    tick(550);
    NEAR(out.semitones, -4.0f);

    tick(650);
    NEAR(out.semitones, 0.0f);

    in.kart_valid = 0;
    tick(951);
    check_silent(&out);

    in.kart_valid = 1;
    in.scale = 0.5f;
    tick(952);
    tick(1152);
    NEAR(out.semitones, 0.0f);

    in.scale = 0.4f;
    tick(1352);
    NEAR(out.semitones, 5.0f);

    opt.funny = 0;
    in.star = 1;
    in.stumbling = 1;
    tick(1353);
    CHECK(out.radio == 2);
    NEAR(out.semitones, 0.0f);
    NEAR(out.wobble_hz, 0.0f);
    NEAR(out.wobble, 0.0f);

    setup();
    tick(0);
    in.stumbling = 1;
    tick(1);
    NEAR(out.semitones, 7.0f);
    NEAR(out.wobble_hz, 4.0f);
    NEAR(out.wobble, 0.8f);

    in.stumbling = 0;
    tick(2);
    NEAR(out.semitones, 6.99f);
    NEAR(out.wobble, 0.0f);

    tick(351);
    NEAR(out.semitones, 3.5f);

    tick(700);
    NEAR(out.semitones, 0.01f);

    tick(701);
    NEAR(out.semitones, 0.0f);

    in.stumbling = 1;
    tick(702);
    NEAR(out.semitones, 7.0f);

    tick(1402);
    NEAR(out.semitones, 0.0f);
    NEAR(out.wobble, 0.8f);

    in.hit_type = 8;
    tick(1403);
    NEAR(out.semitones, 7.0f);
}

static void test_effect_priority(void)
{
    setup();
    tick(0);

    in.gliding = 1;
    tick(100);
    NEAR(out.semitones, 0.0f);
    NEAR(out.wobble_hz, 1.5f);
    NEAR(out.wobble, 0.35f);

    in.star = 1;
    tick(200);
    NEAR(out.semitones, 2.0f);
    NEAR(out.wobble_hz, 7.0f);
    NEAR(out.wobble, 0.35f);

    in.bullet = 1;
    tick(300);
    NEAR(out.semitones, -1.0f);
    NEAR(out.wobble_hz, 12.0f);
    NEAR(out.wobble, 0.5f);

    in.star = 0;
    tick(400);
    NEAR(out.semitones, -3.0f);

    in.scale = 1.2f;
    tick(500);
    NEAR(out.semitones, -7.0f);

    in.scale = 0.8f;
    in.star = 1;
    in.stumbling = 1;
    tick(501);
    NEAR(out.semitones, 11.0f);
    NEAR(out.wobble_hz, 4.0f);
    NEAR(out.wobble, 0.8f);

    in.bullet = 0;
    in.hit_type = 3;
    tick(502);
    NEAR(out.semitones, 12.0f);

    opt.prox = 0;
    tick(503);
    CHECK(!out.has_kart && out.radio == 2);
    NEAR(out.semitones, 12.0f);
    NEAR(out.wobble, 0.8f);

    in.stumbling = 0;
    in.star = 0;
    in.gliding = 0;
    tick(1502);
    NEAR(out.semitones, 5.0f);
    NEAR(out.wobble_hz, 0.0f);
    NEAR(out.wobble, 0.0f);
}

static void test_clock(void)
{
    setup();
    tick(10000);
    in.stumbling = 1;
    tick(10100);
    CHECK(out.radio == 2);

    tick(50);
    CHECK(out.radio == 0 && out.jumped);
    NEAR(out.semitones, 0.0f);

    in.stumbling = 0;
    tick(51);
    in.stumbling = 1;
    tick(52);
    CHECK(out.radio == 2);

    tick(4052);
    CHECK(out.radio == 0);

    setup();
    tick(UINT64_MAX - 5000);
    in.stumbling = 1;
    tick(UINT64_MAX - 4000);
    CHECK(out.radio == 2);
    tick(UINT64_MAX);
    CHECK(out.radio == 0);

    tick(0);
    CHECK(out.radio == 0 && out.jumped);
}

#define PAD(ms, raw, armed, expected, talking) do {                   \
    int talk_value = -1;                                             \
    uint32_t result = vfx_pad_step(&pad, (raw), (armed), (ms),       \
                                   &talk_value);                     \
    CHECK(result == (expected));                                     \
    CHECK(talk_value == (talking));                                  \
} while (0)

static void test_pad(void)
{
    struct vfx_pad pad = {0};

    PAD(0, OTHER, 1, OTHER, 0);
    PAD(1, OTHER | L3, 1, OTHER, 0);
    PAD(120, OTHER | L3, 1, OTHER, 0);
    PAD(121, OTHER | L3, 1, OTHER, 1);
    PAD(500, OTHER | L3, 1, OTHER, 1);
    PAD(501, OTHER, 1, OTHER, 0);
    PAD(502, OTHER, 1, OTHER, 0);

    PAD(600, L3, 1, 0, 0);
    PAD(719, 0, 1, L3, 0);
    PAD(778, OTHER, 1, OTHER | L3, 0);
    PAD(779, OTHER, 1, OTHER, 0);

    PAD(800, L3, 1, 0, 0);
    PAD(920, 0, 1, 0, 0);

    PAD(1000, L3, 1, 0, 0);
    PAD(1001, 0, 1, L3, 0);
    PAD(1060, 0, 1, L3, 0);
    PAD(1061, 0, 1, 0, 0);

    pad = (struct vfx_pad){0};
    PAD(0, L3, 1, 0, 0);
    PAD(119, L3 | R3 | OTHER, 1, L3 | R3 | OTHER, 0);
    PAD(120, L3 | R3, 1, L3 | R3, 0);
    PAD(200, L3, 1, L3, 0);
    PAD(300, 0, 1, 0, 0);

    PAD(400, R3, 1, R3, 0);
    PAD(519, L3 | R3, 1, L3 | R3, 0);
    PAD(700, L3 | R3, 1, L3 | R3, 0);
    PAD(701, R3, 1, R3, 0);
    PAD(702, 0, 1, 0, 0);

    PAD(800, L3 | R3, 1, L3 | R3, 0);
    PAD(1000, 0, 1, 0, 0);

    PAD(1100, L3, 1, 0, 0);
    PAD(1220, L3 | R3, 1, R3, 1);
    PAD(1300, R3, 1, R3, 0);
    PAD(1301, 0, 1, 0, 0);

    PAD(1400, R3, 1, R3, 0);
    PAD(1520, L3 | R3, 1, R3, 0);
    PAD(1640, L3 | R3, 1, R3, 1);
    PAD(1641, 0, 1, 0, 0);

    pad = (struct vfx_pad){0};
    PAD(0, OTHER | L3 | R3, 0, OTHER | L3 | R3, 0);
    PAD(200, L3, 0, L3, 0);
    PAD(201, L3, 1, L3, 0);
    PAD(400, L3, 1, L3, 0);
    PAD(401, 0, 1, 0, 0);

    PAD(500, L3, 1, 0, 0);
    PAD(510, L3 | OTHER, 0, OTHER, 0);
    PAD(600, L3, 0, 0, 0);
    PAD(700, L3, 1, 0, 0);
    PAD(701, 0, 1, 0, 0);

    PAD(800, L3, 1, 0, 0);
    PAD(920, L3, 1, 0, 1);
    PAD(921, L3 | R3, 0, R3, 0);
    PAD(922, 0, 0, 0, 0);
    PAD(923, L3, 0, L3, 0);
    PAD(924, 0, 0, 0, 0);

    PAD(1000, L3, 1, 0, 0);
    PAD(1010, 0, 1, L3, 0);
    PAD(1011, OTHER, 0, OTHER, 0);
    PAD(1012, 0, 1, 0, 0);

    PAD(2000, L3, 1, 0, 0);
    PAD(2120, L3, 1, 0, 1);
    PAD(10, L3, 1, 0, 0);
    PAD(500, L3, 1, 0, 0);
    PAD(501, 0, 1, 0, 0);

    PAD(600, L3, 1, 0, 0);
    PAD(610, 0, 1, L3, 0);
    PAD(5, 0, 1, 0, 0);
}

static void test_jitter(uint64_t step)
{
    struct vfx_pad pad = {0};
    uint64_t t;

    for (t = 0; t <= 400; t += step) {
        PAD(t, OTHER | L3, 1, OTHER, t >= 120);
    }
    PAD(t, OTHER, 1, OTHER, 0);

    pad = (struct vfx_pad){0};
    PAD(0, L3, 1, 0, 0);
    PAD(step, 0, 1, L3, 0);

    for (t = step; t <= 200; t += step) {
        PAD(step + t, 0, 1, t < 60 ? L3 : 0, 0);
    }

    pad = (struct vfx_pad){0};
    PAD(0, L3, 1, 0, 0);
    PAD(step, L3 | R3, 1, L3 | R3, 0);
    PAD(step * 3, L3 | R3, 1, L3 | R3, 0);

    pad = (struct vfx_pad){0};
    PAD(0, R3, 1, R3, 0);
    PAD(step, L3 | R3, 1, L3 | R3, 0);

    setup();
    tick(0);
    in.stumbling = 1;
    tick(step);
    uint64_t start = step;

    for (t = step; t <= 4200; t += step) {
        tick(start + t);
        CHECK(out.radio == (t < 4000 ? 2 : 0));
        float expected = t < 700 ? 7.0f * (float)(700 - t) / 700.0f : 0.0f;
        NEAR(out.semitones, expected);
    }

    setup();
    tick(0);
    in.stumbling = 1;
    tick(step);
    in.stumbling = 0;

    for (t = step; t < 5000; t += step) {
        tick(start + t);
        CHECK(out.radio == (t < 3000 ? 2 : 0));
    }

    in.stumbling = 1;
    tick(start + t);
    CHECK(out.radio == 2);

    setup();
    tick(0);
    in.scale = 0.5f;
    float previous = 0.0f;

    for (t = step; t <= 400; t += step) {
        tick(t);
        CHECK(out.semitones >= previous);
        CHECK(out.semitones - previous <= 0.04f * (float)step + 0.0001f);
        previous = out.semitones;
    }
    NEAR(out.semitones, 5.0f);

    in.kart_valid = 0;
    uint64_t last = t - step;

    for (t = step; t <= 400; t += step) {
        tick(last + t);
        CHECK(out.has_kart == (t <= 300));
    }
}

static uint32_t random_state = UINT32_C(0x6a09e667);

static uint32_t rnd(void)
{
    uint32_t x = random_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    random_state = x;
    return x;
}

static void test_random(void)
{
    struct vfx_state unheld = {0};
    struct vfx_pad pad = {0};
    struct vfx_out shadow;
    uint64_t now = 0, opened = 0;
    int previous_hit = 0;
    int openings = 0, cuts = 0;
    uint32_t buttons = 0;
    int armed = 1;

    setup();

    for (int n = 0; n < 200000; ++n) {
        uint64_t dt = (rnd() & 1) ? 8 : 100;
        now += dt;

        if (rnd() % 17 == 0)
            in.stumbling = !in.stumbling;
        if (rnd() % 23 == 0)
            in.hit_type = (int)(rnd() % 5) - 1;
        if (rnd() % 31 == 0)
            in.star = !in.star;
        if (rnd() % 37 == 0)
            in.bullet = !in.bullet;
        if (rnd() % 19 == 0)
            in.gliding = !in.gliding;
        if (rnd() % 13 == 0)
            in.scale = (float)(1 + rnd() % 200) / 100.0f;

        in.ready = rnd() % 997 != 0;
        in.rescued = rnd() % 251 == 0;
        in.kart_valid = rnd() % 11 != 0;

        if (rnd() % 101 == 0)
            opt.prox = !opt.prox;
        if (rnd() % 109 == 0)
            opt.funny = !opt.funny;
        if (rnd() % 127 == 0)
            opt.radio_button = !opt.radio_button;
        if (rnd() % 401 == 0)
            opt.hit_radio = !opt.hit_radio;

        for (int i = 0; i < 3; ++i) {
            in.pos[i] = (float)((int)(rnd() % 20001) - 10000);
            in.vel[i] = (float)((int)(rnd() % 401) - 200);
        }

        switch (rnd() % 113) {
        case 0: in.pos[0] = NAN; break;
        case 1: in.pos[1] = INFINITY; break;
        case 2: in.pos[2] = -1000001.0f; break;
        case 3: in.vel[0] = -INFINITY; break;
        case 4: in.vel[1] = 1001.0f; break;
        case 5: in.vel[2] = NAN; break;
        case 6: in.scale = NAN; break;
        case 7: in.scale = -1.0f; break;
        case 8: in.scale = INFINITY; break;
        case 9: in.scale = FLT_MAX; break;
        case 10: in.scale = FLT_MIN; break;
        default: break;
        }

        if (rnd() % 9 == 0)
            buttons ^= L3;
        if (rnd() % 13 == 0)
            buttons ^= R3;
        if (rnd() % 71 == 0)
            armed = !armed;

        buttons = (buttons & (L3 | R3)) | (rnd() & ~(L3 | R3));

        int talk;
        uint32_t game = vfx_pad_step(&pad, buttons, armed, now, &talk);

        CHECK((game & ~L3) == (buttons & ~L3));
        CHECK(talk == 0 || talk == 1);

        if (talk) {
            CHECK(armed && (buttons & L3));
            CHECK(!(game & L3));
        }

        if (!armed) {
            CHECK(!talk);
            CHECK(!(game & L3) || (buttons & L3));
        }

        in.l3_talk = talk;
        tick(now);

        /* Observe the hit timer even while held radio masks it. */
        struct vfx_in copy = in;
        copy.l3_talk = 0;
        vfx_step(&unheld, &opt, &copy, now, &shadow);
        check_output(&shadow);

        CHECK(shadow.radio != 1);
        CHECK(out.cut == shadow.cut);
        CHECK(out.has_kart == shadow.has_kart);
        CHECK(out.jumped == shadow.jumped);
        NEAR(out.semitones, shadow.semitones);
        NEAR(out.wobble, shadow.wobble);
        NEAR(out.wobble_hz, shadow.wobble_hz);

        if (!in.ready) {
            CHECK(!out.cut);
            check_silent(&out);
        }

        if (in.ready && in.rescued)
            CHECK(out.cut);

        if (out.cut) {
            ++cuts;
            check_silent(&out);
        }

        if (!opt.prox)
            CHECK(!out.has_kart);

        if (!opt.funny) {
            CHECK(out.semitones == 0.0f);
            CHECK(out.wobble == 0.0f);
            CHECK(out.wobble_hz == 0.0f);
        }

        if (in.ready && !out.cut && opt.radio_button && in.l3_talk)
            CHECK(out.radio == 1);
        else
            CHECK(out.radio == shadow.radio);

        if (!opt.hit_radio)
            CHECK(shadow.radio == 0);

        if (previous_hit)
            CHECK(now - opened <= 4000 + dt);

        if (shadow.radio == 2) {
            if (!previous_hit) {
                opened = now;
                ++openings;
            }
            CHECK(now - opened < 4000);
        }

        previous_hit = shadow.radio == 2;
    }

    CHECK(openings > 100);
    CHECK(cuts > 100);
}

int main(void)
{
    test_presence();
    test_bad_samples();
    test_hit_edges();
    test_radio_timing();
    test_radio_priority();
    test_pitch();
    test_effect_priority();
    test_clock();
    test_pad();
    test_jitter(8);
    test_jitter(100);
    test_random();

    puts("test_voicefx_rules: OK");
    return 0;
}
