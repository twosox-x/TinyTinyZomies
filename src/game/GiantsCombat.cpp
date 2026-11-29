// Giants, G3 combat (GiantSystem.h): targeting, attacks (splash + knockback), hp, sacs, death / fall / core burst.
// STUB from G1: G3 replaces the bodies.
#include "game/GiantSystem.h"

#include "game/GameScript.h"

namespace ttz::game {

void giantsCombatTick(GameContext&, GiantSystem&, float) {}
bool giantDamage(GameContext&, GiantSystem&, uint32_t, float, V3, bool* sacHit) { if (sacHit) *sacHit = false; return false; }
bool giantsCombatVerb(GameWorld&, const ScriptLine&, std::string&) { return false; }
bool giantsCombatMetric(GameWorld&, const std::string&, const std::vector<std::string>&, size_t&, double&, std::string&) { return false; }

} // namespace ttz::game
