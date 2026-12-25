#pragma once

#include <cstdint>

struct s_ship_design;

// The refit of old warships as the computer weighs it (advisor rules_refits, docs/LocalLLM/tactical.md 5a). The original computer never
// pays for one; the mentat puts this same choice into words for the player. Reads the game, draws nothing from game_random.
namespace refit_rules {
    constexpr int8_t SHIP_IN_REFIT = 4;  // s_ship_data::status: in the dock, on no map or list until it is done

    // The hits a design takes in the game's kind of combat.
    int32_t Design_Hits(const s_ship_design& design);
    // The damage a design is expected to do in a tactical battle, in tenths, over all its rounds: rockets run out, beams do not
    // (battle_lessons.h).
    int32_t Expected_Damage(int16_t player, const s_ship_design& design);
    // What a design is worth in a battle: the damage to expect of it (battle_lessons.h: what the weapons did, against the shields seen) and
    // its hits, as the root of their product, so that two ships are worth twice as much as one.
    int32_t Fighting_Power(int16_t player, const s_ship_design& design);
    // Whether the player's old ships may be rebuilt for production; tactical combat only: the strategic game keeps every ship up to date by
    // itself.
    bool Weighed(int16_t player);
    // The power gained for each production of a refit, in per cent of what a new ship of the design gives; 0 when nothing is gained.
    int32_t Value(int16_t player, const s_ship_design& ship, const s_ship_design& design, int32_t cost);
} // namespace refit_rules
