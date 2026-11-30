#pragma once

#include <cstddef>
#include <cstdint>

// Battles between computers fought in tactical combat, and the battle line of the log
// (docs/LocalLLM/tactical.md section 2, piece tac1). Since the original, a battle between two
// computers is always settled by the strategic formula (combfind.cpp Russ_Combat) and the
// tactical AI (cmbtai.cpp) plays only against a human, so no bench has ever measured it. With
// ai_tactical_battles on, in a game with no human at all (benches), such a battle is fought in
// tactical combat by the computers' own tactical AI, its presentation and waiting skipped
// (timer::headless: no timers, no page flips, no message boxes) - the battle's logic and its
// game_random draws are those of the tactical combat a human fights. Off by default; nothing
// here draws from game_random or changes state. The battle line is written for every battle.
namespace tacbattle {

    extern bool ai_tactical_battles;   // combat ai_tactical_battles

    // The warships of one side: how many, and the sum of their design costs.
    struct s_fleet {
        int32_t ships = 0;
        int32_t cost = 0;
    };

    // Filled by the tactical combat at its end (combinit.cpp Tactical_Combat), read by the battle
    // line of Russ_Combat; Russ_Combat clears them before every battle. Index 0 is the attacker's
    // side, 1 the defender's.
    extern int16_t last_rounds;
    extern int16_t last_retreated[2];

    // The warships (design type combat, not freighters, outposts or colony ships) among the ships
    // `ship_idx[0..count)` of the ship table, with the sum of s_ship_design::cost.
    s_fleet Count_Warships(const int16_t* ship_idx, int16_t count);
    // The same, only the ships still in the ship table and still owned by `owner` (not retired,
    // not captured); a retreating ship is still counted.
    s_fleet Count_Survivors(const int16_t* ship_idx, int16_t count, int16_t owner);

    struct s_battle_line {
        int32_t stardate = 0;
        int32_t star = 0;
        int32_t attacker = 0;
        s_fleet attacker_before;
        int32_t defender = 0;
        s_fleet defender_before;
        int32_t colony = -1;
        bool tactical = false;
        int32_t result = 0;
        s_fleet attacker_left;
        s_fleet defender_left;
        int32_t attacker_retreated = 0;
        int32_t defender_retreated = 0;
        int32_t rounds = 0;
    };

    // The text of the log line (without a trailing newline); returns what snprintf returns.
    int Format_Battle_Line(char* buffer, size_t size, const s_battle_line& line);
    // Writes the line to the log.
    void Log_Battle(const s_battle_line& line);

} // namespace tacbattle
