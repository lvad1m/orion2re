#include "pch.h"

#include "game/war_odds.h"

#include <algorithm>
#include <cmath>

namespace war_odds {
    namespace {
        int32_t Percent_(double x) { return static_cast<int32_t>(std::lround(std::clamp(100.0 / (1.0 + std::exp(-x)), 2.0, 98.0))); }
        double Ratio_(int32_t a, int32_t b) { return std::log((std::max(0, a) + 1.0) / (std::max(0, b) + 1.0)); }
        // The fit counted technologies, the graph shows what they cost to research: over the game's fields the count grows as the
        // cost to the power of 0.22.
        constexpr double COUNT_BY_COST = 0.22;
    } // namespace

    int32_t Battle_Percent(const tacbattle::s_fleet& attacker, const tacbattle::s_fleet& defender, bool tactical, bool at_colony) {
        if (attacker.ships <= 0) return 2;
        if (defender.ships <= 0) return 98;
        struct s_fit { double base, cost, ships; };
        constexpr s_fit FITS[2][2] = {
            {{0.39, 1.48, 1.26}, {0.77, 0.75, 0.97}},  // strategic: open space (940 battles), at a colony (1,051)
            {{0.04, 0.66, 0.72}, {0.61, 0.47, 0.90}},  // tactical: open space (20,081), at a colony (34,649)
        };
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
} // namespace war_odds
