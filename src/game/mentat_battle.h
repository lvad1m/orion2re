#pragma once

#include "game/battle_plan.h"
#include "game/mentat.h"

#include <vector>

// The mentat in a tactical battle (docs/LocalLLM/tactical.md 5b): puts into words what the engine would do with the ship that waits for
// the player's order (battle_plan::Plan). It works out nothing itself.
namespace mentat {

    std::vector<s_text> Battle_Lines(const battle_plan::s_plan& plan);

} // namespace mentat
