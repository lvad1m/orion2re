#pragma once

#include "game/tactical_battles.h"

// The odds of a battle and of a war, fitted to recorded games of the computer against itself (docs/LocalLLM/mentat.md 12.8, the author's
// decision of 26.12.2026): 56,721 battles between two fleets and 21,081 declared wars, judged on maps the fit had not seen.
// Since 27.12.2026 (12.10, approved by the author) the computer goes by them too: a war is begun and a colony attacked when the expected
// outcome is a gain. The political layer goes on choosing the enemy and the pretext; the mentat names the odds.
namespace war_odds {
    // The attacker's chance in per cent to win against a fleet; at a colony the winner holds its sky. Without a fleet to beat: 98.
    int32_t Battle_Percent(const tacbattle::s_fleet& attacker, const tacbattle::s_fleet& defender, bool tactical, bool at_colony);

    // A fleet with monsters in it, as the odds want it: the game gives monsters no cost, so each counts as much as `own` ships of its strength cost.
    // `unpriced`: the strength of the monsters, `ours`: that of `own`, on one scale (AIPOWER). Without it a scout was promised 98 in 100 against a
    // monster forty times as strong (found by the journal of a game, 31.12.2026).
    tacbattle::s_fleet Priced(tacbattle::s_fleet fleet, int32_t unpriced, const tacbattle::s_fleet& own, int32_t ours);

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
    // `refitted`: by the 12,961 wars of the games of 27 and 28.12.2026, whose computers settle, research and attack by worth. The first fit
    // promised too much of a great lead: 55 in 100 where 31 gained. On maps not seen by either the new one errs less (12.14).
    s_war War_Percent(const s_power& declarer, const s_power& target, bool refitted);

    // `advisor rules_war_worth` is on for this empire.
    bool Wars_By_Worth(int16_t player);
    // The economy of an empire 50 turns after it declared war differs by 0.51 * (gain - lose) - 0.10 (21,081 wars): a war pays when the
    // chance to gain is 20 points above the chance to lose.
    constexpr int32_t WAR_BAR = 20;
    constexpr int32_t WAR_BAR_RACE = 10;  // less for a warlike race, more for a peaceful one
    // Of the refitted chances (`advisor rules_war_age`): the economy of 55,107 empires that declared a war, 50 turns later, against others in the
    // same state and with as weak a neighbour. Up to turn 100 a war pays from 16 points on; later it is no loss from 2 points and a proven
    // gain from 10 (+11 %, error 4).
    constexpr int32_t WAR_BAR_YOUNG = 16;
    constexpr int32_t WAR_BAR_OLD = 10;
    constexpr int32_t YOUNG_TURN = 70;
    constexpr int32_t OLD_TURN = 110;
    constexpr int32_t WAR_BAR_RACE_REFITTED = 5;
    // No race and no leader goes lower: a war begun before turn 110 at 5 to 10 points cost 4.5 % of the economy (error 1.8), at 10 to 16 nothing
    // (+0.8 %, error 1.6); later one is no loss from 2 points on.
    constexpr int32_t WAR_BAR_LEAST = 2;
    int32_t War_Bar(int32_t turn);
    // `advisor rules_war_age` is on for this empire.
    bool Refitted(int16_t player);
    // gain - lose - the bar, in points: above 0 the war is worth it now. Against an empire about to win the council it always is.
    // Without `taste`: what the odds alone say, without the declarer's liking for this foe and its leader's temper (race_taste.h).
    int32_t War_Points(int16_t declarer, int16_t target, bool taste = true);
    // gain - lose, by the odds this empire goes by.
    int32_t War_Worth(int16_t declarer, int16_t target);
    // The computer empire does not start this war now: it goes by the odds, and they are against it.
    bool Holds_Back(int16_t declarer, int16_t target);

    // `advisor rules_attack_worth` is on for this empire.
    bool Attacks_By_Worth(int16_t player);
    constexpr double CHANGES_HANDS = 0.39;  // the colony, of the sieges won
    // What sending ships of `cost` against a colony worth `colony` is expected to bring, in units of industry: the colony changes hands after
    // 39 in 100 sieges won; the ships lost are what the forces make of each other. `ours` and `theirs`: strengths on one scale.
    double Sortie(double ours, double theirs, double cost, double colony, bool tactical);
    // The same battle for any other prize.
    struct s_battle {
        double win = 0;   // the chance
        double lost = 0;  // of the ships of a winner, a share; a loser loses all of them
    };
    s_battle Battle(double ours, double theirs, bool tactical);
} // namespace war_odds
