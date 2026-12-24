#include "voicefx_rules.h"

#include <math.h>

enum {
    RADIO_IDLE,
    RADIO_OPEN,
    RADIO_COOLDOWN
};

enum {
    PAD_IDLE,
    PAD_PENDING,
    PAD_PASS,
    PAD_SUPPRESS
};

#define L3 (UINT32_C(1) << 4)
#define R3 (UINT32_C(1) << 5)

void vfx_reset(struct vfx_state *s)
{
    *s = (struct vfx_state){0};
}

static int valid_sample(const struct vfx_in *in)
{
    if (!in->kart_valid)
        return 0;

    for (int i = 0; i < 3; ++i) {
        if (!isfinite(in->pos[i]) || fabsf(in->pos[i]) > 1e6f ||
            !isfinite(in->vel[i]) || fabsf(in->vel[i]) > 1000.0f)
            return 0;
    }
    return 1;
}

static int moved_far(const float a[3], const float b[3])
{
    double distance2 = 0.0;

    for (int i = 0; i < 3; ++i) {
        double d = (double)a[i] - b[i];
        distance2 += d * d;
    }
    return distance2 > 400.0;
}

static void update_radio(struct vfx_state *s, uint64_t now,
                         int enabled, int edge,
                         int was_stumbling, int stumbling)
{
    if (s->radio_phase == RADIO_OPEN) {
        uint64_t age = now - s->radio_ms;
        uint64_t limit = was_stumbling ? 4000 : 3000;

        if (age >= limit) {
            /* A late tick must not extend the cooldown. */
            s->radio_ms += limit;
            s->radio_phase = RADIO_COOLDOWN;
        } else if (!enabled || (!stumbling && age >= 3000)) {
            s->radio_ms = now;
            s->radio_phase = RADIO_COOLDOWN;
        }
    }

    if (s->radio_phase == RADIO_COOLDOWN &&
        now - s->radio_ms >= 2000)
        s->radio_phase = RADIO_IDLE;

    if (enabled && edge && s->radio_phase == RADIO_IDLE) {
        s->radio_phase = RADIO_OPEN;
        s->radio_ms = now;
    }
}

static void update_effects(struct vfx_state *s, struct vfx_out *out,
                           uint64_t now, uint64_t dt, int edge)
{
    const struct vfx_in *k = &s->kart;
    float target = 0.0f;

    /* Keep extreme but finite scales from overflowing the ratio. */
    double ratio = (double)k->scale / s->baseline;
    float size = ratio > 2.0 ? 2.0f : (float)ratio;

    if (size < 0.9f)
        target += 5.0f;
    else if (size > 1.15f)
        target -= 4.0f;

    if (s->hit_active) {
        uint64_t age = now - s->hit_ms;

        if (age < 700)
            target += 7.0f * (float)(700 - age) / 700.0f;
        else
            s->hit_active = 0;
    }

    if (k->star)
        target += 2.0f;
    if (k->bullet)
        target -= 3.0f;

    if (target > 12.0f)
        target = 12.0f;
    if (target < -12.0f)
        target = -12.0f;

    if (!edge) {
        float limit = 0.04f * (float)dt;

        if (target > s->pitch + limit)
            target = s->pitch + limit;
        else if (target < s->pitch - limit)
            target = s->pitch - limit;
    }

    s->pitch = target;
    out->semitones = target;

    if (k->stumbling) {
        out->wobble_hz = 4.0f;
        out->wobble = 0.8f;
    } else if (k->bullet) {
        out->wobble_hz = 12.0f;
        out->wobble = 0.5f;
    } else if (k->star) {
        out->wobble_hz = 7.0f;
        out->wobble = 0.35f;
    } else if (k->gliding) {
        out->wobble_hz = 1.5f;
        out->wobble = 0.35f;
    }
}

void vfx_step(struct vfx_state *s,
              const struct vfx_options *opt,
              const struct vfx_in *in,
              uint64_t now_ms,
              struct vfx_out *out)
{
    *out = (struct vfx_out){0};

    if (!in->ready || now_ms < s->last_ms)
        vfx_reset(s);

    if (!in->ready)
        return;

    int had_kart = s->kart.kart_valid;
    int was_stumbling = had_kart && s->kart.stumbling;
    int old_type = s->kart.hit_type;
    uint64_t dt = had_kart ? now_ms - s->last_ms : 0;
    int jumped = 0;
    int edge = 0;

    s->last_ms = now_ms;

    if (valid_sample(in)) {
        jumped = !had_kart || moved_far(in->pos, s->kart.pos);

        edge = had_kart && in->stumbling &&
               (!was_stumbling || (old_type == -1 && in->hit_type != -1));

        s->kart = *in;
        s->kart.kart_valid = 1;
        s->sample_ms = now_ms;

        if (!isfinite(s->kart.scale) || s->kart.scale <= 0.0f)
            s->kart.scale = 1.0f;

        if (!had_kart)
            s->baseline = s->kart.scale;
    } else if (had_kart && now_ms - s->sample_ms > 300) {
        s->kart = (struct vfx_in){0};
    }

    int have_kart = s->kart.kart_valid;
    int stumbling = have_kart && s->kart.stumbling;
    int cut = in->rescued || (have_kart && s->kart.rescued);

    update_radio(s, now_ms, opt->hit_radio && have_kart && !cut,
                 edge, was_stumbling, stumbling);

    if (!have_kart || cut) {
        s->pitch = 0.0f;
        s->hit_active = 0;
    }

    if (cut) {
        out->cut = 1;
        return;
    }

    if (opt->radio_button && in->l3_talk)
        out->radio = 1;
    else if (s->radio_phase == RADIO_OPEN)
        out->radio = 2;

    if (!have_kart)
        return;

    {   // always: whether distance counts is each listener's own choice (voice_fx_hearing), not the talker's
        out->has_kart = 1;
        out->jumped = jumped;

        for (int i = 0; i < 3; ++i) {
            out->pos[i] = s->kart.pos[i];
            out->vel[i] = s->kart.vel[i];
        }
    }

    if (edge) {
        s->hit_active = 1;
        s->hit_ms = now_ms;
    }

    if (opt->funny)
        update_effects(s, out, now_ms, dt, edge);
    else
        s->pitch = 0.0f;
}

uint32_t vfx_pad_step(struct vfx_pad *p,
                      uint32_t buttons,
                      int armed,
                      uint64_t now_ms,
                      int *talk)
{
    int l3 = (buttons & L3) != 0;
    int r3 = (buttons & R3) != 0;

    *talk = 0;

    if (now_ms < p->last_ms) {
        p->tap = 0;
        p->r3_down = 0;

        if (p->mode == PAD_PENDING)
            p->mode = PAD_SUPPRESS;
    }

    p->last_ms = now_ms;

    if (r3 && !p->r3_down)
        p->r3_ms = now_ms;
    p->r3_down = r3;

    if (!armed) {
        p->tap = 0;

        /* A captured press must never leak into the game. */
        if (p->mode == PAD_PENDING)
            p->mode = PAD_SUPPRESS;
    }

    if (p->tap && now_ms - p->tap_ms >= 60)
        p->tap = 0;

    if (!l3) {
        if (p->mode == PAD_PENDING && now_ms - p->l3_ms < 120) {
            p->tap = 1;
            p->tap_ms = now_ms;
        }
        p->mode = PAD_IDLE;
    } else {
        if (p->mode == PAD_IDLE) {
            p->l3_ms = now_ms;
            p->mode = armed ? PAD_PENDING : PAD_PASS;
        }

        if (p->mode == PAD_PENDING) {
            uint64_t age = now_ms - p->l3_ms;

            if (r3 && age < 120 && now_ms - p->r3_ms < 120)
                p->mode = PAD_PASS;
            else if (age >= 120)
                *talk = 1;
        }

        if (p->mode != PAD_PASS)
            buttons &= ~L3;
    }

    if (p->tap)
        buttons |= L3;

    return buttons;
}
