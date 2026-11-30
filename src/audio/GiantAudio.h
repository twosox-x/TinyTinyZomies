#pragma once
// [SOUND HOOK] Giants (docs/AUDIO.md "Giants"): turns one GiantFxEvent into the AudioCue(s) for it, so D's FX code
// (GiantFx::tick) only calls giantAudio once per event. Game side only: it pushes onto TickEvents::cues, GameAudioBridge
// plays them at the end of the tick and the audio engine does every rate limit (footfalls of many giants, drips ...).
namespace ttz::game { struct GiantFxEvent; struct TickEvents; }

namespace ttz::audio {

void giantAudio(const ttz::game::GiantFxEvent& e, ttz::game::TickEvents& ev);

} // namespace ttz::audio
