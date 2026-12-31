#pragma once

#include <cstdint>
#include <vector>

#include "game/aidudes.h"

// The hands stay where they are (docs/LocalLLM/mentat.md 12.31, approved by the author on 31.12.2026). The original's computer arranges its colonists
// anew every turn: a colony that has nothing to build sends everybody to science and calls them back for a spy that is ready in a turn, and of the
// orders this makes for a human 57 % are taken back within three turns. So its arrangement is only the measure: what is carried out is the one of
// the turn before, changed where hunger, an idle yard, a long work or a clear gain asks for it.
//
// Behind `advisor rules_steady_hands`. A blockaded colony is arranged as before, it reckons with nobody else.
namespace steady_hands {
    // A work the present hands finish within so many turns calls nobody back from science: the science of these turns is worth more than the delay.
    constexpr int32_t SHORT_WORK = 5;
    // A farmer leaves the fields only if the food, and the freighters that bring it, last for everybody born within so many turns.
    constexpr int32_t BIRTHS_AHEAD = 3;

    bool Enabled(int16_t player);

    struct s_people {
        game::id_colony colony;
        std::vector<uint32_t> pops;
    };
    // Who works where before the computer arranges its colonies.
    std::vector<s_people> Remember(const aidudes::s_ai_colony_context& ctx);
    // The colonies stand as the original arranged them, works chosen: put everybody back and move only those who have to.
    void Keep(aidudes::s_ai_colony_context* ctx, int16_t player, const std::vector<s_people>& before);
} // namespace steady_hands
