#pragma once

#include "game/advisor_directive.h"
#include "game/advisor_view.h"
#include "game/mentat.h"
#include "game/mentat_computer.h"

#include <cstdint>
#include <memory>
#include <vector>

// The parts of the advice (mentat_advice.cpp) that the "Recommend" button (mentat_recommend.cpp) shares: the human's own
// view and the advisor's directive on it, and every advice line before the sort and the cut. Read-only, as the advice is.
namespace mentat {

    // AIPOWER::read_only_strength is set while it lives and restored after, however the scope ends: Build_Empire_View and
    // the modules' checks measure ships with AIPOWER::Ship_Strength_Vs_Ships, which otherwise refreshes ship designs.
    struct s_read_only_scope {
        bool saved;
        s_read_only_scope();
        ~s_read_only_scope();
        s_read_only_scope(const s_read_only_scope&) = delete;
        s_read_only_scope& operator=(const s_read_only_scope&) = delete;
    };

    struct s_advice_input {
        std::unique_ptr<advisor::s_empire_view> view;
        advisor::s_directive directive;
        bool has_directive = false;
        s_computer_turn turn;  // the computer's turn in the player's place
    };

    // Builds the human's view and the advisor's directive on it (advisor::Rules_Directive: no stored directive, no draw);
    // false when there is no view (no such player, eliminated). Call it inside a s_read_only_scope.
    bool Advice_Input(int16_t player, s_advice_input* out);

    // Every advice line of `player` at `detail`, in the order the rules find them: no sort by urgency, no cut to the
    // level's count. Call it inside a s_read_only_scope with the input of Advice_Input.
    void Collect_Advice(int16_t player, uint8_t detail, const s_advice_input& in, std::vector<s_advice>* out);

    // "Recommend" (Build_Recommendations) at the detailed level with every line of every area, from an input that is there already: the journal of
    // the game (game_journal.h) keeps the engine's whole turn. Call it inside a s_read_only_scope.
    void Every_Recommendation(int16_t player, const s_advice_input& in, s_recommendations* out);

} // namespace mentat
