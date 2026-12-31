#pragma once

#include <array>
#include <cstdint>
#include <vector>

// Troops for a siege (docs/LocalLLM/mentat.md 12.21, approved by the author on 31.12.2026): how many transports a colony takes, and the four
// decisions that hang on that number: how many to build, where to send them, whether the fleet over the colony bombs it or waits for them, and
// whether it stays.
//
//   n* = the n with the greatest  P(n) * worth of the colony * KEPT * discount - price * n
//   price = its production, and the money for its command points over the limit
//
// P(n) is exact: the ground fight (invasion::Ground_Combat_Round) is a race of hits, and its rules are known. Of 311 recorded landings the
// chance named was 7, 32, 66, 88 and 100 in 100, and 5, 25, 59, 91 and 100 in 100 were won. Without the rule transports are built by the
// neighbours' number, in peace as well; of 945 recorded sieges 700 had no troops with the fleet.
struct s_colony;
struct s_invasion_side_info;

namespace troops_worth {
    // `advisor rules_troops_worth` is on for this empire.
    bool Enabled(int16_t player);

    // The chance that the attacker's marines win the ground fight. The defenders fight in the order tanks, marines, militia.
    double Chance(const s_invasion_side_info& attacker, const s_invasion_side_info& defender);

    constexpr int32_t MARINES = 4;    // in a transport
    constexpr int32_t MOST = 12;      // transports against one colony
    constexpr int32_t WAIT = 10;      // turns a fleet over a colony waits for its troops
    constexpr double KEPT = 0.65;     // of a taken colony's yield over the horizon: 80, 63, 53 and 41 in 100 are held after 10, 25, 50, 77 turns
    constexpr double STAYS = 0.9;     // a fleet over a colony is still there the next turn, unless its own empire sends it away
    constexpr double COMES = 0.65;    // a war that has no siege yet brings one within 25 turns

    struct s_need {
        int32_t ships = 0;    // 0: not worth landing
        int32_t percent = 0;  // their chance
        double worth = 0;     // clear of their price, in units of industry (building_worth.h)
    };
    // What takes `colony` when the troops land in `turns` turns: its garrison grows meanwhile.
    s_need Need(int16_t player, int32_t colony, int32_t turns);

    struct s_order {
        int32_t colony = -1;    // the yard
        int16_t product = -1;   // COLONY_PRODUCTION_TRANSPORT_SHIP, or BUILDING_MARINE_BARRACKS where no yard has them
        int32_t target = -1;    // the enemy's colony
        bool siege = false;     // its sky is won, or a fleet is on its way there
        int32_t ships = 0;      // that it takes
        int32_t percent = 0;    // their chance
        int32_t turns = 0;      // to build this one
        double worth = 0;       // per unit of its price
        double instead = 0;     // of the best building it goes before
    };
    // The transports to begin this turn. In peace none, unless a surprise attack is prepared. `idle`: the yards without work; `busy`: those that
    // would put a building off, for a siege under way only. `poor`: the treasury does not last a turn, nothing is begun but for a siege.
    std::vector<s_order> Orders(int16_t player, std::vector<int32_t> idle, const std::vector<int32_t>& busy, bool poor);

    // Where the transports go: each serves one siege, so that all of them together gain the most. Those that are left over are not named.
    struct s_errand {
        int32_t ship = -1;
        int32_t star = -1;
    };
    std::vector<s_errand> Errands(int16_t player);
    // The empire has an enemy it may attack, or is about to fall upon one.
    bool At_War(int16_t player);

    // What the troops could make of a colony no fleet is at yet: those that no siege needs, and what the yards would build for it. Reckoned from the
    // same list a siege goes by, once a turn (`reserve` keeps it).
    struct s_unit {
        int32_t ship = -1;   // -1: in a yard
        int32_t at = -1;     // the star it is at, or comes to
        int32_t turns = 0;   // until it is there and free to go
        bool bound = false;  // on its way to another siege, it cannot turn back
        int32_t builds = 0;  // not begun yet: the turns its yard takes for it once it is ordered
        double instead = 0;  // ... and what the yard would build otherwise
    };
    struct s_landing {
        double worth = 0;   // clear of the price of the transports; 0: no troops can come in time
        int32_t turns = 0;  // after the fleet is there
    };
    struct s_reserve {
        bool known = false;
        std::vector<s_unit> free;
        std::vector<std::array<s_landing, 2>> landings;  // by colony; a fleet that is there, and one that comes in a few turns
        std::vector<std::array<bool, 2>> reckoned;
    };
    s_landing Landing(int16_t player, int32_t colony, int32_t fleet, s_reserve* reserve);

    // Of several enemy colonies at one star the fleet turns to the one its troops are meant for; -1: none is worth troops.
    int32_t Target_At(int16_t player, int32_t star, bool served = false);  // `served`: only one that has transports already

    // A fleet that holds the sky over a colony.
    enum e_siege { BOMBS, LANDS, WAITS };
    e_siege Siege(int16_t player, int16_t* ships, int32_t count, int32_t colony);
    // The troops with the fleet win at least 7 times in 10 / and the colony is worth them.
    bool Will_Win(int16_t* ships, int32_t count, int32_t colony);
    bool Worth_Landing(int16_t* ships, int32_t count, int32_t colony);
    // ... and where the bombs do nothing and no more troops come there is nothing to wait for, the garrison only grows: a landing that pays on the
    // average is made, whatever its chance. Of 40 recorded games 44 sieges hung there with their troops, one of them for 36 turns.
    bool Worth_Trying(int16_t* ships, int32_t count, int32_t colony);
    // The fleet that held the sky over the colony last turn goes on doing so: its troops are coming, and what they are to take is worth more
    // than the delay of the best other target. Who stays loses that target for those turns only, not for good.
    bool Stays(int16_t player, int32_t colony);
} // namespace troops_worth
