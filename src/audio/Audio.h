#pragma once
// Tiny Tiny Zombies audio (sessionD/sound, Phase 2). SDL3 audio stream + a small software mixer.
//
//   audio::init(assetsRoot, enabled)      once, after SDL_Init. enabled=false (--no-audio): every call is a no-op
//   audio::emit(Ev, pos, intensity)       a world sound (positional), from GameAudioBridge (TickEvents) or App (blasts)
//   audio::ui(name)                       a UI sound by bank name (non-positional), e.g. "ui_tab"
//   audio::frame(camTarget, camHeight, camYaw, dt)   once per rendered frame: listener + horde/ambience + mixing
//   audio::setHorde(live) / setNight(bool)            aggregate state (horde loops, day / night ambience)
//   audio::shutdown()                     prints the event counters (headless verification)
//
// Mixing rules (approved preview, docs/SOUND_APPROVALS.md):
//   - buses sfx / voice / ambience / ui / music(placeholder)
//   - stereo pan + distance falloff around the camera target; the audible radius grows with camera height
//   - camera height crossfade: individual voices and steps dominate close up, aggregated horde / squad loops far away
//   - voice limit (48) with priority + per-sound rate limits; 1000 zombies = 3 layered loops scaled by count, not 1000 voices
//   - random variation per play
#include "render/Math.h"

#include <cstdint>
#include <string>
#include <vector>

namespace ttz::audio {

enum class Ev : uint16_t {
    ShotRifle, ShotMG, ShotSniper, ShotCarbine, Reload, EmptyClick,
    ImpactFlesh, ImpactMetal, ImpactConcrete, ImpactWood,
    Explosion, FireWhoosh,
    ZombieAggro, ZombieAttack, ZombieDeath, ZombieReanimate, ZombieFall, Gore,
    Footstep, BodyFall, Landing, CrateLand, ContainerLand, PlaneFlyover, ChuteDeploy,
    Flame, FlameStop,
    CalloutContact, CalloutAmmo, CalloutKill, CalloutPanic, CalloutOrder, SoldierHurt, SoldierDeath, Radio,
    GenStart, GenStop, GenOutOfFuel, StructureCollapse, TowerCreak,
    AlertAttack, AlertBreach, AlertAmmo, AlertCasualty, DayNight,
    ZombieAttackWood, ZombieAttackMetal, ZombieAttackSandbag, TowerClimb,
    VehicleStart, VehicleStop, VehicleDoorOpen, VehicleDoorClose, VehicleRam, VehicleRunOver,
    ShotTurretMG, RunnerShriek, RunnerFootfall, BomberFlyover, BombWhistle, BombBlast, IncendiaryBlast, FirePool, RunnerBite,   // R20
    // Giants (docs/AUDIO.md "Giants"): one event per sound and tier (kMap picks one sound per Ev)
    GiantStepHulk, GiantStepBehemoth, GiantStepColossus, GiantRoarHulk, GiantRoarBehemoth, GiantRoarColossus,
    GiantSlamHulk, GiantSlamBehemoth, GiantSlamColossus, GiantFallHulk, GiantFallBehemoth, GiantFallColossus,
    GiantSacBurst, GiantDrip, GiantHit, GiantCoreBurst, GiantPool,
    Count
};
const char* evName(Ev e);

enum class Bus : uint8_t { Sfx, Voice, Amb, Ui, Music, Count };
// Settings menu: linear volume 0..2 per bus (1 = mixed level; Music 1 = music.json musicVolumeDb), and master.
void setBusVolume(Bus b, float linear);
float getBusVolume(Bus b);
void setMasterVolume(float linear);
float getMasterVolume();

struct Stats {
    uint64_t emitted[(size_t)Ev::Count] = {};
    uint64_t uiPlayed = 0, started = 0, rateLimited = 0, culledFar = 0, stolen = 0, dropped = 0, missing = 0;
    uint64_t stolenImportant = 0, droppedImportant = 0;   // prio >= 4 (explosions, UI, alerts, collapses): must stay 0
    int peakVoices = 0, clips = 0, sounds = 0;
    uint64_t framesMixed = 0;
    bool enabled = false, deviceOpen = false;
    std::string driver;
};

bool init(const std::string& sfxDir, bool enabled, bool headless = false);   // sfxDir = assets/audio/sfx
void shutdown();
void emit(Ev e, V3 pos, float intensity = 1.f);
// R20: BomberFlyover moves with `vel` (m/s, the voice travels + doppler); FirePool burns `seconds` (0 = 15 s); Giants:
// GiantPool glows `seconds` (0 = 12 s). Other events ignore both.
void emit(Ev e, V3 pos, float intensity, V3 vel, float seconds);
void ui(const char* name);
void uiAction(const std::string& actionId, bool ok);   // HUD card / selection action clicked (ok=false: refused)
void setHorde(uint32_t live);            // whole simulated population (music input only)
void setHordeNear(uint32_t n);          // zombies in view / near soldiers: drives the horde loops (0 = silence)
void setSirens(const std::vector<V3>& positions);   // police cars / ambulances with a running siren (3D loops, nearest 4)
// GAME_DESIGN 14f vehicles: running engines (3D loops, nearest 3). load 0 idle .. 1 flat out (pitch + level follow it).
struct EngineState { V3 pos; float load = 0.f; };
void setEngines(const std::vector<EngineState>& engines);
void setGenerators(const std::vector<V3>& positions);   // running generators: hum loops (nearest 3)
void setNight(bool night);
void setMusicVolume(float linear);      // independent music volume (1 = config level)
void setMusicIntensity(float v);        // manual intensity 0..1 for testing; < 0 = automatic (battlefield data)
float musicIntensity();
void frame(V3 camTarget, float camHeight, float camYaw, float dt);
const Stats& stats();
bool enabled();

} // namespace ttz::audio
