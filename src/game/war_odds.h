#pragma once

#include "game/tactical_battles.h"

// The odds of a battle and of a war, fitted to recorded games of the computer against itself (docs/LocalLLM/mentat.md 12.8, the author's
// decision of 26.12.2026): 56,721 battles between two fleets and 21,081 declared wars, judged on maps the fit had not seen.
// Since 27.12.2026 (12.10, approved by the author) the computer goes by them too: a war is begun and a colony attacked when the expected
// outcome is a gain. The political layer goes on choosing the enemy and the pretext; the mentat names the odds.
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

    // `advisor rules_war_worth` is on for this empire.
    bool Wars_By_Worth(int16_t player);
    // The economy of an empire 50 turns after it declared war differs by 0.51 * (gain - lose) - 0.10 (21,081 wars): a war pays when the
    // chance to gain is 20 points above the chance to lose.
    constexpr int32_t WAR_BAR = 20;
    constexpr int32_t WAR_BAR_RACE = 10;  // less for a warlike race, more for a peaceful one
    // gain - lose - the bar, in points: above 0 the war is worth it now. Against an empire about to win the council it always is.
    int32_t War_Points(int16_t declarer, int16_t target);
    // The computer empire does not start this war now: it goes by the odds, and they are against it.
    bool Holds_Back(int16_t declarer, int16_t target);

    // `advisor rules_attack_worth` is on for this empire.
    bool Attacks_By_Worth(int16_t player);
    constexpr double CHANGES_HANDS = 0.39;  // the colony, of the sieges won
    // What sending ships of `cost` against a colony worth `colony` is expected to bring, in units of industry: the colony changes hands after
    // 39 in 100 sieges won; the ships lost are what the forces make of each other. `ours` and `theirs`: strengths on one scale.
    double Sortie(double ours, double theirs, double cost, double colony, bool tactical);
} // namespace war_odds
