#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "game/advisor_directive.h"
#include "game/mox.h"
#include "game/newtech.h"

// The turn a computer player would play in the player's place (docs/LocalLLM/mentat.md 12.7; the author's decision of
// 24.12.2026: the mentat has no rules of its own, it is a layer over the computer that puts the computer's decisions into words,
// with the reason for each). The computer's own functions run, in the order of a turn, on the game's state; what they changed is
// read off, and the state is put back. No draw of game_random is used up, nothing of the game changes.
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
    };
    // What the computer puts at the head of a queue: a building, a COLONY_PRODUCTION_* of the build list or a ship design.
    struct s_queue_plan {
        int32_t colony = -1;
        int16_t before = -1;  // the head now, -1 for an empty queue
        int16_t product = -1;
        int32_t cost = 0;
        int32_t turns = 0;    // at the colony's industry after upkeep, as the computer places the colonists
        int32_t planet = -1;  // COLONY_BASE, OUTPOST_SHIP in a colony ship's place: the planet it is for
        int32_t ship_turns = 0;  // ... and the turns of that colony ship, 0 when it was no choice
        int32_t opens = 0;       // ... and the unexplored stars an outpost there brings within range
        int32_t ship = -1;       // REFIT: the ship, and the player's design it is rebuilt to
        int32_t design = -1;
        // A building: what the turn after it differs by, worked out by the game's own formulas with it built.
        bool measured = false;
        int32_t food = 0, industry = 0, research = 0, bc = 0, morale = 0, population = 0, growth = 0, command = 0;
    };
    struct s_purchase_plan {
        int32_t colony = -1;
        int32_t price = 0;
        int32_t turns = 0;  // to the end without the purchase
    };
    // A field to research, and the application to take in it. The computer's weights order them (newtech::Tech_Choices); over them stand
    // two decisions of the author's: food for an empire that starves, then range for one whose ships reach no unexplored star.
    enum e_research_rule : uint8_t { RESEARCH_WEIGHT, RESEARCH_FOOD, RESEARCH_BOXED, RESEARCH_HYPER };
    struct s_research_plan {
        int16_t field = 0;
        int16_t application = 0;
        int32_t turns = -1;     // the science screen's estimate; -1: no research points
        e_research_rule rule = RESEARCH_WEIGHT;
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
        FLEET_STAGE = 3,      // to the star where the fleet gathers; said in a war only
        FLEET_INTERCEPT = 5,  // to a colony of the player's with a hostile fleet at it or on its way there
        FLEET_RAID = 6,       // an attack three times as strong as the defence
        FLEET_EXPLORE = 7,    // to an unexplored star, while nobody is met (s_computer_turn::scouts)
        FLEET_RETREAT = 9,    // FLEET_STAGE away from a stronger fleet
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
    };
    // What the computer in the player's seat wants of one neighbour.
    struct s_neighbour_plan {
        // The treaties still to be made and the chance of a yes in per cent, by the rule every computer answers proposals with
        // (diplomac::Proposal_Score) on what the player knows; 0: held already, not on offer, or against the player's own strategy.
        int32_t pact = 0;
        int32_t alliance = 0;
        int32_t trade = 0;
        int32_t research = 0;
        int32_t next = 0;             // the relations from which a yes to the next treaty is likelier than a no; 0: none is left
        bool peace = false;           // at war: it would make peace now
        int32_t quiet = 0;            // at war: the turns without a battle
        int32_t peace_in = 0;         // at war: the turns until they listen to an offer of peace after the last battle
        int32_t peace_yes = 0;        // at war: the chance of a yes to an offer of peace, by the fleets the player sees
        int32_t peace_price = 0;      // and the chance that they ask a price for it
        int32_t peace_wait = 0;       // the turns until one of the two is likely, when both are not; -1: waiting alone does not bring it
        bool fleet_unseen = false;    // at war: the player sees no warship of theirs, so the two chances say nothing
        bool unarmed = false;         // at war: the player has no warship against them
        bool embargo_join = false;
        int16_t defence = -1;         // a defence pact with it, against whom
        int16_t guarantee = -1;       // a guarantee for it, against whom
    };
    constexpr int32_t LIKELY = 50;  // per cent: a treaty is proposed from this chance on
    struct s_diplomacy_plan {
        int16_t rival = -1;       // to declare the rival
        bool rival_drop = false;  // the present one
        int16_t embargo = -1;     // to put under an embargo
        std::array<s_neighbour_plan, MAX_PLAYERS> with;
    };
    struct s_computer_turn {
        bool valid = false;
        s_diplomacy_plan diplomacy;
        std::vector<s_fleet_plan> fleets;    // the most urgent first
        std::vector<s_fleet_plan> scouts;    // FLEET_EXPLORE, the nearest star first
        std::vector<s_design_plan> designs;  // worth DESIGN_GAIN more (damage times hits for the money) than the player's, the greatest gain first
        std::vector<s_purchase_plan> purchases;
        std::vector<s_queue_plan> queues;
        std::vector<s_job_plan> jobs;
        std::vector<s_research_plan> research;      // the fields to take once the present one is done, the best first
        std::vector<s_research_plan> research_now;  // the same, were none in work: with no field set, or one that takes over SHIP_TURNS
        int32_t research_turns = 0;                 // to the end of the present field; 0: none in work, -1: no research points
        // What it counts as missing (AIDATA::s_build_needs), behind the ships, spies and freighters it queues.
        int32_t fleet = 0;
        int32_t fleet_wanted = 0;
        int32_t freighters_wanted = 0;
        int32_t spies_wanted = 0;
        int32_t transports_wanted = 0;
    };
    // `directive`: the strategy the advisor's rules give this empire (advisor::Rules_Directive), or nullptr. `free_planets`, `free_sites`:
    // the free planets and outpost sites in reach (advisor::s_view_self). The author's decision of 17.12.2026 holds: where a colony
    // ship takes more than SHIP_TURNS, a Colony Base in the system of a colony, else an outpost ship, takes the planet.
    // `explore`: at peace, with less than half the galaxy explored.
    s_computer_turn Computer_Turn(int16_t player, const advisor::s_directive* directive, int32_t free_planets, int32_t free_sites, bool explore);
    // Research choices of one weight are all the same to the computer, which draws among them, while a player is told one name: first
    // the buildings that bring something each turn, last those of defence. Different weights keep their order.
    void Peaceful_First(std::vector<newtech::s_tech_choice>* choices);
} // namespace mentat
