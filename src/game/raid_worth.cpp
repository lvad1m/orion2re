#include "pch.h"

#include "game/raid_worth.h"

#include <algorithm>
#include <cmath>

#include "game/advisor.h"
#include "game/building_worth.h"
#include "game/colony_worth.h"
#include "game/war_odds.h"

namespace raid_worth {
    namespace {
        constexpr double HITS = 0.1;         // a unit of strength a day: ten rounds, civilian armour 100 (combat_attacks.cpp)
        constexpr int32_t MOST_HITS = 400;
        constexpr double REGROWN = 0.9;      // of the horizon a killed colonist's work is missing (colcalc.cpp, the growth of 448 bombed colonies)
        constexpr double BLOCKADE = 0.5;     // of the work of farmers and workers (COLCALC::Colony_Job_Production)
        constexpr int32_t DAYS = 5;          // a raid is reckoned for so many days at most
        constexpr int32_t SIEGE_DAYS = 3;    // before the colony changes hands

        bool At_War_(int16_t a, int16_t b) { return MOX::player[a].treaty[b] >= 4 && MOX::player[a].treaty[b] <= 6; }

        double People_(int16_t player) { return std::max<double>(1, war_odds::Graph(player).people); }

        double Chance_(int16_t player) {
            double all = 0;
            for (int16_t i = 0; i < MOX::NUM_PLAYERS && i < MAX_PLAYERS; ++i) {
                if (MOX::player[i].eliminated == 0) all += std::pow(People_(i), WIN_POWER);
            }
            return all <= 0 ? 0 : std::pow(People_(player), WIN_POWER) / all;
        }

        // What the blockade takes a turn while no other empire holds one there.
        double Blockade_(int16_t player, int32_t colony) {
            const s_colony& c = MOX::colony[colony];
            const s_star_data& star = MOX::star[MOX::planet[c.planet].star_index];
            const uint8_t by = star.blockaded_by[c.owner];
            if ((by & ~(1 << player)) != 0) return 0;
            const double work = c.production[ECON_INDUSTRY] + building_worth::Rates(player).food * c.production[ECON_FOOD];
            return by != 0 ? work : work * BLOCKADE;  // held already, the figures of the colony are the halved ones
        }

        // The colony as a prize for whoever else fights this enemy: good for us when it goes from a strong hand to a weaker one, bad the other way.
        double Third_(int16_t player, int32_t colony) {
            const s_colony& c = MOX::colony[colony];
            s_star_data* const star = &MOX::star[MOX::planet[c.planet].star_index];
            double fleets = 0, sum = 0;
            for (int16_t i = 0; i < MOX::NUM_PLAYERS && i < MAX_PLAYERS; ++i) {
                if (i == player || i == c.owner || MOX::player[i].eliminated != 0 || !At_War_(i, c.owner) || !SHIPMOVE::Star_In_Normal_Range_Of_Player(star, i)) continue;
                const double fleet = std::max<double>(1, war_odds::Graph(i).fleet);
                fleets += fleet;
                sum += fleet * (Share(player, c.owner) - Share(player, i));
            }
            return fleets <= 0 ? 0 : THIRD_TAKES * colony_worth::Of_Enemy(player, c) * sum / fleets;
        }
    } // namespace

    bool Enabled(int16_t player) {
        return war_odds::Attacks_By_Worth(player) && building_worth::Seated(player, advisor::rules_raid_worth, advisor::raid_worth_scope);
    }

    double Share(int16_t player, int16_t foe) {
        return People_(player) / People_(foe) * Chance_(foe) / std::max(0.01, 1 - Chance_(player));
    }

    double Damage(int16_t player, int32_t colony, double strength, int32_t days) {
        s_colony& c = MOX::colony[colony];
        if (c.n_pops <= 1) return 0;
        const double head = building_worth::Makes(player, c) / c.n_pops * REGROWN * advisor::building_horizon;
        double buildings = 0, price = 0;
        for (int16_t i = BUILDING_NO_BUILDING + 1; i < BUILDING_COUNT; ++i) {
            if (c.buildings[i] == 0 || i == BUILDING_CAPITOL || i == BUILDING_BATTLESTATION || i == BUILDING_STAR_BASE || i == BUILDING_STAR_FORTRESS) continue;
            ++buildings;
            price += COLCALC::Colony_Product_Cost(&c, i);
        }
        const double each = buildings <= 0 ? 0 : price / buildings, built = buildings;
        double people = c.n_pops, troops = c.military[0] + c.military[1];
        for (int32_t hits = static_cast<int32_t>(std::min<double>(MOST_HITS, strength * HITS * days)); hits > 0; --hits) {
            const double targets = people + troops + buildings + (c.production_spent != 0 ? 1 : 0);
            people = std::max(1.0, people - people / targets);
            troops -= troops / targets;
            buildings -= buildings / targets;
        }
        return (c.n_pops - people) * head + (built - buildings) * each;
    }

    double Stay(int16_t player, int32_t colony, double strength) {
        return Share(player, MOX::colony[colony].owner) * (Damage(player, colony, strength, 1) + Blockade_(player, colony));
    }

    double Go(int16_t player, int32_t colony, double strength, int32_t turns, double lost, double prize) {
        const double share = Share(player, MOX::colony[colony].owner), blockade = Blockade_(player, colony), third = Third_(player, colony);
        const int32_t siege = MOX::colony[colony].outpost_flag != 0 ? 1 : SIEGE_DAYS;  // an outpost falls with its sky
        double best = 0;
        for (int32_t day = 1; day <= DAYS; ++day) {
            const double gain = share * (Damage(player, colony, strength, day) + blockade * day) + third - lost + (day >= siege ? prize : 0);
            best = std::max(best, gain / (turns + day));
        }
        return best;
    }
} // namespace raid_worth
