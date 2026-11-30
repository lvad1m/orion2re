#include "pch.h"

#include "game/tactical_battles.h"

// Configuration globals bound from specs/config/main.json5 (namespace "combat"), kept apart from
// tactical_battles.cpp like the other *_config.cpp files (docs/LocalLLM/tactical.md section 2).
namespace tacbattle {

    bool ai_tactical_battles = false;

} // namespace tacbattle
