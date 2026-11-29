// [SOUND HOOK] Giants: GiantFxEvent -> AudioCue(s). Table: docs/AUDIO.md "Giants".
#include "audio/GiantAudio.h"

#include "game/GameEvents.h"
#include "game/Giants.h"

#include <algorithm>
#include <cmath>

namespace ttz::audio {

void giantAudio(const game::GiantFxEvent& e, game::TickEvents& ev) {
    using game::AudioCueKind; using game::GiantFxKind;
    const int t = std::clamp((int)e.tier - 1, 0, 2);   // Hulk 0, Behemoth 1, Colossus 2
    auto cue = [&](AudioCueKind k, float intensity = 1.f, float seconds = 0.f) {
        game::AudioCue c{k, e.pos, intensity};
        c.seconds = seconds;
        ev.cues.push_back(c);
    };
    static constexpr AudioCueKind kStep[3] = {AudioCueKind::GiantStepHulk, AudioCueKind::GiantStepBehemoth, AudioCueKind::GiantStepColossus};
    static constexpr AudioCueKind kRoar[3] = {AudioCueKind::GiantRoarHulk, AudioCueKind::GiantRoarBehemoth, AudioCueKind::GiantRoarColossus};
    static constexpr AudioCueKind kSlam[3] = {AudioCueKind::GiantSlamHulk, AudioCueKind::GiantSlamBehemoth, AudioCueKind::GiantSlamColossus};
    static constexpr AudioCueKind kFall[3] = {AudioCueKind::GiantFallHulk, AudioCueKind::GiantFallBehemoth, AudioCueKind::GiantFallColossus};
    static constexpr float kPoolLevel[3] = {0.8f, 1.f, 1.2f};   // a bigger giant's sacs leave a bigger, louder pool
    switch (e.kind) {
        case GiantFxKind::Footfall: cue(kStep[t]); break;
        case GiantFxKind::Stomp: cue(kSlam[t]); break;
        case GiantFxKind::Roar: cue(kRoar[t]); break;
        case GiantFxKind::DeathFall: cue(kFall[t]); break;
        case GiantFxKind::Drip: cue(AudioCueKind::GiantDrip); break;
        case GiantFxKind::Hit: cue(AudioCueKind::GiantHit, std::clamp(0.6f + 0.2f * std::sqrt(std::max(e.scale, 0.f)), 0.6f, 1.3f)); break;   // scale = damage: rifle 0.6 -> 0.75, 12+ -> 1.3
        case GiantFxKind::SacBurst:   // the pop + the radiation pool it leaves (GiantFx::Pool life 12 s)
            cue(AudioCueKind::GiantSacBurst);
            cue(AudioCueKind::GiantPool, kPoolLevel[t], 12.f);
            break;
        case GiantFxKind::CoreBurst:
            cue(AudioCueKind::GiantCoreBurst);
            cue(AudioCueKind::GiantPool, 1.5f, 12.f);
            break;
    }
}

} // namespace ttz::audio
