#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

// The computer's rules for its leaders (advisor rules_leaders, docs/LocalLLM/mentat.md 12.7): whom to hire, and where a hired
// leader does the most good. The original hires only for a few general skills, forgets the leaders it turned down, and never
// moves a colony leader. The mentat reads the same decisions for the human and puts them into words; nothing here changes the
// game or draws from game_random.
namespace leader_rules {

    constexpr int8_t FOR_HIRE = 4;            // s_leader_data::status: waits in its player's pool for hire
    constexpr int8_t IN_HQ = 0;               // hired, waits in the Officers HQ until posted
    constexpr int32_t POOL_TURNS = 30;        // OFFICER::Decrement_Officer_ETA: a pool leader's eta counts up; at 30 it leaves
    constexpr int32_t LEAVING_TURNS = 3;      // a pool leader leaving within this many turns may be hired below the reserve,
    constexpr int32_t REFILL_TURNS = 10;      // in peace, if the income refills the reserve within this many turns

    // ---- posts ----

    // What a colony leader's skills add to the player's colonies at a star in a turn, in hundredths of a unit.
    enum e_post_part : uint8_t { PART_FOOD, PART_INDUSTRY, PART_RESEARCH, PART_MONEY, PART_POLLUTION, PART_COUNT };
    using t_post_gain = std::array<int32_t, PART_COUNT>;

    struct s_post {
        int16_t star = -1;    // -1: nowhere
        int16_t other = -1;   // the leader replaced there, or -1
        t_post_gain gain{};   // over that leader
        int32_t value = 0;    // the gain's sum; 0 when it is too small to choose a post by
    };
    // Where a colony leader does the most good: the system where the skills add the most over the leader who governs it now, else
    // the most populous one without a leader. Not the systems in `taken`.
    s_post Best_Post(int16_t player, int16_t leader, const std::vector<int16_t>& taken);

    struct s_posting {
        int16_t leader = -1;
        s_post post;           // a colony leader's
        int16_t ship = -1;     // a ship leader's
        int32_t ships = 0;     // armed ships without a leader, that one included
    };
    // The leaders idle in the Officers HQ (their skills count only at a post, and the HQ pays them for nothing) and where each
    // should go: colony leaders first, the one who adds the most choosing first, then ship leaders to the dearest armed ships.
    std::vector<s_posting> Postings(int16_t player);
    // The best post of a leader not hired yet, with those idle in the headquarters already at theirs: they are posted the same turn.
    s_post Post_If_Hired(int16_t player, int16_t leader);

    // ---- hiring ----

    // What a leader brings the empire from the moment of the hire, even idle in the HQ (colcalc_main.cpp counts Megawealth and
    // Researcher for every leader owned). Nothing for one already hired: that is in the income.
    struct s_gain {
        int32_t money = 0;
        int32_t research = 0;
    };
    s_gain Gain(int16_t player, int16_t leader);
    // The upkeep less the money the leader brings: below zero, the hire raises the income.
    int32_t Net_Upkeep(int16_t player, int16_t leader);

    // The technologies the leader hands over on the hire which the player can have and has not, and the research points their
    // fields cost. For the mentat's words only: counting them in the decision did not pass its bench (mentat.md 12.7, lt).
    std::vector<int16_t> Technologies(int16_t player, int16_t leader);
    int32_t Technology_Worth(int16_t player, int16_t leader);

    // What the leader adds in a turn, upkeep paid, in hundredths of a unit: the gain above and the skills at the best post.
    int32_t Worth(int16_t player, int16_t leader);
    // In how many turns that repays the price of the hire; 0: never.
    int32_t Payback(int16_t player, int16_t leader);

    // What there is to pay with.
    struct s_purse {
        int32_t bc = 0;         // the treasury, less what is to be bought this turn
        int32_t reserve = 0;    // to be left after the price
        int32_t income = 0;     // a turn, which stays at zero or above after the upkeep
        bool peace = false;     // a leader about to leave the pool may break into the reserve
        bool warships = false;  // a ship leader has something to command
    };
    s_purse Purse(int16_t player);  // the computer's: all it has, with the reserve it keeps (prudence::Reserve)
    // Of use: the original computer wants the skills (aileader::Wants_Leader), or the hire repays itself within
    // advisor::leader_payback_turns.
    enum e_answer : uint8_t { ANSWER_HIRE, ANSWER_NO_SHIPS, ANSWER_NO_USE, ANSWER_TOO_DEAR };
    e_answer Answer(int16_t player, int16_t leader, const s_purse& purse);

    struct s_pool {
        int32_t waiting = 0;     // in the player's pool
        int16_t best = -1;       // the most skilled leader of use and affordable, the cheaper of two alike
        int16_t leaving = -1;    // without one: the most skilled who leaves soon and may break into the reserve
        int16_t cheapest = -1;   // the cheapest leader of use, whatever the price; -1: none is of use
        int16_t unwanted = -1;   // the most skilled of those of no use (ANSWER_NO_USE)
        int16_t Hire() const { return best >= 0 ? best : leaving; }
    };
    s_pool Pool(int16_t player, const s_purse& purse);
    // The price of the cheapest leader of use in the pool who only waits for the money; 0: none.
    int32_t Saves_For(int16_t player);

    // ---- the computer's turn ----

    bool Enabled(int16_t player);   // the rule is on and the player is a computer the advisor is for
    void Play(int16_t player);      // answers the leader who offers service, hires from the pool, posts the idle
} // namespace leader_rules
