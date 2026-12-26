#pragma once

#include "game/tactical_battles.h"

// The odds of a battle and of a war, fitted to recorded games of the computer against itself (docs/LocalLLM/mentat.md 12.8, the author's
// decision of 26.12.2026): 56,721 battles between two fleets and 21,081 declared wars, judged on maps the fit had not seen.
// The computer decides by strength and dice as before; the mentat names these odds.
namespace war_odds {
    // The attacker's chance in per cent to win against a fleet; at a colony the winner holds its sky. Without a fleet to beat: 98.
    int32_t Battle_Percent(const tacbattle::s_fleet& attacker, const tacbattle::s_fleet& defender, bool tactical, bool at_colony);

    // An empire as the game's history graph (INFO) shows it to whoever has met it.
    struct s_power {
        int32_t fleet = 0;
        int32_t technology = 0;
        int32_t people = 0;
    };
    struct s_war {
        int32_t gain = 0;  // per cent: after 40 turns the one who declared it has taken more colonies than it lost
        int32_t lose = 0;  // ... has lost more; otherwise the borders stand
    };
    s_power Graph(int16_t player);
    s_war War_Percent(const s_power& declarer, const s_power& target);
} // namespace war_odds
