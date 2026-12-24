// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
#ifndef MKWMP_VOICEFX_H
#define MKWMP_VOICEFX_H

#include "gameaddrs.h"
#include "mkw_plugin.h"

#include <stdint.h>

// Native mode, once from mkw_plugin_init.
void voicefx_init(const MkwPluginApi *api);

// Player 1's pad goes through fn first (the mod has one input filter: the quick menu, ui/quickmenu.h).
typedef void (*voicefx_pad_fn)(MkwPad *pad);
void voicefx_pad_first(voicefx_pad_fn fn);

// The voice thread, once per settings pass.
void voicefx_poll(void);
void voicefx_step(void);
void voicefx_deactivate(void);
int voicefx_configured(void);

// The address installer, before the kart hooks go in.
// Returns the number of guarded addresses written (0..2).
int voicefx_targets(const struct game_addrs *a, uint64_t out[2]);

// After the original update, with the original pc and x0.
void voicefx_kart(const struct game_addrs *a, uint64_t pc, uint64_t x0);

// Settings shared with the options page.
#include <string.h>
static inline int voicefx_distance(const char *value) {
    if (value && !strcmp(value, "60")) return 60;
    if (value && !strcmp(value, "240")) return 240;
    return 120;
}
int voicefx_flag(const char *value);

#endif
