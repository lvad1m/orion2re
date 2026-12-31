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
//
// With `advisor rules_arms_worth` (12.19, approved by the author on 29.12.2026) there is one scale for all: weapons, armour, shields and
// computers give what a stronger fleet gives (arms_worth.h), and a field is worth what it leads to as well. The fields of a branch open
// one another, so the order of research is the scheduling of chains, whose best answer is known exactly (Horn 1972): take the branch whose
// beginning, however long, has the most worth per turn of research.
//
//   worth of a field = the most of (sum of what the first n fields of its branch give * discount) / (their turns), n = 1, 2, ...
//
// Communications are worth the upkeep their command points save (31.12.2026): in 20 recorded games no empire took the first of them by its worth,
// while they paid 45 BC a turn for ships over the limit between turns 150 and 200, twice their income.
//
// The dice keep their say: what they draw stands when it is worth at least half of the best.
namespace research_worth {
    constexpr double DRAWN = 0.5;  // the dice's field stands from this share of the best on, as a favourite of the race (race_taste.h)

    // `advisor rules_research_worth` is on for this empire.
    bool Enabled(int16_t player);
    // `advisor rules_arms_worth` too.
    bool One_Scale(int16_t player);
    // The present worth of knowing the application, in units of industry.
    double Of_Application(int16_t player, int16_t application);

    struct s_field {
        int16_t field = 0;
        int16_t application = 0;  // the most useful one in it; one scale: when none is of use, the one the computer's weights like best
        int32_t turns = 0;
        double gives = 0;         // Of_Application: of that one, or of all for a creative race
        double worth = 0;         // gives, as of the day it is known, per turn of research
        // One scale only:
        double arms = 0;          // what of `gives` is for the warships
        int32_t stronger = 0;     // ... by how much stronger they get for the same money, in per cent
        int16_t leads = 0;        // the application further on for which the field is worth most; 0: it is worth it by itself
        int32_t leads_turns = 0;  // ... and the turns of research up to it
    };
    // The fields on offer that add to the economy (one scale: or to the fleet, or lead to one that does), the best first.
    std::vector<s_field> Fields(int16_t player);
    // One scale, for a race that likes warships: the field the sums alone put first, when that is another than Fields()[0], and how much more
    // it gives by them, in per cent. Field 0: they agree. It is the second advice of the mentat, as race_taste::War_By_Sums is.
    struct s_sums {
        int16_t field = 0;
        int16_t application = 0;
        int32_t percent = 0;
    };
    s_sums By_Sums(int16_t player);
    // The computer's dice named `drawn`: when it serves the economy, the application of the best field instead. One scale: that of the best
    // field unless `drawn` is worth DRAWN of it.
    int16_t Instead_Of(int16_t player, int16_t drawn);
    // The same for the order the dice go by (prudence::Research_Order), likeliest first: the draw falls on the economy as often as all its
    // applications weigh together, and then the best field is taken; a weapon stands by its own weight. The needs keep their places. One scale:
    // the best first.
    void Arrange(int16_t player, const std::vector<newtech::s_tech_choice>& choices, std::vector<prudence::s_choice>* order);
} // namespace research_worth
