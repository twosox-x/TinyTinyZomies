// Dead soldiers rise again as tougher zombies (GAME_DESIGN 14c). See Reanimation.h.
#include "game/Reanimation.h"

#include "game/Config.h"
#include "game/HordeInterface.h"
#include "game/NavGrid.h"
#include "game/SoldierAnim.h"
#include "game/Soldiers.h"

#include <algorithm>
#include <cmath>

namespace ttz::game {

void zombieSoldierLook(uint32_t seed, int infantry, uint32_t& lookX, uint32_t& lookY) {
    // modules (zombie_parts.json): head 3 beanie (an olive cap reads as the helmet), torso 3 open jacket (cloth sleeves),
    // sleeves + hands, trousers; one torn sleeve and a little decay so it reads as a zombie at RTS distance
    uint32_t s = pcg(seed * 2654435761u + 0x5EED5u);
    const uint32_t torn = (s & 1u) ? 2u : 0u;
    const uint32_t m[10] = {3u, 3u, torn, torn ? 0u : 2u, 0u, 0u, 0u, 0u, 0u, 0u};
    s = pcg(s);
    const uint32_t tier = 1u, decay = 1u + (s & 1u);
    // R19 #2: tie 3 marks a soldier zombie (common.glsl isSoldierZombie: armour, helmet, speed; drawn alive as the soldier
    // model by GameRender); skin | shoe bit 0 << 3 carry his infantry index (HordeInterface lookInfantry). The olive
    // garments are what his dying body and corpse show (zombie renderer).
    const uint32_t inf = (uint32_t)std::clamp(infantry, 0, 15);
    const uint32_t skin = inf & 7u;
    const uint32_t top = 0u;      // ZP_TOPS[0]  olive jacket
    const uint32_t shirt = 1u, pants = 4u /* olive drab */, hair = 2u, tie = 3u /* soldier zombie */, hat = 2u /* olive */, shoe = (inf >> 3) & 1u;
    lookX = (m[0] << 8) | (m[1] << 11) | (m[2] << 14) | (m[3] << 17) | (m[4] << 20) | (m[5] << 23) | (m[6] << 26) | (m[7] << 29);
    lookY = m[8] | (m[9] << 3) | (tier << 6) | (decay << 8) | (skin << 10) | (top << 13) | (shirt << 17) | (pants << 19) | (hair << 22) |
            (tie << 25) | (hat << 27) | (shoe << 30);
}

bool riseMatches(const TrackedZombie& z, V3 bodyPos, uint32_t lookY) {
    const float dx = z.pos.x - bodyPos.x, dz = z.pos.z - bodyPos.z;
    return z.lookY == lookY && z.state < 3u && dx * dx + dz * dz < 2.5f * 2.5f && std::fabs(z.pos.y - bodyPos.y) < 2.f;
}

bool Reanimation::claims(const TrackedZombie& z, const SoldierPool& P) const {
    for (const Body& b : bodies_)
        if (b.wait >= 0.f && P.valid(b.id) && riseMatches(z, P.pos[b.id.index], b.lookY)) return true;
    return false;
}

uint64_t Reanimation::rising() const {
    uint64_t n = 0;
    for (const Body& b : bodies_) n += b.rise >= 0.f ? 1 : 0;
    return n;
}

void Reanimation::tick(GameContext& ctx, SoldierAnimator* animator) {
    if (!ctx.soldiers || !ctx.cfg) return;
    const ReanimationConfig& rc = ctx.cfg->reanimation;
    SoldierPool& P = *ctx.soldiers;
    if (!rc.enabled) return;
    // new bodies (Dead: the death clip has played and holds its last frame)
    for (uint32_t i = 0; i < (uint32_t)P.capacity(); ++i) {
        if (!P.used[i] || P.state[i] != SoldierState::Dead) continue;
        const SoldierId id = P.idOf(i);
        if (std::any_of(bodies_.begin(), bodies_.end(), [&](const Body& b) { return b.id == id; })) continue;
        Body b;
        b.id = id;
        uint32_t s = pcg(P.rng[i] ^ 0xDEADu);
        b.riseAt = delayOverride >= 0.f ? delayOverride : rc.delayMin + rand01(s) * std::max(0.f, rc.delayMax - rc.delayMin);
        bodies_.push_back(b);
    }
    for (Body& b : bodies_) {
        if (!P.valid(b.id) || b.never) continue;
        const uint32_t i = b.id.index;
        b.t += ctx.dt;
        if (b.wait >= 0.f) {   // risen: the standing body stays until its agent is in the soldier-zombie readback
            b.wait += ctx.dt;
            bool seen = false;
            if (const std::vector<TrackedZombie>* zs = ctx.horde ? ctx.horde->soldierZombies() : nullptr)
                for (const TrackedZombie& z : *zs) seen = seen || riseMatches(z, P.pos[i], b.lookY);
            if (seen || b.wait > kRiseWaitMax) {
                if (!seen) ++riseLost_;
                P.release(b.id);   // the soldier entity is gone: the zombie agent (drawn as the soldier) takes its place
            }
            continue;
        }
        if (b.rise < 0.f) {
            if (b.t < b.riseAt) continue;
            // can the horde place a walker here? (open ground in the simulated window; roofs: B3)
            const V3 p = P.pos[i];
            bool ok = ctx.horde && ctx.horde->simulated(p.x, p.z);
            if (ok && ctx.nav && ctx.nav->ready() && p.y > 0.6f && std::fabs(ctx.nav->surface(p.x, p.z) - p.y) < 1.0f &&
                (ctx.nav->walkable(p.x, p.z) || ctx.nav->onRoof(p.x, p.z))) {
                // on a roof / elevated level (owner round 15: a sniper killed on a roof must turn too): the body lies on
                // a walkable surface; the zombie spawns on that level (HordeBridge::spawnZombie) and fights there
            } else if (ok && ctx.nav && ctx.nav->ready()) {
                float g = p.y;
                for (int k = 0; k < 8; ++k) g = std::min(g, ctx.nav->surface(p.x + 6.f * std::cos(k * 0.785398f), p.z + 6.f * std::sin(k * 0.785398f)));
                ok = p.y - g < 1.0f;
            }
            if (!ok) { b.never = true; ++stayDead_; continue; }
            // the weapon stays where the death clip dropped it; the body gets up without it
            AnimPlayback& a = P.anim[i];
            DroppedWeapon w;
            w.infantry = P.infantry[i]; w.clip = a.clip; w.t = a.t; w.pos = P.pos[i]; w.yaw = P.yaw[i];
            weapons_.push_back(w);
            if (weapons_.size() > maxWeapons) weapons_.erase(weapons_.begin());
            P.unarmed[i] = 1;
            if (animator) {   // get-up: cross-fade from the held death pose to a standing pose (no get-up clip exists)
                const int deathClip = a.clip;
                const float deathT = a.t;
                animator->reset(a, P.infantry[i], AnimAction::Idle);
                if (deathClip >= 0 && a.clip >= 0 && a.clip != deathClip) {
                    a.prevClip = deathClip; a.prevT = deathT; a.blend = 0.f; a.blendDur = std::max(0.2f, rc.riseTime);
                }
            }
            b.rise = 0.f;
            if (ctx.events) ctx.events->cues.push_back({AudioCueKind::ZombieReanimate, P.pos[i], 1.f});   // [SOUND HOOK]
            continue;
        }
        b.rise += ctx.dt;
        if (b.rise < rc.riseTime) continue;
        uint32_t lx, ly;
        zombieSoldierLook(P.rng[i], (int)P.infantry[i], lx, ly);
        if (ctx.horde && ctx.horde->spawnZombie(P.pos[i], P.yaw[i], std::max(0.1f, rc.healthMul), lx, ly)) {
            ++risen_;
            b.wait = 0.f; b.lookY = ly;   // released once the GPU reports the agent (no frame without a body)
        } else { b.never = true; ++stayDead_; }
    }
    bodies_.erase(std::remove_if(bodies_.begin(), bodies_.end(), [&](const Body& b) { return !P.valid(b.id); }), bodies_.end());
}

} // namespace ttz::game
