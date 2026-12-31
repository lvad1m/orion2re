#pragma once

#include <cstdint>
#include <string>
#include <vector>

struct s_ship_design;

// The orders of the computer's empires and why they were given (advisor decision_log; docs/LocalLLM/mentat.md 12.20). The state is compared
// before and after the computer's part of the turn, so no order can be missed, whichever rule gave it; the rules leave their reasons with Why.
// What stands still is written too, every STAND turns: a fleet in a war, a colony that builds nothing, a treasury nobody spends.
// Lines go to the game's log ("decision: stardate ..."), like those of a battle (battle_log.h), and to the journal of the game when the
// player wants the rivals in it (game_journal.h). It reads only: no dice, nothing in saves.
namespace decision_log {

    enum e_level : int32_t {
        NOTHING = 0,
        ORDERS = 1,  // what changed; what stands every STAND turns
        ALL = 2,     // what stands every turn
    };
    extern int32_t level;
    constexpr int32_t STAND = 10;

    enum e_topic : uint8_t { STRATEGY, QUEUE, PURCHASE, RESEARCH, FLEET, DIPLOMACY, SETTLERS };

    // Around the computer's part of the turn (Next_Turn_Calc). The lines are written at its end.
    void Turn_Starts();
    std::vector<std::string> Turn_Is_Decided();

    // Around COLCALC::Apply_All_Player_Changes: every empire's money ("treasury: ..."), and what one without any had to scrap.
    void Treasury_Before();
    void Treasury_After();

    // The log is on, or the journal of the rivals: what happens outside the computer's own turn is told straight.
    bool Open();
    // Whether a reason given now is kept: the log is on, and it is the computer's own turn (not the player's, for the mentat's words).
    bool Listens();
    // `id`: the colony (QUEUE, PURCHASE), the star the fleet is at (FLEET, SETTLERS), the other empire (DIPLOMACY), else 0. A few are kept for each.
    void Why(int16_t player, e_topic topic, int32_t id, const std::string& reason);
    std::string Print(const char* format, ...);

    // The same ship but for its name, date and price: the computers remake their designs again and again.
    bool Same_Design(const s_ship_design& a, const s_ship_design& b);

} // namespace decision_log
