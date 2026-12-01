// Public builds (TTZ_PUBLIC_BUILD): no game scripts / test verbs in the executable. GameScript.cpp and the *Script.cpp
// verb files are not compiled; this stub keeps GameWorld's interface (nothing loads, nothing runs).
#include "game/GameScript.h"

namespace ttz::game {
bool GameScript::load(const std::string&, std::string* error) { if (error) *error = "not available in this build"; return false; }
bool GameScript::tick(GameWorld&, double) { return true; }
} // namespace ttz::game
