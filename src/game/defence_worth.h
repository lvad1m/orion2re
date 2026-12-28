#pragma once

#include <cstdint>

#include "game/race_taste.h"

// What a colony's own defence is worth, in the same measure as the buildings of its economy (docs/LocalLLM/mentat.md 12.14).
//
//   worth = (the building's own yield, upkeep and morale included + command points it frees
//            + part of the risk it takes off * what the colony is worth) / cost
//
// The risk was read from 3,588 recorded games of the computer against itself: 90,000 newly built defences, each colony held against the
// others of the same empire on the same turn (a laboratory, for a check, changed nothing). A base takes off the same number of points
// whatever the risk, but never more than there is. It scares off more than it beats back: fleets of 360 PP come to a bare colony, of 1,270
// to one with a Star Base. How often a human attacks a colony without one the games do not say.
//
// Behind `advisor rules_defence_worth`. The dice go on drawing between the economy and the rest; a defence they draw waits while the
// colony has a building of the economy that is worth more. What the computer builds with ships on their way to the colony stays.
namespace defence_worth {
    constexpr int32_t SPAN = 50;           // the turns within which the losses were counted
    constexpr double LOSS_COMES = 0.75;    // a colony lost some time within them, as of today

    // The chance (0 to 1) that a colony without a base is lost within SPAN turns: 2 % at turn 50, 13 % at 100, 30 % at 150.
    double Risk(int32_t turn);
    // The part of it `building` takes off at that turn, for a colony that has no station yet or has one.
    double Cut(int16_t building, int32_t turn, bool station);
    // The same for a colony as it stands today, in a hundred.
    int32_t Cut_Percent(const s_colony& colony, int16_t building);
    // A defence whose effect was measured. What the shields do to the climate of a radiated planet is not weighed: there they are none.
    bool Measured(const s_colony& colony, int16_t building);
    // `advisor rules_defence_worth` is on for this empire, and it builds by worth at all (building_worth.h).
    bool Enabled(int16_t player);
    // Per unit of cost, as building_worth::s_worth::worth.
    double Of(s_colony* colony, int16_t building);
    // The building of the economy to build before the defence `drawn`: the one worth most of those marked in `can_build` (nullptr: of all
    // it can build), when it is worth more. BUILDING_NO_BUILDING: the defence stays; `arrivals`: foreign ships are on their way here.
    int16_t Sooner(s_colony* colony, int16_t drawn, const uint16_t* can_build, bool arrivals, race_taste::s_favourite* favourite = nullptr);
} // namespace defence_worth
