#pragma once
// Military funding (WS-D). GAME_DESIGN 2 / 2a: one currency; income = base passive + territory passive (B2) + kill
// bounties (diminishing returns per minute, reduced far from supply) - squad upkeep. All values from BalanceConfig (UNAPPROVED).
// Every change goes through the ledger (tests and the UI's income rate read it).
#include "game/Config.h"
#include "game/GameContext.h"
#include "game/GameEvents.h"

#include <array>
#include <string>
#include <vector>

namespace ttz::game {

enum class LedgerKind : uint8_t { Start, PassiveIncome, TerritoryIncome, KillReward, Purchase, Refund, Upkeep };

// Owner R16 #9: where the money comes from, $ per minute (read-only, for the HUD's income tooltip / breakdown).
// base: passive base income; territory: controlled hectares x fort.incomePerHectarePerMin (0 while threatened);
// kills: kill rewards credited over the last 60 s (or the time elapsed); upkeep: squad upkeep rate (>= 0, a cost);
// total = base + territory + kills - upkeep (== incomePerMinute()). killsLastMinute: kills counted in the same window;
// bountyFactor: what the next kill in the supply zone pays, as a share of the full bounty (diminishing returns).
struct IncomeBreakdown {
    double basePerMin = 0, territoryPerMin = 0, killsPerMin = 0, upkeepPerMin = 0, totalPerMin = 0;
    uint64_t killsLastMinute = 0;
    double bountyFactor = 1;
};

struct LedgerEntry { double time; LedgerKind kind; double amount; std::string what; };

class Economy {
public:
    void reset(const BalanceConfig& cfg);
    double funding() const { return funding_; }
    bool canAfford(double price) const { return funding_ >= price; }
    bool spend(double price, const char* what, double time);   // false (and nothing changes) when unaffordable
    void refund(double amount, const char* what, double time);
    // Kill reward with dedupe: a KillEvent whose seq <= the last credited seq is ignored (returns false).
    // Pays killReward[cause] x bountyFactor(kills of the last 60 s) x (1 inside the supply zone, else remoteKillFactor).
    bool creditKill(const KillEvent& k, double time);
    // GAME_DESIGN 2a (pure): share of the bounty a kill pays with `recentKills` kills in the last 60 s.
    static double bountyFactor(const EconomyConfig& e, double recentKills, bool inSupplyZone);
    bool inSupplyZone(float x, float z) const;       // within supplyZoneRadius of an anchor (territory, garrison, container)
    size_t supplyAnchors() const { return anchors_.size(); }
    struct Anchor { float x0, z0, x1, z1; };         // supply-zone anchors (boxes), refreshed every second
    const std::vector<Anchor>& anchors() const { return anchors_; }   // [UI HOOK] the HUD draws the zone's edge
    // Kills the GPU ring could not hold (HordeInterface::killsOverflowed delta): counted and paid at the soldier rate
    // (anonymous, no seq), so rewards never silently drop.
    void creditAnonymousKills(uint64_t n, double time);
    // [GIANTS HOOK] (G3): a fixed bounty paid once by the caller (giant kills): ledger KillReward, counted in the kill income
    void creditBounty(double amount, const char* what, double time) { if (amount <= 0) return; funding_ += amount; add(time, LedgerKind::KillReward, amount, what); addIncome(time, amount, true, 1); }
    void tick(GameContext& ctx);                     // passive income and upkeep (continuous, credited per tick), anchors
    double upkeepPerMinute() const { return upkeepRate_; }
    double incomePerMinute() const;                  // passive + kill income averaged over the last 60 s
    double passivePerMinute() const;                 // base (+ territory in B2) rate
    IncomeBreakdown incomeBreakdown() const;         // owner R16 #9: base / territory / kills $ per minute
    double totalByKind(LedgerKind k) const { return byKind_[(size_t)k]; }
    double spentTotal() const { return -byKind_[(size_t)LedgerKind::Purchase]; }
    uint64_t kills() const { return kills_; }
    uint64_t killsByCause(KillCause c) const { return killsByCause_[(size_t)c]; }
    uint64_t duplicatesDropped() const { return dupes_; }
    double pendingPassive() const { return passiveAcc_ + territoryAcc_ - upkeepAcc_; }   // passive income of the current second (not yet a ledger entry)
    // B2: territory income rate (controlled area x rate, Territory::incomePerMin), credited per tick like base income
    // with its own ledger kind (one entry per second).
    void setTerritoryRate(double perMin) { territoryRate_ = perMin > 0 ? perMin : 0.0; }
    double territoryPerMinute() const { return territoryRate_; }
    const std::vector<LedgerEntry>& ledger() const { return ledger_; }
private:
    void add(double time, LedgerKind kind, double amount, const char* what);
    const BalanceConfig* cfg_ = nullptr;
    double funding_ = 0;
    uint64_t lastKillSeq_ = 0, kills_ = 0, dupes_ = 0;
    uint64_t killsByCause_[3] = {0, 0, 0};
    std::array<double, 7> byKind_{};
    std::vector<LedgerEntry> ledger_;   // passive income is aggregated into one entry per second
    double passiveAcc_ = 0, passiveAccT_ = 0, now_ = 0;
    double territoryRate_ = 0, territoryAcc_ = 0;
    double upkeepRate_ = 0, upkeepAcc_ = 0;          // $ / min (squads deployed), upkeep charged in the current second
    std::vector<Anchor> anchors_;
    double anchorsT_ = -1e9;
    void refreshAnchors(const GameContext& ctx);
    uint32_t recentKills() const;
    // income-rate window: 60 one-second buckets of (passive + kill) income
    std::array<double, 60> bucket_{}, killBucket_{};
    std::array<uint32_t, 60> killCount_{};
    int64_t bucketSec_ = 0;
    void addIncome(double time, double amount, bool kill = false, uint32_t kills = 0);
};

} // namespace ttz::game
