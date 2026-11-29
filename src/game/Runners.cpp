#include "game/Runners.h"

#include "game/Config.h"
#include "game/GameContext.h"
#include "game/GameEvents.h"
#include "game/HordeInterface.h"
#include "game/Soldiers.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace ttz::game {

namespace { constexpr float kSprintCycle = 0.54f; }   // runner/sprint duration (assets/characters/runner_anims.json)

void RunnerSystem::tick(GameContext& ctx) {
    if (!ctx.horde) return;
    const std::vector<TrackedRunner>* rs = ctx.horde->runners();
    const uint64_t f = ctx.horde->contactsFrame();
    if (!rs || f == frame_) return;   // one pass per harvested GPU frame
    frame_ = f;
    for (const TrackedRunner& r : *rs) {
        if (r.state >= 3u) continue;   // dying: no new acquisitions
        Seen& s = seen_[r.key()];
        const bool aware = r.aware();
        if (aware && !s.aware) {       // first spots a target (this acquisition)
            ++acquisitions_;
            s.shrieksThisAcq = 1;
            ++shrieks_;
            if (firstShriek_ < 0.0) firstShriek_ = ctx.time;
            if (ctx.events) ctx.events->cues.push_back({AudioCueKind::RunnerShriek, r.pos, 1.f});   // [SOUND HOOK] R20 shriek (audio rate-limits)
            maxPerAcq_ = std::max<uint64_t>(maxPerAcq_, s.shrieksThisAcq);
        }
        s.aware = aware;
        // bites: the attack clip (lunge + rake, bite at 0.5 s) starts -> one RunnerBite per attack
        const bool attacking = runnerClipOf(r) == kRunnerClipAttack;
        if (attacking && !s.attacking) { ++bites_; if (ctx.events) ctx.events->cues.push_back({AudioCueKind::RunnerBite, r.pos, 1.f}); }   // [SOUND HOOK] R20 bite (D)
        s.attacking = attacking;
        // footfalls: foot contacts of runner/sprint (clip events t = 0 (L) and 0.27 s (R)) crossed since the last frame
        if (runnerClipOf(r) == kRunnerClipSprint) {
            const float t = runnerSprintTime(r);
            if (s.sprintT >= 0.f) {
                float dt = t - s.sprintT;
                if (dt < 0.f) dt += kSprintCycle;
                dt = std::min(dt, kSprintCycle * 0.5f);   // a long gap (capped list, lag) counts at most one step
                int n = 0;
                for (float e : {0.f, kSprintCycle * 0.5f})
                    for (float k = e; k < s.sprintT + dt + 1e-6f; k += kSprintCycle) if (k > s.sprintT + 1e-6f) ++n;
                for (int q = 0; q < n; ++q) {
                    ++footfalls_;
                    if (ctx.events) ctx.events->cues.push_back({AudioCueKind::RunnerFootfall, r.pos, 1.f});   // [SOUND HOOK] R20 runner step
                }
            }
            s.sprintT = t;
        } else s.sprintT = -1.f;
        s.lastSeen = ctx.time;
    }
    if (seen_.size() > 4 * kMaxTrackedRunners)   // forget runners not reported for a while (killed, parked, capped out)
        for (auto it = seen_.begin(); it != seen_.end();) it = ctx.time - it->second.lastSeen > 30.0 ? seen_.erase(it) : std::next(it);
}

float runnerSprintTime(const TrackedRunner& r) {
    const float t = r.phase / (1.f + 4.8f * 4.2f);   // sim_finalize phase rate at 4.8 m/s (char_pose.comp runnerClipPose)
    return std::fmod(std::max(t, 0.f), kSprintCycle);
}

int runnerClipOf(const TrackedRunner& r) {
    const float spd = std::hypot(r.vel.x, r.vel.z);
    if (r.state == 3u) return std::fabs(r.vel.y) > 1.5f ? -1 : kRunnerClipDeath;
    if (r.state != 0u || r.prone > 0.5f) return -1;
    if (r.timer > 0.f) return kRunnerClipAttack;
    if (spd >= 2.f) return kRunnerClipSprint;
    if (spd < 0.3f) return kRunnerClipIdle;
    return -1;
}

bool runnersClosing(const GameContext& ctx, RunnerAlert& out) {
    out = RunnerAlert{};
    if (!ctx.horde || !ctx.soldiers) return false;
    const std::vector<TrackedRunner>* rs = ctx.horde->runners();
    if (!rs || rs->empty()) return false;
    const SoldierPool& P = *ctx.soldiers;
    const float hear = (ctx.cfg ? ctx.cfg->threat.awarenessRadius * std::max(1.f, ctx.cfg->runner.hearingMul) : 108.f);
    float best = 1e18f;
    for (const TrackedRunner& r : *rs) {
        if (r.state != 0u || !r.aware() || r.prone > 0.5f) continue;
        if (std::hypot(r.vel.x, r.vel.z) < 2.f && !r.attacking()) continue;   // sprinting (or already biting)
        float d2 = 1e18f;
        for (uint32_t i = 0; i < (uint32_t)P.capacity(); ++i) {
            if (!P.used[i] || !P.alive(i)) continue;
            const float dx = P.pos[i].x - r.pos.x, dz = P.pos[i].z - r.pos.z;
            d2 = std::min(d2, dx * dx + dz * dz);
        }
        if (d2 > hear * hear) continue;
        ++out.count;
        if (d2 < best) { best = d2; out.nearest = r.pos; out.distance = std::sqrt(d2); }
    }
    return out.count > 0;
}

} // namespace ttz::game
