#pragma once
// R20 runner zombies (docs/R20_APPROVED.md 2): the CPU side. Gameplay stays on the GPU (sim_spawn share, sim_predict
// sprint / hearing, sim_finalize attack clock, game_contacts bites, char_pose clips); this reads the capped runner list
// HordeBridge harvests from game_field (no per-zombie CPU scan) and
//   - emits AudioCueKind::RunnerShriek when a runner first spots a target (its awareness goes from "not pursuing" to
//     "pursuing"; once per acquisition, no game-side throttle: the audio engine rate-limits, docs/AUDIO.md R20 sounds),
//   - emits AudioCueKind::RunnerFootfall on every foot contact of the runner/sprint clip a runner plays (clip events
//     at 0 s and 0.27 s of the 0.54 s cycle, clip time from the gait phase exactly as char_pose.comp),
//   - answers the HUD's "runners closing" query (runnersClosing; Session E: UiR20.h UiRunnerHooks::closing).
#include "game/GameTypes.h"

#include <cstdint>
#include <unordered_map>

namespace ttz::game {

struct GameContext;

// Same fields as UiR20.h UiRunnerAlert (Session E): runners sprinting at a squad.
struct RunnerAlert { int count = 0; V3 nearest{}; float distance = 0.f; };
// True while runners are sprinting at soldiers (aware of an attractor, walking upright at >= 2 m/s, a living soldier
// within 1.8 x the awareness radius): count, the nearest such runner (world position) and its distance to the nearest
// soldier. Const, cheap (the capped readback list only).
bool runnersClosing(const GameContext& ctx, RunnerAlert& out);
// The clip char_pose.comp (runnerClipPose) plays for this runner state: 0 runner/sprint, 1 runner/attack, 2 runner/death,
// 3 runner/idle_twitch, -1 the zombie procedural set (airborne, climbing, crawling, shambling 0.3 .. 2 m/s).
enum : int { kRunnerClipSprint = 0, kRunnerClipAttack = 1, kRunnerClipDeath = 2, kRunnerClipIdle = 3 };
int runnerClipOf(const struct TrackedRunner& r);
// runner/sprint clip time (s, 0 .. 0.54 loop) from the gait phase, as char_pose.comp
float runnerSprintTime(const struct TrackedRunner& r);

class RunnerSystem {
public:
    void tick(GameContext& ctx);
    void reset() { seen_.clear(); frame_ = 0; }
    // stats (tests / logs)
    uint64_t shrieks() const { return shrieks_; }
    uint64_t acquisitions() const { return acquisitions_; }
    uint64_t suppressed() const { return suppressed_; }   // always 0 (no game-side throttle since D's audio API)
    uint64_t footfalls() const { return footfalls_; }
    uint64_t bites() const { return bites_; }   // R20 (D): RunnerBite cues fired (attack clip starts)
    uint64_t maxShrieksPerAcquisition() const { return maxPerAcq_; }
    double firstShriek() const { return firstShriek_; }
private:
    struct Seen { bool aware = false; double lastSeen = 0; uint32_t shrieksThisAcq = 0; float sprintT = -1.f; bool attacking = false; };
    std::unordered_map<uint64_t, Seen> seen_;
    uint64_t frame_ = 0;
    uint64_t shrieks_ = 0, acquisitions_ = 0, suppressed_ = 0, maxPerAcq_ = 0, footfalls_ = 0, bites_ = 0;
    double firstShriek_ = -1.0;
};

} // namespace ttz::game
