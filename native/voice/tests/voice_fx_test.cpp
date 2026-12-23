// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
// The race in the voice (voice_fx.h) by itself: the pitch, the walkie-talkie's life and sound, off the course, and the
// place in the packet, damaged ones included.
#include "voice_fx.h"

#include <cstdio>
#include <vector>

namespace fx = fi::audio::fx;

static int failures = 0;
#define CHECK(cond)                                                                              \
    do {                                                                                         \
        if (!(cond)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } \
    } while (0)

static double Rms(const std::vector<float> &x, size_t from, size_t to) {
    double e = 0;
    for (size_t i = from; i < to; i++) e += static_cast<double>(x[i]) * x[i];
    return std::sqrt(e / static_cast<double>(to - from));
}
// The strength of one frequency in x[from..]
static double Tone(const std::vector<float> &x, size_t from, double hz) {
    double re = 0, im = 0;
    for (size_t i = from; i < x.size(); i++) {
        re += x[i] * std::cos(6.283185307 * hz * static_cast<double>(i) / fx::kRate);
        im += x[i] * std::sin(6.283185307 * hz * static_cast<double>(i) / fx::kRate);
    }
    return 2 * std::sqrt(re * re + im * im) / static_cast<double>(x.size() - from);
}
static std::vector<float> Run(fx::Chain &c, const fx::Want &w, double hz, int blocks, float level = 0.2f) {
    std::vector<float> x(static_cast<size_t>(blocks) * fx::kBlock);
    for (size_t i = 0; i < x.size(); i++) x[i] = level * static_cast<float>(std::sin(6.283185307 * hz * static_cast<double>(i) / fx::kRate));
    for (int b = 0; b < blocks; b++) {
        c.Step(w, true);
        c.Process(&x[static_cast<size_t>(b) * fx::kBlock], fx::kBlock);
    }
    for (const float s : x) CHECK(std::isfinite(s) && std::fabs(s) <= 0.8f);
    return x;
}

static void Pitch() {
    for (const float semitones : {5.0f, -4.0f, 12.0f}) {
        fx::Chain c;
        fx::Want w;
        w.semitones = semitones;
        const std::vector<float> x = Run(c, w, 300.0, 100);
        const double want = 300.0 * std::exp2(semitones / 12.0), hit = [&] { // the strongest near it: the two taps smear a little
            double best = 0;
            for (double f = want - 40; f <= want + 40; f += 2) best = std::max(best, Tone(x, 24000, f));
            return best;
        }();
        std::printf("pitch %+.0f: %.3f near %.0f Hz, %.3f left at 300 Hz\n", semitones, hit, want, Tone(x, 24000, 300.0));
        CHECK(hit > 0.08);
        CHECK(Tone(x, 24000, 300.0) < hit * 0.6);
        CHECK(c.Busy());
    }
    fx::Chain c;
    std::vector<float> x = Run(c, {}, 300.0, 20); // nothing on: the voice as it was
    CHECK(!c.Busy() && !c.Forced() && !c.Blocked());
    for (size_t i = 0; i < x.size(); i++)
        if (std::fabs(x[i] - 0.2f * std::sin(6.283185307 * 300.0 * static_cast<double>(i) / fx::kRate)) > 1e-5) { CHECK(!"untouched"); break; }
    // and back again after an effect
    fx::Want up;
    up.semitones = 5;
    Run(c, up, 300.0, 50);
    x = Run(c, {}, 300.0, 100);
    CHECK(!c.Busy());
    CHECK(std::fabs(Tone(x, 24000, 300.0) - 0.2) < 0.01);
}

static void Walkie() {
    fx::Chain c;
    fx::Want on;
    on.radio = fx::Radio::Manual;
    std::vector<float> low = Run(c, on, 100.0, 60), mid, high;
    CHECK(c.Forced() && c.Now() == fx::Radio::Manual);
    mid = Run(c, on, 1500.0, 60);
    high = Run(c, on, 9000.0, 60);
    const double l = Rms(low, 14400, low.size()), m = Rms(mid, 14400, mid.size()), h = Rms(high, 14400, high.size());
    std::printf("walkie-talkie: 100 Hz %.3f, 1500 Hz %.3f, 9 kHz %.3f\n", l, m, h);
    CHECK(m > 0.1 && l < m / 5 && h < m / 3);
    // let go: the closing click still goes out, then it ends once
    int blocks = 0, ended = 0;
    std::vector<float> block(fx::kBlock, 0.0f);
    double tail = 0;
    for (; blocks < 20; blocks++) {
        c.Step({}, true);
        ended += c.RadioEnded();
        if (!c.Forced()) break;
        std::fill(block.begin(), block.end(), 0.0f);
        c.Process(block.data(), fx::kBlock);
        tail = std::max(tail, Rms(block, 0, block.size()));
    }
    std::printf("walkie-talkie: closed after %d blocks, tail %.3f\n", blocks, tail);
    CHECK(blocks == fx::Chain::kClose && ended == 1 && tail > 0.01);
    c.Step({}, true);
    CHECK(!c.RadioEnded());
    // the opening click, with nobody speaking
    fx::Chain d;
    std::vector<float> open = Run(d, on, 0.0, 6);
    CHECK(Rms(open, 0, 960) > 0.01);
    // keyed again during the closing click: on at once
    d.Step({}, true);
    d.Step(on, true);
    CHECK(d.Forced() && !d.RadioEnded());
}

static void Fall() {
    fx::Chain c;
    fx::Want cut;
    cut.cut = true;
    cut.radio = fx::Radio::Auto; // off the course wins over the walkie-talkie
    int blocks = 0;
    std::vector<float> block(fx::kBlock);
    c.Step({}, true);
    for (; blocks < 50; blocks++) {
        c.Step(cut, blocks < fx::Chain::kCrackle);
        if (c.Blocked()) break;
        for (float &x : block) x = 0.5f;
        c.Process(block.data(), fx::kBlock);
        for (const float x : block) CHECK(std::fabs(x) < 0.05f); // a crackle, none of the voice
    }
    std::printf("off the course: silent after %d blocks\n", blocks);
    CHECK(blocks == fx::Chain::kCrackle && c.Now() == fx::Radio::Off);
    std::fill(block.begin(), block.end(), 0.5f);
    c.Process(block.data(), fx::kBlock);
    for (const float x : block) CHECK(x == 0.0f);
    c.Step({}, false);
    CHECK(!c.Blocked() && !c.Forced());
    fx::Chain quiet; // nobody was speaking: no crackle out of nothing
    quiet.Step(cut, false);
    CHECK(quiet.Blocked() && !quiet.Forced());
}

static void Places() {
    fx::Note n{fx::Radio::Auto, true, true, {-1234.5f, 60.25f, 7.0f}, {-32.5f, 0.01f, 179.99f}}, got;
    std::vector<uint8_t> p = {0x4b, 0x41, static_cast<uint8_t>(fx::kNoteSize + 2), 1, 2, 3, 0, 0}; // code 3, one frame, padded
    const size_t at = p.size();
    p.resize(at + fx::kNoteSize);
    fx::WriteNote(&p[at], n);
    CHECK(fx::ReadNote(p.data(), p.size(), got));
    CHECK(got.radio == fx::Radio::Auto && got.has_kart && got.jumped);
    for (int i = 0; i < 3; i++) CHECK(got.position[i] == n.position[i] && std::fabs(got.velocity[i] - n.velocity[i]) < 0.006f);
    for (size_t i = at; i < p.size(); i++) { // any damaged byte: no note
        std::vector<uint8_t> bad = p;
        bad[i] ^= 0x11;
        CHECK(!fx::ReadNote(bad.data(), bad.size(), got));
    }
    for (size_t size = 0; size < p.size(); size++) CHECK(!fx::ReadNote(p.data(), size, got));
    std::vector<uint8_t> plain = p;
    plain[1] = 0x01; // no padding: those bytes are voice
    CHECK(!fx::ReadNote(plain.data(), plain.size(), got));
    n.position[1] = 2e6f; // no such place in any course
    fx::WriteNote(&p[at], n);
    CHECK(!fx::ReadNote(p.data(), p.size(), got));
    fx::Want w;
    w.has_kart = true;
    w.position[2] = NAN, w.semitones = INFINITY, w.wobble = 9, w.velocity[0] = 1e9f;
    w = fx::Sanitized(w);
    CHECK(!w.has_kart && w.semitones == 0 && w.wobble <= 0.95f && w.velocity[0] == 320.0f);
}

int main() {
    Pitch();
    Walkie();
    Fall();
    Places();
    std::printf("voice_fx_test: %s (%d)\n", failures ? "FAILED" : "ok", failures);
    return failures != 0;
}
