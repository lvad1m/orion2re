#include "pch.h"

#include "game/ai_prudence.h"

// The rules of prudence switched off, for the tests that link a part of the computer without the rest of the game.
namespace prudence {
    bool Enabled(int16_t) { return false; }
    bool Provokes(int16_t, int16_t) { return false; }
    bool Fleet_Affordable(int16_t, int32_t, bool) { return true; }
    bool Can_Settle(int16_t, int32_t) { return false; }
    bool Settlers_Wanted(int16_t) { return false; }
    s_settling Instead_Of_Colony_Ship(int16_t, int32_t) { return {}; }
    std::vector<s_choice> Research_First(int16_t) { return {}; }
    std::vector<s_choice> Research_Order(int16_t) { return {}; }
    int32_t Research_Turns(int16_t, int32_t) { return 0; }
    bool Worth_Changing(int16_t, int32_t) { return false; }
} // namespace prudence
