#include "pch.h"

#include "game/war_odds.h"

#include <algorithm>
#include <cmath>

#include "game/advisor.h"
#include "game/advisor_apply.h"
#include "game/advisor_race.h"
#include "game/building_worth.h"
#include "game/race_taste.h"

namespace war_odds {
    namespace {
        int32_t Percent_(double x) { return static_cast<int32_t>(std::lround(std::clamp(100.0 / (1.0 + std::exp(-x)), 2.0, 98.0))); }
        double Ratio_(int32_t a, int32_t b) { return std::log((std::max(0, a) + 1.0) / (std::max(0, b) + 1.0)); }
        // The fit counted technologies, the graph shows what they cost to research: over the game's fields the count grows as the
        // cost to the power of 0.22.
        constexpr double COUNT_BY_COST = 0.22;

        struct s_fit { double base, cost, ships; };
        constexpr s_fit FITS[2][2] = {
            {{0.39, 1.48, 1.26}, {0.77, 0.75, 0.97}},  // strategic: open space (940 battles), at a colony (1,051)
            {{0.04, 0.66, 0.72}, {0.61, 0.47, 0.90}},  // tactical: open space (20,081), at a colony (34,649)
        };
    } // namespace

    int32_t Battle_Percent(const tacbattle::s_fleet& attacker, const tacbattle::s_fleet& defender, bool tactical, bool at_colony) {
        if (attacker.ships <= 0) return 2;
        if (defender.ships <= 0) return 98;
        const s_fit& fit = FITS[tactical ? 1 : 0][at_colony ? 1 : 0];
        return Percent_(fit.base + fit.cost * std::log(std::max(1.0, 1.0 * attacker.cost) / std::max(1.0, 1.0 * defender.cost)) +
            fit.ships * std::log(1.0 * attacker.ships / defender.ships));
    }

    tacbattle::s_fleet Priced(tacbattle::s_fleet fleet, int32_t unpriced, const tacbattle::s_fleet& own, int32_t ours) {
        fleet.cost += static_cast<int32_t>(std::min<int64_t>(int64_t{own.cost} * unpriced / std::max(1, ours), 1'000'000));
        return fleet;
    }

    s_power Graph(int16_t player) {
        const s_player& empire = MOX::player[player];
        const int32_t now = (MOX::bill_savegame[1] + 349) % 350;  // the last turn recorded (BILL::Record_History)
        return {static_cast<uint8_t>(empire.fleet_history[now]), static_cast<uint8_t>(empire.tech_history[now]),
            static_cast<uint8_t>(empire.population_history[now])};
    }

    s_war War_Percent(const s_power& declarer, const s_power& target, bool refitted) {
        const double fleet = Ratio_(declarer.fleet, target.fleet);
        const double technology = COUNT_BY_COST * Ratio_(declarer.technology, target.technology);
        const double people = Ratio_(declarer.people, target.people);
        if (refitted) {
            return {Percent_(-1.14 + 0.17 * fleet + 0.82 * technology + 0.07 * people),
                Percent_(-1.57 - 0.33 * fleet - 1.10 * technology - 0.26 * people)};
        }
        return {Percent_(-1.35 + 0.38 * fleet + 1.25 * technology + 0.51 * people),
            Percent_(-2.04 - 0.42 * fleet - 1.65 * technology - 0.73 * people)};
    }

    bool Wars_By_Worth(int16_t player) { return building_worth::Seated(player, advisor::rules_war_worth, advisor::worth_scope); }

    int32_t War_Bar(int32_t turn) {
        return WAR_BAR_YOUNG - (WAR_BAR_YOUNG - WAR_BAR_OLD) * (std::clamp(turn, YOUNG_TURN, OLD_TURN) - YOUNG_TURN) / (OLD_TURN - YOUNG_TURN);
    }

    bool Refitted(int16_t player) { return building_worth::On_Trial(player, advisor::rules_war_age, building_worth::TRIAL_WAR_AGE); }

    int32_t War_Worth(int16_t declarer, int16_t target) {
        const s_war odds = War_Percent(Graph(declarer), Graph(target), Refitted(declarer));
        return odds.gain - odds.lose;
    }

    int32_t War_Points(int16_t declarer, int16_t target, bool taste) {
        const bool refitted = Refitted(declarer);
        const s_war odds = War_Percent(Graph(declarer), Graph(target), refitted);
        if (advisor::Against_Winner(static_cast<uint8_t>(declarer), static_cast<uint8_t>(target))) return std::max(1, odds.gain);
        const int32_t war = advisor::rules_race ? advisor::Race_Leanings(MOX::player[declarer].traits).war : 0;
        const int32_t leans = war >= 1 ? 1 : war <= -1 ? -1 : 0;
        // The refitted chances lie half as far apart: their points count double, so that what weighs against them (npcdiplo.cpp) weighs the same.
        if (refitted) {
            const int32_t turn = MOX::stardate - 35000;
            const int32_t least = turn < OLD_TURN ? WAR_BAR_OLD : WAR_BAR_LEAST;
            int32_t bar = std::max(War_Bar(turn) - leans * WAR_BAR_RACE_REFITTED - (taste ? race_taste::Temper(declarer) : 0), least);
            // For the foe it likes most a race does not wait for better odds than those at which a war pays: there is seldom another one
            // to choose from on the day (12.15: contact, range and peace leave one open to attack in 9 cases of 10).
            if (taste && bar > least && race_taste::Motive(declarer, target) != race_taste::FOE_ANY) bar = least;
            return 2 * (odds.gain - odds.lose - bar);
        }
        return odds.gain - odds.lose - WAR_BAR + leans * WAR_BAR_RACE;
    }

    bool Holds_Back(int16_t declarer, int16_t target) { return Wars_By_Worth(declarer) && War_Points(declarer, target) <= 0; }

    bool Attacks_By_Worth(int16_t player) { return building_worth::Seated(player, advisor::rules_attack_worth, advisor::worth_scope); }

    s_battle Battle(double ours, double theirs, bool tactical) {
        if (ours <= 0) return {};
        if (theirs <= 0) return {0.98, 0};
        const s_fit& fit = FITS[tactical ? 1 : 0][1];
        return {std::clamp(1 / (1 + std::exp(-(fit.base + (fit.cost + fit.ships) * std::log(ours / theirs)))), 0.02, 0.98),
            1 - std::sqrt(1 - std::min(1.0, (theirs / ours) * (theirs / ours)))};  // Lanchester's square law
    }

    double Sortie(double ours, double theirs, double cost, double colony, bool tactical) {
        const s_battle battle = Battle(ours, theirs, tactical);
        return battle.win * (CHANGES_HANDS * colony - battle.lost * cost) - (1 - battle.win) * cost;
    }
} // namespace war_odds
