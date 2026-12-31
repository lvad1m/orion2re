#include "pch.h"

#include "game/advisor.h"
#include "game/decision_log.h"

// Configuration globals bound from specs/config/main.json5 (namespace "advisor"). Kept apart
// from advisor.cpp, like the other *_config.cpp files, so every target that links the
// generated config bindings gets them without the rest of the advisor.
namespace advisor {

    bool enabled = false;
    uint8_t journal = JOURNAL_OFF;
    bool rules_objectives = true;
    bool rules_spies = true;
    bool rules_expansion = true;
    bool rules_doctrine = true;
    bool rules_counter_design = true;
    bool rules_seen_ships = true;
    bool rules_battle_lessons = true;
    bool rules_devices = true;
    bool rules_building_worth = true;
    int32_t building_horizon = 77;
    int32_t building_worth_scope = 0;
    bool rules_colony_worth = true;
    bool rules_research_worth = true;
    bool rules_arms_worth = true;
    int32_t arms_worth_scope = 0;
    bool rules_troops_worth = true;
    int32_t troops_worth_scope = 0;
    bool rules_raid_worth = true;
    int32_t raid_worth_scope = 0;
    bool rules_tax_worth = true;
    int32_t tax_worth_scope = 0;
    bool rules_purchase_worth = true;
    int32_t purchase_worth_scope = 0;
    bool rules_settled_hands = true;
    int32_t settled_hands_scope = 0;
    bool rules_steady_hands = true;
    int32_t steady_hands_scope = 0;
    bool rules_war_worth = true;
    bool rules_attack_worth = true;
    bool rules_fleet_worth = true;
    int32_t worth_scope = 0;
    bool rules_defence_worth = false;
    bool rules_war_age = false;
    bool rules_race_taste = false;
    bool rules_race_habits = false;
    int32_t trial_scope = 0;
    bool rules_prudence = true;
    int32_t prudence_scope = 0;
    bool rules_refits = true;
    bool rules_leaders = true;
    int32_t leader_payback_turns = 30;
    bool rules_race = true;
    bool rules_production = false;
    bool rules_war_goals = false;
    bool rules_tactics = false;
    bool rules_outposts = false;
    bool rules_exploration = true;
    int32_t active_players = 255;
    bool rules_lanchester = true;
    bool rules_balance = true;
    int32_t rules_period = 5;
    int32_t objective_min_turns = 10;
    int32_t spy_target_weight_percent = 300;
    int32_t doctrine_parts = DOCTRINE_PART_DEFAULT;
    bool rules_phases = false;
    int32_t phase_parts = PHASE_PART_ALL;

} // namespace advisor

namespace decision_log {

    int32_t level = NOTHING;

} // namespace decision_log
