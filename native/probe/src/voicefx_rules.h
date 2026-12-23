#ifndef VOICEFX_RULES_H
#define VOICEFX_RULES_H

#include <stdint.h>

struct vfx_options {
    int prox, radio_button, hit_radio, funny;
};

struct vfx_in {
    int ready;
    int l3_talk;
    int kart_valid;
    float pos[3], vel[3]; /* metres, metres per second */
    float scale;
    int hit_type; /* -1 none */
    int stumbling, rescued, gliding, star, bullet;
};

struct vfx_out {
    int radio; /* 0 off, 1 held, 2 opened by a hit */
    int cut;
    float semitones, wobble_hz, wobble;
    int has_kart, jumped;
    float pos[3], vel[3];
};

struct vfx_state {
    struct vfx_in kart;
    uint64_t last_ms, sample_ms, radio_ms, hit_ms;
    float baseline, pitch;
    int radio_phase, hit_active;
};

void vfx_reset(struct vfx_state *s);

void vfx_step(struct vfx_state *s,
              const struct vfx_options *opt,
              const struct vfx_in *in,
              uint64_t now_ms,
              struct vfx_out *out);

/* Zero-initialize before first use. */
struct vfx_pad {
    uint64_t last_ms, l3_ms, r3_ms, tap_ms;
    int mode, r3_down, tap;
};

uint32_t vfx_pad_step(struct vfx_pad *p,
                      uint32_t buttons,
                      int armed,
                      uint64_t now_ms,
                      int *talk);

#endif
