// Giants, G2 world (GiantSystem.h): horde plough-through, car shove + 15 % car explosions. STUB from G1: G2 replaces the bodies.
#include "game/GiantSystem.h"

#include "game/GameScript.h"

namespace ttz::game {

void giantsWorldTick(GameContext&, GiantSystem&, float) {}
bool giantsWorldVerb(GameWorld&, const ScriptLine&, std::string&) { return false; }
bool giantsWorldMetric(GameWorld&, const std::string&, const std::vector<std::string>&, size_t&, double&, std::string&) { return false; }

} // namespace ttz::game
