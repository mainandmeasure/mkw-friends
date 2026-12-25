// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
// The quick menu's drawing (../quickmenu.h): one small panel at the left with six big rows, a bar while Start is held,
// and the hint shown once. It only shows what quickmenu_view says; units are of a picture 1080 lines high.
#include "internal.h"
#include "kit.h"

#include "../ui/quickmenu.h"

#include <algorithm>
#include <cstdio>
#include <string>

#include "imgui.h"

namespace mkwmp::ov {
namespace {

constexpr uint32_t kPanel = 0xF0141824, kText = 0xFFFFFFFF, kSoft = 0xFFB4BCCC, kPick = 0xFFFFD21E, kInk = 0xFF16181F, kGood = 0xFF35C759,
                   kIdle = 0xFF5A6274;
constexpr float kWide = 640, kLeft = 64, kPadding = 24, kRowHigh = 88, kStep = 96, kHead = 84, kFootHigh = 62;

float g_in = 0; // 0 away .. 1 there

struct Pen {
    ImDrawList *dl;
    float s, alpha, x, y; // x, y: the panel's corner, pixels
    ImVec2 At(float px, float py) const { return ImVec2(x + px * s, y + py * s); }
    void Box(float x0, float y0, float x1, float y1, uint32_t colour, float round) const {
        dl->AddRectFilled(At(x0, y0), At(x1, y1), Col(colour, alpha), round * s);
    }
    float Wide(const char *text, float em, Weight w) const { return Measure(FontFor(w, em), em, s, text).x / s; }
    // the text's middle line at py; it is cut at `most` units
    void Text(const char *text, float px, float py, float em, uint32_t colour, Weight w = Weight::Bold, float most = 0) const {
        ImFont *font = FontFor(w, em);
        NoteGlyphs(font, text);
        std::string cut;
        if (most > 0) cut = Trim(font, Px(em, s), text, most * s), text = cut.c_str();
        dl->AddText(font, Px(em, s), At(px, py - em * kLine / 2), Col(colour, alpha), text);
    }
};

void Switch(const Pen &p, float right, float mid, bool on) {
    p.Box(right - 84, mid - 22, right, mid + 22, on ? kGood : kIdle, 22);
    p.dl->AddCircleFilled(p.At(on ? right - 22 : right - 62, mid), 17 * p.s, Col(kText, p.alpha), 32);
}

// "Hold Start": a pill at the bottom, filled as the two seconds pass.
void Pill(const Pen &whole, const QmView &v, float width, float height) {
    const float s = whole.s, em = 30, wide = whole.Wide(v.hint, em, Weight::SemiBold) + 72;
    Pen p{whole.dl, s, 1, width / 2 - wide * s / 2, height - 150 * s};
    p.Box(0, 0, wide, 72, kPanel, 36);
    p.Text(v.hint, 36, v.held >= QM_SHOW_MS ? 30 : 36, em, kText, Weight::SemiBold);
    if (v.held >= QM_SHOW_MS) {
        const float done = std::clamp(static_cast<float>(v.held - QM_SHOW_MS) / static_cast<float>(QM_HOLD_MS - QM_SHOW_MS), 0.0f, 1.0f);
        p.Box(36, 54, wide - 36, 62, kIdle, 4);
        if (done > 0.02f) p.Box(36, 54, 36 + (wide - 72) * done, 62, kPick, 4);
    }
}

// One line of news at the bottom: "Joining Ana..."
void News(const Pen &whole, const QmView &v, float width, float height) {
    const float s = whole.s, em = 32, wide = std::min(whole.Wide(v.news, em, Weight::SemiBold) + 80, width / s - 80);
    Pen p{whole.dl, s, 1, width / 2 - wide * s / 2, height - 160 * s};
    p.Box(0, 0, wide, 76, kPanel, 38);
    p.Text(v.news, 40, 38, em, kText, Weight::SemiBold, wide - 80);
}

// "Ana invites you to race": at the top, with the two answers and the time that is left.
void Ask(const Pen &whole, const QmView &v, float width) {
    constexpr float kAskWide = 860, kAskHigh = 208, kGap = 20, kButton = (kAskWide - 2 * 28 - kGap) / 2;
    const float s = whole.s;
    Pen p{whole.dl, s, 1, width / 2 - kAskWide * s / 2, 48 * s};
    p.Box(0, 0, kAskWide, kAskHigh, kPanel, 28);
    const char *title = v.asks;
    const float em = 40, wide = std::min(p.Wide(title, em, Weight::SemiBold), kAskWide - 64);
    p.Text(title, (kAskWide - wide) / 2, 50, em, kText, Weight::SemiBold, kAskWide - 60);
    for (int i = 0; i < 2; ++i) {
        const char *word = i ? v.decline : v.join;
        const float x = 28 + static_cast<float>(i) * (kButton + kGap), mid = 134, text = p.Wide(word, 34, Weight::SemiBold);
        const uint32_t ink = i ? kText : kInk;
        p.Box(x, 96, x + kButton, 172, i ? kIdle : kPick, 20);
        const float left = x + (kButton - text - 48) / 2, top = i ? mid + 9 : mid - 9;   // the D-pad's arrow
        const ImVec2 a = p.At(left, mid + (i ? -9.0f : 9.0f)), b = p.At(left + 28, mid + (i ? -9.0f : 9.0f)), c = p.At(left + 14, top);
        p.dl->AddTriangleFilled(a, b, c, Col(ink, 1));
        p.Text(word, left + 48, mid, 34, ink, Weight::SemiBold);
    }
    const float done = v.whole > 0 ? std::clamp(static_cast<float>(v.left) / static_cast<float>(v.whole), 0.0f, 1.0f) : 0;
    p.Box(28, 186, kAskWide - 28, 192, kIdle, 3);
    if (done > 0.02f) p.Box(28, 186, 28 + (kAskWide - 56) * done, 192, kPick, 3);
}

} // namespace

bool DrawQuick(float width, float height, float dt) {
    static QmView v, shown; // the present thread's; shown: what fades out
    quickmenu_view(&v);
    if (v.open) shown = v;
    g_in = std::clamp(g_in + (v.open ? dt : -dt) / 0.12f, 0.0f, 1.0f);
    const float s = height / 1080.0f;
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    if (!v.open && (v.held >= QM_SHOW_MS || v.teach)) Pill(Pen{dl, s, 1, 0, 0}, v, width, height);
    if (v.offer) Ask(Pen{dl, s, 1, 0, 0}, v, width);
    if (v.news[0] && v.held < QM_SHOW_MS && (v.open || !v.teach)) News(Pen{dl, s, 1, 0, 0}, v, width, height);
    if (g_in <= 0) return v.open || v.held >= QM_SHOW_MS || v.teach || v.offer || v.news[0];

    const QmView &q = shown;
    const float high = kHead + static_cast<float>(QM_ROWS) * kStep + kFootHigh, ease = 1 - (1 - g_in) * (1 - g_in);
    Pen p{dl, s, ease, (kLeft - 40 * (1 - ease)) * s, (height - high * s) / 2};
    p.Box(0, 0, kWide, high, kPanel, 28);
    const bool people = q.rows.people != 0;
    p.Text(people ? q.label[QM_PEOPLE] : q.title, kPadding + 8, kHead / 2 + 4, 42, kText, Weight::SemiBold);

    static const char *const icons[QM_ROWS] = {"mic", "settings", "volume", "smile", "headset", "friends"};
    const float right = kWide - kPadding - 16;
    for (int i = 0; i < QM_ROWS; ++i) {
        const float top = kHead + static_cast<float>(i) * kStep, mid = top + kRowHigh / 2;
        const int f = q.rows.first + i;
        if (people && (f >= q.now.friends || f >= QM_FRIENDS)) {
            if (i == 0) p.Text(q.nobody, kPadding + 16, mid, 34, kSoft, Weight::SemiBold);
            break;
        }
        const bool picked = people ? f == q.rows.person : i == q.rows.at;
        const uint32_t ink = picked ? kInk : kText, soft = picked ? kInk : kSoft;
        if (picked) p.Box(12, top, kWide - 12, top + kRowHigh, kPick, 20);
        const char *icon = people ? "user" : i == QM_MIC && !q.now.mic ? "micOff" : icons[i];
        DrawIcon(dl, icon, p.At(kPadding + 8, mid - 22), 44 * s, Col(ink, p.alpha), 2.2f);
        const float left = kPadding + 72;
        if (people) {
            p.Text(q.friends[f].name, left, mid - 17, 34, ink, Weight::SemiBold, right - left);
            p.Text(q.friends[f].line, left, mid + 20, 24, soft, Weight::SemiBold, right - left);
            continue;
        }
        if (i == QM_DEVICE) {
            p.Text(q.label[i], left, mid - 17, 34, ink, Weight::SemiBold);
            p.Text(q.mic, left, mid + 20, 24, soft, Weight::SemiBold, right - 44 - left);
            if (q.now.mics > 1) DrawIcon(dl, "chevronRight", p.At(right - 36, mid - 18), 36 * s, Col(ink, p.alpha), 2.4f);
            continue;
        }
        if (i == QM_PEOPLE) {
            p.Text(q.label[i], left, mid - 17, 34, ink, Weight::SemiBold);
            p.Text(q.now.race ? q.later : q.who_text, left, mid + 20, 24, soft, Weight::SemiBold);
            if (!q.now.race) DrawIcon(dl, "chevronRight", p.At(right - 36, mid - 18), 36 * s, Col(ink, p.alpha), 2.4f);
            continue;
        }
        p.Text(q.label[i], left, mid, 34, ink, Weight::SemiBold, 340);
        if (i == QM_VOLUME) {
            for (int b = 1; b < q.now.volumes; ++b) {
                const float x = right - static_cast<float>(q.now.volumes - b) * 26 + 8, tall = 18 + 7 * static_cast<float>(b);
                p.Box(x, mid + 22 - tall, x + 18, mid + 22, b <= q.now.volume ? (picked ? kInk : kGood) : (picked ? 0x50141824 : kIdle), 5);
            }
        } else if (i == QM_HEAR) {
            const char *word = q.now.near_me ? q.near_me : q.always;
            const float w = p.Wide(word, 30, Weight::SemiBold);
            p.Text(word, right - w, mid, 30, ink, Weight::SemiBold);
        } else {
            if (i == QM_MIC && q.now.mic && q.level >= 0) { // it moves when the player talks
                static float loud;
                loud = std::max(static_cast<float>(q.level), loud - dt * 160);
                for (int b = 0; b < 5; ++b) {
                    const float x = right - 200 + static_cast<float>(b) * 18, tall = 14 + 6 * static_cast<float>(b);
                    p.Box(x, mid - tall / 2, x + 11, mid + tall / 2, loud > 3 + 14 * static_cast<float>(b) ? (picked ? kInk : kGood) : (picked ? 0x50141824 : kIdle), 4);
                }
            }
            Switch(p, right, mid, i == QM_MIC ? q.now.mic : q.now.funny);
        }
    }
    const char *foot = people ? q.foot_people : q.now.race ? q.foot_race : q.foot;
    p.Text(foot, kPadding + 8, high - kFootHigh / 2 - 2, 24, kSoft, Weight::SemiBold, kWide - 2 * kPadding - 16);
    return true;
}

} // namespace mkwmp::ov
