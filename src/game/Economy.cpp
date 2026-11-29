// Military funding (WS-D): funding, ledger, passive income, kill rewards with seq dedupe (GAME_DESIGN 2, 14b).
#include "game/Economy.h"

#include "game/Buildings.h"
#include "game/Config.h"
#include "game/Logistics.h"
#include "game/Soldiers.h"
#include "game/Territory.h"

#include <algorithm>
#include <cmath>

namespace ttz::game {

void Economy::reset(const BalanceConfig& cfg) {
    cfg_ = &cfg;
    funding_ = cfg.economy.startFunding;
    lastKillSeq_ = 0; kills_ = 0; dupes_ = 0;
    killsByCause_[0] = killsByCause_[1] = killsByCause_[2] = 0;
    byKind_.fill(0.0);
    ledger_.clear();
    passiveAcc_ = passiveAccT_ = now_ = 0;
    territoryRate_ = territoryAcc_ = 0;
    upkeepRate_ = upkeepAcc_ = 0;
    anchors_.clear(); anchorsT_ = -1e9;
    bucket_.fill(0.0); killBucket_.fill(0.0); killCount_.fill(0);
    bucketSec_ = 0;
    add(0.0, LedgerKind::Start, funding_, "start");
}

void Economy::add(double time, LedgerKind kind, double amount, const char* what) {
    ledger_.push_back({time, kind, amount, what});
    byKind_[(size_t)kind] += amount;
}

void Economy::addIncome(double time, double amount, bool kill, uint32_t kills) {
    const int64_t sec = (int64_t)std::floor(time);
    if (sec > bucketSec_) {   // advance the ring, clearing the seconds skipped
        for (int64_t s = bucketSec_ + 1; s <= sec && s <= bucketSec_ + 60; ++s) {
            const size_t b = (size_t)(s % 60);
            bucket_[b] = 0.0; killBucket_[b] = 0.0; killCount_[b] = 0;
        }
        bucketSec_ = sec;
    }
    if (sec > bucketSec_ - 60) {
        const size_t b = (size_t)((sec % 60 + 60) % 60);
        bucket_[b] += amount;
        if (kill) { killBucket_[b] += amount; killCount_[b] += kills; }
    }
}

IncomeBreakdown Economy::incomeBreakdown() const {
    IncomeBreakdown r;
    r.basePerMin = cfg_ ? cfg_->economy.baseIncomePerMin : 0.0;
    r.territoryPerMin = territoryRate_;
    const double window = std::min(60.0, std::max(1.0, now_));
    double k = 0;
    uint64_t n = 0;
    for (size_t b = 0; b < 60; ++b) { k += killBucket_[b]; n += killCount_[b]; }
    r.killsPerMin = k * 60.0 / window;
    r.killsLastMinute = n;
    r.upkeepPerMin = upkeepRate_;
    r.totalPerMin = r.basePerMin + r.territoryPerMin + r.killsPerMin - r.upkeepPerMin;
    r.bountyFactor = cfg_ ? bountyFactor(cfg_->economy, (double)n, true) : 1.0;
    return r;
}

uint32_t Economy::recentKills() const {
    uint32_t n = 0;
    for (uint32_t c : killCount_) n += c;
    return n;
}

double Economy::bountyFactor(const EconomyConfig& e, double recentKills, bool inSupplyZone) {
    const double soft = e.killSoftCap > 0 ? 1.0 / (1.0 + std::max(0.0, recentKills) / e.killSoftCap) : 1.0;
    return soft * (inSupplyZone ? 1.0 : std::clamp(e.remoteKillFactor, 0.0, 1.0));
}

bool Economy::inSupplyZone(float x, float z) const {
    const float r = cfg_ ? cfg_->economy.supplyZoneRadius : 0.f;
    for (const Anchor& a : anchors_) {
        const float dx = std::max({a.x0 - x, 0.f, x - a.x1}), dz = std::max({a.z0 - z, 0.f, z - a.z1});
        if (dx * dx + dz * dz <= r * r) return true;
    }
    return false;
}

void Economy::refreshAnchors(const GameContext& ctx) {
    anchors_.clear();
    if (ctx.territory)   // held ground (Controlled; Threatened still counts: the player is defending it)
        for (const Region& g : ctx.territory->regions())
            if (g.state == RegionState::Controlled || g.state == RegionState::Threatened) anchors_.push_back({g.x0, g.z0, g.x1, g.z1});
    if (ctx.registry)    // garrisons (B3a role)
        for (const Building& b : ctx.registry->all())
            if (b.role == BuildingRole::Garrison) { const V3 c = b.centre(); anchors_.push_back({c.x, c.z, c.x, c.z}); }
    if (ctx.logistics)   // landed ammunition containers (crates are consumables, not a base)
        for (const SupplyPoint& p : ctx.logistics->points())
            if (p.alive && p.landed && p.kind == SupplyKind::Container) anchors_.push_back({p.pos.x, p.pos.z, p.pos.x, p.pos.z});
}

bool Economy::spend(double price, const char* what, double time) {
    if (!(price >= 0) || funding_ < price) return false;
    funding_ -= price;
    add(time, LedgerKind::Purchase, -price, what);
    return true;
}

void Economy::refund(double amount, const char* what, double time) {
    funding_ += amount;
    add(time, LedgerKind::Refund, amount, what);
}

bool Economy::creditKill(const KillEvent& k, double time) {
    if (k.seq <= lastKillSeq_) { ++dupes_; return false; }   // already credited (dedupe)
    lastKillSeq_ = k.seq;
    ++kills_;
    const size_t c = (size_t)k.cause < 3 ? (size_t)k.cause : 2;
    ++killsByCause_[c];
    const double r = cfg_ ? cfg_->economy.killReward[c] * bountyFactor(cfg_->economy, (double)recentKills(), inSupplyZone(k.pos.x, k.pos.z)) : 0.0;
    if (r != 0.0) { funding_ += r; add(time, LedgerKind::KillReward, r, c == 0 ? "kill" : c == 1 ? "kill (explosion)" : "kill (other)"); addIncome(time, r, true, 1); }
    return true;
}

void Economy::creditAnonymousKills(uint64_t n, double time) {
    if (!n) return;
    kills_ += n;
    killsByCause_[2] += n;
    // position unknown: paid at the remote rate (not proven near supply), with the diminishing-returns factor
    const double r = (cfg_ ? cfg_->economy.killReward[0] * bountyFactor(cfg_->economy, (double)recentKills() + 0.5 * (double)n, false) : 0.0) * (double)n;
    if (r != 0.0) { funding_ += r; add(time, LedgerKind::KillReward, r, "kills (ring overflow)"); addIncome(time, r, true, (uint32_t)n); }
}

double Economy::passivePerMinute() const {
    if (!cfg_) return 0.0;
    return cfg_->economy.baseIncomePerMin + territoryRate_;   // base + territory (B2: controlled area x rate)
}

void Economy::tick(GameContext& ctx) {
    now_ = ctx.time + ctx.dt;
    if (ctx.time - anchorsT_ >= 1.0) { refreshAnchors(ctx); anchorsT_ = ctx.time; }
    // GAME_DESIGN 2a upkeep: every deployed squad costs upkeepPerMin, pro rata of its members alive
    upkeepRate_ = 0;
    if (cfg_ && ctx.squads && ctx.soldiers)
        for (const Squad& q : ctx.squads->squads) {
            const SquadDef& d = cfg_->squad[(size_t)q.type];
            if (d.upkeepPerMin <= 0 || q.members.empty()) continue;
            upkeepRate_ += d.upkeepPerMin * (double)ctx.squads->aliveMembers(q, *ctx.soldiers) / (double)std::max<size_t>(q.members.size(), (size_t)std::max(d.size, 1));
        }
    const double base = (cfg_ ? cfg_->economy.baseIncomePerMin : 0.0) / 60.0 * ctx.dt, terr = territoryRate_ / 60.0 * ctx.dt;
    // upkeep never takes funding below zero (the loss rule is "everyone dead and broke", not debt)
    const double upkeep = std::clamp(upkeepRate_ / 60.0 * ctx.dt, 0.0, std::max(0.0, funding_ + base + terr));
    const double amount = base + terr - upkeep;
    funding_ += amount;
    passiveAcc_ += base;
    territoryAcc_ += terr;
    upkeepAcc_ += upkeep;
    passiveAccT_ += ctx.dt;
    addIncome(ctx.time, amount);
    if (passiveAccT_ >= 1.0 - 1e-9) {   // one ledger entry per second of passive income / upkeep
        add(ctx.time, LedgerKind::PassiveIncome, passiveAcc_, "base income");
        if (territoryAcc_ > 0) add(ctx.time, LedgerKind::TerritoryIncome, territoryAcc_, "territory income");
        if (upkeepAcc_ > 0) add(ctx.time, LedgerKind::Upkeep, -upkeepAcc_, "squad upkeep");
        passiveAcc_ = 0; passiveAccT_ = 0; territoryAcc_ = 0; upkeepAcc_ = 0;
    }
}

double Economy::incomePerMinute() const {
    // passive rate (exact) + kill rewards over the last 60 s (or the time elapsed) - upkeep: the breakdown's total
    return incomeBreakdown().totalPerMin;
}

} // namespace ttz::game
