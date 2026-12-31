#pragma once

#include <cstdint>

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
    // What `days` of bombs of `strength` (AIPOWER::Ship_Strength_Vs_Planetary_Shield) destroy, in units of industry. The last colonist is spared.
    double Damage(int16_t player, int32_t colony, double strength, int32_t days);

    // A turn more over a colony whose sky is ours and which no troops are coming for.
    double Stay(int16_t player, int32_t colony, double strength);
    // A turn of the way there, `turns` long, and of what the fleet does there. `lost`: the ships it is expected to lose; `prize`: what the colony is
    // worth when taken, times the chance that it changes hands.
    double Go(int16_t player, int32_t colony, double strength, int32_t turns, double lost, double prize);
} // namespace raid_worth
