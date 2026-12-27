#pragma once

#include "game/mentat.h"

#include <cstdint>
#include <filesystem>

// The mentat's follower on the self-play bench (docs/LocalLLM/mentat.md 12, F4; the author's word of 24.12.2026: rules from the
// game's formulas, tried in automatic games). An empire chosen by `oracle-mentat` stays a computer player, but its colonies,
// purchases, research, leaders and ships are run by the mentat's "Recommend" list and by nothing else, through the operations a
// player's clicks make. Diplomacy, spies and war stay with the computer, and so does the landing of settlers. Debug builds and `oracle-record` only: a
// player's game, its saves and the draws from game_random never change.
namespace mentat_pilot {
#if defined(ORION2RE_DEBUG_BUILD)
    // `players`: a bit an empire; 0 follows nobody and only writes the figures, for the same game without the mentat. `path`:
    // the record, a JSON line an order carried out and a JSON line a turn.
    void Prepare(uint32_t players, const std::filesystem::path& path);
    bool Follows(int32_t player);
    bool Anyone_Follows();
    // Its ships fly by the words alone (AIMOVE::Move_All_AI passes it over): not with bit 8, the computer's turn itself in place of the list.
    bool Sails_By_Words(int32_t player);
    // The words did not have its settling ship at the star land this turn (COLONIZE::AI_Colonize).
    bool Keeps_Ship(int32_t player, int32_t star);
    // Bit 9 of `players`: the computer's turn is worked out for the empire and dropped (mentat_computer.h). The game must come out the
    // same as without it, to the last byte.
    void Rehearse(int16_t player);
    // Bit 11: every tenth turn all that the mentat would say to a player in each seat is written out. The game stays the same here too.
    // Bit 10: the empires of the mask play as the computer without its gifts of freighters and refits: what advice can reach at best.
    bool Ungifted(int32_t player);
    // The computer's place for a colony turn (aidudes::Colony_AI), a leader's answer and a research choice: reads the
    // list, carries it out, reads it again as a player does, up to PASSES times.
    constexpr int32_t PASSES = 4;
    void Play_Economy(int16_t player);
    // One step, as the player's click does it; false when the game refuses it. Nothing is changed then.
    bool Carry_Out(int16_t player, const mentat::s_order& order);
    // After a turn: the figures of every empire, and the colonies of the ones that follow (with none, of empire 0).
    void Write_Turn(int32_t turn);
#else
    inline bool Follows(int32_t) { return false; }
    inline bool Anyone_Follows() { return false; }
    inline bool Sails_By_Words(int32_t) { return false; }
    inline bool Keeps_Ship(int32_t, int32_t) { return false; }
    inline void Play_Economy(int16_t) {}
    inline void Rehearse(int16_t) {}
    inline bool Ungifted(int32_t) { return false; }
#endif
} // namespace mentat_pilot
