#include "pch.h"

#include "game/battle_lessons.h"
#include "game/combat_dice.h"
#include "game/tactical_battles.h"

// The battle dice log and critical hits are not under test in the beam and bomb tests.
namespace combat_dice {
    void Log_Beam_Shot(int16_t, int16_t, int16_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t) {}
    void Log_Ordnance_Hit(int16_t, int16_t, int16_t, int32_t, int32_t) {}
    e_system On_Critical_Hit(int16_t, int16_t) { return SYSTEM_COUNT; }
} // namespace combat_dice

// Nor is the record of what the weapons did.
namespace lessons {
    bool Counting() { return false; }
    void Hit(int16_t, int32_t, int32_t) {}
} // namespace lessons

namespace tacbattle {
    int32_t Current_Durability(int16_t) { return 0; }
} // namespace tacbattle
