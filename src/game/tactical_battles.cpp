#include "pch.h"

#include "game/tactical_battles.h"

namespace tacbattle {

    int16_t last_rounds = 0;
    int16_t last_retreated[2] = {0, 0};
    int32_t finish_changes = 0;
    int32_t focus_changes = 0;
    int32_t keep_range_moves = 0;
    int32_t close_range_moves = 0;
    int32_t withdrawn = 0;

    s_fleet Count_Warships(const int16_t* ship_idx, int16_t count) {
        s_fleet fleet;
        for (int16_t i = 0; i < count; ++i) {
            const int16_t idx = ship_idx[i];
            if (idx < 0 || idx >= MOX::NUM_SHIPS) continue;
            const s_ship_data& ship = MOX::ship[idx];
            if (ship.d.ship_type != SHIP_TYPE_COMBAT) continue;
            ++fleet.ships;
            fleet.cost += ship.d.cost;
        }
        return fleet;
    }

    s_fleet Count_Survivors(const int16_t* ship_idx, int16_t count, int16_t owner) {
        s_fleet fleet;
        for (int16_t i = 0; i < count; ++i) {
            const int16_t idx = ship_idx[i];
            if (idx < 0 || idx >= MOX::NUM_SHIPS) continue;
            const s_ship_data& ship = MOX::ship[idx];
            if (ship.d.ship_type != SHIP_TYPE_COMBAT) continue;
            if (ship.owner != owner || ship.status == 5 || ship.location == -1) continue;
            ++fleet.ships;
            fleet.cost += ship.d.cost;
        }
        return fleet;
    }

    namespace {
        constexpr int16_t FOCUS_SLOTS = 16;
        int16_t focus_target[FOCUS_SLOTS] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
        int32_t start_durability[MAX_COMBAT_SHIPS] = {};
    } // namespace

    bool Scope_Allows(int32_t scope, int16_t owner, int16_t max_players) {
        if (owner < 0 || owner >= max_players) return false;
        if (scope == 1) return owner % 2 == 0;
        if (scope == 2) return owner % 2 == 1;
        return true;
    }

    bool Improved(int16_t owner) {
        return Scope_Allows(ai_tactics_scope, owner, MAX_PLAYERS);
    }

    bool Can_Finish(int32_t expected_damage, int32_t remaining_hits) {
        return expected_damage > 0 && remaining_hits > 0 && expected_damage >= remaining_hits;
    }

    int32_t Focus_Score(int32_t damage_against_side, int32_t remaining_hits, int32_t own_damage) {
        if (damage_against_side <= 0 || own_damage <= 0) return 0;
        if (remaining_hits < 1) remaining_hits = 1;
        const int64_t destroyable = own_damage < remaining_hits ? own_damage : remaining_hits;
        return (int32_t)((int64_t)damage_against_side * destroyable * 100 / remaining_hits);
    }

    int32_t Overkill_Scale(int32_t value, int32_t expected_damage, int32_t remaining_hits) {
        if (value <= 0 || remaining_hits <= 0 || expected_damage <= remaining_hits) return value;
        const int64_t scaled = (int64_t)value * remaining_hits / expected_damage;
        return scaled < 1 ? 1 : (int32_t)scaled;
    }

    int32_t Boost_Score(int32_t value, int32_t percent) {
        if (value <= 0) return value;
        const int64_t boosted = (int64_t)value * percent / 100;
        return boosted > SCORE_CAP ? (value > SCORE_CAP ? value : SCORE_CAP) : (int32_t)boosted;
    }

    int16_t Get_Focus(int16_t owner) {
        return owner >= 0 && owner < FOCUS_SLOTS ? focus_target[owner] : (int16_t)-1;
    }

    void Set_Focus(int16_t owner, int16_t target) {
        if (owner >= 0 && owner < FOCUS_SLOTS) focus_target[owner] = target;
    }

    void Reset_Focus() {
        for (int16_t i = 0; i < FOCUS_SLOTS; ++i) focus_target[i] = -1;
    }

    int32_t Preferred_Range(const int32_t* damage) {
        int32_t best = 0;
        for (int32_t i = 0; i < PROBE_COUNT; ++i) {
            if (damage[i] > best) best = damage[i];
        }
        if (best <= 0) return 0;
        int32_t preferred = 0;
        for (int32_t i = 0; i < PROBE_COUNT; ++i) {
            if ((int64_t)damage[i] * 100 >= (int64_t)best * KEEP_RANGE_PERCENT) preferred = PROBE_RANGES[i];
        }
        return preferred;
    }

    bool Wants_Step_Back(int32_t distance, int32_t preferred, int32_t enemy_now, int32_t enemy_at_preferred) {
        return preferred > 0 && distance < preferred && enemy_now > enemy_at_preferred;
    }

    bool Wants_Close_Range(int32_t movement_class, int32_t own_now, int32_t distance, int32_t preferred) {
        return movement_class == 2 && preferred > 0 && own_now <= 0 && distance > preferred;
    }

    void Reset_Counters() {
        finish_changes = 0;
        focus_changes = 0;
        keep_range_moves = 0;
        close_range_moves = 0;
        withdrawn = 0;
    }

    bool Improvement_Counters_On() {
        return ai_focus_fire || ai_keep_range || ai_withdraw_damaged;
    }

    int Format_Battle_Line(char* buffer, size_t size, const s_battle_line& line) {
        const int base = snprintf(buffer, size,
            "battle: stardate %d, star %d, attacker %d (%d ships, cost %d) vs defender %d (%d ships, cost %d), "
            "colony %d, mode %s, result %d, attacker left %d ships (cost %d), defender left %d ships (cost %d), "
            "attacker retreated %d, defender retreated %d, rounds %d",
            (int)line.stardate, (int)line.star,
            (int)line.attacker, (int)line.attacker_before.ships, (int)line.attacker_before.cost,
            (int)line.defender, (int)line.defender_before.ships, (int)line.defender_before.cost,
            (int)line.colony, line.tactical ? "tactical" : "strategic", (int)line.result,
            (int)line.attacker_left.ships, (int)line.attacker_left.cost,
            (int)line.defender_left.ships, (int)line.defender_left.cost,
            (int)line.attacker_retreated, (int)line.defender_retreated, (int)line.rounds);
        if (!line.improved || base < 0 || (size_t)base >= size) return base;
        const int extra = snprintf(buffer + base, size - (size_t)base,
            ", improved: finish %d, focus %d, keep-range %d, close-range %d, withdrawn %d",
            (int)line.finish_changes, (int)line.focus_changes, (int)line.keep_range_moves, (int)line.close_range_moves,
            (int)line.withdrawn);
        return extra < 0 ? base : base + extra;
    }

    bool Needs_Design_Combat_Speed(bool headless_battle, int16_t owner, int16_t max_players, int32_t design_speed,
        bool has_drive) {
        return headless_battle && owner >= 0 && owner < max_players && design_speed == 0 && has_drive;
    }

    bool Should_Withdraw(int32_t start_durability, int32_t current_durability, bool others_staying) {
        return start_durability > 0 && others_staying &&
               (int64_t)current_durability * 100 < (int64_t)start_durability * WITHDRAW_PERCENT;
    }

    int32_t Current_Durability(int16_t combat_idx) {
        const s_combat_data& ship = MOX::combat_data[combat_idx];
        return (int32_t)ship.armor_remaining + ship.structure_max - ship.structure_damage;
    }

    int32_t Start_Durability(int16_t combat_idx) {
        return combat_idx >= 0 && combat_idx < MAX_COMBAT_SHIPS ? start_durability[combat_idx] : 0;
    }

    void Record_Start_Durability() {
        for (int16_t i = 0; i < MAX_COMBAT_SHIPS; ++i) start_durability[i] = 0;
        for (int16_t i = 1; i < MOX::combat_total_ship_count && i < MAX_COMBAT_SHIPS; ++i) {
            if (MOX::combat_data[i].ship_idx == -1) continue;
            const int32_t durability = Current_Durability(i);
            start_durability[i] = durability > 0 ? durability : 0;
        }
    }

    bool Wants_Withdraw(int16_t combat_idx) {
        const int32_t start = Start_Durability(combat_idx);
        if (start <= 0) return false;
        const s_combat_data& self = MOX::combat_data[combat_idx];
        if (self.unit_status != 0 || self.is_captured != 0 || self.is_retreating != 0) return false;
        bool others_staying = false;
        for (int16_t i = 1; i < MOX::combat_total_ship_count && !others_staying; ++i) {
            if (i == combat_idx) continue;
            const s_combat_data& other = MOX::combat_data[i];
            if (other.ship_idx == -1 || other.owner != self.owner) continue;
            if (other.unit_status != 0 || other.is_captured != 0 || other.is_retreating != 0) continue;
            if (Current_Durability(i) <= 0) continue;
            others_staying = true;
        }
        return Should_Withdraw(start, Current_Durability(combat_idx), others_staying);
    }

    void Log_Battle(const s_battle_line& line) {
        char text[448];
        Format_Battle_Line(text, sizeof(text), line);
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "%s", text);
    }

} // namespace tacbattle
