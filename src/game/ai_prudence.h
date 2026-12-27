#pragma once

#include <cstdint>
#include <vector>

struct s_colony;
struct s_player;
struct s_ship_data;

// What the original computer does not weigh and every advised empire does (docs/LocalLLM/mentat.md 12.7): whether a settler will ever
// be finished, whether the fleet can be paid, what the treasury keeps, whether the present research will end. The rules came from the
// author's own games, where the mentat first said them on its own; the mentat decides nothing (the author's word of 26.12.2026: "a press
// secretary"), so they stand here, in the computer's turn, and hold for the computers and for the turn worked out in the player's seat.
//
// Behind `advisor rules_prudence`. The functions read the game and draw nothing.
namespace newtech {
    struct s_tech_choice;
}

namespace prudence {
    // The player in whose seat the computer decides just now (mentat_computer.cpp, mentat_advice.cpp), -1: nobody; and the empires it
    // offers peace or a treaty to this turn, a bit each.
    extern int16_t seated;
    extern uint32_t seat_offers;
    struct s_seat {
        s_seat(int16_t player, uint32_t offers) : was_seated(seated), was_offers(seat_offers) {
            seated = player;
            seat_offers = offers;
        }
        ~s_seat() {
            seated = was_seated;
            seat_offers = was_offers;
        }
        s_seat(const s_seat&) = delete;
        s_seat& operator=(const s_seat&) = delete;
        const int16_t was_seated;
        const uint32_t was_offers;
    };
    // The rule is on for this empire (advisor prudence_scope: for benches), and for the computer in the player's seat.
    bool Enabled(int16_t player);

    // ---- war and peace ----

    constexpr int32_t NEAR_UNITS = 45;  // "near a colony": its star and ships up to this far (map units)
    bool At_War_With(int16_t player, int32_t other);  // with an empire that still lives
    bool At_War(int16_t player);
    // A foreign armed ship (a monster's too) the player detects near one of its colonies.
    bool Warships_Near_Colonies(int16_t player);
    // No empire met that still lives and no foreign warship near a colony.
    bool In_Peace(int16_t player);
    // `other` is bound to defend the player while there is no war between them: a defence pact, its guarantee, an alliance.
    bool Defender(int16_t player, int16_t other);
    // No hostile act is made against `other`: it defends the player, or is offered peace or a treaty the same turn (the author's game on
    // turn 211: an embargo on the player's own guarantor). False when the rule is off, as the two below.
    bool Spares(int16_t player, int16_t other);
    // Nor one that only makes it an enemy (a rivalry, an embargo, a guarantee against it): it is spared, or much stronger at peace, 3 to 2
    // by the ships the player knows of. In the player's seat an empire with no warship seen is of unknown strength, not weak.
    bool Provokes(int16_t player, int16_t other);
    // A war to end now rather than after the lull (npcdiplo::Peace_Lull): the other's fleet, as far as it is seen, is half as strong again,
    // or twice the ships were lost to it. Among computers the winner grants peace where its own answer to such a proposal is likelier a yes.
    bool Losing(int16_t player, int16_t other);
    // A proposal is made when a yes is likelier than a no: a refusal counts against the next one (npcdiplo::NPC_Proposal_Rejection_Accept).
    constexpr int32_t ASK_CHANCE = 50;

    // ---- the treasury ----

    constexpr int32_t BANKRUPTCY_TURNS = 3;   // the treasury runs out this soon at the present income
    constexpr int32_t COMMAND_POINT_BC = 10;  // a turn for a command point used over the limit (COLCALC, the fleet's maintenance)
    // BC a turn the empire pays besides the income the game shows (surplus_bc), each charged by its own module at the turn's
    // end: propaganda against war weariness, the leaders' guards, the counterintelligence mode, the pirates' protection.
    int32_t Running_Costs(int16_t player);
    // What the treasury really changes by in a turn: surplus_bc less Running_Costs.
    int32_t True_Income(int16_t player);
    // The BC a turn the colony's industry after upkeep trades for: at trade goods, and with an empty queue too (COLCALC).
    int32_t Trade_Income(const s_colony& colony);
    // The treasury can do without the colony's trade for `turns` turns of building.
    bool Can_Spare_Trade(const s_colony& colony, int32_t turns);
    // What the treasury loses when a colony that makes trade goods takes up a ship: the most such a colony brings a turn.
    int32_t Builder_Trade(int16_t player);
    // One more ship of hull size `size` is within the empire's means: it stays within the command points, or the treasury does not shrink
    // with its upkeep, or enemy warships are at the colonies and nothing else counts. A ship not yet in a queue (`queued` false) also
    // costs Builder_Trade: its upkeep cannot rest on trade goods (the author's game on turn 212: an income of +10 with the trade, -6 with
    // the frigate).
    bool Fleet_Affordable(int16_t player, int32_t size, bool queued);
    // What the treasury keeps when a leader is hired: 50 BC in peace with an income, else 100 BC and five turns of a deficit (the author's
    // decision of 17.12.2026: their game piled up 154 BC by turn 21 and hired nobody).
    int32_t Reserve(int16_t player);

    // ---- queues ----

    // A product that its colony makes in more turns than this is no plan (the author's game on turn 10: a colony ship of 500 production at
    // 3 a turn), nor is a research field that takes longer.
    constexpr int32_t LONG_TURNS = 40;
    // The ship a queue slot builds: the game makes it when it is queued (status 6) and keeps its index in the slot. nullptr for other items
    // and for a refit (the ship is out already).
    const s_ship_data* Queued_Ship(int16_t item);
    // The production a colony's queue holds before a new item: its items' costs less what is paid of the head (spent and bought); trade
    // goods and housing never end and leave the queue when an item is added. Below zero when the colony has production in store.
    int32_t Queue_Ahead(s_colony& colony);
    // Turns until the colony completes a new item of that cost, put at the queue's head or at its end; the production in store counts, as
    // on the game's own screen (COLCALC::Colony_N_Turns_To_Produce). 0 when it makes nothing or the item never ends.
    int32_t Queue_Turns(s_colony& colony, int32_t cost, bool at_head);

    // ---- settlers ----

    // The free planets (or outpost sites) in reach.
    int32_t Free_Planets(int16_t player, bool outpost_sites);
    // The empire's settling ships of `ship_type` out and in its colonies' queues (`product` in a slot, or a ship made for the queue).
    int32_t Settler_Ships(int16_t player, int16_t product, int8_t ship_type);
    // The free planets the settlers already take: colony ships out and queued, Colony Bases queued or built and waiting, and outpost ships
    // beyond the `free_sites` (an outpost holds a planet too).
    int32_t Planets_Covered(int16_t player, int32_t free_sites);
    // The computer in a human's seat knows neither the planets nor the guard of a star none of the human's ships has seen; a rival knows all.
    bool Star_Known(int16_t player, int32_t star);
    // A colony ship may take the planet: a free one, or one the empire holds with an outpost already (the computers of the original leave
    // such an outpost as it is for good).
    bool Can_Settle(int16_t player, int32_t planet);
    // The computer in a human's seat knows only the explored stars. While its warships still explore (nobody met, an unexplored star within
    // their normal range), a colony ship is not spent on a planet of `star` that a Colony Base would settle for less.
    bool Colony_Ship_Waits(int16_t player, int32_t star);
    // Such a planet waits for a settler still to be built.
    bool Settlers_Wanted(int16_t player);
    // The settled colony that can build a Colony Base for a free planet of its system, the one with the most industry after upkeep; a colony
    // whose trade the treasury cannot do without trades on. colony -1: none.
    struct s_base_site {
        int32_t colony = -1;
        int32_t planet = -1;         // the system's first free planet
        int32_t turns = INT32_MAX;   // after its queue
    };
    s_base_site Colony_Base_Site(int16_t player);
    // The free planet for an outpost ship: the one whose outpost brings the most unexplored stars within the ships' normal range, then the
    // nearest to the map point (x, y). With `skip_base_systems`, not a planet of a system where a settled colony can build a Colony Base.
    // The first `skip` planets of that order are passed over: the outpost ships out or queued take them. -1 none; `opens` gets the stars.
    int32_t Outpost_Planet_Target(int16_t player, int32_t x, int32_t y, bool skip_base_systems, int32_t skip, int32_t* opens);
    // What takes a planet sooner than a colony ship of `colony`, when that ship takes more than LONG_TURNS (the author's decision of
    // 17.12.2026): a Colony Base in the system of a colony, else an outpost ship on a planet elsewhere.
    struct s_settling {
        bool slow = false;       // the colony ship takes too long
        int32_t ship_turns = 0;  // how long
        int32_t colony = -1;     // where the other is built, -1: nowhere within LONG_TURNS either
        int16_t product = -1;
        int32_t planet = -1;     // for which planet
        int32_t opens = 0;       // the unexplored stars an outpost there brings within range
        int32_t repaid = 0;      // turns from its landing until the colony has given back its cost, 0: not reckoned
    };
    s_settling Instead_Of_Colony_Ship(int16_t player, int32_t colony);

    // ---- research ----

    // No star the player has not visited lies within its ships' normal range: they can explore nothing more. False when no star is left.
    bool Boxed_In(int16_t player);
    bool Food_Building_Known(int16_t player);  // the empire knows a building that makes food
    bool Food_Application(int16_t app);        // opens a building that makes food
    // The applications to take before what the weights say, which leave out a field that takes long: the cheapest that feeds, in an empire
    // that starves and knows no building for it; then the cheapest that carries the ships farther, in one at peace, boxed in and with less
    // than half the galaxy explored, if it takes no more than RANGE_TURNS.
    constexpr int32_t RANGE_TURNS = 80;
    enum e_need : uint8_t { NEED_NONE, NEED_FOOD, NEED_RANGE };
    struct s_choice {
        int16_t application = 0;
        int16_t field = 0;
        e_need need = NEED_NONE;
    };
    std::vector<s_choice> Research_First(int16_t player);
    // Every field on offer, the best first: those above, then by the weights of the computer's own draw (newtech::Tech_Choices). Of equal
    // weights (the author's game on turn 39: Lasers 0.4 % over Neutronics) in peace the peaceful one is first.
    std::vector<s_choice> Research_Order(int16_t player);
    // Among equal weights an economy building first, a defence last.
    void Peaceful_First(std::vector<newtech::s_tech_choice>* choices);
    // The turns to the end of `field` were it in work now, as the science screen counts them; 0: done or none, -1: no research points.
    int32_t Research_Turns(int16_t player, int32_t field);
    // The present field takes more than LONG_TURNS and `other` half as long or less: the points gathered are one sum for all fields
    // (research_accumulated), so the change loses none.
    bool Worth_Changing(int16_t player, int32_t other);
} // namespace prudence
