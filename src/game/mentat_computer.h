#pragma once

#include <cstdint>
#include <vector>

#include "game/advisor_directive.h"

// The turn a computer player would play in the player's place (docs/LocalLLM/mentat.md 12.7; the author's decision of
// 24.12.2026: the mentat has no rules of its own, it is a layer over the computer that puts the computer's decisions into words,
// with the reason for each). The computer's own functions run, in the order of a turn, on the game's state; what they changed is
// read off, and the state is put back. No draw of game_random is used up, nothing of the game changes.
//
// Not in it: the computer's gifts (free freighters and refits, bonuses to production, growth, taxes), the game's own dice (the rules
// throw theirs from a seed of the turn), and what the player cannot see (empires not met, ships on their way unseen).
namespace mentat {
    // The colonists of a colony now and as the computer places them (index: POP::PROF_FARMER, WORKER, SCIENTIST), with what the
    // colony makes before and after; industry after its upkeep.
    struct s_job_plan {
        int32_t colony = -1;
        int32_t hands[3] = {};
        int32_t wanted[3] = {};
        int32_t food[2] = {};
        int32_t industry[2] = {};
        int32_t research[2] = {};
    };
    // What the computer puts at the head of a queue: a building, a COLONY_PRODUCTION_* of the build list or a ship design.
    struct s_queue_plan {
        int32_t colony = -1;
        int16_t before = -1;  // the head now, -1 for an empty queue
        int16_t product = -1;
        int32_t cost = 0;
        int32_t turns = 0;    // at the colony's industry after upkeep, as the computer places the colonists
    };
    struct s_purchase_plan {
        int32_t colony = -1;
        int32_t price = 0;
        int32_t turns = 0;  // to the end without the purchase
    };
    struct s_computer_turn {
        bool valid = false;
        std::vector<s_purchase_plan> purchases;
        std::vector<s_queue_plan> queues;
        std::vector<s_job_plan> jobs;
        int32_t field = 0;        // the research it takes up, 0: the present one goes on
        int32_t application = 0;
        // What it counts as missing (AIDATA::s_build_needs), behind the ships, spies and freighters it queues.
        int32_t fleet = 0;
        int32_t fleet_wanted = 0;
        int32_t freighters_wanted = 0;
        int32_t spies_wanted = 0;
        int32_t transports_wanted = 0;
    };
    // `directive`: the strategy the advisor's rules give this empire (advisor::Rules_Directive), or nullptr.
    s_computer_turn Computer_Turn(int16_t player, const advisor::s_directive* directive);
} // namespace mentat
