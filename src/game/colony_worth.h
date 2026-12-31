#pragma once

#include <cstdint>
#include <vector>

// What a planet is worth to an empire that settles it, reckoned in the units of building_worth.h, so that a colony stands in one queue
// with the buildings (docs/LocalLLM/mentat.md 12.10, approved by the author on 27.12.2026).
//
//   worth of a settler = (what the colony yields from its landing on, as of today) / (cost of the ship or base)
//
// An idle colony builds the settler when that is more than its best building gives for the same production, and more than its cost. The
// original rolls dice instead, and the further an empire is behind the rarer it settles.
//
// An outpost yields nothing itself: it is worth the planets and unexplored stars it brings within the settlers' reach, and the planet it
// keeps from the others.
namespace colony_worth {
    // `advisor rules_colony_worth` is on for this empire.
    bool Enabled(int16_t player);

    // The present worth of a colony landing on `planet` now, in units of industry; 0: it feeds nobody.
    double Of_Planet(int16_t player, int32_t planet);
    // Turns from its landing until the colony has given back `cost`; 0: not within three horizons.
    int32_t Repaid_In(int16_t player, int32_t planet, int32_t cost);

    // Of a colony of another empire, taken as it stands: what it makes now, or would for our settlers.
    double Of_Enemy(int16_t player, const s_colony& colony);

    struct s_order {
        int32_t colony = -1;    // which builds it
        int16_t product = -1;   // BUILDING_COLONY_BASE, COLONY_PRODUCTION_COLONY_SHIP or COLONY_PRODUCTION_OUTPOST_SHIP
        int32_t planet = -1;
        int32_t turns = 0;      // to build it
        int32_t opens = 0;      // an outpost: the unexplored stars it brings within reach
        int32_t repaid = 0;     // Repaid_In of a colony
        double worth = 0;       // per unit of its cost
        double instead = 0;     // of the best building it goes before
    };
    // The settlers worth building in the idle colonies `yards`, the best first, each planet once. `ships`: the empire's ships can fly at all;
    // `at_war`: one settler at a time, the rest of the production is the fleet's.
    std::vector<s_order> Orders(int16_t player, std::vector<int32_t> yards, bool ships, bool at_war);

    // The colony base, colony ship or outpost ship `colony` is building now: the worth of the best site left to it by the other settlers, as
    // of the day it is finished, with the race's leaning as in Orders. 0: no site.
    double In_Yard(int32_t colony);

    // The best site for an outpost ship at `star` that flies there, -1: none is worth it. `spoken_for`: per star, another one is on its way.
    int32_t Outpost_Site(int16_t player, int16_t star, const std::vector<uint8_t>& spoken_for);
} // namespace colony_worth
