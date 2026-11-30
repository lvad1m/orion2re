#include "pch.h"

#include "game/tactical_battles.h"

namespace tacbattle {

    int16_t last_rounds = 0;
    int16_t last_retreated[2] = {0, 0};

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

    int32_t Focus_Score(int32_t damage_against_side, int32_t remaining_hits) {
        if (damage_against_side <= 0) return 0;
        if (remaining_hits < 1) remaining_hits = 1;
        return (int32_t)((int64_t)damage_against_side * 1000 / remaining_hits);
    }

    int32_t Boost_Score(int32_t value, int32_t factor) {
        if (value <= 0) return value;
        const int64_t boosted = (int64_t)value * factor;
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

    int Format_Battle_Line(char* buffer, size_t size, const s_battle_line& line) {
        return snprintf(buffer, size,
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
    }

    void Log_Battle(const s_battle_line& line) {
        char text[384];
        Format_Battle_Line(text, sizeof(text), line);
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "%s", text);
    }

} // namespace tacbattle
