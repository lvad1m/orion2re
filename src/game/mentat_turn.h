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

    // The research in words: the summary's line above and "Recommend" (mentat_recommend.cpp) say the same.
    std::vector<std::pair<std::string, std::string>> Research_Args(const s_research_plan& plan);  // screen, field, tech
    // `first`: the field the computer takes first; the others say what they give and how long they take.
    s_text Research_Why(int16_t player, const s_advice_input& in, const s_research_plan& plan, bool first);
    // A field to change to now: the one in work takes more than SHIP_TURNS turns, and the one the computer would choose today is done in
    // half of them or fewer; nullptr when there is none. The points gathered are one sum for all fields (research_accumulated), so a
    // change loses none. The author's save of turn 0: Ion Fission, 325 turns at 3 points; their word of 24.12.2026 is that the mentat
    // advises the change and says why and how many turns more the present field takes.
    const s_research_plan* Research_Change(int16_t player, const s_computer_turn& turn);
    s_text Research_Change_Text(int16_t player, const s_computer_turn& turn, const s_research_plan& to);
    s_text Research_Change_Why(int16_t player, const s_advice_input& in, const s_research_plan& to);

    // The computer's design in a slot of the player's: the command that makes it and what it carries; and what past battles say for it.
    s_text Design_Text(int16_t player, const s_design_plan& plan);
    s_text Design_Why(const s_design_plan& plan);

    // The human's armed design with the most fighting power for its price (attack times hits; in tactical games the damage expected over
    // a battle, refit_rules::Expected_Damage, times hits), among those the settled colony `colony`
    // (-1: any) can build now. A design out within SHIP_TURNS comes before a stronger one that is not.
    struct s_warship_pick {
        int32_t design = -1;
        int32_t colony = -1;
        int32_t attack = 0;         // or that damage
        int32_t hits = 0;
        int32_t turns = 0;          // at the colony's industry after upkeep
        bool stronger_late = false;  // a stronger one for the price takes more than SHIP_TURNS
    };
    s_warship_pick Best_Warship(int16_t player, int32_t colony);

    // A design's fighting power from the tables, to compare the human's designs (AIPOWER measures built ships only): the
    // attack is the greatest damage of its ship weapons times their count (beams, missiles, torpedoes; a fighter bay: what the arms of
    // its craft do in one sortie; bombs
    // and the special devices do not fight ships), the hits are the hull's strategic hits raised by the armour's bonus
    // (as AIPOWER::Max_Ship_Hits does).
    struct s_design_power {
        int32_t attack = 0;
        int32_t hits = 0;
    };
    s_design_power Design_Power(int16_t player, const s_ship_design& design);
} // namespace mentat
