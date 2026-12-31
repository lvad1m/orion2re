#include "pch.h"

#include "game/game_journal.h"

// The journal of the game is off (interface game_journal = off).
namespace game_journal {

    void Turn_Starts(int16_t, bool) {}
    void Turn_Ends_For_Humans() {}
    void Game_Ends(int16_t) {}
    bool Failed(int32_t) { return false; }

} // namespace game_journal
