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
// (spy_ops::Turn for the spy operations, secrets::Turn for the smear campaigns and for the uses of secrets, on the
// turn where the computers use theirs). An order that is impossible when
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
        KIND_SECRET = 3,  // a use of a secret the human holds: target = its slot, op = e_secret_op, value = the stamp
        KIND_LAST = 3,
    };

    // The slots of the secrets module (secrets.h MAX_SECRETS, checked in orders.cpp).
    constexpr int32_t SECRET_SLOTS = 32;
    // What a human does with a secret: the actions a computer holder takes (secrets.cpp Use_All_).
    enum e_secret_op : uint8_t {
        SECRET_SELL = 0,             // to the victim
        SECRET_SELL_THIRD = 1,       // to a third empire
        SECRET_BLACKMAIL_TRIBUTE = 2,
        SECRET_BLACKMAIL_TECH = 3,
        SECRET_BLACKMAIL_VOTE = 4,   // the owner's council vote (a session due, the human a nominee)
        SECRET_PUBLIC = 5,
        SECRET_OP_COUNT = 6,
    };

    struct s_order {
        uint8_t kind = KIND_NONE;
        int8_t player = -1;
        int8_t target = -1;
        uint8_t op = 0;
        int8_t third = -1;
        int32_t issued = 0;  // the stardate it was given
        int32_t value = 0;   // KIND_SECRET: the stardate the secret was learned (it tells the same secret from a new one in the slot)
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
        WHY_STALE = 8,        // a secret: gone, too old, or no longer true
        WHY_NO_BUYER = 9,     // a secret: nobody can buy it
        WHY_NO_VOTE = 10,     // a secret: no council session is due, or the human is not a nominee, or the module is off
        WHY_ORDERED = 11,     // a secret: an order for it is already given
        WHY_WAITING = 12,     // a secret: kept for the council vote
    };
    // The text key (data/base/texts, actions.spy.why.*) of a reason.
    const char* Why_Key(e_why why);

    // Can `player` give this action now. `count_pending`: the points of the orders already given are kept.
    // Only the checks a computer's call goes through before the dice (the subject of an operation is found when it runs).
    e_why Why_Not(uint8_t kind, int16_t player, int16_t target, uint8_t op, int16_t third, bool count_pending);

    // Can `player` give `op` on the secret in `slot` now (the checks of the computers' Use_All_ and of the function the
    // op calls, before their own treasury tests). `stamp` >= 0: the secret must be the one learned on that stardate.
    // `count_pending`: an order already given for the slot counts. No points are spent on secrets.
    e_why Secret_Why(int16_t player, int32_t slot, uint8_t op, int32_t stamp, bool count_pending);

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
    // Executes (and removes) the uses of secrets ordered: secrets::Turn, on the turn the computers use theirs, after them.
    void Run_Secrets();

    void Clear();
    bool Empty();

    // Save section 'ORDR' (game/rules_sections.h): payload version 2, then the count (uint8), per record kind
    // (uint8), player (int8), target (int8), op (uint8), third (int8), issued (int32), value (int32); then per
    // player the stardate of its last smear campaign (int32 x 8). Version 1 (records without `value`) is still read.
    uint32_t Save_Size();
    void Write_Save(SERIAL::Writer_* writer);
    bool Parse_Save(SERIAL::Reader_* reader, std::string* error);
    void Commit_Save();
    void Discard_Save();

} // namespace orders
