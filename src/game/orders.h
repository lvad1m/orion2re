#pragma once

#include <cstdint>
#include <string>

namespace SERIAL {
    class Reader_;
    class Writer_;
} // namespace SERIAL

// The human's orders (docs/LocalLLM/human-ui.md section 6, piece R3-A). A human acts through the F11 panel's tabs
// only when events human_actions is on, and only through the same functions and checks a computer uses
// (spy_ops::Execute, secrets::Smear, espionage::Set_Mode). An action with a dice check is an order: it is queued
// (this module's save section), and executed in the turn, after the computers act, in the order given
// (spy_ops::Turn for the spy operations, secrets::Turn for the smear campaigns). An order that is impossible when
// its turn comes (the spies are gone, too few points) is removed with a log line and no effect. Nothing is queued,
// kept or executed with the setting off, and nothing here draws from game_random itself: the dice are thrown by the
// functions the orders call, and only for a human's order, so a game without a human plays and draws as before.
// This header is bound to the configuration (specs/config/main.json5): it includes only standard headers.
namespace orders {

    extern bool enabled;  // events human_actions

    constexpr int32_t MAX_ORDERS = 32;
    // A human's smear campaigns: one in this many turns, the computers' limit (secrets.h PERIOD, checked in orders.cpp).
    constexpr int32_t SMEAR_PERIOD = 10;

    enum e_kind : uint8_t {
        KIND_NONE = 0,
        KIND_SPY_OP = 1,  // op = spy_ops::e_op, target = the empire, third = the empire to blame (false flag)
        KIND_SMEAR = 2,   // target = the empire to smear
        KIND_LAST = 2,
    };

    struct s_order {
        uint8_t kind = KIND_NONE;
        int8_t player = -1;
        int8_t target = -1;
        uint8_t op = 0;
        int8_t third = -1;
        int32_t issued = 0;  // the stardate it was given
    };

    struct s_state {
        int32_t count = 0;
        s_order order[MAX_ORDERS];
        int32_t last_smear[8] = {};  // the stardate of each human's last campaign, 0 none
    };
    s_state* State();

    // The setting is on and `player` exists, is alive and human, and the game is not a network game.
    bool Human_Acts(int16_t player);
    // The panel's action tabs may be shown at all: the setting is on and the game is not a network game.
    bool Panel_Available();

    // Why an action cannot be given now (for the panel's greyed lines and the log).
    enum e_why : uint8_t {
        WHY_OK = 0,
        WHY_OFF = 1,          // the mechanic (spy network, the operation, smear) is off
        WHY_NOT_HUMAN = 2,
        WHY_NO_CONTACT = 3,
        WHY_NO_SPIES = 4,
        WHY_POINTS = 5,       // too few network points (those the earlier orders keep are not counted)
        WHY_NEEDS_THIRD = 6,  // a false flag needs a third empire to blame
        WHY_SMEAR_WAIT = 7,   // a campaign was run or ordered within SMEAR_PERIOD turns
    };
    // The text key (data/base/texts, actions.spy.why.*) of a reason.
    const char* Why_Key(e_why why);

    // Can `player` give this action now. `count_pending`: the points of the orders already given are kept.
    // Only the checks a computer's call goes through before the dice (the subject of an operation is found when it runs).
    e_why Why_Not(uint8_t kind, int16_t player, int16_t target, uint8_t op, int16_t third, bool count_pending);

    // The cost in network points of an order of this kind.
    int32_t Cost(uint8_t kind, uint8_t op);
    // The mentat's estimate of the chance of success in percent (the target's defence as the rules count it).
    int32_t Estimate_Percent(uint8_t kind, int16_t player, int16_t target, uint8_t op);
    // Network points `player` has at `target` after the orders already given.
    int32_t Points_Left(int16_t player, int16_t target);

    // Queues an order; false when the queue is full, the setting is off, the player is not a human who may act,
    // the values are out of range, or (smear) a campaign is already ordered or was run within SMEAR_PERIOD turns.
    bool Add(const s_order& order);
    int32_t Count(int16_t player);
    // The `n`-th (from 0) order of `player`, or nullptr.
    const s_order* Nth(int16_t player, int32_t n);
    // Cancels the `n`-th order of `player`.
    bool Cancel(int16_t player, int32_t n);

    // Executes (and removes) the spy operations ordered, in the order given: spy_ops::Turn, after the computers.
    // Nothing with the setting off or no orders.
    void Run_Spy_Ops();
    // Executes (and removes) the smear campaigns ordered: secrets::Turn, after the computers' campaigns.
    void Run_Smears();

    void Clear();
    bool Empty();

    // Save section 'ORDR' (game/rules_sections.h): payload version 1, then the count (uint8), per record kind
    // (uint8), player (int8), target (int8), op (uint8), third (int8), issued (int32); then per player the
    // stardate of its last smear campaign (int32 x 8).
    uint32_t Save_Size();
    void Write_Save(SERIAL::Writer_* writer);
    bool Parse_Save(SERIAL::Reader_* reader, std::string* error);
    void Commit_Save();
    void Discard_Save();

} // namespace orders
