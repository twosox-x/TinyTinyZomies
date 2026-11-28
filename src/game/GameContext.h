#pragma once
// The bundle every gameplay module's tick receives. GameWorld owns all the pointed-to objects; modules never keep
// pointers to each other, they get them here each tick (no hidden coupling, easy to fake in tests).
#include "game/GameTypes.h"

#include <vector>

namespace ttz::game {

struct BalanceConfig;
class Progression;
class Vehicles;
struct SoldierPool;
struct SquadList;
struct TickEvents;
struct AnimEvent;
class NavGrid;
class HordeInterface;
class SoldierAnimator;
class Economy;
class Logistics;
class Deploy;
class Walls;
class Territory;
class EngineerAI;
class CorpseGas;
class FlameAI;
class BuildingRegistry;

struct GameContext {
    const BalanceConfig* cfg = nullptr;
    SoldierPool* soldiers = nullptr;
    SquadList* squads = nullptr;
    NavGrid* nav = nullptr;
    HordeInterface* horde = nullptr;
    SoldierAnimator* animator = nullptr;
    Economy* economy = nullptr;
    const Progression* progression = nullptr;
    const Vehicles* vehicles = nullptr;            // 14f Humvee (HUD vehicle panel reads it; [UI HOOK])      // R16 day / night director (HUD reads the day; [UI HOOK])
    Logistics* logistics = nullptr;
    Deploy* deploy = nullptr;
    Walls* walls = nullptr;                         // B2 (Fortifications)
    Territory* territory = nullptr;                 // B2 (Fortifications)
    EngineerAI* engineers = nullptr;                // GAME_DESIGN 14d: construction jobs, engineer radius, car clearing
    CorpseGas* gas = nullptr;                       // GAME_DESIGN 14d corpse rot gas / flame fire (null: headless CPU tests)
    FlameAI* flame = nullptr;                       // GAME_DESIGN 14d flamethrower behaviour (Combat::fire hands it flamethrower rounds)
    const BuildingRegistry* registry = nullptr;     // B3a buildings (roof hatch / doors: soldiers' stair route between roof and street)
    TickEvents* events = nullptr;
    std::vector<AnimEvent>* animEvents = nullptr;   // clip events crossed this tick (SoldierAnimator::tick)
    double time = 0.0;                              // game time (s), advances kTickDt per tick
    uint64_t tick = 0;
    float dt = (float)kTickDt;
};

} // namespace ttz::game
