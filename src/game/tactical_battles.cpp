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
