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
        KIND_MARRY = 4,   // a marriage proposal (R4-B): target = the computer, rolled with its dice in covenants::Turn
        KIND_HIRE = 5,    // hired pirates (R4-B): target = the empire at war, op = world_events::e_hire, run in the turn computers hire
        KIND_MOLE_HUNT = 6,  // a mole hunt (counterspy.h): target = the player itself, rolled in counterspy::Turn after the computers
        KIND_LAST = 6,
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
    // The acts by their names in data/base/texts: actions.secrets.<name>, actions.spy.op.<name> (spy_ops::e_op), actions.diplomacy.<name>.
    inline constexpr const char* SECRET_NAMES[SECRET_OP_COUNT] = {"sell", "sell_third", "blackmail_tribute", "blackmail_tech", "blackmail_vote", "make_public"};
    inline constexpr const char* OP_NAMES[] = {"unrest", "kill_scientist", "bribery", "frame_leader", "data", "false_flag", "assassination", "poison_feast",
        "sabotage_shipyard", "sabotage_research", "sabotage_food", "sabotage_trade", "strike", "poison_water"};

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
        WHY_NO_SUSPICION = 13,  // a mole hunt: nothing makes the empire suspect a mole (counterspy::Human_Suspects)
        WHY_HUNT_WAIT = 14,     // a mole hunt: the last one is less than counterspy::HUNT_COOLDOWN turns old
        WHY_NO_SUSPECT = 15,    // a mole hunt: no assigned leader to check
        WHY_NEVER_FOOLED = 16,  // a false flag before telepaths (race_habit::Never_Fooled)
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
    // Executes (and removes) the marriage proposals: covenants::Turn on the computers' review turn, after their matches
    // (the computer's dice are rolled there, for a human's proposal only).
    void Run_Marriages();
    // Executes (and removes) the hires of pirates: world_events::Turn on the turn the computers hire, after them.
    void Run_Hires();
    // Executes (and removes) the mole hunts: counterspy::Turn, every turn, after the computers' hunts (the dice are
    // rolled there, for a human's order only).
    void Run_Mole_Hunts();

    // ---- the Diplomacy tab (piece R4-A, orders_diplomacy.cpp) ----
    // Plain acts that apply at once, through the modules' own functions (rivalry::Declare, pacts::Propose_Pact, embargo::Join,
    // ...) and under the conditions a computer must meet; nothing is queued or saved here. A game without a human never
    // calls them.
    enum e_dip_act : uint8_t {
        DIP_RIVAL = 0,        // declare the empire your rival (replaces an earlier one)
        DIP_RIVAL_DROP = 1,
        DIP_PACT = 2,         // propose a defence pact: the computer answers by the rule it uses for a computer partner
        DIP_PACT_END = 3,
        DIP_GUARANTEE = 4,    // guarantee a weaker empire
        DIP_GUARANTEE_END = 5,
        DIP_EMBARGO = 6,      // declare an embargo on the empire
        DIP_EMBARGO_JOIN = 7,
        DIP_EMBARGO_LEAVE = 8,
        // R4-B: marriage and secret clauses, vassalage, hired pirates.
        DIP_MARRY = 9,        // propose a marriage: an order, the computer's dice are rolled in the turn
        DIP_DIVORCE = 10,     // break the marriage (the breaker bears the consequences)
        DIP_CLAUSE = 11,      // a secret clause with this empire against `third`
        DIP_CLAUSE_END = 12,  // end the clause with this empire against `third`
        DIP_VASSAL_ASK = 13,  // ask this (stronger) empire for protection: it answers by its rule, the tribute starts
        DIP_VASSAL_FREE = 14, // break away from this overlord
        DIP_HIRE_RAID = 15,   // pay pirates to raid this empire at war with you: an order, the dice are thrown in the turn
        DIP_HIRE_ARM = 16,    // arm pirates at one of its stars
        DIP_PROOF = 17,       // prove who committed the deed this empire blames you for (frame_trail.h)
        DIP_ACT_COUNT = 18,
    };
    inline constexpr const char* DIP_NAMES[DIP_ACT_COUNT] = {"rival", "rival_drop", "pact", "pact_end", "guarantee", "guarantee_end", "embargo", "embargo_join",
        "embargo_leave", "marry", "divorce", "clause", "clause_end", "vassal_ask", "vassal_free", "hire_raid", "hire_arm", "proof"};
    enum e_dip_why : uint8_t {
        DIP_OK = 0,
        DIP_OFF = 1,              // the mechanic is off
        DIP_NOT_HUMAN = 2,
        DIP_NO_CONTACT = 3,
        DIP_NOT_COMPUTER = 4,     // a pact is answered by a computer
        DIP_ALREADY = 5,
        DIP_NOTHING = 6,          // nothing to drop, end or leave
        DIP_AT_WAR = 7,
        DIP_FRIENDS = 8,          // allied or at peace (rival), allied (embargo)
        DIP_NO_GROUNDS = 9,       // embargo: the target has no bad name
        DIP_TOO_SOON = 10,        // leaving an embargo before min_turns
        DIP_COUNCIL = 11,         // a council embargo binds everyone
        DIP_NO_SLOT = 12,         // guarantee: at guarantees_max
        DIP_NOT_STRONGER = 13,    // guarantee: not twice as strong as the ward
        DIP_NO_THREAT = 14,       // pact or guarantee: no empire to aim it at
        DIP_NO_EMBARGO = 15,      // join: no embargo on the empire
        DIP_NO_RANGE = 16,        // not in contact and in range
        DIP_REFUSE_OPINION = 17,  // the computer's answer: it thinks too ill of you
        DIP_REFUSE_ADVISOR = 18,
        DIP_REFUSE_FAITH = 19,    // it does not believe you keep your word
        DIP_MARRIED = 20,         // a marriage: either is married already
        DIP_NO_TREATY = 21,       // a marriage: neither a peace nor a trade treaty
        DIP_REFUSE_DICE = 22,     // a marriage: the computer's dice said no (the order's outcome)
        DIP_ALLIED = 23,          // a clause: an alliance is in the way
        DIP_NO_HATRED = 24,       // a clause: it does not think ill enough of the third
        DIP_NO_ROOM = 25,         // a clause or a hire: no room for another
        DIP_BUSY = 26,            // vassalage: either is bound already
        DIP_REFUSE_STRONG = 27,   // vassalage, the computer's answer: you are too strong to need protection
        DIP_NO_SPIES = 28,        // a hire: no spies there and no known pirate cache
        DIP_NO_MONEY = 29,
        DIP_NO_STAR = 30,         // a hire: nowhere to arm pirates
        DIP_POOR = 31,            // a hire: it has too little to take
        DIP_ORDERED = 32,         // an order for it is already given
        DIP_NOT_AT_WAR = 33,      // a hire: only against an empire at war with you
        DIP_QUEUED = 34,          // the answer of an act that is an order: it is carried out in the turn
        DIP_NO_PROOF = 35,        // the culprit is not found, or this empire blames you for nothing
    };
    // The text key (actions.diplomacy.why.*) of a reason.
    const char* Dip_Key(e_dip_why why);
    // Can `player` do this act to `target` now. For DIP_PACT it only says the proposal may be made (the computer's
    // answer comes with the proposal).
    // `third` is the empire a clause is aimed at (DIP_CLAUSE, DIP_CLAUSE_END), else ignored.
    // The acts that are orders (DIP_MARRY, DIP_HIRE_*) say DIP_ORDERED while one is given.
    e_dip_why Dip_Why(uint8_t act, int16_t player, int16_t target, int16_t third = -1);
    // Does it: DIP_OK when done; for DIP_PACT a refusal is the computer's answer (DIP_REFUSE_*, DIP_NO_THREAT, ...).
    // An act that is an order is queued (Add) and answers DIP_QUEUED.
    e_dip_why Dip_Do(uint8_t act, int16_t player, int16_t target, int16_t third = -1);
    // A queued act (DIP_MARRY, DIP_HIRE_*) waits for the turn on which the computers do the same: the turns until its answer is seen, 1 at least.
    int32_t Turns_To_Answer(uint8_t act);
    // The price a hire would cost now (world_events::Hire_Check).
    int32_t Hire_Price(int16_t player, int16_t target, bool arm);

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
