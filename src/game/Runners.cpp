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

void RunnerSystem::tick(GameContext& ctx) {
    if (!ctx.horde) return;
    const std::vector<TrackedRunner>* rs = ctx.horde->runners();
    const uint64_t f = ctx.horde->contactsFrame();
    if (!rs || f == frame_) return;   // one pass per harvested GPU frame
    frame_ = f;
    const float cd = ctx.cfg ? ctx.cfg->runner.shriekCooldown : 8.f;
    for (const TrackedRunner& r : *rs) {
        if (r.state >= 3u) continue;   // dying: no new acquisitions
        Seen& s = seen_[r.key()];
        const bool aware = r.aware();
        if (aware && !s.aware) {       // first spots a target (this acquisition)
            ++acquisitions_;
            s.shrieksThisAcq = 0;
            if (ctx.time - s.lastShriek >= cd) {
                s.lastShriek = ctx.time;
                ++s.shrieksThisAcq;
                ++shrieks_;
                if (firstShriek_ < 0.0) firstShriek_ = ctx.time;
                if (ctx.events) ctx.events->cues.push_back({AudioCueKind::RunnerShriek, r.pos, 1.f});   // [SOUND HOOK] D: shriek
            } else ++suppressed_;
            maxPerAcq_ = std::max<uint64_t>(maxPerAcq_, s.shrieksThisAcq);
        }
        s.aware = aware;
        s.lastSeen = ctx.time;
    }
    if (seen_.size() > 4 * kMaxTrackedRunners)   // forget runners not reported for a while (killed, parked, capped out)
        for (auto it = seen_.begin(); it != seen_.end();) it = ctx.time - it->second.lastSeen > 30.0 ? seen_.erase(it) : std::next(it);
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
