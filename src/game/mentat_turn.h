#pragma once

#include "game/mentat.h"
#include "game/mentat_advice.h"

#include <cstdint>
#include <vector>

namespace mentat {
    // The computer's turn (mentat_computer.h) in words: a line for each purchase, each queue and each colony whose colonists it moves,
    // with the reason from the computer's own numbers (docs/LocalLLM/mentat.md 12.7). Both the summary's advice and "Recommend" show
    // these lines. Appends to `out`, which holds the alerts already: a colony told to earn for an empty treasury gets no other queue.
    void Turn_Advice(int16_t player, const s_advice_input& in, std::vector<s_advice>* out);

    // The human's armed design with the most fighting power (attack times hits) for its price, among those the settled colony `colony`
    // (-1: any) can build now. A design out within SHIP_TURNS comes before a stronger one that is not.
    struct s_warship_pick {
        int32_t design = -1;
        int32_t colony = -1;
        int32_t attack = 0;
        int32_t hits = 0;
        int32_t turns = 0;          // at the colony's industry after upkeep
        bool stronger_late = false;  // a stronger one for the price takes more than SHIP_TURNS
    };
    s_warship_pick Best_Warship(int16_t player, int32_t colony);

    // A design's fighting power from the tables, to compare the human's designs (AIPOWER measures built ships only): the
    // attack is the greatest damage of its ship weapons times their count (beams, missiles, torpedoes, fighters; bombs
    // and the special devices do not fight ships), the hits are the hull's strategic hits raised by the armour's bonus
    // (as AIPOWER::Max_Ship_Hits does).
    struct s_design_power {
        int32_t attack = 0;
        int32_t hits = 0;
    };
    s_design_power Design_Power(const s_ship_design& design);
} // namespace mentat
