// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Alexandre and contributors. See LICENSE and NOTICE.
// The race in the voice: what a player's own microphone sounds like while things happen to their kart, the
// walkie-talkie, and the kart's place that goes with each packet. Header-only and free of the platform, so the tests
// check it sample by sample.
//
//   - Everything is done to the voice that leaves this PC, before Opus: a listener with an older library hears it too.
//   - The chain only ever changes or silences a voice that may leave the PC. It never opens a microphone: the caller
//     decides whether voice may be sent at all (mute, voice off, no friend room), and that comes first.
//   - The place travels as an extension in the Opus packet's own padding (RFC 6716 section 3.2.5; Opus 1.5's padding
//     extensions, a long one with an id nobody uses). A decoder skips what it does not know, the relay copies the packet
//     as it is: old clients and relays need no change.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace fi::audio::fx {

constexpr int kRate = 48000, kBlock = 480; // 10 ms
constexpr float kTau = 6.28318530717959f;

enum class Radio : uint8_t { Off = 0, Manual = 1, Auto = 2 };

// What the game side asks for now.
struct Want {
    Radio radio = Radio::Off;   // the walkie-talkie: held by the player, or opened by a hit
    bool cut = false;           // off the course: a crackle, then nothing until this ends
    float semitones = 0.0f;     // shrunk: up; mega: down
    float wobble_hz = 0.0f, wobble = 0.0f; // spinning: the level swings `wobble` (0..1) deep
    bool has_kart = false, jumped = false;
    float position[3] = {}, velocity[3] = {}; // the game's units, a second
};

inline Want Sanitized(Want w) {
    auto finite = [](float v) { return std::isfinite(v) ? v : 0.0f; };
    if (w.radio > Radio::Auto) w.radio = Radio::Off;
    w.semitones = std::clamp(finite(w.semitones), -12.0f, 12.0f);
    w.wobble_hz = std::clamp(finite(w.wobble_hz), 0.0f, 30.0f);
    w.wobble = std::clamp(finite(w.wobble), 0.0f, 0.95f);
    for (int i = 0; i < 3; i++) {
        if (!std::isfinite(w.position[i]) || std::fabs(w.position[i]) > 1e6f) w.has_kart = false;
        w.velocity[i] = std::clamp(finite(w.velocity[i]), -320.0f, 320.0f);
    }
    return w;
}

// ---------------------------------------------------------------- parts

class Biquad {
public:
    static Biquad HighPass(double hz, double q = 0.70710678) { return Make(0, hz, q, 0); }
    static Biquad LowPass(double hz, double q = 0.70710678) { return Make(1, hz, q, 0); }
    static Biquad Peak(double hz, double q, double db) { return Make(2, hz, q, db); }
    float Process(float x) {
        const double y = b0_ * x + z1_;
        z1_ = b1_ * x - a1_ * y + z2_;
        z2_ = b2_ * x - a2_ * y;
        if (std::fabs(z1_) < 1e-15) z1_ = 0.0;
        if (std::fabs(z2_) < 1e-15) z2_ = 0.0;
        return static_cast<float>(y);
    }
    void Reset() { z1_ = z2_ = 0.0; }

private:
    static Biquad Make(int kind, double hz, double q, double db) {
        const double w = 6.283185307179586 * hz / kRate, c = std::cos(w), alpha = std::sin(w) / (2.0 * q), a = std::pow(10.0, db / 40.0);
        double b0, b1, b2, a0, a1 = -2.0 * c, a2;
        if (kind == 0) b0 = (1 + c) / 2, b1 = -(1 + c), b2 = b0, a0 = 1 + alpha, a2 = 1 - alpha;
        else if (kind == 1) b0 = (1 - c) / 2, b1 = 1 - c, b2 = b0, a0 = 1 + alpha, a2 = 1 - alpha;
        else b0 = 1 + alpha * a, b1 = -2 * c, b2 = 1 - alpha * a, a0 = 1 + alpha / a, a2 = 1 - alpha / a;
        Biquad f;
        f.b0_ = b0 / a0, f.b1_ = b1 / a0, f.b2_ = b2 / a0, f.a1_ = a1 / a0, f.a2_ = a2 / a0;
        return f;
    }
    double b0_ = 1, b1_ = 0, b2_ = 0, a1_ = 0, a2_ = 0, z1_ = 0, z2_ = 0;
};

// Pitch by two read points that run through a short delay line, half a period apart, one fading in while the other
// fades out. A read point starts where the voice looks most like what the other one is playing, so the two add up
// instead of beating. At pitch 0 and with nothing left to fade it is out of the way (the input itself, no delay).
class Pitch {
public:
    void Process(float *x, int n, float semitones) {
        for (int i = 0; i < n; i++) {
            line_[w_ & kMask] = x[i];
            now_ += std::clamp(semitones - now_, -kSlew, kSlew);
            const bool on = std::fabs(now_) > 0.02f;
            mix_ += std::clamp((on ? 1.0f : 0.0f) - mix_, -1.0f / kFade, 1.0f / kFade);
            if (mix_ > 0.0f) {
                const float step = 1.0f - std::exp2(now_ / 12.0f); // up: the delay shrinks
                float wet = 0.0f;
                for (int k = 0; k < 2; k++) {
                    if (++at_[k] >= kPeriod) at_[k] = 0, delay_[k] = Start(step, delay_[1 - k]);
                    const float fade = std::sin(kTau * 0.5f * static_cast<float>(at_[k]) / kPeriod); // the squares add up to 1
                    wet += Read(delay_[k]) * fade * fade;
                    delay_[k] = std::clamp(delay_[k] + step, 0.0f, static_cast<float>(kSize - 2));
                }
                x[i] += (wet - x[i]) * mix_;
            }
            w_++;
        }
    }
    void Snap(float semitones) { now_ = semitones; }
    float Now() const { return now_; }
    bool Idle() const { return mix_ <= 0.0f; }

private:
    static constexpr int kSize = 8192, kMask = kSize - 1;
    static constexpr int kPeriod = 1440, kLook = 600, kMatch = 480; // 30 ms; 12.5 ms: a voice down to 80 Hz; 10 ms compared
    static constexpr float kFade = 720.0f;                          // in and out over 15 ms
    static constexpr float kSlew = 12.0f / 7200.0f;                 // an octave in 150 ms
    float Start(float step, float other) const {
        const int from = step < 0.0f ? static_cast<int>(-step * kPeriod) + 1 : 1, there = static_cast<int>(other);
        int best = from;
        float least = 1e30f;
        for (int d = from; d < from + kLook; d += 4) {
            float off = 0.0f;
            for (int j = 0; j < kMatch && off < least; j += 6) {
                const float e = line_[(w_ - static_cast<uint32_t>(d + j)) & kMask] - line_[(w_ - static_cast<uint32_t>(there + j)) & kMask];
                off += e * e;
            }
            if (off < least) least = off, best = d;
        }
        return static_cast<float>(best);
    }
    float Read(float delay) const {
        const int d = static_cast<int>(delay);
        const float f = delay - static_cast<float>(d);
        const float a = line_[(w_ - static_cast<uint32_t>(d)) & kMask], b = line_[(w_ - static_cast<uint32_t>(d) - 1) & kMask];
        return a + (b - a) * f;
    }
    float line_[kSize] = {};
    uint32_t w_ = 0;
    int at_[2] = {0, kPeriod / 2};
    float delay_[2] = {1.0f, 1.0f};
    float now_ = 0.0f, mix_ = 0.0f;
};

// A cheap pair of radios: 350-3400 Hz with a nasal bump, squeezed hard, driven a little, with a breath of hiss.
class RadioTone {
public:
    float Process(float x, float hiss) {
        x = low_.Process(high_.Process(x));
        x = bump_.Process(x);
        const float level = std::fabs(x);
        env_ += (level > env_ ? kAttack : kRelease) * (level - env_);
        if (env_ > kThreshold) x *= std::pow(env_ / kThreshold, 1.0f / 4.0f - 1.0f); // 4:1 above -20 dBFS
        x *= 1.9f;
        x += 0.35f * (std::tanh(2.2f * x) - x);
        return x + hiss;
    }

private:
    static constexpr float kThreshold = 0.1f;
    static constexpr float kAttack = 0.0069f, kRelease = 0.0003f; // 3 ms, 70 ms
    Biquad high_ = Biquad::HighPass(350.0), low_ = Biquad::LowPass(3400.0), bump_ = Biquad::Peak(1800.0, 1.1, 3.0);
    float env_ = 0.0f;
};

// ---------------------------------------------------------------- the chain

class Chain {
public:
    // Once per 10 ms block, before Process: what is wanted now, and whether the voice was going out until now.
    void Step(const Want &want, bool sending) {
        w_ = want;
        ended_ = false;
        const bool cut = w_.cut;
        if (cut && !cut_) crackle_ = sending || radio_ != Radio::Off ? kCrackle : 0;
        if (!cut && cut_) { crackle_ = 0; pitch_.Snap(-5.0f); reboot_ = kReboot; } // back on the course: the voice boots up
        cut_ = cut;
        if (cut) {
            if (crackle_ > 0) crackle_--;
            else crackle_ = -1;
            radio_ = Radio::Off;
            open_ = close_ = 0;
            return;
        }
        if (reboot_ > 0) reboot_--;
        if (w_.radio != Radio::Off) {
            if (radio_ == Radio::Off) open_ = kOpen;
            else if (open_ > 0) open_--;
            radio_ = w_.radio;
            close_ = kClose;
        } else if (radio_ != Radio::Off) {
            open_ = 0;
            if (close_ > 0) close_--;
            else { radio_ = Radio::Off; ended_ = true; }
        }
    }
    // The microphone may not be heard now (off the course), whatever else is wanted.
    bool Blocked() const { return cut_ && crackle_ < 0; }
    // The walkie-talkie is on, its closing click too: send whether or not anybody speaks.
    bool Forced() const { return radio_ != Radio::Off || (cut_ && crackle_ >= 0); }
    bool RadioEnded() const { return ended_; } // in this block: end the spurt unless a voice goes on
    Radio Now() const { return radio_; }
    // Something is on: the encoder gets more bits (hiss and shifted voices at 6 kbit/s fall apart).
    bool Busy() const { return Forced() || !pitch_.Idle() || w_.semitones != 0.0f || w_.wobble > 0.0f || depth_ > 0.0f; }

    // One 10 ms block, samples in [-1, 1], in place.
    void Process(float *x, int n) {
        if (cut_) {
            for (int i = 0; i < n; i++) x[i] = crackle_ > 0 ? 0.045f * Noise() * static_cast<float>(crackle_) / kCrackle : 0.0f;
            return;
        }
        pitch_.Process(x, n, reboot_ > 0 ? w_.semitones - 5.0f * reboot_ / kReboot : w_.semitones);
        const bool radio = radio_ != Radio::Off;
        for (int i = 0; i < n; i++) {
            depth_ += std::clamp(w_.wobble - depth_, -kStep, kStep);
            if (depth_ > 0.0f) {
                turn_ += w_.wobble_hz / kRate;
                turn_ -= std::floor(turn_);
                x[i] *= 1.0f - depth_ * (0.5f - 0.5f * std::cos(kTau * turn_));
            }
            on_ += std::clamp((radio ? 1.0f : 0.0f) - on_, -kStep, kStep);
            if (on_ > 0.0f) {
                float s = close_ < kClose ? 0.0f : tone_.Process(x[i], 0.004f * Noise());
                if (open_ > 0) { // a click, then static that makes way for the voice
                    const float t = static_cast<float>((kOpen - open_) * n + i) / static_cast<float>(kOpen * n);
                    if (open_ == kOpen && i < 48) s += 0.08f * (i & 16 ? -1.0f : 1.0f);
                    s = s * t + band_.Process(0.09f * Noise()) * (1.0f - t);
                } else if (close_ < kClose) {
                    s = band_.Process(0.12f * Noise()) * static_cast<float>(close_ * n + n - i) / static_cast<float>(kClose * n);
                }
                x[i] += (s - x[i]) * on_;
            }
            x[i] = std::clamp(x[i], -0.79f, 0.79f); // -2 dBFS
        }
    }

    static constexpr int kOpen = 4, kClose = 6, kCrackle = 6, kReboot = 30; // blocks

private:
    static constexpr float kStep = 1.0f / 720.0f; // 15 ms
    float Noise() {
        seed_ = seed_ * 1664525u + 1013904223u;
        return static_cast<float>(static_cast<int32_t>(seed_)) * (1.0f / 2147483648.0f);
    }
    Want w_;
    Pitch pitch_;
    RadioTone tone_;
    Biquad band_ = Biquad::HighPass(900.0);
    Radio radio_ = Radio::Off;
    bool cut_ = false, ended_ = false;
    int open_ = 0, close_ = 0, crackle_ = 0, reboot_ = 0;
    float on_ = 0.0f, depth_ = 0.0f, turn_ = 0.0f;
    uint32_t seed_ = 0x4d4b5756u;
};

// ---------------------------------------------------------------- the place in the packet

struct Note {
    Radio radio = Radio::Off;
    bool has_kart = false, jumped = false;
    float position[3] = {}, velocity[3] = {};
};

constexpr int kNoteSize = 23;                // the extension: its header, 'K' 1, flags, 3 floats, 3 s16, a check byte
constexpr uint8_t kNoteHeader = (120 << 1);  // long extension 120, to the end of the padding (L = 0)
constexpr int kNoteRoom = kNoteSize + 4;     // ... and what turning a packet into a padded one costs at most

inline uint8_t NoteCheck(const uint8_t *p, int n) {
    uint8_t c = 0x5a;
    for (int i = 0; i < n; i++) c = static_cast<uint8_t>((c << 1 | c >> 7) ^ p[i]);
    return c;
}

inline void WriteNote(uint8_t *out, const Note &note) {
    out[0] = kNoteHeader;
    out[1] = 'K';
    out[2] = 1;
    out[3] = static_cast<uint8_t>(static_cast<int>(note.radio) | (note.has_kart ? 4 : 0) | (note.jumped ? 8 : 0));
    for (int i = 0; i < 3; i++) {
        uint32_t u;
        const float p = note.has_kart ? note.position[i] : 0.0f;
        std::memcpy(&u, &p, 4);
        for (int k = 0; k < 4; k++) out[4 + 4 * i + k] = static_cast<uint8_t>(u >> (8 * k));
        const int v = note.has_kart ? static_cast<int>(std::lround(std::clamp(note.velocity[i], -320.0f, 320.0f) * 100.0f)) : 0;
        out[16 + 2 * i] = static_cast<uint8_t>(v);
        out[17 + 2 * i] = static_cast<uint8_t>(v >> 8);
    }
    out[22] = NoteCheck(out, 22);
}

// The note at the end of a packet that has the padding for one; false: an older client's, or not ours.
inline bool ReadNote(const uint8_t *packet, size_t size, Note &note) {
    if (!packet || size < 2 + 1 + static_cast<size_t>(kNoteSize) || (packet[0] & 3) != 3 || !(packet[1] & 0x40)) return false;
    size_t padding = 0, at = 2;
    for (;;) {
        if (at >= size) return false;
        const uint8_t b = packet[at++];
        padding += b == 255 ? 254 : b;
        if (b != 255) break;
    }
    if (padding < static_cast<size_t>(kNoteSize) || at + padding > size) return false;
    const uint8_t *p = packet + size - kNoteSize;
    if (p[0] != kNoteHeader || p[1] != 'K' || p[2] != 1 || (p[3] & 3) == 3 || p[22] != NoteCheck(p, 22)) return false;
    Note got;
    got.radio = static_cast<Radio>(p[3] & 3);
    got.has_kart = (p[3] & 4) != 0;
    got.jumped = (p[3] & 8) != 0;
    for (int i = 0; i < 3; i++) {
        uint32_t u = 0;
        for (int k = 0; k < 4; k++) u |= static_cast<uint32_t>(p[4 + 4 * i + k]) << (8 * k);
        std::memcpy(&got.position[i], &u, 4);
        if (!std::isfinite(got.position[i]) || std::fabs(got.position[i]) > 1e6f) return false;
        got.velocity[i] = static_cast<int16_t>(p[16 + 2 * i] | p[17 + 2 * i] << 8) / 100.0f;
    }
    note = got;
    return true;
}

} // namespace fi::audio::fx
