#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "game/advisor_directive.h"
#include "game/mox.h"
#include "game/newtech.h"

// The turn a computer player would play in the player's place (docs/LocalLLM/mentat.md 12.7). The mentat decides nothing (the author,
// 26.12.2026: "a press secretary"): the computer's own functions run, in the order of a turn, on the game's state; what they changed is
// read off here and put into words elsewhere, with the reason for each; the state is put back. No draw of game_random is used up,
// nothing of the game changes.
//
// Not in it: the computer's gifts (free freighters and refits, bonuses to production, growth, taxes), the game's own dice (the rules
// throw theirs from a seed of the turn), and what the player cannot see (empires not met, ships on their way unseen).
namespace mentat {
    // The colonists of a colony now and as the computer places them (index: POP::PROF_FARMER, WORKER, SCIENTIST), with what the
    // colony makes before and after; industry after its upkeep.
    struct s_job_plan {
        int32_t colony = -1;
        int32_t hands[3] = {};
        int32_t wanted[3] = {};
        int32_t food[2] = {};
        int32_t industry[2] = {};
        int32_t research[2] = {};
        int32_t yard[2] = {};  // the head of the queue now and as the computer has it
    };
    // What the computer puts at the head of a queue: a building, a COLONY_PRODUCTION_* of the build list or a ship design.
    // It takes the head out for good (AIBUILD::Assign_Empire_Building) when the treasury does not cover a turn of upkeep, or the colony
    // is besieged: what is built there for elsewhere.
    enum e_drop : uint8_t { DROP_NONE, DROP_MONEY, DROP_SIEGE };
    struct s_queue_plan {
        int32_t colony = -1;
        int16_t before = -1;  // the head now, -1 for an empty queue
        int16_t product = -1;
        e_drop dropped = DROP_NONE;  // `before` leaves the queue
        int32_t cost = 0;
        int32_t turns = 0;    // at the colony's industry after upkeep, as the computer places the colonists
        int32_t planet = -1;  // COLONY_BASE, OUTPOST_SHIP in a colony ship's place: the planet it is for
        int32_t ship_turns = 0;  // ... and the turns of that colony ship, 0 when it was no choice
        int32_t repaid = 0;      // turns from its landing until the colony has given back its cost, 0: not reckoned
        int32_t opens = 0;       // ... and the unexplored stars an outpost there brings within range
        int32_t ship = -1;       // REFIT: the ship, and the player's design it is rebuilt to
        int32_t design = -1;
        int16_t instead = -1;    // a warship or a defence the race likes, though the sums put this building first (race_taste.h); -1: they agree
        int32_t more = 0;        // the sums' answer (s_computer_turn::sums): what it gives more than the race's for the same price, in per cent
        int32_t adds = 0;        // a warship built for its worth (fleet_worth.h): what it adds to the economy, in per cent; 0: for another reason
        // A building: what the turn after it differs by, worked out by the game's own formulas with it built.
        bool measured = false;
        int32_t food = 0, industry = 0, research = 0, bc = 0, morale = 0, population = 0, growth = 0, command = 0;
        int16_t defence = -1;      // a defence of the colony that waits for this building, which is worth more (defence_worth.h); -1: none
        int32_t defence_cut = 0;   // the losses it would take off, in a hundred colonies within defence_worth::SPAN turns
        int32_t guard = -1;        // a defence itself: the same cases in a hundred, for this building; -1: not weighed
        bool last = false;         // ... and no building of the economy that repays its cost is left in the colony
        int32_t target = -1;       // a transport, or barracks to train its marines: the enemy's colony it is for (troops_worth.h); -1: none
        int32_t troops = 0;        // ... the transports it takes and their chance in per cent
        int32_t troops_chance = 0;
        bool siege = false;        // ... a fleet is there or on its way
        int32_t payback = 0;  // turns after it stands until it has repaid its cost (building_worth.h, by which the computer chose it); 0: not reckoned
    };
    struct s_purchase_plan {
        int32_t colony = -1;
        int32_t price = 0;
        int32_t turns = 0;  // to the end without the purchase
        int32_t unit = 0;    // bought by worth (purchase_worth.h): BC a unit of industry, 0: by the dice
        int32_t behind = 0;  // ... and the buildings waiting behind it
    };
    // A field to research, and the application to take in it, in the order of prudence::Research_Order: food for an empire that starves,
    // then range for one whose ships reach no unexplored star, then by the computer's weights.
    enum e_research_rule : uint8_t { RESEARCH_WEIGHT, RESEARCH_FOOD, RESEARCH_BOXED, RESEARCH_HYPER };
    struct s_research_plan {
        int16_t field = 0;
        int16_t application = 0;
        int32_t turns = -1;     // the science screen's estimate; -1: no research points
        e_research_rule rule = RESEARCH_WEIGHT;
        bool most = false;      // the field of the economy that gives most for each turn of research (research_worth.h); one scale: of all fields
        int16_t leads = 0;      // one scale: the application further down the branch for which it is taken, 0: for its own
        int32_t leads_turns = 0;  // ... and the turns of research up to it
        int32_t stronger = 0;   // one scale: taken for the warships, which get so much stronger for the same money, in per cent; 0: for the colonies
        int16_t sums_field = 0;   // one scale: the race takes this field for its warships, though the sums put that one first (research_worth::By_Sums)
        int32_t sums_percent = 0;  // ... and by how much
        s_queue_plan building;  // the building it opens, measured in the colony with the most people that lacks it; product -1: none
    };
    // A design of the player's that the computer would make otherwise: the game's own command AD (build screen) rebuilds the designs with
    // the computer's designer (aidesign::Auto_Design_Ship, by the lessons of past battles: battle_lessons.h). Index 0: the player's design,
    // 1: the computer's.
    struct s_design_plan {
        int32_t slot = -1;
        s_ship_design design = {};     // the computer's
        int32_t damage[2] = {};        // to expect over a battle for every 100 production points of its cost
        int32_t hits[2] = {};          // of its armour and structure, for the same
        std::vector<int16_t> devices;  // the proven ones (aidesign::Proven_Fit) that only the computer's design has
        int32_t weapon_class[2] = {};  // lessons::BEAM..SPECIAL: what brings the most of it
        int32_t yield[2] = {};         // what that class does of the damage it could, in per cent
        int32_t battles = 0;           // of the player, behind the yields; 0: the usual ones
    };
    // Warships of the player's that the computer would send off from one star together (AIMOVE::Move_AI on what the player sees).
    enum e_fleet_mission : uint8_t {  // s_ship_data::mission as aimove.cpp sets it, but the last
        FLEET_ATTACK = 1,
        FLEET_BLOCKADE = 2,   // too weak for the colony's defences, strong enough for the ships there
        FLEET_STAGE = 3,      // to the star where the fleet gathers
        FLEET_ESCORT = 4,     // along with a colony ship, to a star other empires reach too (AIMOVE::Dispatch_Escorted_Colony_Ship)
        FLEET_INTERCEPT = 5,  // to a colony of the player's with a hostile fleet at it or on its way there
        FLEET_RAID = 6,       // an attack three times as strong as the defence
        FLEET_EXPLORE = 7,    // to an unexplored star, while nobody is met (s_computer_turn::scouts)
        FLEET_RETREAT = 9,    // FLEET_STAGE away from a stronger fleet
        FLEET_LAND = 10,      // transports with troops, to an enemy's colony where the warships are or go (AIMOVE::Move_Transports)
        FLEET_LAND_STAGE = 11,  // ... to the star where they wait for such an attack
        FLEET_GARRISON = 12,    // ... down to the player's colony where they are (invasion::Unload_Transports)
        FLEET_WATCH = 13,       // FLEET_INTERCEPT of ships the player is not at war with
    };
    struct s_fleet_plan {
        e_fleet_mission mission = FLEET_STAGE;
        int32_t from = -1;  // stars
        int32_t to = -1;
        int32_t turns = 0;
        std::vector<int16_t> ships;
        int32_t rival = -1;    // the owner of what they meet there (at `from` for a retreat); -1: nobody
        int32_t planet = -1;   // an attack, a raid, a blockade: the colony's planet
        int32_t percent = 0;   // the strength they meet in per cent of theirs, as the computer reckons both
        int32_t chance = -1;   // to win that battle, in per cent (war_odds::Battle_Percent on the warships the player sees); -1: no warship seen
        int32_t left = -1;     // the planet of the enemy's colony the ships hang over now and need not stay for (raid_worth.h)
    };
    // The spies as the computer places them (spy::Allocate_AI_Spies): at an empire, or at home (target: the player).
    struct s_spy_plan {
        int16_t target = -1;
        int32_t now = 0;
        int32_t wanted = 0;
        int32_t mission_now = 0;  // 0: theft, 1: sabotage, 2: hiding
        int32_t mission = 0;
    };
    // A settling ship in orbit: it lands on `planet` where it is (star == from), or flies to that planet's star.
    struct s_settler_plan {
        int16_t ship = -1;
        bool outpost = false;
        int32_t from = -1;  // stars
        int32_t star = -1;
        int32_t planet = -1;
        int32_t turns = 0;
        int32_t opens = 0;  // an outpost on a planet: the unexplored stars it brings within range
    };
    // A colony base that is built and waits for a planet of its system: the one the computer settles (COLONIZE::Colony_Planet).
    struct s_base_plan {
        int16_t colony = -1;
        int32_t planet = -1;
    };
    enum e_offer : uint8_t { OFFER_NONE, OFFER_PACT, OFFER_TRADE, OFFER_RESEARCH, OFFER_ALLIANCE };
    // What the computer in the player's seat wants of one neighbour.
    struct s_neighbour_plan {
        // The treaties still to be made and the chance of a yes in per cent, by the rule every computer answers proposals with
        // (diplomac::Proposal_Score) on what the player knows; 0: held already, not on offer, or not wanted (npcdiplo::Treaties_Wanted).
        int32_t pact = 0;
        int32_t alliance = 0;
        int32_t trade = 0;
        int32_t research = 0;
        e_offer offer = OFFER_NONE;  // the one it proposes this turn (prudence::ASK_CHANCE)
        int32_t next = 0;             // the relations from which a yes to the next treaty is likelier than a no; 0: none is left
        bool peace = false;           // at war: it would make peace now
        int32_t quiet = 0;            // at war: the turns without a battle
        int32_t peace_in = 0;         // at war: the turns until they listen to an offer of peace after the last battle
        int32_t peace_yes = 0;        // at war: the chance of a yes to an offer of peace, by the fleets the player sees
        int32_t peace_price = 0;      // and the chance that they ask a price for it
        int32_t peace_wait = 0;       // the turns until one of the two is likely, when both are not; -1: waiting alone does not bring it
        uint8_t stand = 0;            // at war: race_habit::e_stand, what keeps them from any peace
        bool fleet_unseen = false;    // at war: the player sees no warship of theirs, so the two chances say nothing
        bool unarmed = false;         // at war: the player has no warship against them
        int16_t culprit = -1;         // the proof it would show them now: whose deed they blame the player for (frame_trail::Shows)
        uint8_t proof = 0;            // frame_trail::e_answer: what they would answer, by the fleets the player sees
        int32_t proof_back = 0;       // and the points of relations they would give back
        bool attacking = false;       // at war: their ships in sight fly to a colony of the player's or lie there (diplomac::Peace_Bar)
        bool embargo_join = false;
        int16_t operation = -1;       // of the spy network (spy_ops::e_op); -1: none
        int16_t scapegoat = -1;       // of a false flag
        int16_t defence = -1;         // a defence pact with it, against whom
        int16_t guarantee = -1;       // a guarantee for it, against whom
    };
    struct s_diplomacy_plan {
        int16_t rival = -1;       // to declare the rival
        bool rival_drop = false;  // the present one
        int16_t foe = -1;         // where its strategy starts a war: the one it takes for it (race_taste::Foe)
        uint8_t foe_taste = 0;    // race_taste::e_foe, when that is not the one the strategy named
        bool foe_waits = false;   // ... but its own bar holds the war back (war_odds::Holds_Back): the computer starts none yet
        int16_t sums_foe = -1;    // the sums' answer where it differs: another foe,
        bool sums_wait = false;   // ... or no war yet (race_taste::War_By_Sums)
        int16_t embargo = -1;     // to put under an embargo
        uint32_t offers = 0;      // the empires offered peace or a treaty this turn, a bit each
        std::array<s_neighbour_plan, MAX_PLAYERS> with;
    };
    struct s_computer_turn {
        bool valid = false;
        s_diplomacy_plan diplomacy;
        std::vector<s_spy_plan> spies;       // where the numbers or the mission differ from the player's, home last
        int32_t spies_home = 0;              // of them all, at home
        std::vector<s_fleet_plan> fleets;    // the most urgent first
        std::vector<s_fleet_plan> scouts;    // FLEET_EXPLORE, the nearest star first
        std::vector<s_base_plan> bases;
        std::vector<s_settler_plan> settlers;
        int32_t settler_waits = -1;          // the star where the computer leaves a colony ship in orbit
        bool settler_scouts = false;         // ... until the scouts are done (prudence::Colony_Ship_Waits)
        int32_t settler_goal = -1;           // ... or for want of an escort to this star,
        int32_t settler_threat = -1;         // where this empire could come (AIMOVE::Dispatch_Escorted_Colony_Ship)
        std::vector<s_design_plan> designs;  // worth more (damage times hits for the money) than the player's, the greatest gain first
        std::vector<s_purchase_plan> purchases;
        tax_worth::s_choice tax;             // the rate it sets, and what that leaves in the treasury (tax_worth.h)
        std::vector<s_queue_plan> queues;
        std::vector<s_queue_plan> sums;      // the sums' answer for the colonies whose race took its favourite (s_queue_plan::instead)
        std::vector<s_job_plan> jobs;
        int32_t industry_for_10_research = 0;  // aidudes::Hands_Balance of the empire; 0: it wants no more research
        std::vector<s_research_plan> research;      // the fields to take once the present one is done, the best first
        std::vector<s_research_plan> research_now;  // the same, were none in work: with no field set, or one that takes over prudence::LONG_TURNS
        bool research_change = false;               // the computer leaves the present field for the first of those
        int32_t research_turns = 0;                 // to the end of the present field; 0: none in work, -1: no research points
        // What it counts as missing (AIDATA::s_build_needs), behind the ships, spies and freighters it queues.
        int32_t fleet = 0;
        int32_t fleet_wanted = 0;
        int32_t freighters_wanted = 0;
        int32_t spies_wanted = 0;
        int32_t transports_wanted = 0;
    };
    // `directive`: the strategy the advisor's rules give this empire (advisor::Rules_Directive), or nullptr.
    s_computer_turn Computer_Turn(int16_t player, const advisor::s_directive* directive);
} // namespace mentat
