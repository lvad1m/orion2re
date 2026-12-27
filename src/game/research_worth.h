#pragma once

#include <cstdint>
#include <vector>

#include "game/ai_prudence.h"
#include "game/newtech.h"

// What a field of research is worth to the economy, reckoned in the units of building_worth.h (docs/LocalLLM/mentat.md 12.10, approved by
// the author on 27.12.2026).
//
//   worth = (what its applications add to the colonies the empire has, less what their buildings cost) * discount / turns of research
//
// The original scores an application by its level and the leader's leaning, whatever the empire has: the same for one colony as for ten.
// What a weapon or a shield is worth no such sum says: the dice go on choosing between the economy and the rest, as with the buildings,
// and only the field of the economy is chosen here.
namespace research_worth {
    // `advisor rules_research_worth` is on for this empire.
    bool Enabled(int16_t player);
    // The present worth of knowing the application, in units of industry.
    double Of_Application(int16_t player, int16_t application);

    struct s_field {
        int16_t field = 0;
        int16_t application = 0;  // the most useful one in it
        int32_t turns = 0;
        double gives = 0;         // Of_Application: of that one, or of all for a creative race
        double worth = 0;         // gives, as of the day it is known, per turn of research
    };
    // The fields on offer that add to the economy, the best first.
    std::vector<s_field> Fields(int16_t player);
    // The computer's dice named `drawn`: when it serves the economy, the application of the best field instead.
    int16_t Instead_Of(int16_t player, int16_t drawn);
    // The same for the order the dice go by (prudence::Research_Order), likeliest first: the draw falls on the economy as often as all its
    // applications weigh together, and then the best field is taken; a weapon stands by its own weight. The needs keep their places.
    void Arrange(int16_t player, const std::vector<newtech::s_tech_choice>& choices, std::vector<prudence::s_choice>* order);
} // namespace research_worth
