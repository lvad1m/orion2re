#pragma once

#include <cstdint>

#include "game/building_worth.h"
#include "game/race_taste.h"

// What one warship more is worth to an empire, beside the buildings of its economy (docs/LocalLLM/mentat.md 12.13).
//
//   worth = (share * economy * horizon * discount for the turns it takes to build - what its command points cost over the limit) / cost
//
// `share` is what a warship adds to the economy: from 75,070 recorded states of empires, each against the others of its game and turn and
// against itself at other times, the economy 50 turns later is greater by 1.5 % for a warship at turn 25-50, 2.2 % at 75-100 and 4.5 % at
// 125-150, by as much for the sixth as for the second. So nothing but the command points and the better buildings limits a fleet.
//
// Behind `advisor rules_fleet_worth`. It only adds to the fleet: what the computer builds because its rivals are stronger or a war is on
// stays with its dice, and so do the stations.
namespace fleet_worth {
    constexpr double SHARE_A_TURN = 0.0003;  // of the economy, for a warship, for every turn the game has lasted
    constexpr int32_t SHARE_TURNS = 150;     // no later states were measured

    double Share(int32_t turn);
    // `advisor rules_fleet_worth` is on for this empire.
    bool Enabled(int16_t player);
    // What the empire makes a turn, in units of industry (building_worth::RESEARCH_RATE).
    double Economy(int16_t player);
    // The command points of all its ships, those still in the yards too.
    int32_t Command_Used(int16_t player);
    // Per unit of `cost`; `overdrawn` command points more over the limit than without it, a BC at `price` units of industry (tax_worth::Price).
    double Of(double share, double economy, int32_t cost, int32_t turns, int32_t overdrawn, double price = building_worth::MONEY_RATE);
    // A warship of `hull` by the player's design of it, built in `colony` with nothing before it; 0: no such design or no industry.
    double Of_Ship(int16_t player, const s_colony& colony, int32_t hull);
    // A warship of the hull the computer's dice like best (Assign_Empire_Building: `target_size`, `war_level`) is worth more to the colony
    // than its best building.
    // `favourite`: it is worth less than that building, but the race likes warships.
    bool Before_Buildings(int16_t player, s_colony* colony, int32_t target_size, int32_t war_level, race_taste::s_favourite* favourite = nullptr);
} // namespace fleet_worth
