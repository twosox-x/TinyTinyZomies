#pragma once
// Events passed between gameplay modules inside one game tick (GameWorld owns the queues and clears them per tick).
// Producers append, consumers read; no module calls another module's internals through these.
#include "game/GameTypes.h"

#include <vector>

namespace ttz::game {

// A round leaves a muzzle. Produced by Combat when the animator reports a `muzzle_flash` (or `suppressed`) clip event
// for a soldier whose fire request is active; consumed by HordeBridge (as a HitRequest), Noise, and the renderer (FX).
struct ShotEvent {
    SoldierId shooter;
    SoldierClass cls = SoldierClass::Rifleman;
    V3 origin, dir;                  // muzzle (world), unit direction after spread
    float maxDist = 0.f, damage = 0.f;
    bool headshot = false;           // rolled on the CPU (deterministic stream), applied on the GPU if the ray hits
    bool turret = false;             // [VEHICLES HOOK] R20 gun Humvee round (its own sound: AudioCueKind::TurretShot)
};

// A zombie died. Read back from the GPU kill ring (HordeBridge); `seq` is strictly increasing over the whole session,
// so a record seen twice (ring slot harvested twice, overlapping readbacks) is dropped by seq <= lastSeq.
struct KillEvent {
    uint64_t seq = 0;
    KillCause cause = KillCause::Other;
    uint32_t shooterPacked = 0;      // Handle::packed() of the shooter (cause Soldier), else 0
    V3 pos;
    bool soldierZombie = false;      // R19 #2: the kill was a risen soldier (paid like any zombie, once)
    bool runner = false;             // R20: the kill was a runner zombie (paid like any zombie, once)
};

// Spatial noise (GAME_DESIGN 8): gunfire, explosions, landings. Converted to horde attractors by HordeBridge.
struct NoiseEvent {
    V3 pos;
    float intensity = 1.f, radius = 50.f, duration = 4.f;   // config per source (WeaponStats.noise / noiseRadius)
};

// Visual-only FX request for the soldier renderer (muzzle flash, tracer, casing, suppressor puff, dust, impact).
// The animator already knows where the muzzle is at render time; game code only says "soldier X fired".
enum class FxKind : uint8_t { Shot, Footstep, BodyFall, Landing, CrateTouch, Impact, Flame /* flamethrower spray: pos nozzle, dir */ };
struct FxEvent { FxKind kind; SoldierId soldier; V3 pos, dir; };

// Sound-only cues (sessionD/sound, agreed with A): events that have no other source on this bus. Producers push them in
// their own modules; GameAudioBridge consumes and clears them at the end of every tick. Missing cues are simply silent.
enum class AudioCueKind : uint8_t {
    ZombieAggro, ZombieAttack, ZombieReanimate, ZombieRoofFall,
    SoldierHurt, SoldierDeath, CalloutContact, CalloutAmmo, CalloutKill, CalloutPanic, CalloutOrder,
    Reload, EmptyClick, ImpactMetal, ImpactConcrete, ImpactWood,
    AlertAttack, AlertBreach, AlertCasualty, AlertAmmo,
    GenStart, GenStop, GenOutOfFuel, StructureCollapse, TowerCreak, PlaneFlyover, ChuteDeploy, ContainerLand, Radio,
    ZombieAttackWood, ZombieAttackMetal, ZombieAttackSandbag, TowerClimb,
    VehicleStart, VehicleStop, VehicleDoorOpen, VehicleDoorClose, VehicleRam, VehicleRunOver,  // 14f
    // [SOUND HOOK] R20 (docs/AUDIO.md "R20 sounds"): D turret, B runners, C bombardment
    TurretShot,        // D: one round of the gun Humvee's turret MG (pos = muzzle); fire every round, audio rate-limits
    RunnerShriek,      // B: a runner first spots a target (pos = runner); audio keeps >= 4 s between audible shrieks
    RunnerFootfall,    // B: one sprinting footfall (pos = runner); audio rate-limits, never one voice per runner
    BomberFlyover,     // C: once per run (pos = bomber now, vel = bomber velocity m/s); audio moves it + doppler
    BombWhistle,       // C: per bomb, 1.6 s before impact (pos = impact point); the clip ends at the impact
    BombBlast,         // C: per HE bomb at impact (pos = impact point)
    IncendiaryBlast,   // C: per incendiary bomb at impact (pos = impact point)
    FirePool,          // C: a fire pool starts (pos = centre, intensity = radius / 3.4 m, seconds = burn time, 0 = 15 s)
    RunnerBite,        // B: a runner's attack (lunge + bite), once per attack; pos = runner
    // [SOUND HOOK] Giants (docs/AUDIO.md "Giants"): pushed by audio::giantAudio(GiantFxEvent, TickEvents) (src/audio/GiantAudio.h),
    // one call per GiantFxEvent on D's FX side; one kind per sound and tier. Fire every time, audio rate-limits.
    GiantStepHulk, GiantStepBehemoth, GiantStepColossus,      // a foot (or knuckle) strike; pos = foot
    GiantRoarHulk, GiantRoarBehemoth, GiantRoarColossus,      // a roar; pos = head
    GiantSlamHulk, GiantSlamBehemoth, GiantSlamColossus,      // the attack impact (slam / rear-up slam / sumo stomp); pos = impact
    GiantFallHulk, GiantFallBehemoth, GiantFallColossus,      // the dead body lands; pos = landing centre
    GiantSacBurst,     // a uranium sac bursts; pos = sac
    GiantDrip,         // a sac drips (very quiet, heavily rate-limited); pos = the sac / drop
    GiantHit,          // rounds hit a giant; pos = hit point; intensity ~ damage (clamped by audio)
    GiantCoreBurst,    // the Colossus core bursts; pos = core
    GiantPool          // a radiation pool starts glowing; pos = centre, intensity = radius / 2 m, seconds = glow time (0 = 12 s)
};
struct AudioCue { AudioCueKind kind; V3 pos; float intensity = 1.f; V3 vel{}; float seconds = 0.f; };   // [SOUND HOOK] R20: vel / seconds

struct TickEvents {
    std::vector<ShotEvent> shots;
    std::vector<KillEvent> kills;
    std::vector<NoiseEvent> noise;
    std::vector<FxEvent> fx;
    std::vector<AudioCue> cues;
    void clear() { shots.clear(); kills.clear(); noise.clear(); fx.clear(); cues.clear(); }
};

} // namespace ttz::game
