#pragma once
// Giant zombies HUD hook (docs/GIANTS_APPROVED.md 6, session E): gameplay fills GameUI::giants.list with every giant in play;
// the HUD draws a health bar over each giant (name, HP, sacs), a "Giant approaching" alert + off-screen arrow, and a boss bar
// at the top while a giant is near your units. Empty hook = nothing drawn (GameScript 'ui giant ...' adds preview stubs).
#include "game/GameTypes.h"

#include <functional>
#include <string>
#include <vector>

namespace ttz::game {

struct GameContext;

struct UiGiant {
    int id = 0;                // stable while the giant lives
    int tier = 1;              // 1 Hulk, 2 Behemoth, 3 Colossus
    std::string name;          // "Colossus"
    V3 pos{};                  // ground position (world)
    float height = 5.f;        // m (the bar sits above pos + height)
    float hp = 1.f, hpMax = 1.f;
    int sacs = 0, sacsMax = 0; // intact / total uranium sacs
    bool dying = false;        // death clip playing (bar fades out)
};
struct UiGiantHooks {
    std::function<void(const GameContext&, std::vector<UiGiant>&)> list;
};

} // namespace ttz::game
