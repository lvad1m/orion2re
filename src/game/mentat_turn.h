#pragma once

#include "game/mentat.h"
#include "game/mentat_advice.h"

#include <cstdint>
#include <vector>

namespace mentat {
    // The computer's turn (mentat_computer.h) in words: a line for each purchase, each queue and each colony whose colonists it moves,
    // with the reason from the computer's own numbers (docs/LocalLLM/mentat.md 12.7). Both the summary's advice and "Recommend" show
    // these lines. Appends to `out`.
    void Turn_Advice(int16_t player, const s_advice_input& in, std::vector<s_advice>* out);

    // The research in words: the summary's line above and "Recommend" (mentat_recommend.cpp) say the same.
    std::vector<std::pair<std::string, std::string>> Research_Args(const s_research_plan& plan);  // screen, field, tech
    // `first`: the field the computer takes first; the others say what they give and how long they take.
    s_text Research_Why(int16_t player, const s_advice_input& in, const s_research_plan& plan, bool first);
    // The fields in the order the mentat tells them: the engine's own, or with `interface mentat_taste = sums` the sums' field before the one
    // the race likes better.
    std::vector<s_research_plan> Research_Told(const s_computer_turn& turn);
    // The field the computer leaves the present one for (prudence::Worth_Changing); nullptr when it does not. The points gathered are one
    // sum for all fields (research_accumulated), so a change loses none. The author's word of 24.12.2026: the mentat says why, and how many
    // turns more the present field takes.
    const s_research_plan* Research_Change(const s_computer_turn& turn);
    s_text Research_Change_Text(int16_t player, const s_computer_turn& turn, const s_research_plan& to);
    s_text Research_Change_Why(int16_t player, const s_advice_input& in, const s_research_plan& to);

    // The computer's design in a slot of the player's: the command that makes it and what it carries; and what past battles say for it.
    s_text Design_Text(int16_t player, const s_design_plan& plan);
    s_text Design_Why(const s_design_plan& plan);

    // The treaty the computer proposes to a neighbour this turn: its texts (mentat.advice.<name>) and the chance of a yes.
    struct s_treaty_offer {
        e_advice kind = ADVICE_PACT;
        const char* name = nullptr;  // nullptr: none
        int32_t chance = 0;
    };
    s_treaty_offer Treaty_Offer(const s_neighbour_plan& with);
    // What a trade or research treaty costs `player` at first and brings later, by the game's rule; "" for the others.
    std::string Treaty_Terms(int16_t player, const s_treaty_offer& offer);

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
