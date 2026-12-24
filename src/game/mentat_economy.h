#pragma once

#include "game/mentat.h"

#include <cstdint>
#include <vector>

struct s_player;

namespace mentat {

    // M4 (docs/LocalLLM/mentat.md): the economy advice of the human's own colonies and research. Read-only: it reads the
    // fields the colony and science screens show (production, maintenance, imports, morale, pollution, the build queue,
    // the research state) and calls only COLCALC::Colony_Can_Build_Product, Colony_Product_Cost and
    // Colony_Cost_To_Buy_Given_Product (tables and the colony's own fields: no cache, no queue, no draw). The classic
    // calculations that rebuild colony numbers (Recalculate_Colony, Update_Player_Stats, the build-array builders) are never
    // called. Appends to `out`; Build_Advice ranks and cuts the list.
    // `free_planets` and `free_sites`: the explored planets and outpost sites in the human's reach (from the empire view);
    // `research_focus`: the advisor's directive focus (advisor::RESEARCH_*), or -1 when the advisor gave no directive.
    void Economy_Advice(int16_t player, int32_t free_planets, int32_t free_sites, int32_t research_focus, std::vector<s_advice>* out);

    // The kinds of building the empire needs now and knows none of (M4's research rule): food when a colony starves or the
    // empire runs short, first; then science (any empire), production when a colony has the industry for one, morale when a
    // colony's morale is low, by the research the way to the building costs, the nearest first (the author's game on turn
    // 76: Holo Simulator 1050 points away, for a colony of 3, came before a Research Laboratory 150 points away). A need
    // with no way on the science screen yet is last. Read-only, over the same stored fields as Economy_Advice.
    struct s_building_need {
        const char* why = nullptr;       // mentat.advice_why.economy.<why>: research_need_food / _science / _production / _morale
        std::vector<int16_t> buildings;  // the buildings that would answer it, in the list's order
        int32_t colony = -1;             // the colony that shows it, named by the reason (morale: the gloomiest); -1 none
        int16_t building = -1;           // the first building of the list the science screen has a way to; -1 none
        int32_t field = -1;              // the field that opens it
        int32_t path = -1;               // the field offered now on the way to it (Research_Path_Field)
        int32_t cost = 0;                // the research of the fields from `path` to `field`
    };
    std::vector<s_building_need> Building_Needs(int16_t player);
    // The application opens a building of the colonies' economy (food, production, morale, pollution, research, growth).
    bool Economy_Application(int16_t app);
    bool Food_Application(int16_t app);  // opens a building that makes food

    // A ship its best builder makes in more turns than this is no next step (the author's game on turn 10: a colony ship
    // of 500 production at 3 a turn): Recommend says how long instead, the colonize advice leaves it out.
    constexpr int32_t SHIP_TURNS = 40;
    // The turns the settled colony with the most industry after upkeep needs for `product` after its queue (Queue_Ahead);
    // INT32_MAX with no industry.
    int32_t Best_Build_Turns(int16_t player, int16_t product);

    // The name of what a queue holds or a build list offers, as the colony screen shows it (the game's own Option_String is not called:
    // it reads the colony screen's handle and waits for a key on an unknown product).
    std::string Product_Name(int16_t player, int16_t product);

    // The ship a queue slot builds. The game makes the ship when it is queued (status 6) and keeps its index in the slot
    // (COLBLDG, BUILD_QUEUE, the computer's builds alike): the build list's ids (COLONY_PRODUCTION_COLONY_SHIP, a design)
    // are not what a queue holds (the author's game on turn 12: an outpost ship queued, Recommend counted 0). nullptr for
    // other items and for a refit (status 4: the ship is out already).
    const s_ship_data* Queued_Ship(int16_t item);

    // No star the player has not visited lies within its ships' normal range (SHIPMOVE::Star_In_Normal_Range_Of_Player:
    // from its colonies, an ally's, black holes and wormholes): its ships can explore nothing more. False when no star is
    // left to visit. At peace and under half the galaxy explored, range research then comes right after food, in Recommend
    // and in the advice (the author's decision of 09.12.2026).
    bool Boxed_In(int16_t player);

    // The diplomacy screen offers a treaty between the two: a repulsive race, yours or theirs, has only war, peace and
    // surrender there (dip_scrn_main.cpp, Get_Main_Repulsive_Diplomacy_Choices).
    bool Treaties_Possible(int16_t player, int32_t other);

    // The turns until `other`'s ambassador hears yours, 0 when it does now: DIP_SCRN::Diplomacy_Screen turns yours away while the
    // worst modifier between you is AUDIENCE_CLOSED or lower (a declared war sets -200), and each comes back by ten a turn. In a
    // network game the screen always opens.
    constexpr int32_t AUDIENCE_CLOSED = -100;
    constexpr int32_t MODIFIER_STEP = 10;
    int32_t Audience_Turns(int16_t player, int32_t other);

    // The settled colony that can build a Colony Base for a free planet of its system (the technology, a free planet of the
    // regular type there, no base built and waiting; the build list offers it while the system's queued bases are fewer than
    // its free planets, BUILD_QUEUE Colony_Base_Available), the one with the most industry after upkeep; a colony whose trade
    // the treasury cannot do without trades on, as for a ship. `planet` the system's first free planet, `turns` after its
    // queue. colony -1: none.
    struct s_base_site {
        int32_t colony = -1;
        int32_t planet = -1;
        int32_t turns = INT32_MAX;
    };
    s_base_site Colony_Base_Site(int16_t player);

    // The production a colony's queue holds before a new item: its items' costs less what is paid of the head (spent and
    // bought); trade goods and housing never end and leave the queue when an item is added.
    int32_t Queue_Ahead(s_colony& colony);

    // The player's settling ships of `ship_type` out (alive) and in its colonies' queues (`product` in a slot, or a ship of
    // the type made for a queue: Queued_Ship). Recommend and the colonize advice ask for more only while the free worlds
    // in reach outnumber them.
    int32_t Settler_Ships(int16_t player, int16_t product, int8_t ship_type);

    // The free planets in reach the player's settlers already take: colony ships out and queued (Settler_Ships), Colony
    // Bases queued or built and waiting (COLONIZE settles a free planet of the base's system with one), and outpost ships
    // beyond the free outpost sites (an outpost holds a planet too: the author's decision of 17.12.2026). Recommend and
    // the colonize advice ask for more only while the free planets outnumber them.
    int32_t Planets_Covered(int16_t player, int32_t free_sites);

    // The free planet in reach (advisor::Free_World_In_Reach, the regular type) for an outpost ship when the colony ship
    // takes too long (the author's decision of 17.12.2026): the one whose outpost brings the most unexplored stars within
    // the ships' normal range (SHIPMOVE::Star_In_Range_Of_Player_Aux1: ship_range parsecs of 30 map units from a star of
    // the empire, outposts included; black holes block), then the nearest to the map point (x, y). With
    // `skip_base_systems`, not a planet of a system where a settled colony can build a Colony Base (the base takes it).
    // The first `skip` planets of that order are passed over: the outpost ships out or queued for planets take them
    // (the author's game on turns 59-61: with an outpost ship queued for Galos I the next line named Galos I again).
    // -1 none; `opens` gets the stars.
    int32_t Outpost_Planet_Target(int16_t player, int32_t x, int32_t y, bool skip_base_systems, int32_t skip, int32_t* opens);

    // The treasury the mentat keeps after a purchase or a hire: 50 BC in peace (no contact with another empire, no
    // foreign warship near a colony, no deficit), else 100 BC plus five turns of a deficit. The author's decision of
    // 17.12.2026: their game piled up 154 BC by turn 21 with an outpost ship half built and nothing advised.
    int32_t Treasury_Reserve(int16_t player);
    // No empire met that still lives and no foreign warship near a colony of `player` (Warships_Near_Colonies): the
    // treasury keeps the peace reserve, and the warships may leave home to explore.
    bool In_Peace(int16_t player);
    // At war with an empire that still lives.
    bool At_War(int16_t player);
    // The armed combat ship made for the queue item `item` (Queued_Ship); nullptr when the item is no such ship.
    const s_ship_data* Queued_Warship(int16_t item);

    // The purchase the economy advice names: the cheapest key item (a food, production, morale or pollution building, a
    // Colony Base, a colony or outpost ship; at war a warship, before all of these: the author's game on turn 107 was to buy
    // barracks for a colony of one) at the head of a settled colony's queue, not bought this turn, at most 150 BC, paid with the
    // treasury reserve kept. colony -1: none. Recommend's leader line counts it as spent (the author's game on turn 21 was
    // advised the outpost ship for 98 BC and a leader for 100 BC out of 154).
    struct s_buy {
        int32_t colony = -1;
        int32_t price = 0;
    };
    s_buy Best_Buy(int16_t player);

    // BC a turn the empire pays besides the income the game shows (surplus_bc), each charged by its own module at the turn's
    // end: propaganda against war weariness, the leaders' guards, the counterintelligence mode, the pirates' protection.
    int32_t Running_Costs(int16_t player);
    // What the treasury really changes by in a turn: surplus_bc less Running_Costs.
    int32_t True_Income(int16_t player);

    // A command point used over the limit costs a human this many BC a turn (COLCALC, the fleet's maintenance).
    constexpr int32_t COMMAND_POINT_BC = 10;
    // What the treasury loses when a colony that makes trade goods takes up a ship: the most such a colony brings a turn.
    int32_t Builder_Trade(int16_t player);
    // One more ship of hull size `size` is within the empire's means: it stays within the command points, or the treasury
    // does not shrink with its upkeep, or enemy warships are at the colonies and nothing else counts. A ship not yet in a
    // queue (`queued` false) also costs Builder_Trade: its upkeep cannot rest on trade goods (the author's game on turn 212:
    // an income of +10 with the trade, -6 with the frigate).
    bool Fleet_Affordable(int16_t player, int32_t size, bool queued);

    // The field the science screen offers now on the way to `field` (TECH::Init_Entry_Data's rule: in the field's group,
    // the first field in progress, status 2, at or before it in the chain): `field` itself when it is offered, an earlier
    // one of its group when the way goes through it; -1 when the way has no such field (researched, or out of the chains).
    // The current field counts (the caller compares it with s_player::current_research_field). Reads the tables only.
    int32_t Research_Path_Field(const s_player& me, int32_t field);

    // "Recommend" R2 (docs/LocalLLM/mentat.md 10.2): the next thing a settled colony should build, by its first need in
    // this order: food (it starves), morale (low), pollution, production (a building paid within 10 turns), research (a
    // research building where the colony's research is at or above the colonies' average, paid within 15 turns), growth
    // (biospheres in a full colony, a cloning center where there is room, paid within 15 turns), income (a spaceport or a stock
    // exchange that adds at least 3 BC a turn after its upkeep, paid within 15 turns); an empty queue with
    // nothing short is NEED_IDLE. One plan a colony at most: none when its need is in its queue already, when the head of
    // the queue is as urgent, or when it makes no industry after upkeep (a starving colony then gets the farmers, also while
    // its food building waits in the queue: the plan has no product). Read-only, over the same stored fields and pure functions as Economy_Advice. Sorted by need, then
    // by turns.
    enum e_colony_need : uint8_t {
        NEED_FOOD = 0,
        NEED_MORALE = 1,
        NEED_POLLUTION = 2,
        NEED_PRODUCTION = 3,
        NEED_RESEARCH = 4,
        NEED_GROWTH = 5,
        NEED_INCOME = 6,
        NEED_IDLE = 7,
        NEED_COUNT = 8,
    };
    struct s_colony_plan {
        int32_t colony = -1;
        uint8_t need = NEED_COUNT;
        int16_t product = -1;   // the building; -1 for the farmers; COLONY_PRODUCTION_TRADE_GOODS for NEED_IDLE
        int32_t cost = 0;
        int32_t turns = 0;      // at the colony's industry after upkeep
        int32_t net = 0;        // the colony's industry after upkeep
        int32_t average = 0;    // the settled colonies' average research (the reason of NEED_RESEARCH)
        int32_t points = 0;     // NEED_RESEARCH at a colony that only trades: the building's own research, 0 where scientists work
        int32_t gain = 0;       // NEED_INCOME: the BC a turn the building adds after its upkeep
        bool first = false;     // the head of the queue is less urgent: move the product there (else the queue is empty, or its
                                // head is bought or nearly done: the product goes behind it)
        bool reserve = false;   // NEED_FOOD with nobody hungry yet: the empire has no food to spare and colonies that grow
        bool poor = false;      // NEED_IDLE: a building was needed, but the treasury cannot do without the colony's trade
    };
    std::vector<s_colony_plan> Colony_Plans(int16_t player);

    // The answer to colony `colony` of `player` being `deficit` food short when no food building helps: farmers there;
    // when its farmers grow nothing (a barren world), farmers at the colony that grows the most per farmer while the
    // empire is short of food, and freighters when too few are free to carry it: the colony that brings them out first (or,
    // when some are at the head of a queue, when they come and their price now). Its text is
    // mentat.advice.economy.<name>, with these args besides {screen}.
    struct s_food_fix {
        const char* name = "food_farmers";
        bool shared = false;  // it feeds every hungry colony on barren land, not this one alone
        std::vector<std::pair<std::string, std::string>> args;
        int32_t yard = -1;  // the colony told to build freighters, or -1
        std::vector<s_order> orders;
    };
    s_food_fix Food_Fix(int16_t player, int32_t colony, int32_t deficit);

    // The BC a turn the colony's industry after upkeep trades for: at trade goods, and with an empty queue too (COLCALC).
    int32_t Trade_Income(const s_colony& colony);
    // The treasury can do without the colony's trade for `turns` turns of building (it does not trade now, or the income
    // without it leaves the treasury more than BANKRUPTCY_TURNS from empty at the end).
    bool Can_Spare_Trade(const s_colony& colony, int32_t turns);
    // What to do before the treasury runs out, the mildest measure that is enough first: trade goods at the colony that earns
    // the most by them (not in place of a building against hunger or unrest); a warship over the command points scrapped,
    // unless enemy warships are at the colonies; the tax. The text is mentat.advice.<name>, on screen `screen`.
    struct s_treasury_fix {
        const char* name = "bankrupt";
        const char* screen = "colony";
        std::vector<std::pair<std::string, std::string>> args;
        std::vector<s_order> orders;
    };
    s_treasury_fix Treasury_Fix(int16_t player);
    // The colony's population limit as the game shows it (COLCALC::Planet_Max_Population_For_Player; reads only).
    // s_colony::max_population is not kept by the engine (the playtest of 07.12.2026: "full (3 of 0)").
    int32_t Colony_Max_Population(const s_colony& colony);

} // namespace mentat
