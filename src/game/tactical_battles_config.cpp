#include "pch.h"

#include "game/battle_log.h"
#include "game/battle_plan.h"
#include "game/tactical_battles.h"

// Configuration globals bound from specs/config/main.json5 (namespace "combat"), kept apart from
// tactical_battles.cpp like the other *_config.cpp files (docs/LocalLLM/tactical.md section 2).
namespace tacbattle {

    bool ai_tactical_battles = false;
    bool ai_focus_fire = false;
    bool ai_keep_range = false;
    bool ai_withdraw_damaged = false;
    bool ai_value_retreat = false;
    bool ai_siege = false;
    bool ai_wear_down = false;
    int32_t ai_value_colony_pop = 1000;
    int32_t ai_tactics_scope = 0;
    int32_t ai_retreat_ratio = 5;
    int32_t ai_retreat_ratio_role = 0;

} // namespace tacbattle

namespace battle_plan {

    bool counts_loaded_only = false;

} // namespace battle_plan

namespace battle_log {

    int32_t level = NOTHING;

} // namespace battle_log
