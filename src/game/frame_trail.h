#pragma once

#include <cstdint>
#include <string>

namespace SERIAL {
    class Reader_;
    class Writer_;
} // namespace SERIAL

// The trail of a frame-up (docs/LocalLLM/race-character.md section 10, mentat.md 12.16). A theft or a sabotage whose blame fell on a
// third empire is no longer the end of it:
// - the framed empire learns in the same turn who accuses it and of what, not who did it;
// - every PERIOD turns its counter-intelligence rolls 2d10 against DIFFICULTY for the latest such deed (an empire without a single agent at
//   home never rolls); a success gives the culprit's name;
// - the proof is shown to the victim once: a computer shows it when it is not at war with the victim, a human by the button of the
//   Diplomacy tab (where there is no such tab, in a network game, it is shown for them as for a computer). The victim gives back what the frame took from their relations, as far as it is not forgotten, and charges the culprit
//   what it charged the framed empire. A computer that went to war over this frame weighs the war anew by the formula it declares wars by
//   (war_odds::War_Points): not worth it - peace at once, worth it - the war goes on.
// `spy frame_trail`, off by default: then nothing is kept, drawn from game_random or changed.
// The state is in frame_trail_state.cpp (no game logic). This header is bound to the configuration: only standard headers.
namespace frame_trail {

    extern bool enabled;  // spy frame_trail

    constexpr int32_t PERIOD = 10;
    constexpr int32_t PHASE = 3;          // stardate % PERIOD
    constexpr int32_t DIFFICULTY = 12;    // as the mole hunt's (counterspy::HUNT_DIFFICULTY)
    constexpr int32_t SKILL_BONUS = 3;    // a spy master, a telepath among the leaders
    constexpr int32_t AGENTS_MAX = 3;     // one point for two agents, at most this
    constexpr int32_t DRIFT_TURNS = 8;    // relations go back to their base by about one point in this many turns (diplomac.cpp, phase 3)
    constexpr int32_t MAX_FRAMES = 32;    // the oldest goes first

    enum e_deed : uint8_t {
        DEED_THEFT = 0,     // `what` = the technology
        DEED_SABOTAGE = 1,  // `what` = the building, `planet` = where
        DEED_COUNT = 2,
    };

    struct s_frame {
        int8_t culprit = -1;
        int8_t victim = -1;
        int8_t framed = -1;
        uint8_t deed = DEED_THEFT;
        int16_t what = 0;
        int16_t planet = -1;
        int8_t before = 0;    // the victim's relations with the framed empire before the frame
        uint8_t taken = 0;    // points of them it took (0 for a human victim: it has none)
        uint8_t penalty = 0;  // the blow before the victim's temper and mood were counted: the culprit is charged the same
        uint8_t found = 0;    // the framed empire knows the culprit
        int32_t turn = 0;     // stardate
    };
    struct s_state {
        int32_t count = 0;
        s_frame frame[MAX_FRAMES];  // the oldest first
    };
    s_state* State();

    // The victim blames `framed` for the culprit's deed (spy.cpp, right after diplomac::Change_Relations). `before`: their relations before it,
    // `penalty`: the blow given to Change_Relations (negative). Nothing with the setting off or without a frame.
    void On_Framed(int16_t culprit, int16_t victim, int16_t framed, e_deed deed, int16_t what, int16_t planet, int32_t penalty, int32_t before);

    // The agents who look for the culprit: the spies kept at home and the counter-agents of the colonies.
    int32_t Agents(int16_t player);
    // The chance in percent that one try of `framed` finds this culprit; 0 without agents. No dice.
    int32_t Chance_Percent(int16_t framed, int16_t culprit);
    // One try for frame `index`: the dice are rolled, or given. False without agents, when it is found already, or on a failure.
    bool Investigate(int32_t index, const int32_t* dice_values = nullptr);

    // The latest deed `framed` can prove to `victim`: its index, -1 none (nothing found, one of them gone, no contact).
    int32_t Proof(int16_t framed, int16_t victim);
    // `victim`, a computer, is at war with `framed` because of this deed (last_bad_diplomatic_incident keeps the cause).
    bool War_Over(const s_frame& frame);
    // What a computer does with the proof it has for `victim`: shows it unless they are at war for another cause.
    bool Shows(int16_t framed, int16_t victim);
    // The victim's answer to the proof, before it is shown: no dice, so it may be foretold.
    enum e_answer : uint8_t {
        ANSWER_NONE = 0,       // no proof to show
        ANSWER_RELATIONS = 1,  // it gives back what the frame took and blames the culprit
        ANSWER_PEACE = 2,      // ... and ends the war
        ANSWER_WAR = 3,        // ... but the war pays, it goes on
    };
    e_answer Answer(int16_t framed, int16_t victim);
    // The points of relations the victim would give back now.
    int32_t Given_Back(const s_frame& frame);
    // Shows it. The deed is forgotten then: a proof is shown once.
    e_answer Show(int16_t framed, int16_t victim);

    // Once a turn (spy.cpp, after counterspy::Turn): the tries, then the computers' proofs.
    void Turn();

    void Clear();
    bool Empty();

    // Save section 'FRAM' (game/rules_sections.h): payload version 1, the count (uint8), then per frame culprit, victim, framed (int8), deed
    // (uint8), what, planet (int16), before (int8), taken, penalty, found (uint8), turn (int32).
    uint32_t Save_Size();
    void Write_Save(SERIAL::Writer_* writer);
    bool Parse_Save(SERIAL::Reader_* reader, std::string* error);
    void Commit_Save();
    void Discard_Save();

} // namespace frame_trail
