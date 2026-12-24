// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
#include "voice.h"
#include "voicefx.h"
#include "voiceoff.h"

#include "config.h"
#include "friends.h"
#include "launcher.h"
#include "log.h"
#include "rtapi.h"
#include "seat.h"
#include "plat.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ---- parsing (pure) ---------------------------------------------------------------------------

static void defaults(VoiceSettings *s) {
    memset(s, 0, sizeof *s);
    s->enabled = 1;
    s->input_gain = s->output_gain = 100;
}

// The value after `"key":` in a flat JSON object, or NULL.
static const char *field(const char *json, const char *key) {
    char pat[40];
    snprintf(pat, sizeof pat, "\"%s\"", key);
    for (const char *p = strstr(json, pat); p; p = strstr(p + 1, pat)) {
        const char *q = p + strlen(pat);
        while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') q++;
        if (*q != ':') continue;
        q++;
        while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') q++;
        return q;
    }
    return NULL;
}

// A JSON string at p into dst (\" \\ \/ and \uXXXX below 0x80 unescaped; others kept raw). Returns the char after it.
static const char *string_at(const char *p, char *dst, size_t n) {
    if (n) dst[0] = 0;
    if (!p || *p != '"') return p;
    size_t k = 0;
    for (p++; *p && *p != '"'; p++) {
        char c = *p;
        if (c == '\\' && p[1]) {
            p++;
            if (*p == 'u' && p[1] && p[2] && p[3] && p[4]) {
                char hex[5] = {p[1], p[2], p[3], p[4], 0};
                long v = strtol(hex, NULL, 16);
                c = v > 0 && v < 0x80 ? (char)v : '?';
                p += 4;
            } else {
                c = *p == 'n' ? '\n' : *p == 't' ? '\t' : *p;
            }
        }
        if (k + 1 < n) dst[k++] = c;
    }
    if (n) dst[k] = 0;
    return *p == '"' ? p + 1 : p;
}

static int int_field(const char *json, const char *key, int def, int lo, int hi) {
    const char *p = field(json, key);
    if (!p || (*p != '-' && (*p < '0' || *p > '9'))) return def;
    int v = atoi(p);
    return v < lo || v > hi ? def : v;
}

int voice_parse_settings(int http_status, const char *body, VoiceSettings *out) {
    defaults(out);
    if (http_status != 200 || !body) return 0;
    const char *p = field(body, "enabled");
    if (p && !strncmp(p, "false", 5)) out->enabled = 0;
    string_at(field(body, "input"), out->input, sizeof out->input);
    string_at(field(body, "output"), out->output, sizeof out->output);
    out->input_gain = int_field(body, "inputGain", 100, 1, 100);
    out->output_gain = int_field(body, "outputGain", 100, 0, 100);
    p = field(body, "mutes");
    if (p && *p == '[') {
        const char *end = strchr(p, ']');
        for (const char *a = strstr(p, "\"account\""); a && (!end || a < end) && out->mute_count < VOICE_MAX_MUTES;
             a = strstr(a + 1, "\"account\"")) {
            const char *v = field(a, "account");
            char num[32];
            if (v && *v == '"') string_at(v, num, sizeof num);
            else if (v) { snprintf(num, sizeof num, "%.20s", v); }
            else continue;
            uint64_t id = strtoull(num, NULL, 10);
            if (id) out->mutes[out->mute_count++] = id;
        }
    }
    return 1;
}

// ---- runtime ------------------------------------------------------------------------------------

static struct {
    void *dll;
    void (*init)(mkwmp_voice_log_fn);
    void (*connect)(const char *, int, const char *);
    void (*disconnect)(void);
    void (*settings)(int, const char *, const char *, int, int);
    void (*set_mutes)(const uint64_t *, int);
    void (*set_self)(int, int);   // optional: an engine without it keeps the microphone open
    void (*set_account)(uint64_t);
    int (*devices_json)(char *, int);
    int (*peers)(mkwmp_voice_peer *, int);
    int (*status)(void);
    // friend rooms and video: room API 2 with all of it there, or room_api stays 0 (an older library)
    int room_api;
    void (*room_mode)(int);
    void (*room_camera)(int);
    void (*video_subscribe)(const uint64_t *, int);
    int (*video_send)(const uint8_t *, int, uint32_t);
    void (*video_receiver)(mkwmp_voice_video_fn, void *);
    int (*room_state)(mkwmp_voice_room *);
    void (*fx)(const mkwmp_voice_fx_state *);
    void (*fx_hearing)(int, int);
} g_dll;

// Published after successful initialization. The library stays loaded.
static atomic_int g_fx_api;
static atomic_int g_fx_online;

static PlatLock g_lock = PLAT_LOCK_INIT;
static int g_online;
static char g_host[128];
static VoiceSettings g_settings;   // the launcher's last answer (mutes = the launcher's list)
static uint64_t g_mutes[VOICE_MAX_MUTES];   // the launcher's list (the mod has no mute control of its own in the game)
static int g_mute_count;
static int g_thread;   // the voice thread was started

static atomic_int g_mic_muted;
static PlatLock g_mic_lock = PLAT_LOCK_INIT;   // what is said and what the library does change together
int voice_mic_is_muted(void) { return atomic_load(&g_mic_muted); }
void voice_mic_mute(int on) {
    plat_lock(&g_mic_lock);
    // (published after the library's init; it stays loaded)
    if (atomic_load_explicit(&g_fx_api, memory_order_acquire) && g_dll.set_self) g_dll.set_self(on != 0, 0);
    atomic_store(&g_mic_muted, on != 0);
    plat_unlock(&g_mic_lock);
    mkwmp_log("voice: my microphone %s", on ? "off" : "on");
}

static void dll_log(const char *line) { mkwmp_log("%s", line); }

static int load_dll(void) {
    if (g_dll.dll) return 1;
    char path[1024];
    if (!plat_home_path(path, sizeof path, PLAT_VOICE_LIB)) return 0;
    void *m = plat_dl_open(path);
    if (!m) { mkwmp_log("voice: %s not found (error %lu): voice chat off", PLAT_VOICE_LIB, plat_last_error()); return 0; }
    mkwmp_voice_abi_fn abi = (mkwmp_voice_abi_fn)plat_dl_sym(m, "mkwmp_voice_abi");
    if (!abi || abi() != MKWMP_VOICE_ABI) {
        mkwmp_log("voice: %s ABI %d, want %d: voice chat off", PLAT_VOICE_LIB, abi ? abi() : -1, MKWMP_VOICE_ABI);
        plat_dl_close(m);
        return 0;
    }
#define SYM(f, name) *(void **)&g_dll.f = plat_dl_sym(m, name)
    SYM(init, "mkwmp_voice_init");
    SYM(connect, "mkwmp_voice_connect");
    SYM(disconnect, "mkwmp_voice_disconnect");
    SYM(settings, "mkwmp_voice_settings");
    SYM(set_mutes, "mkwmp_voice_set_mutes");
    SYM(set_self, "mkwmp_voice_set_self");
    SYM(set_account, "mkwmp_voice_set_account");
    SYM(devices_json, "mkwmp_voice_devices_json");
    SYM(peers, "mkwmp_voice_peers");
    SYM(status, "mkwmp_voice_status");
    SYM(room_mode, "mkwmp_voice_room_mode");
    SYM(room_camera, "mkwmp_voice_room_camera");
    SYM(video_subscribe, "mkwmp_voice_video_subscribe");
    SYM(video_send, "mkwmp_voice_video_send");
    SYM(video_receiver, "mkwmp_voice_video_receiver");
    SYM(room_state, "mkwmp_voice_room_state");
    SYM(fx, "mkwmp_voice_fx");
    SYM(fx_hearing, "mkwmp_voice_fx_hearing");
#undef SYM
    mkwmp_voice_fx_api_fn fx_api = (mkwmp_voice_fx_api_fn)plat_dl_sym(m, "mkwmp_voice_fx_api");
    int fx = fx_api ? fx_api() : 0;
    if (fx < MKWMP_VOICE_FX_API || !g_dll.fx || !g_dll.fx_hearing)
        fx = 0;
    mkwmp_voice_room_api_fn room_api = (mkwmp_voice_room_api_fn)plat_dl_sym(m, "mkwmp_voice_room_api");
    int room = room_api ? room_api() : 0;
    // room API 1 asked the relay for chat rooms (a sharing key, a room ticket) and gave a smaller room state: not spoken
    if (room < 2 || !g_dll.room_mode || !g_dll.room_camera || !g_dll.video_subscribe || !g_dll.video_send || !g_dll.video_receiver ||
        !g_dll.room_state)
        room = 0;
    if (!g_dll.init || !g_dll.connect || !g_dll.disconnect || !g_dll.settings || !g_dll.set_mutes || !g_dll.set_account ||
        !g_dll.devices_json || !g_dll.peers || !g_dll.status) {
        mkwmp_log("voice: %s lacks an export: voice chat off", PLAT_VOICE_LIB);
        plat_dl_close(m);
        memset(&g_dll, 0, sizeof g_dll);
        return 0;
    }
    g_dll.room_api = room;
    g_dll.dll = m;
    g_dll.init(dll_log);
    atomic_store_explicit(&g_fx_api, fx, memory_order_release);
    mkwmp_log("voice: engine loaded (%s)", room ? "with friend rooms and video: room API 2" :
              "without room API 2, an older library: no friend rooms on the relay, the camera stays off the network");
    return 1;
}

static int find_mute(uint64_t account) {
    for (int i = 0; i < g_mute_count; i++)
        if (g_mutes[i] == account) return i;
    return -1;
}

// Under g_lock. What the engine (and through it the relay) is told: the player's own mutes. Who is heard at all is the
// relay's business: everyone in the player's friend room, nobody in a matchmade lobby (roomnet.h). Nothing is
// filtered here.
static void push_mutes(void) {
    if (g_dll.set_mutes) g_dll.set_mutes(g_mutes, g_mute_count);
}

// Room ID for "SEARCH GROUP ID" (user decision 2026-11-15): mkw-recomp has no text-entry window, so
// nn::swkbd::ShowKeyboard returns the game's default name ("Jogado") unless MKW_SWKBD_ANSWER is set.
// The player types the 6-digit Room ID in the launcher (GET /local/v1/room); we keep that variable
// equal to it (both the Win32 and the CRT environment, whichever the runtime reads).
static void room_id_poll(void) {
    static char last[16] = "\x01";   // never a real value: the first answer always applies
    static int missing;               // the launcher has no /local/v1/room (older build): stop asking
    if (missing > 3) return;
    char buf[1024];
    const char *body;
    int st = launcher_request("GET", "/local/v1/room", buf, sizeof buf, &body);
    if (st == 404) { missing++; return; }
    if (st != 200) return;
    char id[16] = {0};
    const char *p = strstr(body, "\"roomId\"");
    if (p && (p = strchr(p + 8, '"'))) {
        size_t k = 0;
        for (p++; *p && *p != '"' && k + 1 < sizeof id; p++)
            if (*p >= '0' && *p <= '9') id[k++] = *p;
    }
    if (!strcmp(id, last)) return;
    memcpy(last, id, sizeof last);
    plat_setenv(MKWMP_CFG("SWKBD_ANSWER"), id[0] ? id : NULL);
    const char *seen = g_rt.cfg_get ? g_rt.cfg_get(MKWMP_CFG("SWKBD_ANSWER")) : NULL;
    mkwmp_event("room id from the launcher: %s (runtime sees \"%s\")", id[0] ? id : "(none)", seen ? seen : "");
}

static void room_thread(void *unused) {
    (void)unused;
    for (;;) {
        plat_lock_shared(&g_lock);
        int online = g_online;
        plat_unlock_shared(&g_lock);
        if (online) room_id_poll();
        plat_sleep_ms(1000);
    }
}

static void voice_thread(void *unused) {
    (void)unused;
    char last_ticket[sizeof ((SeatReply *)0)->ticket] = {0};
    char last_devices[8192] = {0};
    uint64_t devices_at = 0;
    int last_enabled = -1;
    static char buf[16384];
    for (;;) {
        plat_lock_shared(&g_lock);
        int online = g_online;
        char host[128];
        memcpy(host, g_host, sizeof host);
        plat_unlock_shared(&g_lock);
        const MkwmpConfig *cfg = mkwmp_config();
        voicefx_poll();
        const unsigned player = voice_player_serial();   // before the settings are read

        // the launcher's settings (and its mute list)
        const char *body;
        int st = launcher_request("GET", "/local/v1/voice", buf, sizeof buf, &body);
        VoiceSettings s;
        if (!voice_parse_settings(st, body, &s) && st != 404 && st != 0 && st != -1) mkwmp_log("voice: settings HTTP %d", st);
        // an older launcher (404) or none: the defaults (voice on, default devices)
        plat_lock(&g_lock);
        if (st == 200) {
            // the launcher's list is the truth
            g_mute_count = 0;
            for (int i = 0; i < s.mute_count; i++) g_mutes[g_mute_count++] = s.mutes[i];
        }
        g_settings = s;
        push_mutes();
        plat_unlock(&g_lock);
        if (voice_player_is_off()) s.enabled = 0;
        if (s.enabled != last_enabled) {
            mkwmp_log("voice: chat %s by the launcher's settings", s.enabled ? "on" : "off");
            last_enabled = s.enabled;
        }
        g_dll.settings(s.enabled, s.input, s.output, s.input_gain, s.output_gain);
        plat_lock(&g_mic_lock);
        if (g_dll.set_self) g_dll.set_self(voice_mic_is_muted(), 0);
        plat_unlock(&g_mic_lock);

        // the relay: the seat ticket, the lobby host, the voice port
        char ticket[sizeof last_ticket];
        if (!seat_ticket(ticket, sizeof ticket)) snprintf(ticket, sizeof ticket, "%s", cfg->ticket);
        if (online && ticket[0] && host[0] && cfg->voice_port > 0) {
            if (strcmp(ticket, last_ticket)) {
                g_dll.set_account(friends_account_id(cfg->name));
                g_dll.connect(host, cfg->voice_port, ticket);
                memcpy(last_ticket, ticket, sizeof last_ticket);
            }
        } else if (last_ticket[0]) {
            g_dll.disconnect();
            last_ticket[0] = 0;
        }

        // the devices this process sees, for the launcher's settings pane: only while the voice engine already runs in
        // a friend room's voice room (its devices are open then anyway), first when it starts and every 30 s after;
        // never in the menus, a matchmade lobby or single player
        uint64_t now = plat_ms();
        if (online && voice_active() && (now - devices_at > 30000 || !devices_at)) {
            devices_at = now;
            static char devices[8192];
            if (g_dll.devices_json(devices, sizeof devices) > 0 && strcmp(devices, last_devices)) {
                int ps = launcher_request_json("POST", "/local/v1/voice/devices", devices, buf, sizeof buf, &body);
                if (ps == 204 || ps == 200) memcpy(last_devices, devices, sizeof last_devices);
                mkwmp_log("voice: devices sent to the launcher (HTTP %d)", ps);
            }
        }
        if (online && voicefx_configured() && s.enabled) {
            const uint64_t until = plat_ms() + 2000;
            do {
                voicefx_step();
                plat_sleep_ms(10);
            } while (plat_ms() < until && voice_player_serial() == player);
        } else {
            if (voicefx_configured()) voicefx_deactivate();
            plat_sleep_ms(2000);
        }
    }
}

void voice_online(const char *lobby_host) {
    const MkwmpConfig *cfg = mkwmp_config();
    plat_lock(&g_lock);
    g_online = 1;   // also drives the Room ID poll, which does not need voice
    atomic_store(&g_fx_online, 1);
    static int room;
    if (!room) room = plat_thread_start(room_thread, NULL);
    if (cfg->voice_port <= 0) { plat_unlock(&g_lock); return; }
    int ok = load_dll();
    if (ok) {
        snprintf(g_host, sizeof g_host, "%s", lobby_host && *lobby_host ? lobby_host : cfg->host);
        if (!g_thread) g_thread = plat_thread_start(voice_thread, NULL);
        mkwmp_event("voice: online (relay %s:%d)", g_host, cfg->voice_port);
    }
    plat_unlock(&g_lock);
}

void voice_offline(void) {
    plat_lock(&g_lock);
    if (g_online) mkwmp_event("voice: offline");
    g_online = 0;
    atomic_store(&g_fx_online, 0);
    plat_unlock(&g_lock);
}

void voice_shutdown(void) {
    voice_offline();
    // at once, not at the voice thread's next pass: the relay is left and the engine (microphone, output) stops
    if (g_dll.dll && g_dll.disconnect) g_dll.disconnect();
}

int voice_is_muted(uint64_t account) {
    plat_lock_shared(&g_lock);
    int m = find_mute(account) >= 0;
    plat_unlock_shared(&g_lock);
    return m;
}

int voice_is_online(void) {
    plat_lock_shared(&g_lock);
    int online = g_online;
    plat_unlock_shared(&g_lock);
    return online;
}

int voice_room_api(void) {
    plat_lock_shared(&g_lock);
    int api = g_dll.dll ? g_dll.room_api : -1;
    plat_unlock_shared(&g_lock);
    return api;
}

int voice_enabled(void) {
    plat_lock_shared(&g_lock);
    int on = g_settings.enabled;
    plat_unlock_shared(&g_lock);
    return on;
}

void voice_room_mode(int on) {
    if (voice_room_api() >= 1) g_dll.room_mode(on);
}

void voice_room_camera(int on) {
    if (voice_room_api() >= 1) g_dll.room_camera(on);
}

void voice_video_subscribe(const uint64_t *accounts, int count) {
    if (voice_room_api() >= 1) g_dll.video_subscribe(accounts, count);
}

// (the game's thread, every frame sent: g_dll is written once, before its handle, so no lock here)
int voice_video_send(const uint8_t *jpeg, int len, uint32_t ts_ms) {
    return g_dll.dll && g_dll.room_api >= 1 ? g_dll.video_send(jpeg, len, ts_ms) : 0;
}

void voice_video_receiver(mkwmp_voice_video_fn fn, void *user) {
    if (voice_room_api() >= 1) g_dll.video_receiver(fn, user);
}

int voice_room_state(mkwmp_voice_room *out) {
    memset(out, 0, sizeof *out);
    return voice_room_api() >= 1 ? g_dll.room_state(out) : 0;
}

int voice_active(void) {
    return g_dll.status && (g_dll.status() & (MKWMP_VOICE_SUBSCRIBED | MKWMP_VOICE_RUNNING)) == (MKWMP_VOICE_SUBSCRIBED | MKWMP_VOICE_RUNNING);
}

int voice_fx_api(void) {
    return atomic_load_explicit(&g_fx_api, memory_order_acquire);
}

void voice_fx_send(const mkwmp_voice_fx_state *state) {
    if (voice_fx_api() && state) g_dll.fx(state);
}

void voice_fx_hearing(int proximity, int range) {
    if (voice_fx_api()) g_dll.fx_hearing(proximity, range);
}

uint64_t voice_fx_room(void) {
    mkwmp_voice_room room = {0};
    if (!voice_fx_api() || !atomic_load(&g_fx_online) ||
        g_dll.room_api < MKWMP_VOICE_ROOM_API || !g_dll.room_state(&room))
        return 0;
    return room.relay == 2 ? room.room_id : 0;
}
