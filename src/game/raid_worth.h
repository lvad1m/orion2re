#pragma once

#include <array>
#include <cstdint>

#include "game/troops_worth.h"
#include "game/war_odds.h"

// Bomb and go (docs/LocalLLM/mentat.md 12.22, approved by the author on 31.12.2026): what a turn of a fleet is worth over an enemy colony, and
// what at another one with the way there. A fleet leaves when the next turn here brings less than the best other target does a turn.
//
// Without the rule the star the fleet hangs over is a target like the others, no turns away and priced as if the colony were taken: of 1,466
// recorded days without troops 843 passed with nothing done, 456 of them over a colony of a single colonist.
namespace raid_worth {
    // `advisor rules_raid_worth` is on for this empire.
    bool Enabled(int16_t player);

    constexpr double WIN_POWER = 2.6;    // the chance to win grows as this power of the people (706 recorded victories, error 0.14)
    constexpr double THIRD_TAKES = 0.05;  // a third empire at war with the same enemy took the colony within 25 turns of a raid (15 of 292)
    constexpr double NOTHING = 1;         // a unit of industry a turn: less is not worth a fleet's time

    // What the loss of a unit of `foe`'s economy is worth to `player` in units of its own. 1 in a game of two equals, 0.25 among five; more for a
    // leader than for a dwarf.
    double Share(int16_t player, int16_t foe);
    // The hits a warship is expected to add to a day of bombs (COMBAT::Bombardment, both kinds of it), by the shield of the planet. The game counts
    // the whole hits of the fleet together: a destroyer has a quarter of one. AIPOWER::Ship_Strength_Vs_Planetary_Shield is no measure of them: the
    // first exam of this rule failed on that, of the raids by 40 and less of that strength 24 in 31 did nothing.
    std::array<double, 4> Ship_Hits(int32_t ship);
    // What `days` of a fleet with so many hits a day destroy, in units of industry. The last colonist may be spared.
    double Damage(int16_t player, int32_t colony, double hits, int32_t days);

    // A turn more over a colony whose sky is ours and which no troops are coming for.
    double Stay(int16_t player, int32_t colony, double hits);
    // A turn of the way there, `turns` long, and of what the fleet does there: the battle for the sky with ships of `cost`, the bombs, the blockade,
    // and the troops that can follow it.
    double Go(int16_t player, int32_t colony, double hits, int32_t turns, const war_odds::s_battle& battle, double cost, const troops_worth::s_landing& landing);
} // namespace raid_worth
