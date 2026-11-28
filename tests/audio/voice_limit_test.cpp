// Saturation test of the audio voice limit (dummy driver): floods the mixer with low-priority sounds at the listener
// (zombie deaths, footsteps, impacts, shots), then fires explosions, UI clicks and alerts in the same frames.
// Expect: peak voices capped at 48, important sounds (prio >= 4) never stolen or dropped.
// Build (from repo root, after the main build):
//   g++ -std=c++20 -O1 -Isrc -Ibuild/_deps/sdl3-src/include -Ibuild/_deps/stb-src tests/audio/voice_limit_test.cpp \
//       src/audio/Audio.cpp src/audio/Music.cpp build/_deps/sdl3-build/libSDL3.a -lm -ldl -lpthread -o build/voice_limit_test
//   ./build/voice_limit_test
#include "audio/Audio.h"
#include <SDL3/SDL.h>
#include <cstdio>

int main() {
    using namespace ttz::audio;
    using ttz::V3;
    SDL_Init(0);
    // also exercised: commands from this (game) thread, mixing on the SDL audio thread
    init("assets/audio/sfx", true, true);
    const V3 at{0, 0, 0};
    uint64_t importantSent = 0;
    for (int f = 0; f < 600; ++f) {            // 10 s at 60 fps
        for (int k = 0; k < 40; ++k) {         // a big fight right under a low camera: 2400 low-priority events / s
            const V3 p{(float)(k % 9) - 4.f, 0.f, (float)(k / 9) - 2.f};
            emit(k % 4 == 0 ? Ev::ZombieDeath : k % 4 == 1 ? Ev::ImpactFlesh : k % 4 == 2 ? Ev::ShotRifle : Ev::ZombieAggro, p);
            emit(Ev::Footstep, p);
        }
        if (f % 20 == 0) { emit(Ev::Explosion, at, 1.f); ui("ui_select"); ++importantSent; }
        if (f % 90 == 5) { emit(Ev::AlertAttack, at); ++importantSent; }
        frame(at, 6.f, 0.f, 1.f / 60.f);
        SDL_Delay(16);   // real-time pacing: the audio thread mixes in parallel
    }
    const Stats s = stats();
    std::printf("peakVoices=%d started=%llu stolen=%llu dropped=%llu rateLimited=%llu stolenImportant=%llu droppedImportant=%llu (important sent %llu)\n",
                s.peakVoices, (unsigned long long)s.started, (unsigned long long)s.stolen, (unsigned long long)s.dropped,
                (unsigned long long)s.rateLimited, (unsigned long long)s.stolenImportant, (unsigned long long)s.droppedImportant,
                (unsigned long long)importantSent);
    int fails = 0;
    if (s.peakVoices > 48) { std::puts("FAIL: more than 48 voices"); ++fails; }
    if (s.stolenImportant || s.droppedImportant) { std::puts("FAIL: an explosion / UI / alert voice was stolen or dropped"); ++fails; }
    if (s.peakVoices < 20) { std::puts("FAIL: the test did not saturate the mixer"); ++fails; }
    shutdown();
    std::puts(fails ? "FAILED" : "PASS");
    return fails;
}
