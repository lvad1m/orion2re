#pragma once

#include <array>
#include <string>
#include <vector>

#include "game/battle_plan.h"

// The decisions of the tactical AI, for whoever wants to know why a fleet did what it did (combat ai_decision_log; docs/LocalLLM/tactical.md 5c):
// one line a round for each side (stay or leave, and by what sums) and one for each ship that moves by itself (its target, its stance, where it
// went, what every weapon did or why it was silent, what the enemy lost). It reads the battle only: no dice, nothing in saves.
// The lines are kept until the battle is over and written to the log then.
namespace battle_log {

    enum e_level : int32_t {
        NOTHING = 0,
        STUCK = 1,  // only the battles that ran out of rounds
        ALL = 2,
    };
    extern int32_t level;

    void Side(int16_t player, const battle_plan::s_balance& balance, bool leaves, bool hopeless);
    // Written to the log and forgotten, or only forgotten.
    void Battle_Over(bool out_of_rounds);
    const std::vector<std::string>& Kept();  // since the last battle's end

    constexpr int16_t A_MISSILE = -2;

    // One ship's turn on automatic, from the moment it is made to its end.
    class s_turn {
      public:
        explicit s_turn(int16_t ship);
        ~s_turn();
        s_turn(const s_turn&) = delete;
        s_turn& operator=(const s_turn&) = delete;
        // What it goes for; `chosen` is what the original's choice was.
        void Aims(int16_t chosen, int16_t target);
        // Each weapon picks whom it fires at by itself: a ship, the planet (0) or A_MISSILE.
        void Fires(int16_t slot, int16_t target);

      private:
        struct s_slot {
            int32_t shots = 0;
            int32_t ammo = 0;
        };
        int16_t ship_;
        bool on_;
        int16_t chosen_ = -1;
        int16_t target_ = -1;
        int32_t x_ = 0;
        int32_t y_ = 0;
        std::array<s_slot, 8> slots_{};
        std::array<std::string, 8> at_;
        std::vector<int32_t> hits_;
    };

} // namespace battle_log
