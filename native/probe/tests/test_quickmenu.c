// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
// The quick menu's rules (src/quickmenu.c, its pure part): Start held, what the game reads meanwhile, and the five rows.
#define QUICKMENU_TEST
#include "../src/ui/quickmenu.c"
#define ROOMWALK_TEST
#include "../src/roomwalk.c"

#include <stdio.h>

static int fails;
#define CHECK(x) ((x) ? (void)0 : (void)(fails++, printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x)))
static QmGate g;
static uint64_t t = 1000;
static QmPad out;
static int go(uint64_t buttons, int ms, int race) {   // one reading, ms after the last
    t += (uint64_t)ms;
    out = (QmPad){.buttons = buttons, .lx = race ? 20000 : 0};
    return qm_gate(&g, &out, t, 1, race);
}
#define PLUS BIT(MKW_PAD_PLUS)
#define A BIT(MKW_PAD_A)

int main(void) {
    // a short Start reaches the game on its release, for a moment
    go(PLUS, 8, 0), CHECK(!out.buttons);
    go(PLUS | A, 300, 0), CHECK(out.buttons == A);
    go(0, 8, 0), CHECK(out.buttons == PLUS);
    go(0, 40, 0), CHECK(out.buttons == PLUS);
    go(0, 40, 0), CHECK(!out.buttons);
    // Minus and Plus stay the runtime's own shortcut, whichever came first
    go(PLUS | BIT(MKW_PAD_MINUS), 8, 0), CHECK(out.buttons == (PLUS | BIT(MKW_PAD_MINUS)));
    go(PLUS | BIT(MKW_PAD_MINUS), 5000, 0), CHECK(!g.open && out.buttons);
    go(0, 8, 0), CHECK(!out.buttons);
    go(PLUS, 8, 0), go(PLUS | BIT(MKW_PAD_MINUS), 50, 0), CHECK(out.buttons == (PLUS | BIT(MKW_PAD_MINUS)));
    go(0, 8, 0), CHECK(!out.buttons);
    // two seconds open it; the release and what follows never reach the game
    go(PLUS, 8, 0), go(PLUS, 1990, 0), CHECK(!g.open && qm_held(&g, t) == 1990);
    go(PLUS, 20, 0), CHECK(g.open && !out.buttons && !qm_held(&g, t));
    CHECK(go(PLUS, 500, 0) == QM_KEY_NONE && g.open);
    CHECK(go(0, 8, 0) == QM_KEY_NONE && g.open && !out.buttons);
    CHECK(go(BIT(MKW_PAD_DOWN), 8, 0) == QM_KEY_DOWN && !out.buttons);
    CHECK(go(BIT(MKW_PAD_DOWN), 100, 0) == QM_KEY_NONE);
    CHECK(go(BIT(MKW_PAD_DOWN), 300, 0) == QM_KEY_DOWN);
    CHECK(go(A, 8, 0) == QM_KEY_YES && !out.buttons);
    // Start closes it, and holding on does not open it again
    go(0, 8, 0);
    CHECK(go(PLUS, 8, 0) == QM_KEY_CLOSE && !g.open && !out.buttons);
    go(PLUS, 3000, 0), CHECK(!g.open && !out.buttons);
    go(PLUS | A, 8, 0), CHECK(out.buttons == A);    // pressed after it closed: the game's at once
    go(0, 8, 0), go(A, 8, 0), CHECK(out.buttons == A);
    // B closes it (the caller's), and that B is not the game's; a stick held then rests first, but never into a race
    go(0, 8, 0), go(PLUS, 8, 0), go(PLUS, 2010, 0), go(0, 8, 0);
    CHECK(go(BIT(MKW_PAD_B), 8, 0) == QM_KEY_BACK), g.open = 0;
    go(BIT(MKW_PAD_B) | A, 8, 0), CHECK(out.buttons == A);
    g.idle = 1, out = (QmPad){.lx = 20000}, qm_gate(&g, &out, t += 8, 1, 0), CHECK(!out.lx && g.idle);
    out = (QmPad){.lx = 20000, .buttons = A}, qm_gate(&g, &out, t += 8, 1, 1), CHECK(out.lx == 20000 && out.buttons == A && !g.idle);
    // a direction held since before it opened chooses nothing, a button pressed right after it opened does
    go(0, 8, 0), go(PLUS | BIT(MKW_PAD_RIGHT), 8, 0), go(PLUS | BIT(MKW_PAD_RIGHT), 2010, 0), CHECK(g.open);
    CHECK(go(PLUS | BIT(MKW_PAD_RIGHT), 1500, 0) == QM_KEY_NONE);
    CHECK(go(PLUS | A, 8, 0) == QM_KEY_YES);
    go(0, 8, 0), go(PLUS, 8, 0), CHECK(!g.open);
    // in a race the kart goes on: only the arrows and Start are the menu's
    go(0, 8, 1), go(PLUS | A, 8, 1), go(PLUS | A, 2000, 1), CHECK(g.open && out.buttons == A && out.lx == 20000);
    CHECK(go(A, 8, 1) == QM_KEY_NONE && out.buttons == A);                      // the stick steers, it does not choose
    CHECK(go(A | BIT(MKW_PAD_RIGHT), 8, 1) == QM_KEY_RIGHT && out.buttons == A);
    CHECK(go(A | PLUS, 8, 1) == QM_KEY_CLOSE && out.buttons == A && out.lx == 20000);
    go(A | PLUS, 8, 1), CHECK(out.buttons == A);
    go(A, 8, 1), CHECK(out.buttons == A);
    // it cannot be shown: every button is the game's
    out = (QmPad){.buttons = PLUS};
    qm_gate(&g, &out, t + 9000, 0, 0), CHECK(out.buttons == PLUS && !g.open);

    QmRows r = {0};
    QmNow n = {.mic = 1, .volume = 4, .volumes = 5, .funny = 1, .near_me = 1, .friends = 8, .mics = 3};
    QmDo d = qm_press(&r, &n, QM_KEY_YES);
    CHECK(d.row == QM_MIC && d.value == 0);
    CHECK(qm_press(&r, &n, QM_KEY_RIGHT).row == -1);         // on already
    CHECK(qm_press(&r, &n, QM_KEY_LEFT).row == QM_MIC);
    qm_press(&r, &n, QM_KEY_UP), CHECK(r.at == 0);
    qm_press(&r, &n, QM_KEY_DOWN);                           // the microphones go round, both ways
    d = qm_press(&r, &n, QM_KEY_RIGHT), CHECK(d.row == QM_DEVICE && d.value == 1);
    d = qm_press(&r, &n, QM_KEY_LEFT), CHECK(d.row == QM_DEVICE && d.value == 2);
    n.mic_at = 2, d = qm_press(&r, &n, QM_KEY_YES), CHECK(d.row == QM_DEVICE && d.value == 0);
    n.mics = 0, d = qm_press(&r, &n, QM_KEY_YES), CHECK(d.row == -1);
    qm_press(&r, &n, QM_KEY_DOWN);
    CHECK(qm_press(&r, &n, QM_KEY_RIGHT).row == -1);         // the loudest
    d = qm_press(&r, &n, QM_KEY_LEFT), CHECK(d.row == QM_VOLUME && d.value == 3);
    qm_press(&r, &n, QM_KEY_DOWN), d = qm_press(&r, &n, QM_KEY_LEFT), CHECK(d.row == QM_FUNNY && d.value == 0);
    qm_press(&r, &n, QM_KEY_DOWN), d = qm_press(&r, &n, QM_KEY_RIGHT), CHECK(d.row == QM_HEAR && d.value == 0);
    qm_press(&r, &n, QM_KEY_DOWN), qm_press(&r, &n, QM_KEY_DOWN), CHECK(r.at == QM_PEOPLE);
    n.race = 1, qm_press(&r, &n, QM_KEY_YES), CHECK(!r.people);
    n.race = 0, qm_press(&r, &n, QM_KEY_YES), CHECK(r.people);
    for (int i = 0; i < 10; i++) qm_press(&r, &n, QM_KEY_DOWN);
    CHECK(r.person == 7 && r.first == 2);
    d = qm_press(&r, &n, QM_KEY_YES), CHECK(d.row == QM_PEOPLE && d.value == 7);
    n.friends = 0, d = qm_press(&r, &n, QM_KEY_YES), CHECK(d.row == -1 && r.person == 0);
    CHECK(!qm_press(&r, &n, QM_KEY_BACK).close && !r.people);
    CHECK(qm_press(&r, &n, QM_KEY_BACK).close && qm_press(&r, &n, QM_KEY_CLOSE).close);
    // "Ana invites you": up is yes and down is no, once, and neither is the game's until it is up again
    {
        QmAsk a = {0};
        QmPad p;
        uint64_t n = 5000;
#define ASK(b, ms, on) (n += (ms), p = (QmPad){.buttons = (b)}, qm_ask(&a, &p, n, on))
        const uint64_t up = BIT(MKW_PAD_UP), down = BIT(MKW_PAD_DOWN);
        CHECK(!ASK(up, 8, 0) && p.buttons == up);                 // nothing is asked: the game's
        CHECK(!ASK(up, 8, 1) && p.buttons == up);                 // held as it came: no answer
        CHECK(!ASK(up, 2000, 1) && p.buttons == up);
        CHECK(!ASK(0, 8, 1) && ASK(up | A, 8, 1) == 1 && p.buttons == A);
        CHECK(!ASK(up, 8, 0) && !p.buttons);                      // still down after the answer
        CHECK(!ASK(0, 8, 0) && !ASK(up, 8, 0) && p.buttons == up);
        CHECK(!ASK(0, 8, 0) && !ASK(0, 8, 1) && !ASK(down, 100, 1) && !p.buttons);   // too soon to be meant
        CHECK(!ASK(0, 8, 1) && ASK(down, 700, 1) == -1);
        CHECK(!ASK(down, 8, 1));
        CHECK(!ASK(0, 8, 2) && !ASK(up, 100, 2) && !ASK(0, 8, 2) && ASK(up, 700, 2) == 1);   // another's took its place: read it first
    }
    {
        const uint16_t name[8] = {'T', 'e', 's', 't', 'O', 'n', 'e', 0};
        CHECK(roomwalk_name_is(name, 8, "testone") && !roomwalk_name_is(name, 8, "teston") && !roomwalk_name_is(name, 8, "testones"));
        CHECK(roomwalk_name_is(name, 7, "TestOne") && !roomwalk_name_is(name, 6, "TestOne") && !roomwalk_name_is(name, 8, ""));
        CHECK(roomwalk_toward(0, 2) == 1 && roomwalk_toward(3, 2) == -1 && !roomwalk_toward(2, 2));
    }
    printf(fails ? "%d FAILED\n" : "test_quickmenu: all passed\n", fails);
    return fails != 0;
}
