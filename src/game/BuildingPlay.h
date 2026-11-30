#pragma once
// B3a building gameplay (GAME_DESIGN 6 / 7 / 14b): capture (PROPOSED rule), roles Garrison / Hospital (costs
// UNAPPROVED), garrison firing positions (windows / roof edges; soldiers enter through a door with the enter_building
// clip, are shown at their window / roof position and fire from there; zombies that reach the floor / roof hurt them),
// hospital (wounded soldiers seek it through SoldierAI::medicalSeek, heal inside, then rejoin their squad), and
// fortification (approved barricades on doors / windows, window nests / roof rings at firing positions).
//
// Tick placement (GameWorld::tick):
//   preAi    : before SoldierAI: a new player order releases garrisoned soldiers (they step out of the door first)
//   tick     : after the animator: capture, approach -> entering -> posted (or waiting inside when every position is
//              taken: a squad enters whole), posted soldiers pinned to their
//              position, garrison ammo stack, hospital healing / discharge, barricade breach fallback
//   preCombat / postCombat : around Combat::tick (nest defence: contact damage scaled at nests)
// No GPU and no App here (the self-test links it); the App side (window loading, UI, drawing, script verbs) is in
// BuildingGame.cpp.
#include "game/Buildings.h"
#include "game/GameContext.h"

#include <array>
#include <functional>
#include <string>
#include <vector>

namespace ttz::game {

struct BuildingNotice { std::string text; bool bad = false; };

class BuildingPlay {
public:
    BuildingRegistry& registry() { return reg_; }
    const BuildingRegistry& registry() const { return reg_; }

    // ---- player actions (UI / scripts). false + msg = refused (nothing charged).
    bool setRole(GameContext& ctx, BuildingId b, BuildingRole role, std::string& msg);
    bool garrison(GameContext& ctx, SquadId squad, BuildingId b, std::string& msg);   // squad occupies firing positions
    bool barricade(GameContext& ctx, BuildingId b, int opening, BarricadeType t, std::string& msg);   // opening -1: all doors
    bool barricadeWindows(GameContext& ctx, BuildingId b, BarricadeType t, std::string& msg);         // closed lower windows (covers), never firing windows
    // Defence level +1 (owner round 15, item 16; prices UNAPPROVED): L1 planks on the doors and the closed lower windows;
    // L2 plates there, sandbag walls beside the entrances, sandbag positions at the roof posts; L3 heavy plating on the
    // ground floor, sandbags in the doors with a sandbag perimeter in front, roof nests (rings) at the roof posts.
    bool fortify(GameContext& ctx, BuildingId b, std::string& msg, bool free = false);   // free: TEST HOOK (screenshots)
    static int fortifyPrice(const BuildingConfig& bc, const Building& B);   // price of the next level (0: at L3)
    bool nest(GameContext& ctx, BuildingId b, int firing, std::string& msg);                          // -1: every position
    void release(GameContext& ctx, uint32_t soldier);       // step out of the building (door), slot freed

    // SoldierAI::medicalSeek hook: a wounded, idle soldier walks to the nearest hospital with a free bed.
    bool medicalSeek(GameContext& ctx, uint32_t i);

    void preAi(GameContext& ctx);
    void tick(GameContext& ctx);
    void preCombat(const GameContext& ctx);
    void postCombat(GameContext& ctx);
    void takeNotices(std::vector<BuildingNotice>& out) { out.insert(out.end(), notices_.begin(), notices_.end()); notices_.clear(); }

    BuildingId selected;              // UI selection (one building)
    // Fort-piece collision hooks (GameWorld): stamp an oriented box like B2 walls (CityVehicles::addObstacle: horde grid
    // + soldier NavGrid patch), and "a parked vehicle within r of (x, z)". Unset: placement still checks the NavGrid.
    std::function<uint32_t(float cx, float cz, float hx, float hz, float yaw, float top)> addObstacle;
    std::function<void(uint32_t id)> removeObstacle;   // L2 replaces the L1 flank pieces by the whole run
    std::function<bool(float x, float z, float r)> carNear;
    // B polish (perf): parked car ground boxes (cx, cz, hx, hz, yaw) in a rect, read once per placement (carNear per
    // candidate scanned every window vehicle: ~45 % of an L3 tower placement). Unset: carNear.
    std::function<void(float x0, float z0, float x1, float z1, std::vector<std::array<float, 5>>& out)> carBoxes;
    std::function<bool(float x0, float z0, float x1, float z1)> resident;   // baked height grid streamed over the rect
    std::function<float(float x, float z)> bakedTop;
    std::function<void(float x0, float z0, float x1, float z1, std::vector<std::array<float, 5>>& out)> propBoxes;   // street furniture ground boxes   // baked HGT0 top (m): props, walls, curbs (no vehicles)

    // UI / script requests, applied at the start of the next tick (input never mutates game state directly)
    enum class Act : uint8_t { Role, Garrison, BarricadeDoors, BarricadeWindows, Nest, Release, Fortify };
    struct Action { Act act; BuildingId b; SquadId squad; int arg = 0; };
    void request(const Action& a) { pending_.push_back(a); }
    void applyPending(GameContext& ctx);

    // stats (tests / HUD)
    struct Stats {
        uint32_t captured = 0, entered = 0, posted = 0, admitted = 0, discharged = 0, barricades = 0, nests = 0, breached = 0, released = 0;
        double healed = 0, ammoIssued = 0;
    };
    const Stats& stats() const { return stats_; }
    int ammoStock(BuildingId b) const { return b.v < ammo_.size() ? ammo_[b.v] : 0; }
    bool posted(uint32_t soldier) const;
    // TEST HOOK (scripts): zombies inside a building as B3b would report them (-1: off); wins over the B3b count
    void forceZombiesInside(BuildingId b, int n) { if (forced_.size() <= b.v) forced_.resize(b.v + 1, -1); forced_[b.v] = n; }
    // door exit (walkable point 1.6 m outside the entrance) of opening k
    static V3 doorExit(const Building& B, int k);
    // R18 #12: why capture does not progress (UI / scripts): 0 none, 1 zombies inside, 2 zombies at the entrance
    int captureBlock(BuildingId b) const { return b.v < block_.size() ? block_[b.v] : 0; }
    // R18 #14: capacity per squad, not per soldier (a squad always enters whole, never split; a squad that does not fit
    // is refused). N by building size: floor area w x d x floors (balance.json buildings.squadCapacity, UNAPPROVED)
    static int squadCapacity(const BuildingConfig& bc, const Building& B);
    int squadsIn(const GameContext& ctx, BuildingId b) const;   // squads inside / on their way in (garrison or hospital)
    // Fort pieces vs soldiers (owner round 18 item 13; tests / HUD). inside: soldiers (not posted in a building) whose
    // position lies within a stamped piece's footprint + 0.15 m; insideMax: the most seen at any tick; stuck: such
    // soldiers on a NavGrid cell that is not walkable within 0.8 m of a piece (frozen in the clearance band); pushed:
    // soldiers walked out of a piece / stepped aside for one; lane: the kept door's exit is reachable on the NavGrid from
    // outside the whole position (8-connected walkLine flood).
    int fortInside(const GameContext& ctx) const;
    int fortInsideMax() const { return fortInsideMax_; }
    int fortStuck(const GameContext& ctx) const;
    uint32_t fortPushed() const { return fortPushed_; }
    uint32_t fortRepaths() const { return fortRepaths_; }
    uint32_t fortFullFloods() const { return fullFloods_; }
    uint32_t fortLocalChecks() const { return localChecks_; }
    bool fortLane(const GameContext& ctx, const Building& B) const;
    int fortPockets(const GameContext& ctx, const Building& B) const;   // walkable cells beside pieces cut off the way in

private:
    void capture(GameContext& ctx, float dt);
    void placeFortPieces(GameContext& ctx, Building& B);
public:
    static int keptDoor(const Building& B);   // the one entrance kept open by the fortification (doctrine), -1 none
    bool inStampedPiece(V3 p, float margin) const { return inPiece(p, margin, nullptr, false); }   // B polish: jank scan
private:
    void approach(GameContext& ctx);
    void hospital(GameContext& ctx, float dt);
    void breachFallback(GameContext& ctx, float dt);
    void walkTo(GameContext& ctx, uint32_t i, V3 goal);
    void fortNav(GameContext& ctx);   // soldiers vs fort pieces: walk out, homes / goals moved off pieces, re-plans
    bool freeSpot(const GameContext& ctx, V3 p, V3& out) const;   // nearest walkable point clear of every piece
    bool laneStart(const GameContext& ctx, const Building& B, V3& s) const;   // kept door's street point (NavGrid)
    bool inPiece(V3 p, float margin, const Building** of = nullptr, bool planned = true) const;   // inside a stamped (/ planned) piece box
    void notice(const std::string& t, bool bad) { notices_.push_back({t, bad}); }
    int firingSlotOf(const Building& B, uint32_t soldier, const SoldierPool& P) const;
    int pickSlot(const GameContext& ctx, const Building& B) const;

    BuildingRegistry reg_;
    std::vector<Action> pending_;
    std::vector<int> forced_;
    std::vector<BuildingNotice> notices_;
    std::vector<int> ammo_;                  // per building: garrison ammo stack (rounds)
    std::vector<uint32_t> orderSerial_;      // per soldier: squad order serial when the building took him over
    std::vector<float> enterT_;              // per soldier: s into the enter clip
    std::vector<V3> enterFrom_;
    std::vector<float> hpBefore_;            // preCombat snapshot (nest damage scale)
    std::vector<uint8_t> hospitalTrip_;      // per soldier: 1 = approaching / inside a hospital (not a garrison)
    struct DoorCache { std::vector<uint16_t> doors; size_t size = 0; bool prepared = false, valid = false; };
    std::vector<DoorCache> doorCache_;       // per building: indices of its door openings (breachFallback)
    float captureClock_ = 0.f;
    std::vector<uint8_t> block_;             // per building: captureBlock
    float fullNoticeT_ = -1e9f;              // last "hospital full" notice (throttle)
    Stats stats_;
    // fort pieces (r18 #13): buildings with stamped pieces / waiting to be placed; planned boxes of a placement deferred
    // while soldiers stand in its footprint (they step aside first, at most kFortWait s); per-soldier push-out target
    struct FortWait { uint32_t b = ~0u; float since = -1.f, next = 0.f; std::vector<Building::FortPiece> plan; };
    std::vector<uint32_t> fortB_;
    std::vector<FortWait> fortWait_;
    std::vector<V3> pushTo_;
    std::vector<float> repathT_;
    int fortInsideMax_ = 0;
    uint32_t fortPushed_ = 0, fortRepaths_ = 0;
    uint32_t fullFloods_ = 0, localChecks_ = 0;   // fort placement way-in checks: full local floods / local reroute shortcuts
};

} // namespace ttz::game
