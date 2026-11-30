#pragma once
// Irradiated giant zombies: the contract between B (giant entity / AI core) and D (assets, drawing, FX, audio).
// Approved preview: docs/GIANTS_APPROVED.md (session E), sources tools/giant_lab/ (giant_model.js, giant_scene.js).
//
//   B owns the giants: spawn, movement, targeting, hp, attacks, sac hits, death; every tick it fills one GiantPose per
//   giant (what to draw) and pushes GiantFxEvents for the moments that make effects / sounds (stomps, drips, bursts ...).
//   D owns everything you see and hear: drawGiant() (converted models + baked clips, sacs hidden once burst, damage
//   states), the voxel FX for every event in the engine's own style (fx volumes, voxel debris, dust, decals, fire / pool
//   look), camera shake, the audio cues, and the radiation pools a sac burst / core burst leave (they hurt soldiers:
//   GiantFx::tick damages soldiers standing in them, so B does not need to).
// All values are UNAPPROVED proposals until the owner's balance pass.
#include "game/GameTypes.h"

#include <cstdint>
#include <string>   // [GIANT ASSETS]
#include <vector>

namespace ttz { class MilitaryRenderer; struct AppState; }

namespace ttz::game {

struct GameContext;

enum class GiantTier : uint8_t { Hulk = 1, Behemoth = 2, Colossus = 3 };   // 5.25 / 10.5 / 21 m
enum class GiantClip : uint8_t { Idle = 0, Walk = 1, Attack = 2, Death = 3, Count };   // Attack: Hulk slam, Behemoth rear-up slam, Colossus stomp

// What B fills per giant per tick (D draws it, interpolated between ticks like the Humvee).
struct GiantPose {
    uint32_t id = 0;                 // stable per giant (B)
    GiantTier tier = GiantTier::Hulk;
    V3 pos;                          // feet / root on the ground (world)
    float yaw = 0.f;                 // facing: (sin yaw, cos yaw)
    GiantClip clip = GiantClip::Walk;
    float t = 0.f;                   // s into the clip (loops for Idle / Walk; Attack / Death one-shot, hold the last frame)
    float speed = 1.f;               // playback rate (walk cycle matched to the ground speed by B)
    uint32_t sacsAlive = ~0u;        // bit k = sac k still on the body (burst sacs are not drawn)
    float damage = 0.f;              // 0 healthy .. 1 dead (raw patches / scorch grow with it)
    bool visible = true;
};

enum class GiantFxKind : uint8_t {
    Footfall,    // a foot strikes the ground: pos = foot; dust puff, small shake by tier, footfall sound by tier
    Stomp,       // the attack impact (slam / rear-up slam / sumo stomp): pos = impact; voxel dust ring + ground crack decal +
                 // camera shake scaled by tier (+ the Colossus radiation pulse ring); stomp sound
    Drip,        // a sac drips: pos = the sac (world); a glowing green voxel droplet falls, a small glowing puddle fades
    SacBurst,    // sac k bursts (shot or death): pos = the sac (world), index = k; green voxel splash + flash ring + a radiation
                 // pool on the ground below (hurts soldiers while it glows); burst sound
    Roar,        // the giant roars (spots its target / takes heavy fire / starts an attack): pos = head; roar sound by tier
    Hit,         // rounds hit the giant: pos = hit point, dir = the round's direction, scale = damage; voxel gore chunks
    DeathFall,   // the body lands (death clip impact frame): pos = landing centre, dir = fall direction; heavy dust burst +
                 // shake + the fall sound by tier (B applies the fall damage to what it lands on)
    CoreBurst,   // the Colossus core bursts while it kneels: pos = core; a big green-white voxel blast + radiation pool + flash
                 // light + the core-burst sound (B applies its area damage)
};
struct GiantFxEvent {
    GiantFxKind kind = GiantFxKind::Footfall;
    GiantTier tier = GiantTier::Hulk;
    uint32_t giant = 0;              // GiantPose::id
    V3 pos, dir;
    float scale = 1.f;               // Hit: damage of the round(s); others: 1
    int index = -1;                  // SacBurst: sac index
};

// ---- D's side (GiantsGame.cpp / GiantFx.cpp) --------------------------------------------------------------------
// B calls these (or fills the vectors of GiantFx::frame) every tick:
class GiantFx {
public:
    std::vector<GiantPose> poses;             // B: the current poses (cleared and refilled every tick)
    std::vector<GiantFxEvent> events;         // B: this tick's events (D consumes and clears them in tick())
    void tick(GameContext& ctx);              // D: radiation pools (damage soldiers inside), audio cues, FX queue
    // radiation pools (sac bursts / core burst): world position, radius, seconds left
    struct Pool { V3 pos; float radius = 2.f, life = 12.f, age = 0.f, dps = 6.f; };
    const std::vector<Pool>& pools() const { return pools_; }
    struct Stats { uint64_t events[8] = {}; uint64_t poolTicks = 0; double poolDamage = 0; };
    const Stats& stats() const { return stats_; }
    void clearFx() { pools_.clear(); drawQueue.clear(); }   // [GIANT FX] test hook (`giantfx clear`): pools and queued FX gone
    std::vector<GiantFxEvent> drawQueue;      // D internal: events the renderer turns into voxel FX this frame
private:
    std::vector<Pool> pools_;
    Stats stats_;
};

// Drawing (App side, D): every pose of GiantFx::poses, called from the game's extra draw pass.
void drawGiants(MilitaryRenderer& mil, const GiantFx& fx, float alpha);
// [GIANT FX] (D, src/game/GiantFxRender.cpp): consumes fx.drawQueue (filled by GiantFx::tick) into voxel FX (dust,
// rings, cracks, splashes, gore, drips), green flash / pool lights, the core-burst blast volume and camera shake; draws
// the radiation pools and drip puddles every frame. Called from the game's extra draw pass (after drawVehicles).
void giantFxDraw(MilitaryRenderer& mil, GiantFx& fx, AppState& app, float frameDt);
const char* giantFxKindName(GiantFxKind k);   // "footfall" .. "coreburst" (script verb / metric names)

// ---- [GIANT ASSETS] converted models + baked clips (assets/military/giants.{ttzm,json}, giants_anims.bin; converter:
// tools/convert_military.mjs bakeGiants from tools/giant_lab/giant_model.js + giant_scene.js). CPU side, no renderer needed
// (loaded on first use). Clip times in seconds of clip time (GiantPose::t): sample at t, loops wrap, one-shots hold the last
// frame (the death clip's last frame is the corpse).
//   footfalls: foot (Behemoth: also hand) strikes per walk cycle (the Lab's g_footFx rising edges)  -> GiantFxKind::Footfall
//   impacts  : Attack: the slam / stomp impact                                                      -> GiantFxKind::Stomp
//              Death : Hulk kneel, land; Behemoth buckle, land; Colossus kneel, coreBurst, land     -> DeathFall / CoreBurst
struct GiantClipInfo {
    float length = 0.f;
    bool loop = false;
    std::vector<float> footfalls, impacts;
    std::vector<std::string> footfallParts;   // parallel to footfalls: footL / footR / forearmL / forearmR (the striking limb)
    std::vector<std::string> impactKinds;     // parallel to impacts: impact / kneel / buckle / coreBurst / land
    std::vector<V3> impactAt;                 // parallel to impacts: model space (m, giant root at the origin, facing +Z; y 0 =
                                              // on the ground); (0,0,0) for kneel / buckle
    std::vector<float> impactRadius;          // parallel to impacts: splash / crush / core-burst radius (m), 0 = none
    float speed = 0.f;                        // Walk: ground speed (m/s) at playback rate 1 (feet planted)
};
const GiantClipInfo* giantClipInfo(GiantTier tier, GiantClip clip);   // nullptr: assets missing
// World position of a part pivot ("pelvis", "torso", "head", "footL", "forearmR" ...) or a sac centre ("sac3") of a giant at
// its pose (pose.clip at pose.t). Also "drip3": the drip point of sac 3 (under the sac). False when unknown / no assets.
bool giantSocketWorld(const GiantPose& pose, const char* partOrSac, V3& out);
int giantSacCount(GiantTier tier);                                     // 7 / 12 / 19 (0: no assets)
float giantHeight(GiantTier tier);                                     // 5.25 / 10.5 / 21 (0: no assets)

} // namespace ttz::game
