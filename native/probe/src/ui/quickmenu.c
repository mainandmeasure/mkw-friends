// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
// See quickmenu.h.
#include "quickmenu.h"

#include "../mkw_plugin.h"

#include <string.h>

// ---- pure ----------------------------------------------------------------------------------------------------------
#define BIT(b) (UINT64_C(1) << (b))
#define DPAD (BIT(MKW_PAD_UP) | BIT(MKW_PAD_DOWN) | BIT(MKW_PAD_LEFT) | BIT(MKW_PAD_RIGHT))
enum { STICK = 16000, REST = 8000, FIRST_MS = 380, NEXT_MS = 130 };

static int off(int32_t v) { return v > REST || v < -REST; }

static int dir_of(const QmPad *p, int stick) {
    uint64_t b = p->buttons;
    if (b & BIT(MKW_PAD_UP) || (stick && p->ly > STICK)) return QM_KEY_UP;
    if (b & BIT(MKW_PAD_DOWN) || (stick && p->ly < -STICK)) return QM_KEY_DOWN;
    if (b & BIT(MKW_PAD_LEFT) || (stick && p->lx < -STICK)) return QM_KEY_LEFT;
    if (b & BIT(MKW_PAD_RIGHT) || (stick && p->lx > STICK)) return QM_KEY_RIGHT;
    return QM_KEY_NONE;
}

int qm_held(const QmGate *g, uint64_t now) {
    return g->held && !g->fired && now > g->since ? (int)(now - g->since) : 0;
}

int qm_gate(QmGate *g, QmPad *p, uint64_t now, int ready, int race) {
    const uint64_t plus = BIT(MKW_PAD_PLUS), minus = BIT(MKW_PAD_MINUS), in = p->buttons;
    int key = QM_KEY_NONE;
    if (!ready) {
        memset(g, 0, sizeof *g);
        return key;
    }
    if (g->open) {
        uint64_t down = in & ~g->was;
        g->was = in;
        int dir = dir_of(p, !race);
        if (down & plus) key = QM_KEY_CLOSE;
        else if (!race && down & BIT(MKW_PAD_B)) key = QM_KEY_BACK;
        else if (!race && down & BIT(MKW_PAD_A)) key = QM_KEY_YES;
        else if (dir != g->dir) key = dir, g->repeat_at = now + FIRST_MS;
        else if (dir && now >= g->repeat_at) key = dir, g->repeat_at = now + NEXT_MS;
        g->dir = dir;
        if (key == QM_KEY_CLOSE) g->open = 0;
    }
    if (!(in & plus)) {
        if (g->held && !g->fired && !g->with) g->replay_until = now + QM_REPLAY_MS;   // a normal press, late
        g->held = g->fired = g->with = 0;
    } else if (!g->held) {
        g->held = 1;
        g->since = now;
        g->with = (in & minus) != 0;
        g->fired = g->open || key == QM_KEY_CLOSE;   // (the press that closes it does not open it again)
    } else if (!g->fired && !g->with) {
        if (in & minus) g->with = 1;
        else if (now - g->since >= QM_HOLD_MS) {
            g->fired = g->open = 1;
            g->was = in, g->dir = dir_of(p, !race), g->repeat_at = UINT64_MAX;   // what is held as it opens is no press
        }
    }
    if (g->open || key) {        // open, or closed by this very press: the menu's buttons are not the game's
        g->replay_until = 0;
        g->idle = !race;
        g->eat = in & (race ? DPAD | plus : ~UINT64_C(0));   // (a button of the menu's is not the game's until it is up)
        if (race) p->buttons &= ~(DPAD | plus);
        else memset(p, 0, sizeof *p);
        return key;
    }
    if (g->idle && !race && (off(p->lx) || off(p->ly) || off(p->rx) || off(p->ry))) p->lx = p->ly = p->rx = p->ry = 0;
    else g->idle = 0;
    g->eat &= in;
    p->buttons &= ~g->eat;
    if (!g->with) {
        p->buttons &= ~plus;
        if (!g->held && now < g->replay_until) p->buttons |= plus;
    }
    return key;
}

int qm_ask(QmAsk *a, QmPad *p, uint64_t now, int asked) {
    const uint64_t yes = BIT(MKW_PAD_UP), no = BIT(MKW_PAD_DOWN), in = p->buttons;
    int answer = 0;
    if (asked) {
        if (a->on != asked) a->on = asked, a->since = now, a->was = in;
        const uint64_t down = in & ~a->was;
        if (now - a->since >= QM_ASK_MS) answer = down & yes ? 1 : down & no ? -1 : 0;
        a->eat |= down & (yes | no);
    } else a->on = 0;
    a->was = in;
    a->eat &= in;                // (not the game's until it is up)
    p->buttons &= ~a->eat;
    return answer;
}

static int clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

QmDo qm_press(QmRows *r, const QmNow *now, int key) {
    QmDo d = {-1, 0, 0};
    if (key == QM_KEY_CLOSE) {
        d.close = 1;
        return d;
    }
    if (now->race) r->people = 0;
    if (r->people) {
        r->person = clamp(r->person, 0, now->friends > 0 ? now->friends - 1 : 0);
        if (key == QM_KEY_BACK || key == QM_KEY_LEFT) r->people = 0;
        else if (key == QM_KEY_UP && r->person > 0) r->person--;
        else if (key == QM_KEY_DOWN && r->person < now->friends - 1) r->person++;
        else if (key == QM_KEY_YES && now->friends > 0) d.row = QM_PEOPLE, d.value = r->person;
        r->first = clamp(r->first, r->person - QM_SEEN + 1 > 0 ? r->person - QM_SEEN + 1 : 0, r->person);
        return d;
    }
    if (key == QM_KEY_BACK) d.close = 1;
    else if (key == QM_KEY_UP) r->at = clamp(r->at - 1, 0, QM_ROWS - 1);
    else if (key == QM_KEY_DOWN) r->at = clamp(r->at + 1, 0, QM_ROWS - 1);
    else if (key == QM_KEY_LEFT || key == QM_KEY_RIGHT || key == QM_KEY_YES) {
        if (r->at == QM_PEOPLE) {
            if (key != QM_KEY_LEFT && !now->race) r->people = 1, r->person = r->first = 0;
        } else if (r->at == QM_DEVICE) {
            if (now->mics > 1) d.row = QM_DEVICE, d.value = (now->mic_at + (key == QM_KEY_LEFT ? now->mics - 1 : 1)) % now->mics;
        } else if (r->at == QM_VOLUME) {
            int v = clamp(now->volume + (key == QM_KEY_RIGHT) - (key == QM_KEY_LEFT), 0, now->volumes - 1);
            if (v != now->volume) d.row = QM_VOLUME, d.value = v;
        } else {
            int is = r->at == QM_MIC ? now->mic : r->at == QM_FUNNY ? now->funny : now->near_me;
            // (Hear Friends has its two words side by side: left is "Near me")
            int to = key == QM_KEY_YES ? !is : (key == QM_KEY_RIGHT) != (r->at == QM_HEAR);
            if (to != is) d.row = r->at, d.value = to;
        }
    }
    return d;
}

#ifndef QUICKMENU_TEST

#include "../ingame.h"
#include "../log.h"
#include "../online/appbridge.h"
#include "../online/voicedev.h"
#include "../plat.h"
#include "../roomwalk.h"
#include "../setmenu.h"
#include "../voice.h"
#include "../voicefx.h"
#include "invites.h"
#include "page_voice.h"
#include "strings.h"

#include <stdio.h>

static PlatLock g_lock = PLAT_LOCK_INIT;   // the gate, the rows, who was invited
static const MkwPluginApi *g_api;
static int (*g_racing)(void);
static QmGate g_gate;
static QmAsk g_ask;
static QmRows g_rows;
static char g_sent[8][17];
static int g_nsent;
static char g_who[17];                     // the friend who is shown as chosen: the list changes under the menu
static int g_taught = -1;
static uint64_t g_teach_until;

static int racing(void) { return g_racing && g_racing(); }

static int was_sent(const char *id) {
    for (int i = 0; i < g_nsent; i++)
        if (!strcmp(g_sent[i], id)) return 1;
    return 0;
}

// The friends who can be reached, those in the Friends app (never the whole list: nobody invites who is away).
static int people(const AppbridgeView *v, int *index) {
    int n = 0;
    for (int i = 0; v->app && i < v->n && n < QM_FRIENDS; i++)
        if (v->friends[i].reachable) index[n++] = i;
    return n;
}

// The chosen friend stays the chosen one when others come and go. 0: that one is gone, and another is shown. (g_lock)
static int follow(const AppbridgeView *v, const int *index, int n) {
    if (!g_rows.people) return 1;
    int at = -1;
    for (int i = 0; i < n && at < 0; i++)
        if (!strcmp(v->friends[index[i]].id, g_who)) at = i;
    int same = at >= 0 || !g_who[0];
    g_rows.person = at >= 0 ? at : clamp(g_rows.person, 0, n > 0 ? n - 1 : 0);
    g_rows.first = clamp(g_rows.first, g_rows.person - QM_SEEN + 1 > 0 ? g_rows.person - QM_SEEN + 1 : 0, g_rows.person);
    snprintf(g_who, sizeof g_who, "%s", n > 0 ? v->friends[index[g_rows.person]].id : "");
    return same;
}

// That friend in the voice room here: 1, and *account is theirs.
static int in_voice(const VoiceRoom *room, const AppFriend *f, uint64_t *account) {
    *account = f->tag[0] ? voicedev_account_of(f->tag) : 0;
    for (int i = 0; *account && room->running && i < room->n; i++)
        if (!room->peer[i].self && room->peer[i].account == *account) return 1;
    return 0;
}

static void now_of(QmNow *now, int friends) {
    int on, volume, funny, near_me;
    setmenu_voice_get(&on, &volume);
    page_voice_quick_get(&funny, &near_me);
    *now = (QmNow){.mic = on && !voice_mic_is_muted(), .volume = setmenu_volume_count() - 1 - setmenu_volume_index(volume),
                   .volumes = setmenu_volume_count(),
                   .funny = funny, .near_me = near_me, .race = racing(), .friends = friends};
    now->mics = page_voice_quick_mics(&now->mic_at);
}

void quickmenu_view(QmView *o) {
    static AppbridgeView v;      // the present thread's
    int index[QM_FRIENDS];
    memset(o, 0, sizeof *o);
    uint64_t now = plat_ms();
    plat_lock(&g_lock);
    o->open = g_gate.open, o->held = qm_held(&g_gate, now), o->rows = g_rows, o->teach = now < g_teach_until;
    plat_unlock(&g_lock);
    o->hint = TR("quick.hint", "Hold Start (+): mic and friends");
    static InvitesShow one;
    if (mkwmp_invites_show(&one)) {
        o->offer = one.offer && !o->open, o->left = one.left, o->whole = one.whole, o->join = one.join, o->decline = one.decline;
        memcpy(o->asks, one.title, sizeof o->asks), memcpy(o->news, one.note, sizeof o->news);
    }
    if (!o->open) return;
    appbridge_view(&v);
    int n = people(&v, index);
    now_of(&o->now, n);
    o->title = TR("quick.title", "Friends");
    o->label[QM_MIC] = TR("quick.mic", "My Mic");
    o->label[QM_DEVICE] = TR("voice.microphone", "Microphone");
    if (o->now.mics) page_voice_mic_name(o->now.mic_at, o->mic, sizeof o->mic);
    else snprintf(o->mic, sizeof o->mic, "%s", TR("quick.no_mic", "none found"));
    static VoiceRoom room;
    voicedev_room(&room);
    o->level = room.running && o->now.mic && !room.listen_only ? voicedev_test_level() : -1;
    o->label[QM_VOLUME] = TR("voice.menu_volume", "Friends' Volume");
    o->label[QM_FUNNY] = TR("quick.funny", "Funny Voices");
    o->label[QM_HEAR] = TR("quick.hear", "Hear Friends");
    o->label[QM_PEOPLE] = TR("quick.people", "Play Together");
    o->near_me = TR("quick.near", "Near me"), o->always = TR("quick.always", "Always");
    o->on = TR("quick.on", "On"), o->off = TR("quick.off", "Off");
    o->later = TR("quick.later", "after this race");
    o->nobody = TR("quick.nobody", "Nobody is online yet");
    o->foot = TR("quick.foot", "Start (+) closes this");
    o->foot_race = TR("quick.foot_race", "Use the arrows. Start (+) closes this");
    o->foot_people = o->foot;
    if (n) snprintf(o->who_text, sizeof o->who_text, TR("quick.online", "%d online"), n);
    else snprintf(o->who_text, sizeof o->who_text, "%s", TR("quick.none", "nobody online"));
    plat_lock(&g_lock);
    follow(&v, index, n);
    o->rows = g_rows;
    for (int i = 0; i < n; i++) {
        const AppFriend *f = &v.friends[index[i]];
        uint64_t account;
        const int chosen = g_rows.people && g_rows.person == i, asked = !strcmp(v.asked, f->id) ? v.said : APPBRIDGE_NONE;
        o->friends[i].here = in_voice(&room, f, &account);
        o->friends[i].muted = o->friends[i].here && voicedev_is_muted(account);
        snprintf(o->friends[i].name, sizeof o->friends[i].name, "%s", f->name);
        const int does = chosen ? mkwmp_invites_does(f, v.in_room) : INVITES_DO_NOTHING;
        const char *line = o->friends[i].muted ? chosen ? TR("quick.unmute", "Muted. A: hear them") : TR("voice.muted", "Muted")
                         : o->friends[i].here ? chosen ? TR("quick.mute", "Here with you. A: mute") : TR("quick.here", "Here with you")
                         : asked == APPBRIDGE_ASKING ? TR("invite.asking", "Inviting...")
                         : asked == APPBRIDGE_NOANSWER ? TR("invite.noanswer", "No answer. Try again.")
                         : asked == APPBRIDGE_OLD ? TR("invite.old", "Needs a newer Friends app")
                         : asked == APPBRIDGE_REFUSED ? TR("invite.refused", "Not possible now")
                         : was_sent(f->id) ? TR("quick.invited", "Invited!")
                         : does == INVITES_DO_JOIN ? TR("quick.hop", "Press A to hop in")
                         : does ? TR("quick.press", "Press A to invite")
                         : f->room ? TR("invite.in_room", "In a private room")
                         : f->kart ? TR("invite.in_kart", "Playing now") : TR("quick.is_online", "Online");
        snprintf(o->friends[i].line, sizeof o->friends[i].line, "%s", line);
    }
    plat_unlock(&g_lock);
}

static void act(const QmDo *d, const AppbridgeView *v, const int *index) {
    if (d->row == QM_MIC) {
        int on, volume;
        setmenu_voice_get(&on, &volume);
        if (d->value && !on) setmenu_voice_set(SETMENU_VOICE, 1, volume);
        voice_mic_mute(!d->value);
    } else if (d->row == QM_VOLUME) setmenu_voice_set(SETMENU_VOLUME, 1, setmenu_volume_percent(setmenu_volume_count() - 1 - d->value));
    else if (d->row == QM_DEVICE) page_voice_quick_mic(d->value);
    else if (d->row == QM_FUNNY) page_voice_quick_set(d->value, -1);
    else if (d->row == QM_HEAR) page_voice_quick_set(-1, d->value);
    else if (d->row == QM_PEOPLE) {
        const AppFriend *f = &v->friends[index[d->value]];
        const char *id = f->id;
        static VoiceRoom room;   // under g_lock
        uint64_t account;
        voicedev_room(&room);
        if (in_voice(&room, f, &account)) {
            voicedev_mute(account, f->name, !voicedev_is_muted(account));
            return;
        }
        if (!v->in_room) {                           // to them, or a room of one's own and the invite then
            if (mkwmp_invites_press(id)) g_gate.open = 0;
            return;
        }
        int failed = !strcmp(v->asked, id) && (v->said == APPBRIDGE_NOANSWER || v->said == APPBRIDGE_REFUSED || v->said == APPBRIDGE_OLD);
        if (failed && was_sent(id)) { appbridge_invite(id); return; }
        if (!was_sent(id) && appbridge_invite(id)) snprintf(g_sent[g_nsent++ % 8], sizeof g_sent[0], "%s", id);
        if (g_nsent > 8) g_nsent = 8;
    }
}

static void quickmenu_filter(MkwPad *pad) {
    static AppbridgeView v;      // under g_lock
    static InvitesShow one;      // the input thread's
    int index[QM_FRIENDS];
    if (!g_api || !pad) return;
    int show = 0, news = mkwmp_invites_show(&one);
    uint64_t now = plat_ms();
    plat_lock(&g_lock);
    int was = g_gate.open;
    QmPad p = {pad->buttons, pad->lx, pad->ly, pad->rx, pad->ry, pad->guide};
    const int answer = qm_ask(&g_ask, &p, now, !g_gate.open && ingame_quick_ready() ? one.offer : 0);
    int key = qm_gate(&g_gate, &p, now, ingame_quick_ready(), racing());
    if (g_gate.open && !was) {
        memset(&g_rows, 0, sizeof g_rows);
        g_nsent = 0;
        voicedev_refresh();                         // which microphones there are now
        g_teach_until = 0;
        if (!g_taught) g_taught = 1, g_api->setting_set("quick_taught", "1");
        mkwmp_log("quick menu: open%s", racing() ? " (in a race)" : "");
    }
    if (key) {
        QmNow q;
        appbridge_view(&v);
        now_of(&q, people(&v, index));
        int same = follow(&v, index, q.friends);
        QmDo d = qm_press(&g_rows, &q, key);
        if (d.row == QM_PEOPLE && !same) d.row = -1;
        if (g_rows.people) snprintf(g_who, sizeof g_who, "%s", q.friends > 0 ? v.friends[index[g_rows.person]].id : "");
        if (d.close) g_gate.open = 0;
        if (d.row >= 0) act(&d, &v, index);
    }
    if (!g_taught && !g_gate.open && !g_teach_until && voice_is_online() && !racing() && ingame_quick_ready())
        g_teach_until = now + 7000;                // once: the first time online, until the menu was opened once
    show = news || g_gate.open || qm_held(&g_gate, now) >= QM_SHOW_MS || now < g_teach_until;
    plat_unlock(&g_lock);
    pad->buttons = p.buttons, pad->lx = p.lx, pad->ly = p.ly, pad->rx = p.rx, pad->ry = p.ry, pad->guide = p.guide;
    if (answer) mkwmp_invites_answer(one.offer, answer > 0);
    roomwalk_pad(pad);
    if (show) ingame_quick_show();
}

void quickmenu_init(const MkwPluginApi *api, int (*is_racing)(void)) {
    char v[8] = "";
    g_racing = is_racing;
    if (!ingame_quick_install(api, mkwmp_log)) return;
    g_taught = api->setting_get("quick_taught", v, sizeof v) && v[0] == '1';
    g_api = api;
    voicefx_pad_first(quickmenu_filter);
    mkwmp_log("quick menu: on (hold Start)");
}

#endif
