#include "pch.h"

#include "game/war_odds.h"

#include <algorithm>
#include <cmath>

#include "game/advisor.h"
#include "game/advisor_apply.h"
#include "game/advisor_race.h"
#include "game/building_worth.h"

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

    s_power Graph(int16_t player) {
        const s_player& empire = MOX::player[player];
        const int32_t now = (MOX::bill_savegame[1] + 349) % 350;  // the last turn recorded (BILL::Record_History)
        return {static_cast<uint8_t>(empire.fleet_history[now]), static_cast<uint8_t>(empire.tech_history[now]),
            static_cast<uint8_t>(empire.population_history[now])};
    }

    s_war War_Percent(const s_power& declarer, const s_power& target) {
        const double fleet = Ratio_(declarer.fleet, target.fleet);
        const double technology = COUNT_BY_COST * Ratio_(declarer.technology, target.technology);
        const double people = Ratio_(declarer.people, target.people);
        return {Percent_(-1.35 + 0.38 * fleet + 1.25 * technology + 0.51 * people),
            Percent_(-2.04 - 0.42 * fleet - 1.65 * technology - 0.73 * people)};
    }

    bool Wars_By_Worth(int16_t player) { return building_worth::Seated(player, advisor::rules_war_worth, advisor::worth_scope); }

    int32_t War_Points(int16_t declarer, int16_t target) {
        const s_war odds = War_Percent(Graph(declarer), Graph(target));
        if (advisor::Against_Winner(static_cast<uint8_t>(declarer), static_cast<uint8_t>(target))) return std::max(1, odds.gain);
        const int32_t war = advisor::Race_Leanings(MOX::player[declarer].traits).war;
        const int32_t bar = WAR_BAR - (war >= 1 ? WAR_BAR_RACE : war <= -1 ? -WAR_BAR_RACE : 0);
        return odds.gain - odds.lose - bar;
    }

    bool Holds_Back(int16_t declarer, int16_t target) { return Wars_By_Worth(declarer) && War_Points(declarer, target) <= 0; }

    bool Attacks_By_Worth(int16_t player) { return building_worth::Seated(player, advisor::rules_attack_worth, advisor::worth_scope); }

    double Sortie(double ours, double theirs, double cost, double colony, bool tactical) {
        if (ours <= 0) return -cost;
        double win = 0.98;
        double lost = 0;  // of the ships of a winner: Lanchester's square law
        if (theirs > 0) {
            const s_fit& fit = FITS[tactical ? 1 : 0][1];
            win = std::clamp(1 / (1 + std::exp(-(fit.base + (fit.cost + fit.ships) * std::log(ours / theirs)))), 0.02, 0.98);
            lost = 1 - std::sqrt(1 - std::min(1.0, (theirs / ours) * (theirs / ours)));
        }
        return win * (CHANGES_HANDS * colony - lost * cost) - (1 - win) * cost;
    }
} // namespace war_odds
