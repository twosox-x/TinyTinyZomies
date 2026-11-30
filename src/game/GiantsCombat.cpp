// Giants, G3 combat (Session B): targeting (units / noise like the horde), the attack cycle (slam / rear-up slam / stomp)
// with splash damage + knockback to soldiers and damage to walls / towers / structures, the damage model (hp, sacs as weak
// points, threshold bursts, death, fall crush, Colossus core burst), the kill reward, soldiers shooting giants (SoldierAI
// extra targets + this tick's rounds vs the giants' bodies). Numbers: docs/GIANTS_APPROVED.md (sessionE/giants), the
// rest UNAPPROVED in config/balance.json "giants" ("combat"). Lingering radiation (pools) is D's (GiantFx::tick).
#include "game/GiantsCombat.h"

#include "app/App.h"
#include "city/Json.h"
#include "game/Abilities.h"
#include "game/Commands.h"
#include "game/Config.h"
#include "game/CorpseGas.h"
#include "game/Vehicles.h"
#include "game/Economy.h"
#include "game/GameContext.h"
#include "game/GameEvents.h"
#include "game/GameScript.h"
#include "game/GameWorld.h"
#include "game/NavGrid.h"
#include "game/SoldierAI.h"
#include "game/Soldiers.h"
#include "game/Structures.h"
#include "game/Walls.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace ttz::game {

namespace {

GiantCombatTuning gTune;
GiantSpawnTuning gSpawn;
GiantCombatStats gStats;
bool gLoaded = false;

void loadTuning() {
    if (gLoaded) return;
    gLoaded = true;
    std::ifstream f("config/balance.json");
    if (!f) return;
    std::stringstream ss;
    ss << f.rdbuf();
    json::Value root;
    if (!json::Parser(ss.str()).parse(root)) return;
    const json::Value& g = root["giants"];
    auto num = [](const json::Value& v, const char* k, float& out) { if (v[k].type == json::Value::Number) out = (float)v[k].num; };
    auto arr3 = [](const json::Value& v, const char* k, float* out) {
        if (v[k].type == json::Value::Array) for (size_t i = 0; i < 3 && i < v[k].arr.size(); ++i) out[i] = (float)v[k][i].n(out[i]);
    };
    auto arr3i = [](const json::Value& v, const char* k, int* out) {
        if (v[k].type == json::Value::Array) for (size_t i = 0; i < 3 && i < v[k].arr.size(); ++i) out[i] = (int)v[k][i].n(out[i]);
    };
    const json::Value& c = g["combat"];
    if (c.type == json::Value::Object) {
        arr3(c, "aggro", gTune.aggro);
        num(c, "noiseMul", gTune.noiseMul);
        num(c, "attackCooldown", gTune.attackCooldown);
        num(c, "sacBonusFrac", gTune.sacBonusFrac);
        num(c, "sacHitScale", gTune.sacHitScale);
        num(c, "sacZombieLethality", gTune.sacZombieLethality);
        num(c, "pulseMul", gTune.pulseMul);
        num(c, "pulseUnitDmg", gTune.pulseUnitDmg);
        num(c, "knockSpeed", gTune.knockSpeed);
        num(c, "knockTime", gTune.knockTime);
        arr3(c, "reward", gTune.reward);
        arr3(c, "deathTime", gTune.deathTime);
        arr3(c, "landFrac", gTune.landFrac);
        num(c, "coreFrac", gTune.coreFrac);
        arr3(c, "standoff", gTune.standoff);
        num(c, "backoff", gTune.backoff);
        num(c, "dodgeMargin", gTune.dodgeMargin);
        num(c, "engineerMargin", gTune.engineerMargin);
        num(c, "blastDmg", gTune.blastDmg);
        num(c, "turretMul", gTune.turretMul);
        num(c, "flameDps", gTune.flameDps);
        num(c, "vehicleMul", gTune.vehicleMul);
        num(c, "flamerStandoff", gTune.flamerStandoff);
        num(c, "carBlastCapFrac", gTune.carBlastCapFrac);
    }
    const json::Value& s = g["spawn"];
    if (s.type == json::Value::Object) {
        arr3i(s, "minDay", gSpawn.minDay);
        arr3(s, "nightChance", gSpawn.nightChance);
        arr3(s, "perDay", gSpawn.perDay);
        arr3i(s, "cap", gSpawn.cap);
        arr3i(s, "perNight", gSpawn.perNight);
        if (s["firstBy"].type == json::Value::Number) gSpawn.firstBy = (int)s["firstBy"].num;
        num(s, "delayMax", gSpawn.delayMax);
        num(s, "minSoldierDist", gSpawn.minSoldierDist);
    }
}

constexpr uint32_t F_IMPACT = 1u, F_LANDED = 2u, F_CORE = 4u, F_REWARDED = 8u, F_GOD = 16u;   // F_GOD: test hook (no damage)

struct Knock { V3 v; float t = 0.f; uint32_t gen = 0; };
std::vector<Knock> gKnock;     // per soldier slot
struct Noise { V3 pos; float strength, radius, age, life; };
std::vector<Noise> gNoise;
struct Per { float cooldown = 0.f, scan = 0.f, burstT = 0.f, roarIn = 0.f; int lockSoldier = -1; std::vector<int> order; V3 attackAt; bool attackStruct = false; };
std::unordered_map<uint32_t, Per> gPer;
struct Life { double firstHit = -1.0, death = -1.0; };
std::unordered_map<uint32_t, Life> gLife;   // per giant id (kept after removal): time-to-kill for tests / logs

inline float d2D(V3 a, V3 b) { return std::hypot(a.x - b.x, a.z - b.z); }
inline V3 fwdOf(float yaw) { return {std::sin(yaw), 0.f, std::cos(yaw)}; }
inline int ti(const GiantEntity& g) { return std::clamp((int)g.tier - 1, 0, 2); }
inline bool finite3(V3 p) { return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z); }

V3 sacWorld(const GiantEntity& g, const GiantSac& s) {
    const V3 f = fwdOf(g.yaw), r{f.z, 0.f, -f.x};   // right = forward rotated -90 deg about +Y (giantSocketWorld at yaw 0)
    return g.pos + r * s.local.x + V3{0.f, s.local.y, 0.f} + f * s.local.z;
}

// D's clip events (assets/military/giants.json via giantClipInfo): time, model-space point, radius of the first event of
// `kind` ("impact" / "land" / "coreBurst"); false when the assets are missing (fallback: spec timings).
struct ClipEv { float t = 0.f, r = 0.f, length = 0.f; V3 at; };
bool clipEvent(GiantTier tier, GiantClip clip, const char* kind, ClipEv& out) {
    const GiantClipInfo* ci = giantClipInfo(tier, clip);
    if (!ci || ci->length <= 0.f) return false;
    out.length = ci->length;
    for (size_t k = 0; k < ci->impacts.size(); ++k)
        if (k < ci->impactKinds.size() && ci->impactKinds[k] == kind) {
            out.t = ci->impacts[k];
            out.at = k < ci->impactAt.size() ? ci->impactAt[k] : V3{};
            out.r = k < ci->impactRadius.size() ? ci->impactRadius[k] : 0.f;
            return true;
        }
    return false;
}
float clipLength(GiantTier tier, GiantClip clip, float fallback) {
    const GiantClipInfo* ci = giantClipInfo(tier, clip);
    return ci && ci->length > 0.f ? ci->length : fallback;
}
V3 modelToWorld(const GiantEntity& g, V3 m) {
    const V3 f = fwdOf(g.yaw), r{f.z, 0.f, -f.x};
    return g.pos + r * m.x + V3{0.f, m.y, 0.f} + f * m.z;
}

// Body for rounds: a vertical capsule-ish cylinder (radius, height) around the root.
float bodyRadius(const GiantEntity& g) { return std::max(0.6f, g.footprintRadius() * 0.8f); }
float aimLift(const GiantEntity& g) { return std::max(0.f, 0.45f * g.height() - 1.1f); }
float bodyHeight(const GiantEntity& g) { return g.height() * (g.tier == GiantTier::Behemoth ? 0.75f : 0.92f); }

// Ray vs vertical cylinder (centre c on the ground, radius r, height h): entry distance or -1.
float rayCylinder(V3 o, V3 d, float maxT, V3 c, float r, float h) {
    const float ox = o.x - c.x, oz = o.z - c.z;
    const float a = d.x * d.x + d.z * d.z, b = 2.f * (ox * d.x + oz * d.z), cc = ox * ox + oz * oz - r * r;
    float t = -1.f;
    if (cc <= 0.f) t = 0.f;   // starts inside (point blank)
    else if (a > 1e-8f) {
        const float disc = b * b - 4.f * a * cc;
        if (disc < 0.f) return -1.f;
        t = (-b - std::sqrt(disc)) / (2.f * a);
        if (t < 0.f) return -1.f;
    } else return -1.f;
    if (t > maxT) return -1.f;
    const float y = o.y + d.y * t;
    if (y < c.y - 0.2f || y > c.y + h) return -1.f;
    return t;
}
float raySphere(V3 o, V3 d, float maxT, V3 c, float r) {
    const V3 oc = o - c;
    const float b = dot(oc, d), cc = dot(oc, oc) - r * r;
    if (cc <= 0.f) return 0.f;
    const float disc = b * b - cc;
    if (disc < 0.f) return -1.f;
    const float t = -b - std::sqrt(disc);
    return t >= 0.f && t <= maxT ? t : -1.f;
}

void pushFx(GiantSystem& gs, GiantFxKind k, const GiantEntity& g, V3 pos, V3 dir = {}, float scale = 1.f, int index = -1) {
    GiantFxEvent e;
    e.kind = k; e.tier = g.tier; e.giant = g.id; e.pos = pos; e.dir = dir; e.scale = scale; e.index = index;
    gs.fx().events.push_back(e);
}

void zombiePush(GiantSystem& gs, V3 at, float r, float strength, float lethality) {
    if (!gs.app) return;
    gs.app->sim.requestPush(at.x, at.y + 0.3f, at.z, r, strength, lethality, 0.6f);
    ++gStats.zombiePushes;
}

// Area damage (full at the centre, half at the edge): soldiers (+ knockback), walls, structures. Returns units hit.
struct AreaOut { int units = 0, structs = 0; double unitDmg = 0, structDmg = 0; };
AreaOut areaDamage(GameContext& ctx, GiantSystem& gs, V3 c, float R, float unitDmg, float structDmg, float knock, const GiantEntity* src = nullptr) {
    AreaOut out;
    if (!(R > 0.f)) return out;
    if (ctx.soldiers && unitDmg > 0.f) {
        SoldierPool& P = *ctx.soldiers;
        if (gKnock.size() < P.capacity()) gKnock.resize(P.capacity());
        for (uint32_t i = 0; i < (uint32_t)P.capacity(); ++i) {
            if (!P.used[i] || !P.alive(i) || P.state[i] == SoldierState::Descending || P.post[i] == POST_INSIDE) continue;
            if (gs.world && gs.world->vehicles().inside(i)) continue;   // aboard a standing Humvee: the vehicle takes it (below)
            const float d = d2D(P.pos[i], c);
            if (d >= R || std::fabs(P.pos[i].y - c.y) > std::max(4.f, R)) continue;
            const float f = 1.f - 0.5f * d / R;
            const float dmg = unitDmg * f;
            P.health[i] -= dmg;
            out.unitDmg += dmg;
            ++out.units;
            if (ctx.events) ctx.events->cues.push_back({AudioCueKind::SoldierHurt, P.pos[i], 1.f});
            // knockback: a push away from the impact (on foot only: posted / tower soldiers stay put)
            if (knock > 0.f && P.post[i] == POST_NONE) {
                V3 dir{P.pos[i].x - c.x, 0.f, P.pos[i].z - c.z};
                const float l = std::hypot(dir.x, dir.z);
                dir = l > 0.05f ? dir * (1.f / l) : V3{std::sin((float)i), 0.f, std::cos((float)i)};
                gKnock[i].v = dir * (knock * f);
                gKnock[i].t = giantCombatTuning().knockTime;
                gKnock[i].gen = P.gen[i];
                ++gStats.knockbacks;
                if (P.health[i] > 0.f && (P.state[i] == SoldierState::Idle || P.state[i] == SoldierState::Engaging || P.state[i] == SoldierState::Moving ||
                                          P.state[i] == SoldierState::Forming || P.state[i] == SoldierState::Resupplying)) {
                    if (P.state[i] != SoldierState::Idle && P.state[i] != SoldierState::Engaging) P.resume[i] = P.state[i];
                    P.vel[i] = {};
                    P.setState(i, SoldierState::Hit);
                    P.hitCooldown[i] = 3.f;
                }
            }
        }
    }
    if (structDmg > 0.f && ctx.walls) {
        Walls& W = *ctx.walls;
        const auto& nodes = W.nodes();
        for (uint32_t k = 0; k < (uint32_t)W.pieces().size(); ++k) {
            const WallPiece& p = W.pieces()[k];
            if (!p.alive) continue;
            const WallNode &a = nodes[p.a], &b = nodes[p.b];
            const float ex = b.x - a.x, ez = b.z - a.z, L2 = ex * ex + ez * ez;
            const float t = L2 > 1e-6f ? std::clamp(((c.x - a.x) * ex + (c.z - a.z) * ez) / L2, 0.f, 1.f) : 0.f;
            const float d = std::max(0.f, std::hypot(a.x + ex * t - c.x, a.z + ez * t - c.z) - 0.5f * Walls::width(p.type));
            if (d >= R) continue;
            const float dmg = structDmg * (1.f - 0.5f * d / R);
            W.damage(k, dmg);
            out.structDmg += dmg;
            ++out.structs;
        }
    }
    if (structDmg > 0.f && gs.world) {   // Humvees (incl. the gun Humvee): structure damage x vehicleMul
        Vehicles& VS = gs.world->vehicles();
        for (size_t k = 0; k < VS.all().size(); ++k) {
            GameVehicle& v = const_cast<GameVehicle&>(VS.all()[k]);
            if (v.phase != VehiclePhase::Ready || v.hp <= 0.f) continue;
            const float d = std::max(0.f, d2D(v.pos, c) - 1.2f);
            if (d >= R) continue;
            const float dmg = structDmg * giantCombatTuning().vehicleMul * (1.f - 0.5f * d / R);
            VS.damage(ctx, v, dmg, "giant");
            out.structDmg += dmg;
            ++out.structs;
            ++gStats.vehicleHits;
            gStats.vehicleDamage += dmg;
        }
    }
    if (structDmg > 0.f && gs.world) {
        Structures& S = gs.world->structures();
        const StructureConfig& SC = ctx.cfg->structures;
        for (size_t s = 0; s < S.all().size(); ++s) {
            const Structure& st = S.all()[s];
            if (!st.alive) continue;
            const Obb b = Structures::footprint(st.kind, st.pos, st.yaw, SC);
            const float d = std::max(0.f, d2D(st.pos, c) - std::min(b.hx, b.hz));
            if (d >= R) continue;
            const float dmg = structDmg * (1.f - 0.5f * d / R);
            S.damage((int)s, dmg);
            out.structDmg += dmg;
            ++out.structs;
        }
    }
    // cars in the area: kicked away + G2's explosion roll (once per car per contact; Behemoth / Colossus 15 %, Hulk never)
    if (src && structDmg > 0.f && gs.app) {
        CityVehicles& cv = gs.app->vehicles;
        for (uint32_t i = 0; i < cv.count(); ++i) {
            const Vehicle& v = cv.vehicle(i);
            if (v.removed || !v.inWindow) continue;
            if (std::fabs(v.p[0] - c.x) > R + 4.f || std::fabs(v.p[2] - c.z) > R + 4.f) continue;
            if (v.p[1] > c.y + 4.f || v.p[1] < c.y - 3.f) continue;
            float cx, cz, hx, hz, yaw;
            cv.groundBox(i, cx, cz, hx, hz, yaw);
            const float d = std::max(0.f, std::hypot(cx - c.x, cz - c.z) - std::min(hx, hz));
            if (d >= R) continue;
            giantHitCar(ctx, gs, *src, i, V3{cx - c.x, 0.f, cz - c.z}, 12.f * (1.f - 0.5f * d / R));
            ++gStats.carHits;
        }
    }
    gStats.unitHits += (uint64_t)out.units;
    gStats.structHits += (uint64_t)out.structs;
    gStats.unitDamage += out.unitDmg;
    gStats.structDamage += out.structDmg;
    return out;
}

void burstSac(GameContext& ctx, GiantSystem& gs, GiantEntity& g, int k, bool shot) {
    if (k < 0 || (size_t)k >= g.sacs.size() || g.sacs[(size_t)k].burst) return;
    GiantSac& s = g.sacs[(size_t)k];
    s.burst = true;
    ++gStats.sacBursts;
    if (shot) ++gStats.sacShot;
    const GiantTierSpec& sp = g.spec();
    V3 at = sacWorld(g, s);
    pushFx(gs, GiantFxKind::SacBurst, g, at, {}, 1.f, k);
    V3 ground{at.x, g.pos.y, at.z};
    const AreaOut o = areaDamage(ctx, gs, ground, sp.sacBurstR, sp.sacUnitDmg, sp.sacStructDmg, 0.f, &g);
    gStats.sacUnitDamage += o.unitDmg;
    zombiePush(gs, ground, sp.sacBurstR, 4.f, giantCombatTuning().sacZombieLethality);
    gStats.sacZombieBlasts += 1;
}

Per& perOf(const GiantEntity& g) {
    Per& p = gPer[g.id];
    if (p.order.size() != g.sacs.size()) {   // fixed shuffled order (threshold bursts)
        p.order.resize(g.sacs.size());
        for (size_t k = 0; k < p.order.size(); ++k) p.order[k] = (int)k;
        uint32_t r = g.id * 2654435761u + 17u;
        for (size_t k = p.order.size(); k > 1; --k) { const size_t j = (size_t)(rand01(r) * (float)k) % k; std::swap(p.order[k - 1], p.order[j]); }
    }
    return p;
}

void die(GameContext& ctx, GiantSystem& gs, GiantEntity& g) {
    g.hp = 0.f;
    g.setState(GiantEntity::State::Dying);
    g.clip = GiantClip::Death;
    g.clipT = 0.f;
    g.clipSpeed = 1.f;
    g.hasTarget = false;
    g.vel = {};
    perOf(g).burstT = 0.f;
    ++gStats.deaths;
    {
        Life& L = gLife[g.id];
        L.death = ctx.time;
        std::printf("  [giants] %s #%u killed at t %.1f: time to kill %.1f s (first hit t %.1f)\n", g.spec().name, g.id, ctx.time, L.firstHit >= 0 ? ctx.time - L.firstHit : -1.0, L.firstHit);
    }
    if (!(g.combatFlags & F_REWARDED)) {
        g.combatFlags |= F_REWARDED;
        const double r = giantCombatTuning().reward[ti(g)];
        if (ctx.economy) { ctx.economy->creditBounty(r, g.tier == GiantTier::Hulk ? "giant kill (Hulk)" : g.tier == GiantTier::Behemoth ? "giant kill (Behemoth)" : "giant kill (Colossus)", ctx.time); }
        gStats.rewardPaid += r;
        ++gStats.rewards;
    }
    pushFx(gs, GiantFxKind::Roar, g, g.pos + V3{0.f, g.height() * 0.9f, 0.f});
}

// Target search: the nearest visible unit within the tier's aggro radius, else the strongest noise heard.
void pickTarget(GameContext& ctx, GiantEntity& g, Per& per) {
    const GiantCombatTuning& T = giantCombatTuning();
    const float R = T.aggro[ti(g)];
    int best = -1;
    float bd = R;
    if (ctx.soldiers) {
        const SoldierPool& P = *ctx.soldiers;
        for (uint32_t i = 0; i < (uint32_t)P.capacity(); ++i) {
            if (!P.used[i] || !P.alive(i) || P.state[i] == SoldierState::Descending || P.post[i] == POST_INSIDE) continue;
            float d = d2D(P.pos[i], g.pos);
            if ((int)i == per.lockSoldier) d *= 0.75f;   // hysteresis: keep the current victim unless another is clearly closer
            if (d < bd) { bd = d; best = (int)i; }
        }
    }
    const bool had = g.hasTarget;
    if (best >= 0) {
        if (per.lockSoldier != best) ++gStats.targetsUnit;
        per.lockSoldier = best;
        g.target = ctx.soldiers->pos[(uint32_t)best];
        g.hasTarget = true;
    } else {
        per.lockSoldier = -1;
        float bs = 0.f;
        const Noise* bn = nullptr;
        for (const Noise& n : gNoise) {
            const float d = d2D(n.pos, g.pos), reach = n.radius * T.noiseMul * (1.f - n.age / n.life);
            if (d > reach) continue;
            const float s = n.strength * (1.f - n.age / n.life) / (1.f + d / 30.f);
            if (s > bs) { bs = s; bn = &n; }
        }
        if (bn) {
            if (!had || d2D(g.target, bn->pos) > 8.f) ++gStats.targetsNoise;
            g.target = bn->pos;
            g.hasTarget = true;
        }
        // else keep the last target (walk to where the noise was) until reached
        else if (g.hasTarget && d2D(g.target, g.pos) < g.spec().reach) g.hasTarget = false;
    }
    (void)had;
}

// Something to smash within reach in front: a unit, a solid wall piece or a structure. Returns the impact point.
bool attackPoint(GameContext& ctx, GiantSystem& gs, const GiantEntity& g, V3& at, bool& structTarget) {
    const GiantTierSpec& sp = g.spec();
    // in reach: the clip's impact point (turned onto the target) lands within 0.6 x splash of it
    ClipEv ev;
    const float reach = clipEvent(g.tier, GiantClip::Attack, "impact", ev) ? std::hypot(ev.at.x, ev.at.z) + 0.6f * sp.splash : sp.reach + 0.5f * sp.splash;
    const V3 f = fwdOf(g.yaw);
    float bd = 1e9f;
    auto consider = [&](V3 p, bool st) {
        if (std::fabs(p.y - g.pos.y) > std::max(3.f, 0.6f * g.height())) return;   // on a roof above it
        const float d = d2D(p, g.pos);
        if (d > reach) return;
        const float front = ((p.x - g.pos.x) * f.x + (p.z - g.pos.z) * f.z) / std::max(d, 0.01f);
        if (d > sp.footprint + 1.f && front < -0.2f) return;   // behind: turn first (G1 steers to the target)
        if (d < bd) { bd = d; at = p; structTarget = st; }
    };
    if (ctx.soldiers) {
        const SoldierPool& P = *ctx.soldiers;
        for (uint32_t i = 0; i < (uint32_t)P.capacity(); ++i)
            if (P.used[i] && P.alive(i) && P.state[i] != SoldierState::Descending && P.post[i] != POST_INSIDE) consider(P.pos[i], false);
    }
    if (ctx.walls) {
        const Walls& W = *ctx.walls;
        for (const WallPiece& p : W.pieces()) {
            if (!p.solid()) continue;
            const WallNode &a = W.nodes()[p.a], &b = W.nodes()[p.b];
            const float ex = b.x - a.x, ez = b.z - a.z, L2 = ex * ex + ez * ez;
            const float t = L2 > 1e-6f ? std::clamp(((g.pos.x - a.x) * ex + (g.pos.z - a.z) * ez) / L2, 0.f, 1.f) : 0.f;
            consider({a.x + ex * t, a.y, a.z + ez * t}, true);
        }
    }
    if (gs.world)
        for (const Structure& s : gs.world->structures().all())
            if (s.solid()) consider(s.pos, true);
    return bd < 1e8f;
}

void stepKnockback(GameContext& ctx, float dt) {
    if (!ctx.soldiers) return;
    SoldierPool& P = *ctx.soldiers;
    for (uint32_t i = 0; i < (uint32_t)gKnock.size() && i < (uint32_t)P.capacity(); ++i) {
        Knock& k = gKnock[i];
        if (k.t <= 0.f) continue;
        k.t -= dt;
        if (!P.used[i] || P.gen[i] != k.gen || P.post[i] != POST_NONE) { k.t = 0.f; continue; }
        const V3 np = P.pos[i] + k.v * dt;
        const bool ok = !ctx.nav || !ctx.nav->ready() || (ctx.nav->walkable(np.x, np.z) && ctx.nav->walkLine(P.pos[i], np));
        if (!ok) { k.t = 0.f; continue; }   // a wall / facade / car stops the push (no clipping)
        gStats.knockMax = std::max(gStats.knockMax, (double)std::hypot(k.v.x, k.v.z) * dt);
        P.pos[i].x = np.x; P.pos[i].z = np.z;
        k.v = k.v * std::max(0.f, 1.f - 3.f * dt);
    }
}

// ---- Session C: soldiers vs giants -------------------------------------------------------------------------------------
// Where the current attack will land, predicted during the wind-up (the giant turns the clip's impact point onto the
// attack point): the clip's impact distance along the bearing to the attack point. tI = impact time in the clip.
V3 predictedImpact(const GiantEntity& g, const Per& per, float& tI) {
    const GiantTierSpec& sp = g.spec();
    ClipEv ev;
    const bool hasEv = clipEvent(g.tier, GiantClip::Attack, "impact", ev);
    const float tA = hasEv ? ev.length : std::max(0.3f, sp.attackTime);
    tI = hasEv ? ev.t : tA * std::clamp(sp.impactFrac, 0.05f, 0.95f);
    V3 dir{per.attackAt.x - g.pos.x, 0.f, per.attackAt.z - g.pos.z};
    const float l = std::hypot(dir.x, dir.z);
    dir = l > 0.1f ? dir * (1.f / l) : fwdOf(g.yaw);
    const float r = hasEv && (std::fabs(ev.at.x) + std::fabs(ev.at.z)) > 0.3f ? std::hypot(ev.at.x, ev.at.z)
                                                                               : std::clamp(l, sp.footprint * 0.6f, sp.reach);
    return {g.pos.x + dir.x * r, g.pos.y, g.pos.z + dir.z * r};
}

// Aim point of soldier at p on giant g: snipers / MGs (wantSac) the intact sac facing them best (weak point), else the
// near side of the body at mid height. sac = the sac index aimed at (-1 body).
V3 aimPoint(const GiantEntity& g, V3 p, bool wantSac, int& sac) {
    const float d = d2D(p, g.pos);
    V3 to{p.x - g.pos.x, 0.f, p.z - g.pos.z};
    to = d > 0.01f ? to * (1.f / d) : fwdOf(g.yaw);
    if (wantSac) {
        if (sac >= 0 && ((size_t)sac >= g.sacs.size() || g.sacs[(size_t)sac].burst)) sac = -1;
        float bs = 0.15f;
        int keep = sac;
        if (keep < 0)
            for (size_t k = 0; k < g.sacs.size(); ++k) {
                if (g.sacs[k].burst) continue;
                const V3 w = sacWorld(g, g.sacs[k]);
                V3 o{w.x - g.pos.x, 0.f, w.z - g.pos.z};
                const float ol = std::hypot(o.x, o.z);
                const float facing = ol > 0.05f ? (o.x * to.x + o.z * to.z) / ol : 0.f;
                const float s = facing + 0.3f * ol / std::max(0.5f, g.footprintRadius()) - 0.02f * std::fabs(w.y - g.pos.y - 0.5f * g.height());
                if (s > bs) { bs = s; keep = (int)k; }
            }
        sac = keep;
        if (sac >= 0) return sacWorld(g, g.sacs[(size_t)sac]);
    } else sac = -1;
    const float k = std::min(bodyRadius(g) * 0.7f, d * 0.5f);
    return {g.pos.x + to.x * k, g.pos.y + aimLift(g) + 1.1f, g.pos.z + to.z * k};
}

// A walkable point `want` m from `from`, away from it through p (fanned out when the straight way is blocked), on p's
// island. false: none found.
bool fleePoint(const NavGrid& nav, V3 p, V3 from, float want, float yawHint, V3& out) {
    V3 dir{p.x - from.x, 0.f, p.z - from.z};
    const float l = std::hypot(dir.x, dir.z);
    dir = l > 0.2f ? dir * (1.f / l) : V3{std::cos(yawHint), 0.f, -std::sin(yawHint)};   // under it: sideways
    const uint32_t isl = nav.walkable(p.x, p.z) ? nav.island(p.x, p.z) : 0u;
    static const float kA[7] = {0.f, 0.6f, -0.6f, 1.2f, -1.2f, 1.8f, -1.8f};
    for (float a : kA) {
        const float c = std::cos(a), s = std::sin(a);
        const V3 d{dir.x * c - dir.z * s, 0.f, dir.x * s + dir.z * c};
        for (float w : {want, want * 0.8f}) {
            V3 o;
            const V3 g{from.x + d.x * w, p.y, from.z + d.z * w};
            if (!nav.nearestWalkable(g, 4.f, o, isl)) continue;
            if (d2D(o, from) < std::min(want - 1.5f, d2D(p, from) + 1.f)) continue;   // not further away: try another bearing
            o.y = nav.surface(o.x, o.z);
            out = o;
            return true;
        }
    }
    return false;
}

bool gFleeOff = false;   // TEST HOOK `giant flee off`: soldiers stand (slam / knockback mechanics tests)

bool giantFleeFor(const GameContext& ctx, GiantSystem& gs, uint32_t i, V3& to, bool& urgent) {
    if (gFleeOff || !ctx.soldiers || !ctx.nav || !ctx.nav->ready()) return false;
    const SoldierPool& P = *ctx.soldiers;
    const GiantCombatTuning& T = giantCombatTuning();
    const V3 p = P.pos[i];
    const Squad* sq = ctx.squads ? ctx.squads->get(P.squad[i]) : nullptr;
    const bool engineer = sq && sq->type == SquadType::Engineer;
    // the most pressing giant: a wind-up whose splash covers him > within the standoff (engineers: the aggro radius)
    int prio = 0;
    V3 from;
    float want = 0.f, yawHint = 0.f;
    for (const GiantEntity& g : gs.giants()) {
        if (!giantActive(g)) continue;   // [G1 gate]
        if (p.y - g.pos.y > std::max(3.f, 0.6f * g.height())) continue;   // on a roof above its reach
        const int t = ti(g);
        const float d = d2D(p, g.pos);
        if (g.state == GiantEntity::State::Attack && !(g.combatFlags & F_IMPACT)) {
            auto it = gPer.find(g.id);
            if (it != gPer.end()) {
                float tI = 0.f;
                const V3 c = predictedImpact(g, it->second, tI);
                const float R = g.spec().splash + T.dodgeMargin;
                if (d2D(p, c) < R && prio < 3) { prio = 3; from = c; want = R + 1.5f; yawHint = g.yaw; }
            }
        }
        if (engineer && d < T.aggro[t] && prio < 2) { prio = 2; from = g.pos; want = T.aggro[t] + T.engineerMargin; yawHint = g.yaw; }
        const float so = P.cls[i] == SoldierClass::Flamethrower ? std::min(T.standoff[t], T.flamerStandoff) : T.standoff[t];
        if (!engineer && d < so && prio < 1) { prio = 1; from = g.pos; want = so + T.backoff; yawHint = g.yaw; }
    }
    if (!prio) return false;
    urgent = prio == 3;
    return fleePoint(*ctx.nav, p, from, want, yawHint, to);
}

} // namespace

void giantsFlame(GameContext& ctx, GiantSystem& gs, const FlameCone& c) {
    const GiantCombatTuning& T = giantCombatTuning();
    if (!finite3(c.origin) || !finite3(c.dir) || !(c.range > 0.f) || !(c.seconds > 0.f)) return;
    const float tanA = std::tan(std::clamp(c.coneDeg, 1.f, 80.f) * 0.0174533f);
    std::vector<uint32_t> ids;
    for (const GiantEntity& g : gs.giants()) if (g.alive()) ids.push_back(g.id);
    for (uint32_t id : ids) {
        GiantEntity* g = gs.get(id);
        if (!g || !g->alive()) continue;
        if (d2D(c.origin, g->pos) > c.range + bodyRadius(*g) + 2.f) continue;
        // samples along the cone axis: the body cylinder within the cone's radius there
        bool hit = false;
        V3 hp;
        for (float t = 0.25f; t <= c.range && !hit; t += 0.5f) {
            const V3 q = c.origin + c.dir * t;
            if (q.y < g->pos.y - 1.f || q.y > g->pos.y + bodyHeight(*g)) continue;
            if (d2D(q, g->pos) < bodyRadius(*g) + t * tanA) { hit = true; hp = q; }
        }
        if (!hit) continue;
        const float dmg = T.flameDps * c.seconds;
        if (giantDamage(ctx, gs, id, dmg, hp, nullptr)) { ++gStats.flameHits; gStats.flameDamage += dmg; }
    }
}

void giantsBlast(GameContext& ctx, GiantSystem& gs, V3 p, float scale, bool car) {
    const GiantCombatTuning& T = giantCombatTuning();
    if (!(scale > 0.f) || !finite3(p)) return;
    const float R = 6.f * std::max(0.3f, scale);   // Combat::kBlastRadius x scale
    std::vector<uint32_t> ids;
    for (const GiantEntity& g : gs.giants()) if (g.alive()) ids.push_back(g.id);
    for (uint32_t id : ids) {
        GiantEntity* g = gs.get(id);
        if (!g || !g->alive()) continue;
        if (p.y > g->pos.y + g->height() + R || p.y < g->pos.y - R) continue;
        const float dc = d2D(p, g->pos);
        const float d = std::max(0.f, dc - bodyRadius(*g));
        if (d >= R) continue;
        float dmg = T.blastDmg * scale * (1.f - 0.5f * d / R);
        if (car) dmg = std::min(dmg, T.carBlastCapFrac * g->hpMax);   // car / fuel blasts: capped (player weapons are not)
        if (gStats.blastHits < 40)
            std::printf("  [giants] blast at (%.1f %.1f) scale %.2f hits %s #%u (%.1f m from the body): %.0f dmg, hp %.0f%s\n", p.x, p.z, scale, g->spec().name, id, d, dmg, g->hp, car ? " (car, capped)" : "");
        // the body point nearest the blast (a sac there bursts: weak point)
        const float k = dc > 0.01f ? std::min(bodyRadius(*g), dc) / dc : 0.f;
        const V3 hp{g->pos.x + (p.x - g->pos.x) * k, std::clamp(p.y, g->pos.y + 0.5f, g->pos.y + bodyHeight(*g)), g->pos.z + (p.z - g->pos.z) * k};
        if (giantDamage(ctx, gs, id, dmg, hp, nullptr)) { ++gStats.blastHits; gStats.blastDamage += dmg; }
    }
}

const GiantCombatTuning& giantCombatTuning() { loadTuning(); return gTune; }
const GiantSpawnTuning& giantSpawnTuning() { loadTuning(); return gSpawn; }
GiantCombatStats& giantCombatStats() { return gStats; }

bool giantDamage(GameContext& ctx, GiantSystem& gs, uint32_t id, float dmg, V3 hitPos, bool* sacHit) {
    if (sacHit) *sacHit = false;
    GiantEntity* gp = gs.get(id);
    if (!gp || !giantActive(*gp) || !(dmg > 0.f) || !std::isfinite(dmg)) return false;   // [G1 gate] placed giants only
    GiantEntity& g = *gp;
    if (g.combatFlags & F_GOD) return false;   // TEST HOOK `giant god ID on` (nav / look scripts: combat never ends them)
    const GiantCombatTuning& T = giantCombatTuning();
    // a hit landing on a sac bursts it: bonus damage + its radiation splash
    int sk = -1;
    float sd = 1e9f;
    for (size_t k = 0; k < g.sacs.size(); ++k) {
        if (g.sacs[k].burst) continue;
        const float d = std::sqrt(dot(sacWorld(g, g.sacs[k]) - hitPos, sacWorld(g, g.sacs[k]) - hitPos));
        if (d < g.sacs[k].r * T.sacHitScale && d < sd) { sd = d; sk = (int)k; }
    }
    float total = dmg;
    if (gLife[g.id].firstHit < 0.0) gLife[g.id].firstHit = ctx.time;
    if (sk >= 0) {
        total += T.sacBonusFrac * g.hpMax;
        burstSac(ctx, gs, g, sk, true);
        if (sacHit) *sacHit = true;
    }
    g.hp -= total;
    gStats.damageTaken += total;
    if (!std::isfinite(g.hp)) { gStats.nan = true; g.hp = 0.f; }
    // threshold bursts (approved: sac k of the shuffled order pops when health < 1 - (k + 1) / (n + 1))
    Per& per = perOf(g);
    const int n = (int)g.sacs.size();
    const float frac = g.hpMax > 0.f ? g.hp / g.hpMax : 0.f;
    for (int k = 0; k < n && g.hp > 0.f; ++k)
        if (frac < 1.f - (float)(k + 1) / (float)(n + 1)) burstSac(ctx, gs, g, per.order[(size_t)k], false);
    if (g.hp <= 0.f) die(ctx, gs, g);
    return true;
}

void giantsCombatTick(GameContext& ctx, GiantSystem& gs, float dt) {
    const GiantCombatTuning& T = giantCombatTuning();
    stepKnockback(ctx, dt);
    for (Noise& n : gNoise) n.age += dt;
    gNoise.erase(std::remove_if(gNoise.begin(), gNoise.end(), [](const Noise& n) { return n.age >= n.life; }), gNoise.end());
    for (GiantEntity& g : gs.giants()) {
        if (!g.placed) continue;   // [G1 gate] not placed yet (nav tiles decoding): no targeting / attacks
        if (!finite3(g.pos) || !std::isfinite(g.hp)) gStats.nan = true;
        gStats.maxStuck = std::max(gStats.maxStuck, (double)g.maxStuck);
        gStats.maxPen = std::max(gStats.maxPen, (double)g.maxPen);
        Per& per = perOf(g);
        const GiantTierSpec& sp = g.spec();
        const int t = ti(g);
        switch (g.state) {
        case GiantEntity::State::Walk:
        case GiantEntity::State::Stunned: {
            per.cooldown -= dt;
            per.scan -= dt;
            per.roarIn -= dt;
            if (per.scan <= 0.f) {
                per.scan = T.rescan;
                const bool had = g.hasTarget;
                pickTarget(ctx, g, per);
                if (g.hasTarget && !had && per.roarIn <= 0.f) {   // spots a target: roar (at most every 10 s)
                    per.roarIn = 10.f;
                    ++gStats.roars;
                    pushFx(gs, GiantFxKind::Roar, g, g.pos + V3{0.f, g.height() * 0.9f, 0.f});
                }
            }
            else if (per.lockSoldier >= 0 && ctx.soldiers && (uint32_t)per.lockSoldier < ctx.soldiers->capacity()) g.target = ctx.soldiers->pos[(uint32_t)per.lockSoldier];
            if (g.state == GiantEntity::State::Stunned || per.cooldown > 0.f) break;
            V3 at;
            bool st = false;
            if (attackPoint(ctx, gs, g, at, st)) {
                per.attackAt = at;
                per.attackStruct = st;
                g.setState(GiantEntity::State::Attack);
                g.clip = GiantClip::Attack;
                g.clipT = 0.f;
                g.clipSpeed = 1.f;
                g.vel = {};
                g.combatFlags &= ~F_IMPACT;
                ++gStats.attacks;
            }
            break;
        }
        case GiantEntity::State::Attack: {
            ClipEv ev;
            const bool hasEv = clipEvent(g.tier, GiantClip::Attack, "impact", ev);
            const float tA = hasEv ? ev.length : std::max(0.3f, sp.attackTime);
            const float tI = hasEv ? ev.t : tA * std::clamp(sp.impactFrac, 0.05f, 0.95f);
            g.vel = {};
            // wind-up: turn to face the attack point (bounded rate)
            if (g.stateTime < tI * 0.8f) {
                // the impact point of the clip (the Colossus stomps on its left) is turned onto the attack point
                const float phi = hasEv && (std::fabs(ev.at.x) + std::fabs(ev.at.z)) > 0.3f ? std::atan2(ev.at.x, ev.at.z) : 0.f;
                const float want = std::atan2(per.attackAt.x - g.pos.x, per.attackAt.z - g.pos.z) - phi;
                float dy = want - g.yaw;
                while (dy > 3.14159265f) dy -= 6.2831853f;
                while (dy < -3.14159265f) dy += 6.2831853f;
                const float mx = 1.6f * dt;
                g.yaw += std::clamp(dy, -mx, mx);
            }
            if (!(g.combatFlags & F_IMPACT) && g.stateTime >= tI) {
                g.combatFlags |= F_IMPACT;
                ++gStats.impacts;
                const V3 f = fwdOf(g.yaw);
                // where the fists / foot land (the clip's impact point), else in front at the target (within reach)
                V3 c;
                if (hasEv) c = modelToWorld(g, {ev.at.x, 0.f, ev.at.z});
                else { const float dAt = std::clamp(d2D(per.attackAt, g.pos), sp.footprint * 0.6f, sp.reach); c = {g.pos.x + f.x * dAt, g.pos.y, g.pos.z + f.z * dAt}; }
                c.y = g.pos.y;
                pushFx(gs, GiantFxKind::Stomp, g, c, f);
                const AreaOut o = areaDamage(ctx, gs, c, sp.splash, sp.unitDmg, sp.structDmg, T.knockSpeed, &g);
                zombiePush(gs, c, sp.splash, 9.f + 2.f * (float)t, 1.2f);
                if (g.tier == GiantTier::Colossus) {   // stomp radiation pulse: an immediate hit on the ring (pools: D)
                    areaDamage(ctx, gs, c, sp.splash * T.pulseMul, T.pulseUnitDmg, 0.f, 0.f);
                    zombiePush(gs, c, sp.splash * T.pulseMul, 3.f, T.sacZombieLethality);
                }
                if (ctx.events) ctx.events->noise.push_back({c, 1.5f, 60.f + 30.f * (float)t, 4.f});
                if (gStats.impacts <= 40)
                    std::printf("  [giants] %s #%u impact at (%.1f %.1f) t %.1f: %d units %.0f dmg, %d structures %.0f dmg\n", sp.name, g.id, c.x, c.z, ctx.time, o.units, o.unitDmg, o.structs, o.structDmg);
            }
            if (g.stateTime >= tA) {
                g.setState(GiantEntity::State::Walk);
                g.clip = GiantClip::Walk;
                g.clipT = 0.f;
                per.cooldown = T.attackCooldown;
                per.scan = 0.f;
            }
            break;
        }
        case GiantEntity::State::Dying: {
            g.vel = {};
            g.hasTarget = false;
            const float tD = clipLength(g.tier, GiantClip::Death, T.deathTime[t]);
            // all remaining sacs burst, staggered 0.09 s
            per.burstT -= dt;
            if (per.burstT <= 0.f)
                for (size_t k = 0; k < g.sacs.size(); ++k)
                    if (!g.sacs[k].burst) { burstSac(ctx, gs, g, (int)k, false); per.burstT = 0.09f; break; }
            const V3 f = fwdOf(g.yaw);
            const float S = g.height() / 0.86f;
            ClipEv core, land;
            const bool hasCore = clipEvent(g.tier, GiantClip::Death, "coreBurst", core);
            const bool hasLand = clipEvent(g.tier, GiantClip::Death, "land", land);
            if (g.tier == GiantTier::Colossus && !(g.combatFlags & F_CORE) && g.stateTime >= (hasCore ? core.t : tD * T.coreFrac)) {
                g.combatFlags |= F_CORE;
                const V3 cp = hasCore ? modelToWorld(g, core.at) : g.pos + V3{0.f, g.height() * 0.53f, 0.f} + f * (sp.footprint * 0.4f);
                const float R = sp.coreR > 0.f ? sp.coreR : core.r;
                pushFx(gs, GiantFxKind::CoreBurst, g, cp);
                const AreaOut o = areaDamage(ctx, gs, {cp.x, g.pos.y, cp.z}, R, sp.coreUnitDmg, sp.coreStructDmg, T.knockSpeed, &g);
                gStats.coreHits += (uint64_t)(o.units + o.structs);
                zombiePush(gs, {cp.x, g.pos.y, cp.z}, R, 14.f, 2.f);
                std::printf("  [giants] %s #%u core burst at (%.1f %.1f) r %.1f: %d units, %d structures\n", sp.name, g.id, cp.x, cp.z, R, o.units, o.structs);
            }
            if (!(g.combatFlags & F_LANDED) && g.stateTime >= (hasLand ? land.t : tD * T.landFrac[t])) {
                g.combatFlags |= F_LANDED;
                // the body lands along its facing: the clip's landing centre, else 0.45 x its length ahead
                V3 c = hasLand ? modelToWorld(g, {land.at.x, 0.f, land.at.z}) : g.pos + f * (0.45f * S);
                c.y = g.pos.y;
                pushFx(gs, GiantFxKind::DeathFall, g, c, f);
                if (sp.fallR > 0.f) {   // the Hulk: no fall damage (owner)
                    const AreaOut o = areaDamage(ctx, gs, c, sp.fallR, sp.fallUnitDmg, sp.fallStructDmg, 0.f, &g);
                    gStats.fallHits += (uint64_t)(o.units + o.structs);
                    gStats.fallUnitDamage += o.unitDmg;
                    gStats.fallStructDamage += o.structDmg;
                    zombiePush(gs, c, sp.fallR, 8.f, 3.f);
                    std::printf("  [giants] %s #%u fell at (%.1f %.1f) r %.1f: %d units %.0f dmg, %d structures %.0f dmg\n", sp.name, g.id, c.x, c.z, sp.fallR, o.units, o.unitDmg, o.structs, o.structDmg);
                }
            }
            if (g.stateTime >= tD) g.setState(GiantEntity::State::Dead);
            break;
        }
        case GiantEntity::State::Dead: g.vel = {}; g.hasTarget = false; break;
        }
        if (g.state == GiantEntity::State::Attack || g.state == GiantEntity::State::Dying) g.clipSpeed = 1.f;
    }
    // forget removed giants
    for (auto it = gPer.begin(); it != gPer.end();) it = gs.get(it->first) ? std::next(it) : gPer.erase(it);
    // SoldierAI hooks (soldiers acquire giants as targets): installed once the world is known
    static GiantSystem* installed = nullptr;
    if (gs.world && installed != &gs) {
        installed = &gs;
        SoldierAI& ai = const_cast<SoldierAI&>(gs.world->ai());   // GameWorld owns it non-const (no extra accessor needed)
        GiantSystem* G = &gs;
        ai.extraTargets = [G](const GameContext& c, uint32_t i, float range, SoldierAI::Cand* out, int maxOut) {
            int n = 0;
            const V3 p = c.soldiers->pos[i];
            const SoldierClass cls = c.soldiers->cls[i];
            const bool wantSac = cls == SoldierClass::Sniper || cls == SoldierClass::MachineGunner;   // weak points
            for (const GiantEntity& g : G->giants()) {
                if (n >= maxOut) break;
                if (!giantActive(g)) continue;   // [G1 gate] placed giants only
                const float d = d2D(p, g.pos);
                if (d > range + bodyRadius(g)) continue;
                SoldierAI::Cand e;
                int sac = -1;
                e.pos = aimPoint(g, p, wantSac, sac);   // the aim point (SoldierAI lowers it by the torso height)
                e.vel = g.vel;
                e.giant = g.id;
                e.sac = sac;
                e.giantTop = std::max(0.f, g.pos.y + bodyHeight(g) - 0.5f - e.pos.y);
                out[n++] = e;
            }
            return n;
        };
        ai.extraFollow = [G](const GameContext& c, uint32_t i, uint32_t id, int& sac, float& top, V3& pos, V3& vel) {
            const GiantEntity* g = G->get(id);
            if (!g || !giantActive(*g)) return false;   // [G1 gate] placed, alive giants only
            const SoldierClass cls = c.soldiers->cls[i];
            pos = aimPoint(*g, c.soldiers->pos[i], cls == SoldierClass::Sniper || cls == SoldierClass::MachineGunner, sac);
            top = std::max(0.f, g->pos.y + bodyHeight(*g) - 0.5f - pos.y);
            pos = pos + g->vel * (float)kTickDt;
            vel = g->vel;
            return true;
        };
        ai.giantFlee = [G](const GameContext& c, uint32_t i, V3& to, bool& urgent) { return giantFleeFor(c, *G, i, to, urgent); };
        gs.world->engineers().giantDanger = [G](V3 p, float margin) {
            for (const GiantEntity& g : G->giants())
                if (giantActive(g) && d2D(p, g.pos) < giantCombatTuning().aggro[ti(g)] + margin && p.y - g.pos.y < std::max(3.f, 0.6f * g.height())) return true;
            return false;
        };
        gs.world->vehicles().giantAim = [G](V3 from, float range, V3& aim) {
            float bd = 1e9f;
            for (const GiantEntity& g : G->giants()) {
                if (!giantActive(g)) continue;   // [G1 gate]
                const float d = d2D(from, g.pos);
                if (d > range + bodyRadius(g) || d >= bd) continue;
                int sac = -1;
                aim = aimPoint(g, from, false, sac);
                bd = d;
            }
            return bd < 1e8f;
        };
        gs.world->combat().onBlast = [G](GameContext& c, V3 p, float scale, bool car) { giantsBlast(c, *G, p, scale, car); };
        gs.world->gas().onFlame = [G](const FlameCone& fc) { giantsFlame(G->world->context(), *G, fc); };
    }
}

void giantsAfterCombat(GameContext& ctx, GiantSystem& gs) {
    if (!ctx.events) return;
    // noise -> what giants hear (merged per 8 m spot)
    for (const NoiseEvent& e : ctx.events->noise) {
        Noise* m = nullptr;
        for (Noise& o : gNoise) if (std::fabs(o.pos.x - e.pos.x) < 8.f && std::fabs(o.pos.z - e.pos.z) < 8.f) { m = &o; break; }
        if (m) { m->age = 0.f; m->strength = std::max(m->strength, e.intensity); m->radius = std::max(m->radius, e.radius); m->life = std::max(e.duration, 1.f); }
        else if (gNoise.size() < 64) gNoise.push_back({e.pos, e.intensity, e.radius, 0.f, std::max(e.duration, 1.f)});
    }
    if (gs.giants().empty()) return;
    // rounds of this tick vs the giants' bodies (the GPU ray still runs on through: zombies behind can be hit too)
    for (const ShotEvent& s : ctx.events->shots) {
        if (!finite3(s.origin) || !finite3(s.dir)) continue;
        ++gStats.roundsTested;
        float bt = 1e9f;
        GiantEntity* bg = nullptr;
        V3 bp;
        int bsac = -1;
        for (GiantEntity& g : gs.giants()) {
            if (!giantActive(g)) continue;   // [G1 gate] placed giants only
            if (d2D(s.origin, g.pos) > s.maxDist + bodyRadius(g) + 2.f) continue;
            float t = rayCylinder(s.origin, s.dir, s.maxDist, g.pos, bodyRadius(g), bodyHeight(g));
            int sk = -1;
            for (size_t k = 0; k < g.sacs.size(); ++k) {   // sacs stick out of the body: a round can catch one first
                if (g.sacs[k].burst) continue;
                const float ts = raySphere(s.origin, s.dir, s.maxDist, sacWorld(g, g.sacs[k]), g.sacs[k].r * giantCombatTuning().sacHitScale);
                if (ts >= 0.f && (t < 0.f || ts <= t + g.sacs[k].r)) { if (t < 0.f || ts < t) t = ts; sk = (int)k; }
            }
            if (t >= 0.f && t < bt) { bt = t; bg = &g; bp = s.origin + s.dir * t; bsac = sk; }
        }
        if (!bg) continue;
        // static geometry between the muzzle and the giant stops the round (buildings, cars)
        if (ctx.nav && ctx.nav->ready() && bt > 2.f && !ctx.nav->lineOfSight(s.origin + s.dir * 0.6f, bp - s.dir * 0.3f)) continue;
        ++gStats.roundsHit;
        if (bsac >= 0) bp = sacWorld(*bg, bg->sacs[(size_t)bsac]);
        const float dmg = s.damage * (s.turret ? giantCombatTuning().turretMul : 1.f);
        if (s.turret) ++gStats.turretHits;
        gStats.roundDamage += dmg;
        bool sac = false;
        const uint32_t id = bg->id;
        const V3 dir = s.dir;
        if (giantDamage(ctx, gs, id, dmg, bp, &sac))
            if (GiantEntity* g = gs.get(id)) pushFx(gs, GiantFxKind::Hit, *g, bp, dir, dmg);
    }
}

// ---- script verbs / metrics (GiantScript.cpp calls these after its own) -------------------------------------------------
//   giant damage ID HP [X Y Z]   apply damage (a hit at X Y Z: sac test)      giant kill ID     hp -> 0
//   giant sacshot ID K           a round on sac K (bursts it)                   giant attack ID   force an attack now
//   giant spawnroll              roll tonight's spawns now (GiantsSpawn.cpp)
// metrics: giant_hp ID, giant_hpmax ID, giant_state ID (0 walk 1 attack 2 stunned 3 dying 4 dead), giant_sacs_left ID (intact),
//   giant_target ID (1 has a target), giantc_attacks impacts unit_hits struct_hits knockbacks sac_bursts sac_shot rounds_hit
//   deaths rewards reward_paid fall_hits fall_unit_dmg fall_struct_dmg core_hits unit_dmg struct_dmg knock_max nan
//   targets_unit targets_noise zombie_pushes, giants_spawned T, giants_first_day T, giants_alive [T]
bool giantsCombatVerb(GameWorld& w, const ScriptLine& L, std::string& err) {
    if (L.verb != "giant" || L.args.empty()) return false;
    const std::vector<std::string>& a = L.args;
    auto f = [&](size_t i) { return i < a.size() ? (float)std::atof(a[i].c_str()) : 0.f; };
    GiantSystem* gs = &w.giants();
    if (!gs) return false;
    GameContext& ctx = w.context();
    const std::string& s = a[0];
    if (s == "spawnroll") { giantsForceSpawnRoll(); return true; }
    if (s == "bomb") {   // giant bomb ID [flame]: the player's bombardment (real ability: price, cooldown) on the giant, along its facing
        if (a.size() < 2) { err = "giant bomb ID [flame]"; return true; }
        GiantEntity* g = gs->get((uint32_t)std::atoi(a[1].c_str()));
        if (!g) { err = "giant bomb: no giant " + a[1]; return true; }
        Command c;
        c.type = CommandType::CallAbility;
        c.pos = g->pos + fwdOf(g->yaw) * (2.f * g->spec().speed);   // where it will be when the bombs land (~2 s)
        c.facing = g->yaw;
        c.count = a.size() > 2 && a[2] == "flame" ? (int)AbilityKind::FlameBombard : (int)AbilityKind::Bombard;
        w.commands().push(c);
        return true;
    }
    if (s == "flee") { gFleeOff = a.size() > 1 && a[1] == "off"; return true; }   // TEST HOOK: giant flee off|on
    if (s == "hp" || s == "god") {   // TEST HOOKS: giant hp ID HP (sets hp and hpMax) / giant god ID on|off (takes no damage)
        if (a.size() < 3) { err = "giant hp ID HP | giant god ID on|off"; return true; }
        GiantEntity* g = gs->get((uint32_t)std::atoi(a[1].c_str()));
        if (!g) { err = "giant " + s + ": no giant " + a[1]; return true; }
        if (s == "hp") { g->hp = g->hpMax = std::max(1.f, f(2)); }
        else if (a[2] == "off") g->combatFlags &= ~F_GOD;
        else g->combatFlags |= F_GOD;
        return true;
    }
    if (s == "soldiers") {   // TEST / DEBUG: every soldier: state, distance to the nearest giant, lock (giant / sac), health
        const SoldierPool& P = *ctx.soldiers;
        for (uint32_t i = 0; i < (uint32_t)P.capacity(); ++i) {
            if (!P.used[i]) continue;
            float bd = 1e9f; uint32_t bid = 0;
            for (const GiantEntity& g : gs->giants()) if (g.alive() && d2D(P.pos[i], g.pos) < bd) { bd = d2D(P.pos[i], g.pos); bid = g.id; }
            std::printf("    soldier %u cls %d state %d pos %.1f %.1f hp %.0f mag %d lock %d giant %u sac %d nearest giant #%u %.1f m post %d\n", i, (int)P.cls[i], (int)P.state[i],
                        P.pos[i].x, P.pos[i].z, P.health[i], P.mag[i], P.target[i].active ? 1 : 0, P.target[i].giant, P.target[i].sac, bid, bd, (int)P.post[i]);
        }
        return true;
    }
    if (s == "damage" || s == "kill" || s == "sacshot" || s == "attack") {
        if (a.size() < 2) { err = "giant " + s + " ID ..."; return true; }
        GiantEntity* g = gs->get((uint32_t)std::atoi(a[1].c_str()));
        if (!g) { err = "giant " + s + ": no giant " + a[1]; return true; }
        if (s == "damage") giantDamage(ctx, *gs, g->id, f(2), a.size() >= 6 ? V3{f(3), f(4), f(5)} : V3{g->pos.x, -1000.f, g->pos.z}, nullptr);
        else if (s == "kill") giantDamage(ctx, *gs, g->id, g->hp + 1.f, {g->pos.x, -1000.f, g->pos.z}, nullptr);
        else if (s == "sacshot") {
            const size_t k = (size_t)std::atoi(a.size() > 2 ? a[2].c_str() : "0");
            if (k < g->sacs.size()) giantDamage(ctx, *gs, g->id, 0.6f, sacWorld(*g, g->sacs[k]), nullptr);
        } else if (s == "attack" && g->alive()) {
            Per& p = perOf(*g);
            p.attackAt = g->pos + fwdOf(g->yaw) * g->spec().reach;
            g->setState(GiantEntity::State::Attack);
            g->clip = GiantClip::Attack; g->clipT = 0.f; g->combatFlags &= ~F_IMPACT;
            ++gStats.attacks;
        }
        return true;
    }
    return false;
}

bool giantsCombatMetric(GameWorld& w, const std::string& m, const std::vector<std::string>& a, size_t& k, double& out, std::string& err) {
    if (m.rfind("giantc_", 0) != 0 && m.rfind("giant_", 0) != 0 && m.rfind("giants_", 0) != 0) return false;
    const GiantCombatStats& S = gStats;
    GiantSystem* gs = &w.giants();
    if (m == "giant_hp" || m == "giant_hpmax" || m == "giant_state" || m == "giant_sacs_left" || m == "giant_target" || m == "giant_x" || m == "giant_z") {
        if (k >= a.size()) { err = m + " ID"; return true; }
        const GiantEntity* g = gs ? gs->get((uint32_t)std::atoi(a[k++].c_str())) : nullptr;
        if (!g) { out = -1; return true; }
        if (m == "giant_hp") out = g->hp;
        else if (m == "giant_hpmax") out = g->hpMax;
        else if (m == "giant_state") out = (double)(int)g->state;
        else if (m == "giant_target") out = g->hasTarget ? 1 : 0;
        else if (m == "giant_x") out = g->pos.x;
        else if (m == "giant_z") out = g->pos.z;
        else { int n = 0; for (const GiantSac& s : g->sacs) n += s.burst ? 0 : 1; out = n; }
        return true;
    }
    if (m == "giant_ttk") {   // giant_ttk ID: s from its first damage to its death (-1 not dead yet)
        if (k >= a.size()) { err = "giant_ttk ID"; return true; }
        auto it = gLife.find((uint32_t)std::atoi(a[k++].c_str()));
        out = it != gLife.end() && it->second.death >= 0.0 && it->second.firstHit >= 0.0 ? it->second.death - it->second.firstHit : -1.0;
        return true;
    }
    if (m == "giants_spawned" || m == "giants_first_day" || m == "giants_alive") {
        int t = 0;
        if (k < a.size() && std::atoi(a[k].c_str()) >= 1 && std::atoi(a[k].c_str()) <= 3) t = std::atoi(a[k++].c_str());
        if (m == "giants_alive") {
            int n = 0;
            if (gs) for (const GiantEntity& g : gs->giants()) n += giantActive(g) && (t == 0 || (int)g.tier == t) ? 1 : 0;   // [G1 gate] placed giants only
            out = n;
        } else if (m == "giants_spawned") out = t ? (double)S.spawned[t - 1] : (double)(S.spawned[0] + S.spawned[1] + S.spawned[2]);
        else out = t ? S.firstDay[t - 1] : 0;
        return true;
    }
    if (m == "giantc_attacks") out = (double)S.attacks;
    else if (m == "giantc_impacts") out = (double)S.impacts;
    else if (m == "giantc_unit_hits") out = (double)S.unitHits;
    else if (m == "giantc_struct_hits") out = (double)S.structHits;
    else if (m == "giantc_knockbacks") out = (double)S.knockbacks;
    else if (m == "giantc_knock_max") out = S.knockMax;
    else if (m == "giantc_sac_bursts") out = (double)S.sacBursts;
    else if (m == "giantc_sac_shot") out = (double)S.sacShot;
    else if (m == "giantc_sac_unit_dmg") out = S.sacUnitDamage;
    else if (m == "giantc_rounds_hit") out = (double)S.roundsHit;
    else if (m == "giantc_rounds_tested") out = (double)S.roundsTested;
    else if (m == "giantc_deaths") out = (double)S.deaths;
    else if (m == "giantc_rewards") out = (double)S.rewards;
    else if (m == "giantc_reward_paid") out = S.rewardPaid;
    else if (m == "giantc_fall_hits") out = (double)S.fallHits;
    else if (m == "giantc_fall_unit_dmg") out = S.fallUnitDamage;
    else if (m == "giantc_fall_struct_dmg") out = S.fallStructDamage;
    else if (m == "giantc_core_hits") out = (double)S.coreHits;
    else if (m == "giantc_unit_dmg") out = S.unitDamage;
    else if (m == "giantc_struct_dmg") out = S.structDamage;
    else if (m == "giantc_damage_taken") out = S.damageTaken;
    else if (m == "giantc_targets_unit") out = (double)S.targetsUnit;
    else if (m == "giantc_targets_noise") out = (double)S.targetsNoise;
    else if (m == "giantc_zombie_pushes") out = (double)S.zombiePushes;
    else if (m == "giantc_roars") out = (double)S.roars;
    else if (m == "giantc_car_hits") out = (double)S.carHits;
    else if (m == "giantc_nan") out = S.nan ? 1 : 0;
    else if (m == "giantc_max_stuck") out = S.maxStuck;   // s, the longest any giant was stuck (alive or not any more)
    else if (m == "giantc_max_pen") out = S.maxPen;
    else if (m == "giantc_hit_frac") out = S.roundsTested ? (double)S.roundsHit / (double)S.roundsTested : 0.0;
    else if (m == "giantc_flame_hits") out = (double)S.flameHits;
    else if (m == "giantc_flame_dmg") out = S.flameDamage;
    else if (m == "giantc_vehicle_hits") out = (double)S.vehicleHits;
    else if (m == "giantc_vehicle_dmg") out = S.vehicleDamage;
    else if (m == "giantc_blast_hits") out = (double)S.blastHits;
    else if (m == "giantc_blast_dmg") out = S.blastDamage;
    else if (m == "giantc_turret_hits") out = (double)S.turretHits;
    else if (m == "giantc_round_dmg") out = S.roundDamage;
    else if (m == "giantc_soldier_nan" || m == "giantc_stuck_walkers") {   // soak: non-finite soldiers / walkers frozen > 20 s
        const SoldierPool& P = *w.context().soldiers;
        int n = 0;
        for (uint32_t i = 0; i < (uint32_t)P.capacity(); ++i) {
            if (!P.used[i]) continue;
            if (m == "giantc_soldier_nan") n += (finite3(P.pos[i]) && std::isfinite(P.health[i]) && finite3(P.vel[i])) ? 0 : 1;
            else n += P.alive(i) && P.state[i] == SoldierState::Moving && P.stateTime[i] > 20.f && std::hypot(P.vel[i].x, P.vel[i].z) < 0.05f ? 1 : 0;
        }
        out = n;
    }
    else if (m == "giantc_eng_pauses") out = (double)w.engineers().giantPauses();
    else if (m == "giantc_dodges") out = (double)w.ai().giantDodges();
    else if (m == "giantc_backoffs") out = (double)w.ai().giantBackoffs();
    else return false;
    return true;
}

} // namespace ttz::game
