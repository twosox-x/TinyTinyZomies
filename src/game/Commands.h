#pragma once
// Player intent (WS-D). Input (mouse / keys) and scripts (--game-script) both produce Commands; GameWorld applies
// them at the start of the next game tick, in order. That keeps orders responsive (<= 1 tick, 33 ms) and makes runs
// reproducible (a script is a command list with timestamps).
//
// Input mapping in --game mode (City Lab RTS rig kept):
//   LMB click / drag box   : select squads (shift adds); click on empty ground clears
//   RMB click (< 6 px move): move order for the selection to the ground point (RMB DRAG still pans the camera)
//   RMB                    : auto pace: run when the move is high-stakes and stamina allows, else run unless tired /
//                            wounded (StaminaConfig); Shift + RMB: force run; Ctrl + RMB (or Alt): walk (quiet, careful)
//                            [PROPOSED, owner approval pending]
//   purchase tools (UI)    : LMB places (deploy, container, airdrop) with preview; Esc / RMB cancels the tool
//   1..9 / Ctrl+1..9       : select / assign control groups (B4 polish)
#include "game/GameTypes.h"

#include <vector>

namespace ttz::game {

enum class CommandType : uint8_t { Select, Move, Stop, BuySquad, BuyContainer, BuyAirdrop, Spawn /* debug / scripts */,
                                   BuildWall /* B2: path of snapped points, wallType, gate */,
                                   BuildGate /* 14d: one gate at pos, yaw = facing (into a wall / at a wall end / alone) */,
                                   ClearCar /* 14d: engineers remove the parked vehicle at pos */,
                                   UndoBuild /* Ctrl+Z: unfinished pieces of the newest placement removed, refunded */,
                                   BuildStructure /* 14e: structure (tower / generator / light / fuel store) at pos, facing = yaw */,
                                   OccupyTower /* 14e: the squads man the defense tower at pos */,
                                   SiphonCar /* 14e: engineers siphon the parked vehicle at pos (fuel to the base) */,
                                   ShootCar /* r16 #15: the squads shoot the parked car at pos until it burns */,
                                   TakeFuel /* r16 #15: one soldier per squad takes a jerrycan from the car at pos to the stash */,
                                   BuyVehicle /* 14f: Humvee airdrop at pos (VehiclesGame.cpp) */,
                                   BoardVehicle /* 14f: the squads board the vehicle at pos */,
                                   RepairVehicle /* r17: engineer squads repair the (damaged) vehicle at pos */,
                                   UnloadVehicle /* 14f: the vehicles of the squads unload */,
                                   VehicleMode /* 14f: count 0 fast, 1 quiet */,
                                   VehicleClearCar /* 14f 2c: the driver of the squads' vehicle clears the car in front */,
                                   AimStructure /* owner R18 #19: the floodlight at pos turns to facing (yaw) */,
                                   Dismantle /* owner R19 #6: engineers take down the wall / gate piece or structure at pos (refund) */,
                                   CallAbility /* R20: bomber run, pos = target, facing = heading (rad, 0 = +Z), count = AbilityKind */ };

struct Command {
    CommandType type = CommandType::Stop;
    std::vector<SquadId> squads;     // Select / Move / Stop
    V3 pos;                          // Move / Buy* / Spawn
    float facing = 0.f;
    bool run = false, additive = false;
    bool walk = false;               // Move: forced walk (Ctrl / Alt + RMB); run = forced run (Shift + RMB); neither = auto
    SquadType squadType = SquadType::Rifle;
    int count = 0;                   // Spawn: zombies (debug / scripted scenarios only)
    std::vector<V3> path;            // BuildWall: polyline (snapped points)
    uint8_t wallType = 0;            // BuildWall: WallType (0 cheap 1.6 m, 1 reinforced 2.4 m)
    bool gate = false;               // BuildWall: gate pieces (PROPOSED)
    bool wide = false;               // [GATE HOOK] BuildGate: R19 #11 vehicle gate (7 m)
    uint8_t structure = 0;           // BuildStructure: StructureKind (14e)
    std::vector<SoldierId> soldiers; // UnloadVehicle (14f): who gets out (empty: everyone)
};

struct Selection {
    std::vector<SquadId> squads;
    bool contains(SquadId id) const { for (const SquadId& s : squads) if (s == id) return true; return false; }
};

class CommandQueue {
public:
    void push(const Command& c) { pending_.push_back(c); }
    void take(std::vector<Command>& out) { out.swap(pending_); pending_.clear(); }
private:
    std::vector<Command> pending_;
};

} // namespace ttz::game
