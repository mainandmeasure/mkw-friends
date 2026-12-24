// SPDX-License-Identifier: AGPL-3.0-or-later
// Which microphone voice opens by itself (voice_audio_devices.h, PickWorking). No device is opened.
#include "voice_audio_devices.h"

#include <cstdio>

using namespace fi::audio::devices;

static int g_bad;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); g_bad++; } } while (0)

int main() {
    // a PC with a remote-play microphone as the default for calls, and a real one as the main default
    std::vector<Candidate> pc{{L"a", L"Microphone (Steam Streaming Microphone)"}, {L"b", L"Microphone (Parsec Virtual Audio)"},
                              {L"c", L"Microphone (2- Shure MV6)"}, {L"d", L"Microphone (NVIDIA Broadcast)"}, {L"e", L"Stereo Mix (Card)"}};
    pc[2].main = true;
    CHECK(PickWorking(pc, 1, L"", {}) == 2);
    CHECK(PickWorking(pc, 3, L"", {}) == 3);             // the player's default for calls, when it is a real one
    CHECK(PickWorking(pc, 3, L"", {L"d"}) == 2);         // it delivers nothing: the main default
    CHECK(PickWorking(pc, 1, L"", {L"c"}) == 3);
    CHECK(PickWorking(pc, 1, L"", {L"c", L"d"}) == 1);   // then the remote ones
    CHECK(PickWorking(pc, 1, L"", {L"a", L"b", L"c", L"d"}) == 2);
    CHECK(PickWorking(pc, 1, L"b", {L"b"}) == 1);        // chosen by the player: never another one
    CHECK(PickWorking(pc, 1, L"e", {}) == 2);            // not a microphone
    CHECK(PickWorking(pc, -1, L"gone", {}) == 2);
    CHECK(PickWorking({{L"b", L"Microphone (Parsec Virtual Audio)"}}, 0, L"", {}) == 0);
    // the lists: the one it opens by itself first, the remote ones last, each once, no Stereo Mix
    const std::vector<Candidate> shown = InOrder(pc, 1);
    CHECK(shown.size() == pc.size() - 1 && shown[0].id == pc[2].id);
    CHECK(IsRemote(shown[shown.size() - 1]) && IsRemote(shown[shown.size() - 2]) && !IsRemote(shown[shown.size() - 3]));
    CHECK(InOrder({}, -1).empty());
    CHECK(PickWorking({{L"e", L"Stereo Mix (Card)"}}, 0, L"", {}) == -1);
    CHECK(PickWorking({}, -1, L"", {}) == -1);
    std::printf(g_bad ? "voice devices: %d FAILED\n" : "voice devices: all passed\n", g_bad);
    return g_bad != 0;
}
