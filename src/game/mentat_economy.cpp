#include "pch.h"

#include "game/mentat_economy.h"
#include "game/texts.h"

#include "game/advisor_directive.h"
#include "game/advisor_view.h"
#include "game/colbldg.h"
#include "game/colcalc.h"
#include "game/counterspy.h"
#include "game/crises.h"
#include "game/diplomac.h"
#include "game/espionage.h"
#include "game/geo.h"
#include "game/legacy_world.h"
#include "game/mox.h"
#include "game/pop.h"
#include "game/shipmove.h"
#include "game/struct.h"
#include "game/techdata.h"
#include "game/world_events.h"

#include <span>

// The mentat's economy advice (docs/LocalLLM/mentat.md, M4). Every number is a stored field of the human's colony or player
// (the ones the colony screen shows) or comes from three pure classic functions, checked while writing:
// - COLCALC::Colony_Can_Build_Product: reads the player's tech table, the colony's buildings, the planet and star tables and
//   the colony's own queue (N_Prods_In_Colony_Queue); no write (the android products call Room_For_Another_Dude: not asked here);
// - COLCALC::Colony_Product_Cost: reads TECHDATA, the planet's terraform count, a design's cost, the lander costs and the
//   government's reduction (DESIGN::Cost_Reduction_For_Govt_Type works on a local copy);
// - COLCALC::Colony_Cost_To_Buy_Given_Product (with Production_Cost_To_Buy): arithmetic over the two above.
// NOT called, because they write: Colony_Calculation / Recalculate_Colony / Update_Player_Stats (rebuild production and
// food, write the caches), COLBLDG::Calculate_Building_Array (writes the screen's list), Colony_Buy_Outright, anything of
// the build queue (BUILD_QUEUE, Delete_Prod_From_Colony_Queue). Colony_N_Turns_To_Produce reads only, but acts on the
// first queue item; the turns here are counted from the stored industry.
namespace mentat {

    namespace {
        // Programmer's choices, tuned by the author's play.
        constexpr int32_t HEAD_DONE_TURNS = 2;       // the head of a queue this near its end is left there
        constexpr int32_t FOOD_KEEP = 2;             // food the empire keeps to spare when farmers move to the factories
        constexpr int32_t FOOD_SURPLUS_MIN = 5;      // a colony and the empire this far above their food need: farmers could work
        constexpr int32_t POLLUTION_MIN = 5;         // a colony polluted above this (the computer's own threshold, aibuild.cpp)
        constexpr int32_t MORALE_LOW = -2;           // the colony's morale from this down is low (the screen shows five percent a step)
        constexpr int32_t PRODUCTION_TURNS = 10;     // a production building worth advising is paid within this many turns
        constexpr int32_t TAX_MAX = 50;              // the highest tax rate of the game's popup, percent
        constexpr int32_t TAX_STEP = 10;             // ... and its step
        constexpr int32_t PRODUCTION_NEED = 5;       // a colony with this net industry needs a production building
        constexpr int32_t BUY_CHEAP_BC = 150;        // a "cheap" item to finish
        constexpr int32_t RESERVE_BC = 100;          // the treasury kept after a purchase or a hire
        constexpr int32_t RESERVE_PEACE_BC = 50;     // ... in peace (Treasury_Reserve)
        constexpr int32_t RESERVE_DEFICIT_TURNS = 5; // ... plus this many turns of a deficit, if the income is negative

        constexpr int16_t FOOD_BUILDINGS[] = {BUILDING_HYDROPONIC_FARM, BUILDING_SUBTERRANEAN_FARMS, BUILDING_SOIL_ENRICHMENT,
            BUILDING_WEATHER_CONTROLLER, BUILDING_FOOD_REPLICATORS};
        constexpr int16_t PRODUCTION_BUILDINGS[] = {BUILDING_AUTOMATED_FACTORY, BUILDING_ROBOTIC_FACTORY, BUILDING_ROBO_MINER_PLANT,
            BUILDING_DEEP_CORE_MINE};
        constexpr int16_t MORALE_BUILDINGS[] = {BUILDING_HOLO_SIMULATOR, BUILDING_PLEASURE_DOME};
        constexpr int16_t POLLUTION_BUILDINGS[] = {BUILDING_POLLUTION_PROCESSOR, BUILDING_ATMOSPHERE_RENEWER};
        constexpr int16_t RESEARCH_BUILDINGS[] = {BUILDING_RESEARCH_LAB, BUILDING_SUPERCOMPUTER, BUILDING_AUTOLAB, BUILDING_GALACTIC_CYBERNET};
        constexpr int16_t GROWTH_FULL_BUILDINGS[] = {BUILDING_BIOSPHERES};     // a full colony: room for more colonists
        constexpr int16_t GROWTH_ROOM_BUILDINGS[] = {BUILDING_CLONING_CENTER};  // a colony with room: faster growth
        constexpr int16_t INCOME_BUILDINGS[] = {BUILDING_SPACEPORT, BUILDING_STOCK_EXCHANGE};
        constexpr int32_t INCOME_GAIN_BC = 3;  // an income building worth advising adds this much a turn after its upkeep
        constexpr int32_t PLAN_TURNS = 15;   // a research or growth building worth advising is paid within this many turns
        constexpr int32_t GROWTH_ROOM = 3;   // a colony with room for this many more colonists grows faster with a cloning center
        constexpr int32_t SCIENCE_GROUPS = 8;     // the science screen's groups: MOX::first_field_in_group[1..8]
        constexpr uint8_t RESEARCH_FRONTIER = 2;   // s_player::tech_fields: the field of its group being worked on, offered

        using t_args = std::vector<std::pair<std::string, std::string>>;

        std::string Num_(int64_t value) {
            return std::to_string(value);
        }

        // A colony's name: its planet's, as the game writes it.
        std::string Colony_Name_(const s_colony& colony) {
            return Planet_Name(colony.planet);
        }

        std::string Building_Name_(int16_t building) {
            const char* name = TECHDATA::buildings[building].name;
            return name != nullptr ? std::string(name) : std::string("?");
        }

        // The compass point of a step (dx, dy) on the galaxy map, whose y grows southward: eight sectors of 45 degrees
        // (tan 22.5 degrees = 0.414). The key of mentat.direction.
        const char* Direction_(int32_t dx, int32_t dy) {
            const int64_t ax = dx < 0 ? -static_cast<int64_t>(dx) : dx;
            const int64_t ay = dy < 0 ? -static_cast<int64_t>(dy) : dy;
            if (ay * 1000 < ax * 414) return dx > 0 ? "e" : "w";
            if (ax * 1000 < ay * 414) return dy < 0 ? "n" : "s";
            if (dy < 0) return dx > 0 ? "ne" : "nw";
            return dx > 0 ? "se" : "sw";
        }

        void Add_(std::vector<s_advice>* out, e_advice kind, uint8_t urgency, const char* screen, const char* name, t_args args,
            t_args why_args, const char* why_name = nullptr, std::vector<s_order> orders = {}) {
            s_advice advice;
            advice.kind = kind;
            advice.urgency = urgency;
            args.emplace_back("screen", texts::Get((std::string("mentat.screen.") + screen).c_str()));
            advice.text.key = std::string("mentat.advice.economy.") + name;
            advice.text.args = std::move(args);
            advice.why.key = std::string("mentat.advice_why.economy.") + (why_name != nullptr ? why_name : name);
            advice.why.args = std::move(why_args);
            advice.orders = std::move(orders);
            out->push_back(std::move(advice));
        }

        // A colony the human settled: it has people and a planet.
        bool Settled_(const s_colony& colony, int16_t player) {
            return colony.owner == player && colony.outpost_flag == 0 && colony.n_pops > 0 && colony.planet >= 0 &&
                colony.planet < MAX_PLANETS;
        }

        bool Queued_(const s_colony& colony, int16_t product) {
            for (const int16_t item : colony.producing) {
                if (item == product) return true;
            }
            return false;
        }

        // The first building of `list` the colony can build now (the game's own rule: only what shows in its build list) and
        // does not already have in its queue; -1 when none.
        int16_t First_Buildable_(s_colony* colony, std::span<const int16_t> list) {
            for (const int16_t building : list) {
                if (COLCALC::Colony_Can_Build_Product(colony, building) == 1 && !Queued_(*colony, building)) return building;
            }
            return -1;
        }

        bool Is_In_(std::span<const int16_t> list, int16_t product) {
            for (const int16_t item : list) {
                if (item == product) return true;
            }
            return false;
        }

        // The buildings that raise this colony's morale, the cheap one first: a barracks where the government takes morale
        // from a colony without one (Colony_Morale: either barracks answers it), then the pleasures of any colony.
        std::vector<int16_t> Morale_Buildings_(const s_colony& colony) {
            std::vector<int16_t> list;
            const int32_t government = MOX::player[colony.owner].traits[TRAIT_CURRENT_GOVERNMENT];
            if (government >= 0 && government < GOVERNMENT_COUNT && COLCALC::barracks_morale_lookup[government] > 0 &&
                colony.buildings[BUILDING_MARINE_BARRACKS] == 0 && colony.buildings[BUILDING_ARMOR_BARRACKS] == 0) {
                list = {BUILDING_MARINE_BARRACKS, BUILDING_ARMOR_BARRACKS};
            }
            list.insert(list.end(), std::begin(MORALE_BUILDINGS), std::end(MORALE_BUILDINGS));
            return list;
        }

        // The building's technology is known (researched) / researchable now (available).
        bool Tech_State_(const s_player& me, int16_t building, uint8_t state) {
            const int32_t app = TECHDATA::buildings[building].tech_app;
            return app > 0 && app < TECH_APP_COUNT && me.tech_applications[app] == state;
        }

        bool Any_Known_(const s_player& me, std::span<const int16_t> list) {
            for (const int16_t building : list) {
                if (Tech_State_(me, building, TECH_RESEARCH_STATUS_RESEARCHED)) return true;
            }
            return false;
        }

        // The first building of `list` the colony can build now (the game's rule), queued or not; -1 when none. *queued: a
        // building of the list is in the colony's queue already, so the need is being met.
        int16_t Candidate_(s_colony* colony, std::span<const int16_t> list, bool* queued) {
            int16_t found = -1;
            for (const int16_t building : list) {
                if (Queued_(*colony, building)) *queued = true;
                if (found < 0 && COLCALC::Colony_Can_Build_Product(colony, building) == 1) found = building;
            }
            return found;
        }

        // The colony trades now: trade goods at the head of the queue, or an empty queue (COLCALC counts both alike).
        bool Trades_(const s_colony& colony) {
            const int16_t head = colony.producing[0];
            return head == COLONY_PRODUCTION_NONE || head == COLONY_PRODUCTION_TRADE_GOODS || head == COLONY_PRODUCTION_AI_TRADE_GOODS;
        }

        // The research a building of RESEARCH_BUILDINGS makes in any colony, scientists or not (Colony_Research_Production).
        int32_t Own_Research_(int16_t building) {
            switch (building) {
                case BUILDING_RESEARCH_LAB: return COLCALC::research_colony_bonus.research_lab;
                case BUILDING_SUPERCOMPUTER: return COLCALC::research_colony_bonus.supercomputer;
                case BUILDING_AUTOLAB: return COLCALC::research_colony_bonus.autolab;
                case BUILDING_GALACTIC_CYBERNET: return COLCALC::research_colony_bonus.galactic_cybernet;
                default: return 0;
            }
        }

        // What a building of INCOME_BUILDINGS adds to the colony's BC a turn, its upkeep taken off: its share of the taxes and
        // of the planet's gold or gems (Colony_BC_Production, which writes the colony and so is not called here).
        int32_t Income_Gain_(const s_colony& colony, int16_t building) {
            const int32_t percent = building == BUILDING_SPACEPORT        ? COLCALC::bc_bonus.spaceport
                                    : building == BUILDING_STOCK_EXCHANGE ? COLCALC::bc_bonus.planetary_stock_exchange
                                                                          : 0;
            int32_t payers = 0;
            for (int32_t i = 0; i < colony.n_pops; ++i) payers += POP::Get_Race(colony.pop[i]) < MAX_PLAYERS ? 1 : 0;
            int32_t base = ((MOX::player[colony.owner].traits[TRAIT_TAX_BONUS] * 2 + 4) * payers + 2) / 4;
            const int8_t special = MOX::planet[colony.planet].planet_special;
            if (special == SYSTEM_SPECIAL_GOLD_DEPOSITS) base += COLCALC::planet_bc_bonus.gold_deposits;
            if (special == SYSTEM_SPECIAL_GEM_DEPOSITS) base += COLCALC::planet_bc_bonus.gem_deposits;
            return base * percent / 100 - TECHDATA::buildings[building].maintenance;
        }

        // Colonists who could take up farming: not on the farms yet, and no androids (built for one work).
        int32_t Could_Farm_(const s_colony& colony) {
            int32_t count = 0;
            for (int32_t i = 0; i < colony.n_pops; ++i) {
                count += !POP::Is_Farmer(colony.pop[i]) && POP::Get_Race(colony.pop[i]) != POP::RACE_ANDROID ? 1 : 0;
            }
            return count;
        }

        // The colony's own farms can grow more: its land bears food and someone there does not farm yet.
        bool Can_Grow_More_(const s_colony& colony, int16_t player) {
            return COLCALC::Colony_Food2_Per_Farmer(&colony, player, nullptr) > 0 && Could_Farm_(colony) > 0;
        }

        // Turns until the item at the head of the queue is done, the turn it was bought for included; INT32_MAX when nothing
        // there gets done (an empty queue, trade goods, housing, no industry).
        int32_t Head_Turns_(s_colony& colony) {
            const int16_t head = colony.producing[0];
            if (head == COLONY_PRODUCTION_NONE || head == COLONY_PRODUCTION_TRADE_GOODS || head == COLONY_PRODUCTION_HOUSING) return INT32_MAX;
            if (colony.bought_outright != 0) return 1;
            const int32_t net = colony.production[ECON_INDUSTRY] - colony.maintenance[ECON_INDUSTRY];
            if (net <= 0) return INT32_MAX;
            const int32_t left = std::max(0, COLCALC::Colony_Product_Cost(&colony, head) - colony.production_spent);
            return std::max(1, (left + net - 1) / net);
        }

        // How many colonists to move so that the colony grows `food` more (to_farms), or how many farmers can go to the factories
        // while it loses no more than `food`: counted on a copy, a colonist at a time, by the game's own sum (race, morale,
        // leader). Natives only farm and androids do one work: they stay.
        int32_t Hands_To_Move_(const s_colony& colony, int32_t food, bool to_farms) {
            s_colony copy = colony;
            const int32_t before = COLCALC::Colony_Job_Production(&copy, ECON_FOOD, nullptr);
            int32_t moved = 0;
            for (int32_t i = 0; i < copy.n_pops; ++i) {
                const auto pop = copy.pop[i];
                if (!POP::Is_Assigned(pop) || POP::Is_Android_Or_Native(pop) || POP::Is_Farmer(pop) == to_farms) continue;
                POP::Set_Prof(&copy.pop[i], to_farms ? POP::PROF_FARMER : POP::PROF_WORKER);
                const int32_t change = std::abs(COLCALC::Colony_Job_Production(&copy, ECON_FOOD, nullptr) - before);
                if (!to_farms && change > food) return moved;
                ++moved;
                if (to_farms && change >= food) return moved;
            }
            return moved;
        }

        // Food goes by freighter, one unit each (colcalc_main.cpp Pass_Out_Imports): those not carrying settlers or food.
        int32_t Free_Freighters_(const s_player& me) {
            return me.n_freighters - me.settlers_freighted * 5 - me.food_freighted;
        }

        // The food that freighters still have to bring: what the colonies that cannot grow more lack, all of them together.
        int32_t Food_To_Carry_(int16_t player) {
            int32_t carry = 0;
            for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                const s_colony& colony = MOX::colony[i];
                if (!Settled_(colony, player) || Can_Grow_More_(colony, player)) continue;
                carry += std::max(0, colony.maintenance[ECON_FOOD] - colony.production[ECON_FOOD] - colony.imports[ECON_FOOD]);
            }
            return carry;
        }

        // The colonists feed `colony` from the next turn on: it has land and hands for its own farms, or another colony has and
        // free freighters carry the food. Then no one starves while a farm is built (a new game of 24.12.2026: a new colony on
        // barren land, five idle freighters, and the advice was a farm of 15 turns).
        bool Farmers_Feed_Now_(int16_t player, int32_t colony, int32_t deficit) {
            const s_colony& hungry = MOX::colony[colony];
            if (Can_Grow_More_(hungry, player)) return true;
            const s_player& me = MOX::player[player];
            if (me.surplus_food >= 0 || Free_Freighters_(me) < deficit) return false;
            for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                const s_colony& other = MOX::colony[i];
                if (i != colony && Settled_(other, player) && Can_Grow_More_(other, player)) return true;
            }
            return false;
        }

        // `turns` of building at an income of `income` leave the treasury more than BANKRUPTCY_TURNS from empty.
        bool Treasury_Lasts_(int16_t player, int32_t income, int32_t turns) {
            return income >= 0 || MOX::player[player].bc + (turns + BANKRUPTCY_TURNS) * income >= 0;
        }

        // How urgent the item at the head of a queue is, on the needs' scale (e_colony_need): a building of a need's list
        // ranks as that need; another building as research (one the player chose: food to production go first); a ship, a
        // spy or another unit as morale (only food goes first: the Ships line judges ships); housing and trade goods last.
        uint8_t Head_Rank_(const s_colony& colony) {
            const int16_t head = colony.producing[0];
            if (COLBLDG::Colony_Production_Is_Building(head)) {
                if (Is_In_(FOOD_BUILDINGS, head)) return NEED_FOOD;
                if (Is_In_(Morale_Buildings_(colony), head)) return NEED_MORALE;
                if (Is_In_(POLLUTION_BUILDINGS, head)) return NEED_POLLUTION;
                if (Is_In_(PRODUCTION_BUILDINGS, head)) return NEED_PRODUCTION;
                if (Is_In_(GROWTH_FULL_BUILDINGS, head) || Is_In_(GROWTH_ROOM_BUILDINGS, head)) return NEED_GROWTH;
                return NEED_RESEARCH;
            }
            if (head == COLONY_PRODUCTION_TRADE_GOODS || head == COLONY_PRODUCTION_HOUSING) return NEED_COUNT;
            return NEED_MORALE;
        }

        // The settling ship a queue item builds: SHIP_TYPE_COLONY, SHIP_TYPE_OUTPOST, or -1.
        int32_t Settler_Type_(int16_t item) {
            if (item == COLONY_PRODUCTION_COLONY_SHIP) return SHIP_TYPE_COLONY;
            if (item == COLONY_PRODUCTION_OUTPOST_SHIP) return SHIP_TYPE_OUTPOST;
            const s_ship_data* ship = Queued_Ship(item);
            if (ship != nullptr && (ship->d.ship_type == SHIP_TYPE_COLONY || ship->d.ship_type == SHIP_TYPE_OUTPOST)) return ship->d.ship_type;
            return -1;
        }

        // The field that opens one of `list`: the first researchable building whose field the science screen offers now or
        // has on its way (*path: the field offered, Research_Path_Field); -1 when none.
        int32_t Field_For_(const s_player& me, std::span<const int16_t> list, int16_t* building, int32_t* path) {
            for (const int16_t candidate : list) {
                if (!Tech_State_(me, candidate, TECH_RESEARCH_STATUS_AVAILABLE)) continue;
                const int32_t field = TECHDATA::technology_applications[TECHDATA::buildings[candidate].tech_app].tech_field_id;
                if (field <= 0 || field >= TECH_FIELD_COUNT) continue;
                const int32_t on_way = Research_Path_Field(me, field);
                if (on_way <= 0) continue;
                *building = candidate;
                *path = on_way;
                return field;
            }
            return -1;
        }

        std::string Focus_Name_(int32_t focus) {
            static const char* const NAMES[advisor::RESEARCH_COUNT] = {"", "", "weapons", "shields_armor", "computers_ecm", "",
                "planetology", "economy", "biology"};
            return texts::Get((std::string("mentat.focus.") + NAMES[focus]).c_str());
        }
    } // namespace

    const s_ship_data* Queued_Ship(int16_t item) {
        constexpr int8_t SHIP_STATUS_QUEUED = 6;  // build_queue.cpp, colbldg.cpp
        if (!COLBLDG::Colony_Production_Is_Queued_Ship(item)) return nullptr;
        const int32_t index = COLBLDG::Colony_Production_Ship_Index(item);
        if (index < 0 || index >= MOX::NUM_SHIPS) return nullptr;
        const s_ship_data& ship = MOX::ship[index];
        return ship.status == SHIP_STATUS_QUEUED ? &ship : nullptr;
    }

    bool Treaties_Possible(int16_t player, int32_t other) {
        return MOX::player[player].traits[TRAIT_REPULSIVE] == 0 && MOX::player[other].traits[TRAIT_REPULSIVE] == 0;
    }

    int32_t Audience_Turns(int16_t player, int32_t other) {
        if (MOX::game_type != 0 && MOX::game_type != 1) return 0;
        const int32_t worst = diplomac::Find_Worst_Modifier(player, static_cast<int16_t>(other));
        return worst <= AUDIENCE_CLOSED ? (AUDIENCE_CLOSED - worst) / MODIFIER_STEP + 1 : 0;
    }

    bool Boxed_In(int16_t player) {
        bool unvisited = false;
        for (int32_t i = 0; i < MOX::NUM_STARS; ++i) {
            s_star_data& star = MOX::star[i];
            if (star.spectral_class == STAR_CLASS_BLACK_HOLE || (((star.visited | star.has_colony) >> (player & 0x1F)) & 1) != 0) continue;
            unvisited = true;
            if (SHIPMOVE::Star_In_Normal_Range_Of_Player(&star, player)) return false;
        }
        return unvisited;
    }

    bool In_Peace(int16_t player) {
        const s_player& me = MOX::player[player];
        for (int32_t i = 0; i < MOX::NUM_PLAYERS && i < MAX_PLAYERS; ++i) {
            if (i != player && me.contact[i] != 0 && MOX::player[i].eliminated == 0) return false;
        }
        return !Warships_Near_Colonies(player);
    }

    bool At_War(int16_t player) {
        const s_player& me = MOX::player[player];
        for (int32_t i = 0; i < MOX::NUM_PLAYERS && i < MAX_PLAYERS; ++i) {
            const int32_t treaty = me.treaty[i];
            if (i != player && me.contact[i] != 0 && MOX::player[i].eliminated == 0 && treaty >= 4 && treaty <= 6) return true;  // war
        }
        return false;
    }

    const s_ship_data* Queued_Warship(int16_t item) {
        const s_ship_data* ship = Queued_Ship(item);
        if (ship == nullptr || ship->d.ship_type != SHIP_TYPE_COMBAT) return nullptr;
        for (const s_ship_weapons& mount : ship->d.ship_weapon) {
            if (mount.type > 0 && mount.count > 0) return ship;
        }
        return nullptr;
    }

    int32_t Running_Costs(int16_t player) {
        int32_t costs = crises::Weariness_Cost(player);
        if (counterspy::Guarded(player)) costs += counterspy::guard_fee;
        costs += std::max<int32_t>(0, MOX::player[player].surplus_bc) * espionage::MODE_COST_PERCENT[espionage::Mode(player)] / 100;
        const world_events::s_entry* protection = world_events::Find(world_events::KIND_PROTECTION, player);
        if (protection != nullptr) costs += protection->value;
        return costs;
    }

    int32_t True_Income(int16_t player) {
        return MOX::player[player].surplus_bc - Running_Costs(player);
    }

    int32_t Trade_Income(const s_colony& colony) {
        const int32_t net = colony.production[ECON_INDUSTRY] - colony.maintenance[ECON_INDUSTRY];
        if (net <= 0 || colony.owner < 0 || colony.owner >= MAX_PLAYERS) return 0;
        const int32_t ratio = MOX::player[colony.owner].traits[TRAIT_FANTASTIC_TRADERS] == 0 ? COLCALC::trade_goods_ratio.normal
                                                                                             : COLCALC::trade_goods_ratio.fantastic_traders;
        return (net * ratio + 99) / 100;
    }

    bool Can_Spare_Trade(const s_colony& colony, int32_t turns) {
        return !Trades_(colony) || Treasury_Lasts_(colony.owner, True_Income(colony.owner) - Trade_Income(colony), turns);
    }

    s_treasury_fix Treasury_Fix(int16_t player) {
        const s_player& me = MOX::player[player];
        int32_t best = -1;
        int32_t best_gain = 0;
        int32_t gain = 0;
        for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
            const s_colony& colony = MOX::colony[i];
            const int16_t head = colony.producing[0];
            if (!Settled_(colony, player) || Trades_(colony) || Is_In_(FOOD_BUILDINGS, head) || Is_In_(Morale_Buildings_(colony), head)) continue;
            const int32_t trade = Trade_Income(colony);
            gain += trade;
            if (trade > best_gain) {
                best = i;
                best_gain = trade;
            }
        }
        const int32_t over = me.command_points_used - me.command_points;
        const bool scrap = over > 0 && !Warships_Near_Colonies(player);
        if (best >= 0 && (!scrap || True_Income(player) + gain >= 0)) {
            return {"bankrupt_trade", "colony", {{"star", Colony_Name_(MOX::colony[best])}, {"gain", Num_(best_gain)}},
                {{.kind = ORDER_BUILD_FIRST, .colony = best, .product = COLONY_PRODUCTION_TRADE_GOODS}}};
        }
        if (scrap) {
            return {"bankrupt_fleet", "fleet", {{"used", Num_(me.command_points_used)}, {"points", Num_(me.command_points)}, {"price", Num_(COMMAND_POINT_BC)}}, {}};
        }
        if (me.tax_rate < TAX_MAX) {
            return {"bankrupt_tax", "colony", {{"rate", Num_(me.tax_rate)}},
                {{.kind = ORDER_TAX, .count = std::min(TAX_MAX, me.tax_rate + TAX_STEP)}}};
        }
        return {};
    }

    int32_t Builder_Trade(int16_t player) {
        int32_t most = 0;
        for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
            const s_colony& colony = MOX::colony[i];
            if (Settled_(colony, player) && Trades_(colony)) most = std::max(most, Trade_Income(colony));
        }
        return most;
    }

    bool Fleet_Affordable(int16_t player, int32_t size, bool queued) {
        if (size < 0 || size >= SHIP_SIZE_COUNT) return true;
        const s_player& me = MOX::player[player];
        const int32_t over = std::max(0, me.command_points_used - me.command_points);
        const int32_t after = std::max(0, me.command_points_used + COLCALC::ship_command_points_usage[size] - me.command_points);
        const int32_t rise = COMMAND_POINT_BC * (after - over);
        return rise <= 0 || True_Income(player) - (queued ? 0 : Builder_Trade(player)) - rise >= 0 || Warships_Near_Colonies(player);
    }

    int32_t Treasury_Reserve(int16_t player) {
        const int32_t income = True_Income(player);
        if (income < 0) return RESERVE_BC + RESERVE_DEFICIT_TURNS * -income;
        return In_Peace(player) ? RESERVE_PEACE_BC : RESERVE_BC;
    }

    int32_t Queue_Ahead(s_colony& colony) {
        int32_t ahead = 0;
        for (const int16_t item : colony.producing) {
            if (item == COLONY_PRODUCTION_NONE || item == COLONY_PRODUCTION_TRADE_GOODS || item == COLONY_PRODUCTION_HOUSING) continue;
            ahead += std::max(0, COLCALC::Colony_Product_Cost(&colony, item));
        }
        return std::max(0, ahead - colony.production_spent - colony.bought_outright);
    }

    int32_t Settler_Ships(int16_t player, int16_t product, int8_t ship_type) {
        constexpr int8_t SHIP_STATUS_FIRST_NOT_ALIVE = 5;  // as mentat.cpp and news.cpp; a queued ship is 6
        int32_t count = 0;
        for (int32_t i = 0; i < MOX::NUM_SHIPS; ++i) {
            const s_ship_data& ship = MOX::ship[i];
            if (ship.owner == player && ship.status < SHIP_STATUS_FIRST_NOT_ALIVE && ship.d.ship_type == ship_type) ++count;
        }
        for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
            const s_colony& colony = MOX::colony[i];
            if (colony.owner != player) continue;
            for (const int16_t item : colony.producing) {
                const s_ship_data* ship = Queued_Ship(item);
                if (item == product || (ship != nullptr && ship->d.ship_type == ship_type)) ++count;
            }
        }
        return count;
    }

    int32_t Planets_Covered(int16_t player, int32_t free_sites) {
        int32_t bases = 0;
        for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
            const s_colony& colony = MOX::colony[i];
            if (colony.owner != player) continue;
            if (colony.buildings[BUILDING_COLONY_BASE] != 0) ++bases;  // built: it settles the planet at the turn
            for (const int16_t item : colony.producing) bases += item == BUILDING_COLONY_BASE ? 1 : 0;
        }
        const int32_t outposts = Settler_Ships(player, COLONY_PRODUCTION_OUTPOST_SHIP, SHIP_TYPE_OUTPOST);
        return Settler_Ships(player, COLONY_PRODUCTION_COLONY_SHIP, SHIP_TYPE_COLONY) + bases + std::max(0, outposts - free_sites);
    }

    namespace {
        // A settled colony of `player` at `star` can build a Colony Base now (COLCALC::Colony_Can_Build_Product: the
        // technology, a free planet of the regular type in its system, no base built and waiting).
        bool Base_System_(int16_t player, int32_t star) {
            for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                s_colony& colony = MOX::colony[i];
                if (Settled_(colony, player) && MOX::planet[colony.planet].star_index == star &&
                    COLCALC::Colony_Can_Build_Product(&colony, BUILDING_COLONY_BASE) == 1) {
                    return true;
                }
            }
            return false;
        }
    } // namespace

    int32_t Outpost_Planet_Target(int16_t player, int32_t x, int32_t y, bool skip_base_systems, int32_t skip, int32_t* opens) {
        if (opens != nullptr) *opens = 0;
        if (player < 0 || player >= MAX_PLAYERS || MOX::player == nullptr) return -1;
        std::vector<int32_t> unreached;  // the unexplored stars out of the ships' normal range now
        for (int32_t s = 0; s < MOX::NUM_STARS && s < MAX_STARS; ++s) {
            s_star_data& star = MOX::star[s];
            if (star.spectral_class == STAR_CLASS_BLACK_HOLE || (((star.visited | star.has_colony) >> (player & 0x1F)) & 1) != 0) continue;
            if (!SHIPMOVE::Star_In_Normal_Range_Of_Player(&star, player)) unreached.push_back(s);
        }
        const int64_t range = static_cast<int64_t>(MOX::player[player].ship_range) * 30;
        const game::s_view world = legacy_world::World();
        struct s_candidate {
            int32_t planet;
            int32_t opens;
            int64_t sq;
        };
        std::vector<s_candidate> candidates;
        for (int32_t p = 0; p < world.Planet_Count(); ++p) {
            if (!advisor::Free_World_In_Reach(&world, static_cast<uint8_t>(player), p, false)) continue;
            const int16_t at = MOX::planet[p].star_index;
            if (skip_base_systems && Base_System_(player, at)) continue;
            s_star_data& from = MOX::star[at];
            int32_t count = 0;
            for (const int32_t t : unreached) {
                if (struct_::Test_Bit_Field(from.black_hole_blocks, static_cast<uint16_t>(t)) != 0) continue;
                const int64_t dx = static_cast<int64_t>(MOX::star[t].x) - from.x;
                const int64_t dy = static_cast<int64_t>(MOX::star[t].y) - from.y;
                if (dx * dx + dy * dy <= range * range) ++count;
            }
            const int64_t dx = static_cast<int64_t>(from.x) - x;
            const int64_t dy = static_cast<int64_t>(from.y) - y;
            candidates.push_back({p, count, dx * dx + dy * dy});
        }
        std::sort(candidates.begin(), candidates.end(), [](const s_candidate& a, const s_candidate& b) {
            if (a.opens != b.opens) return a.opens > b.opens;
            if (a.sq != b.sq) return a.sq < b.sq;
            return a.planet < b.planet;
        });
        const size_t pick = static_cast<size_t>(std::max(0, skip));
        if (pick >= candidates.size()) return -1;
        if (opens != nullptr) *opens = candidates[pick].opens;
        return candidates[pick].planet;
    }

    std::string Product_Name(int16_t player, int16_t product) {
        const auto design_name = [](const s_ship_design& d) { return std::string(d.name, strnlen(d.name, sizeof(d.name))); };
        if (COLBLDG::Colony_Production_Is_Building(product)) return Building_Name_(product);
        if (COLBLDG::Colony_Production_Is_Ship_Design(product)) {
            const int32_t index = COLBLDG::Colony_Production_Ship_Design_Index(product);
            const s_player& me = MOX::player[player];
            if (index >= 0 && index < static_cast<int32_t>(std::size(me.ship_designs))) return design_name(me.ship_designs[index]);
        }
        if (const s_ship_data* ship = Queued_Ship(product)) {
            if (ship->d.ship_type == SHIP_TYPE_COLONY) return texts::Get("mentat.item.colony_ship");
            if (ship->d.ship_type == SHIP_TYPE_OUTPOST) return texts::Get("mentat.item.outpost_ship");
            return design_name(ship->d);
        }
        switch (product) {
            case COLONY_PRODUCTION_COLONY_SHIP: return texts::Get("mentat.item.colony_ship");
            case COLONY_PRODUCTION_OUTPOST_SHIP: return texts::Get("mentat.item.outpost_ship");
            case COLONY_PRODUCTION_TRANSPORT_SHIP: return texts::Get("mentat.item.transport");
            case COLONY_PRODUCTION_FREIGHTERS: return texts::Get("mentat.item.freighters");
            case COLONY_PRODUCTION_SPY: return texts::Get("mentat.item.spy");
            case COLONY_PRODUCTION_TRADE_GOODS:
            case COLONY_PRODUCTION_AI_TRADE_GOODS: return texts::Get("mentat.item.trade_goods");
            case COLONY_PRODUCTION_HOUSING: return texts::Get("mentat.item.housing");
            default: return texts::Get("mentat.item.other");
        }
    }

    s_food_fix Food_Fix(int16_t player, int32_t colony, int32_t deficit) {
        const s_colony& hungry = MOX::colony[colony];
        s_food_fix fix;
        fix.args = {{"star", Colony_Name_(hungry)}, {"deficit", Num_(deficit)}};
        // Its own farms can feed it. A colony where everyone farms already is fed as barren land is (the first automatic games,
        // 24.12.2026: a colony of one farmer was told turn after turn to put one more colonist on the farms).
        if (Can_Grow_More_(hungry, player)) {
            const int32_t hands = std::max(1, Hands_To_Move_(hungry, deficit, true));
            fix.args.emplace_back("hands", Num_(hands));
            fix.orders = {{.kind = ORDER_FARMERS, .colony = colony, .count = hands}};
            return fix;
        }
        const s_player& me = MOX::player[player];
        // The richest land where someone does not farm yet; with none, the richest land.
        int32_t farm = -1, farm_food = 0;
        bool farm_hands = false;
        if (me.surplus_food < 0) {
            for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                if (i == colony || !Settled_(MOX::colony[i], player)) continue;
                const int32_t food = COLCALC::Colony_Food2_Per_Farmer(&MOX::colony[i], player, nullptr);
                const bool hands = Could_Farm_(MOX::colony[i]) > 0;
                if (food > 0 && (hands != farm_hands ? hands : food > farm_food)) {
                    farm = i;
                    farm_food = food;
                    farm_hands = hands;
                }
            }
        }
        // For all the hungry colonies at once, not this one alone (the Darlok game on turn 241: two colonies a unit short each, one
        // free freighter; the farmer was moved as told, and a turn later a freighter was missing).
        const int32_t carry = std::max(deficit, Food_To_Carry_(player));
        const int32_t spare = Free_Freighters_(me);
        const bool freighters = spare < carry;
        fix.shared = true;
        // Freighters already at the head of a queue that builds: when they come and their price now, not a second order.
        // Bought this turn (bought_outright), they come at the turn's end and cost nothing more (the author's game on
        // turn 9: bought, and the advice still offered them for 100 BC in 12 turns).
        int32_t order = -1, order_turns = 0, order_price = 0;
        bool order_bought = false;
        for (int32_t i = 0; freighters && i < MOX::NUM_COLONIES && order < 0; ++i) {
            s_colony& builder = MOX::colony[i];
            if (!Settled_(builder, player) || builder.producing[0] != COLONY_PRODUCTION_FREIGHTERS) continue;
            if (builder.bought_outright != 0) {
                order = i;
                order_bought = true;
                break;
            }
            const int32_t net = builder.production[ECON_INDUSTRY] - builder.maintenance[ECON_INDUSTRY];
            if (net <= 0) continue;
            const int32_t left = std::max(0, COLCALC::Colony_Product_Cost(&builder, COLONY_PRODUCTION_FREIGHTERS) - builder.production_spent);
            order = i;
            order_turns = std::max(1, (left + net - 1) / net);
            order_price = COLCALC::Colony_Cost_To_Buy_Given_Product(&builder, COLONY_PRODUCTION_FREIGHTERS, builder.production_spent);
        }
        // None at the head of a queue: the colony that brings them out first from the head of its queue (hunger does not wait
        // behind the queue; the author's game on turn 190: "build freighters", and not where).
        // Where a purchase is advised (Best_Buy), they go right after it, a turn later: at the head they would push out what is
        // bought (the Darlok game on turn 237: freighters first at Nazin III, and buy the factory there).
        const int32_t buying = freighters && order < 0 ? Best_Buy(player).colony : -1;
        int32_t yard = -1, yard_turns = 0;
        bool yard_after = false;  // behind what is bought there, or what the mentat advises to buy
        for (int32_t i = 0; freighters && order < 0 && i < MOX::NUM_COLONIES; ++i) {
            s_colony& builder = MOX::colony[i];
            const int32_t net = builder.production[ECON_INDUSTRY] - builder.maintenance[ECON_INDUSTRY];
            if (!Settled_(builder, player) || net <= 0 || COLCALC::Colony_Can_Build_Product(&builder, COLONY_PRODUCTION_FREIGHTERS) != 1) continue;
            const bool after = i == buying || builder.bought_outright != 0;
            const int32_t turns = std::max(1, (COLCALC::Colony_Product_Cost(&builder, COLONY_PRODUCTION_FREIGHTERS) + net - 1) / net) + (after ? 1 : 0);
            if (yard >= 0 && turns >= yard_turns) continue;
            yard = i;
            yard_turns = turns;
            yard_after = after;
        }
        // Its own food building at the head of its queue covers the shortage, and freighters are not there far sooner: that
        // building, its turns and price (a new game of 24.12.2026: the farm queued as told, 10 turns, and the next line asked
        // for freighters in the other colony, 9 turns, in place of its own farm).
        s_colony& mine = MOX::colony[colony];
        const int16_t own = mine.producing[0];
        const int32_t makes = own == BUILDING_HYDROPONIC_FARM      ? COLCALC::food_colony_bonus.hydroponic_farms
                              : own == BUILDING_SUBTERRANEAN_FARMS ? COLCALC::food_colony_bonus.subterranean_farms
                                                                   : 0;
        if (freighters && !order_bought && makes >= deficit) {
            if (mine.bought_outright != 0) {
                fix.name = "food_own_bought";
                fix.shared = false;
                fix.args.emplace_back("building", Building_Name_(own));
                return fix;
            }
            const int32_t net = mine.production[ECON_INDUSTRY] - mine.maintenance[ECON_INDUSTRY];
            const int32_t left = std::max(0, COLCALC::Colony_Product_Cost(&mine, own) - mine.production_spent);
            const int32_t own_turns = net > 0 ? std::max(1, (left + net - 1) / net) : INT32_MAX;
            const int32_t fleet_turns = order >= 0 ? order_turns : yard >= 0 ? yard_turns : INT32_MAX / 2;
            if (net > 0 && own_turns <= 2 * fleet_turns) {
                fix.name = "food_own_ordered";
                fix.shared = false;
                fix.args.emplace_back("building", Building_Name_(own));
                fix.args.emplace_back("turns", Num_(own_turns));
                fix.args.emplace_back("price", Num_(COLCALC::Colony_Cost_To_Buy_Given_Product(&mine, own, mine.production_spent)));
                return fix;
            }
        }
        if (farm >= 0) {
            fix.name = order >= 0 ? (order_bought ? "food_elsewhere_bought" : "food_elsewhere_ordered")
                                  : yard >= 0 ? (yard_after ? "food_elsewhere_freighters_after" : "food_elsewhere_freighters_at")
                                  : (freighters ? "food_elsewhere_freighters" : "food_elsewhere");
            fix.args.emplace_back("farm", Colony_Name_(MOX::colony[farm]));
            fix.args.emplace_back("cause", texts::Get(COLCALC::Colony_Food2_Per_Farmer(&hungry, player, nullptr) > 0
                ? "mentat.advice.economy.cause_hands" : "mentat.advice.economy.cause_barren"));
            const int32_t grow = std::min<int32_t>(carry, -me.surplus_food);
            const int32_t hands = std::max(1, Hands_To_Move_(MOX::colony[farm], grow, true));
            fix.args.emplace_back("hands", Num_(hands));
            fix.orders.push_back({.kind = ORDER_FARMERS, .colony = farm, .count = hands});
        } else if (order >= 0) {
            fix.name = order_bought ? "food_bought" : "food_ordered";
        } else if (freighters) {
            fix.name = yard < 0 ? "food_freighters" : yard_after ? "food_freighters_after" : "food_freighters_at";
        }
        if (order >= 0) {
            fix.args.emplace_back("builder", Colony_Name_(MOX::colony[order]));
            if (!order_bought) {
                fix.args.emplace_back("turns", Num_(order_turns));
                fix.args.emplace_back("price", Num_(order_price));
            }
        } else if (freighters) {
            fix.args.emplace_back("free", Num_(std::max(0, spare)));
            fix.yard = yard;
            if (yard >= 0) {
                fix.args.emplace_back("builder", Colony_Name_(MOX::colony[yard]));
                fix.args.emplace_back("turns", Num_(yard_turns));
                if (yard_after) fix.args.emplace_back("item", Product_Name(player, MOX::colony[yard].producing[0]));
                fix.orders.push_back({.kind = yard_after ? ORDER_BUILD_AFTER : ORDER_BUILD_FIRST, .colony = yard, .product = COLONY_PRODUCTION_FREIGHTERS});
            }
        }
        return fix;
    }

    namespace {
        // Freighters are wanted now: none is free while they carry food, or a colony goes short of more than the free ones
        // could bring.
        bool Freighters_Short_(int16_t player) {
            const s_player& me = MOX::player[player];
            const int32_t spare = Free_Freighters_(me);
            if (me.food_freighted > 0 && spare <= 0) return true;
            for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                const s_colony& colony = MOX::colony[i];
                if (!Settled_(colony, player)) continue;
                const int32_t unmet = colony.maintenance[ECON_FOOD] - colony.production[ECON_FOOD] - colony.imports[ECON_FOOD];
                if (unmet > 0 && spare < unmet) return true;
            }
            return false;
        }
    } // namespace

    s_buy Best_Buy(int16_t player) {
        s_buy best;
        if (player < 0 || player >= MAX_PLAYERS || MOX::player == nullptr) return best;
        const s_player& me = MOX::player[player];
        const int32_t reserve = Treasury_Reserve(player);
        const bool war = At_War(player);
        int32_t best_rank = -1;
        for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
            s_colony& colony = MOX::colony[i];
            // Under a blockade nothing can be bought (BUILD_QUEUE Buy, COLONY::Colony_Can_Buy_Product_0).
            if (!Settled_(colony, player) || colony.bought_outright != 0 || COLCALC::Colony_Is_Blockaded(&colony)) continue;
            const int16_t item = colony.producing[0];
            const s_ship_data* ship = Queued_Warship(item);
            const bool warship = war && ship != nullptr && Fleet_Affordable(player, ship->d.size, true);
            const bool key = COLBLDG::Colony_Production_Is_Building(item)
                ? (Is_In_(FOOD_BUILDINGS, item) || Is_In_(PRODUCTION_BUILDINGS, item) || Is_In_(Morale_Buildings_(colony), item) ||
                      Is_In_(POLLUTION_BUILDINGS, item) || Is_In_(RESEARCH_BUILDINGS, item) || Is_In_(GROWTH_FULL_BUILDINGS, item) ||
                      Is_In_(GROWTH_ROOM_BUILDINGS, item) || item == BUILDING_COLONY_BASE ||
                      (item == BUILDING_STAR_BASE && me.command_points_used > me.command_points))
                : warship || Settler_Type_(item) >= 0 || (item == COLONY_PRODUCTION_FREIGHTERS && Freighters_Short_(player));
            if (!key) continue;
            // Finished at the turn's end by the colony's own industry: nothing to buy (the author's game on turn 121: freighters
            // with 2 production left, offered for 4 BC).
            const int32_t net = colony.production[ECON_INDUSTRY] - colony.maintenance[ECON_INDUSTRY];
            if (net > 0 && colony.production_spent + net >= COLCALC::Colony_Product_Cost(&colony, item)) continue;
            const int32_t price = COLCALC::Colony_Cost_To_Buy_Given_Product(&colony, item, colony.production_spent);
            if (price <= 0 || price > BUY_CHEAP_BC || me.bc - price < reserve) continue;
            // A warship at war, then the food of a colony that starves now, then the lowest price (a new game of 24.12.2026:
            // farms at one price in two colonies, and the fed one was named; without freighters its food stays there).
            const bool feeds = Is_In_(FOOD_BUILDINGS, item) && COLBLDG::Colony_Production_Is_Building(item) &&
                               colony.maintenance[ECON_FOOD] - colony.production[ECON_FOOD] - colony.imports[ECON_FOOD] > 0;
            const int32_t rank = warship ? 2 : feeds ? 1 : 0;
            if (best.colony < 0 || (rank != best_rank ? rank > best_rank : price < best.price)) {
                best_rank = rank;
                best.colony = i;
                best.price = price;
            }
        }
        return best;
    }

    void Economy_Advice(int16_t player, int32_t free_planets, int32_t free_sites, int32_t research_focus, std::vector<s_advice>* out) {
        if (out == nullptr || player < 0 || player >= MAX_PLAYERS || MOX::player == nullptr) return;
        const s_player& me = MOX::player[player];
        const int32_t reserve = Treasury_Reserve(player);

        int32_t starving = -1, starving_deficit = 0;       // the colony with the deepest food shortage
        int32_t surplus = -1, surplus_food = 0;            // the colony with the biggest spare food and little industry
        int32_t idle = -1, idle_count = 0;                 // colonies with an empty build queue
        int32_t builder = -1, builder_net = 0, builder_turns = 0;  // the best colony for a production building
        int32_t polluted = -1, polluted_value = 0;
        int32_t gloomy = -1, gloomy_morale = 0;

        for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
            s_colony& colony = MOX::colony[i];
            if (!Settled_(colony, player)) continue;
            const int32_t made = colony.production[ECON_FOOD];
            const int32_t eats = colony.maintenance[ECON_FOOD];
            // Imports are positive for a colony fed from outside and negative for one that feeds others: what stays unmet is
            // the shortage the colony will starve on.
            const int32_t unmet = eats - made - colony.imports[ECON_FOOD];
            if (unmet > starving_deficit) {
                starving = i;
                starving_deficit = unmet;
            }
            const int32_t spare = made - eats;
            const int32_t industry = colony.production[ECON_INDUSTRY];
            if (spare >= FOOD_SURPLUS_MIN && industry < spare && me.surplus_food >= FOOD_SURPLUS_MIN && spare > surplus_food) {
                surplus = i;
                surplus_food = spare;
            }
            if (colony.producing[0] == COLONY_PRODUCTION_NONE && industry > 0) {
                if (idle < 0) idle = i;
                ++idle_count;
            }
            const int32_t net = industry - colony.maintenance[ECON_INDUSTRY];
            if (net > 0 && net > builder_net) {
                const int16_t building = First_Buildable_(&colony, PRODUCTION_BUILDINGS);
                if (building >= 0) {
                    const int32_t cost = COLCALC::Colony_Product_Cost(&colony, building);
                    const int32_t turns = (cost + net - 1) / net;
                    if (cost > 0 && turns <= PRODUCTION_TURNS && Can_Spare_Trade(colony, turns)) {
                        builder = i;
                        builder_net = net;
                        builder_turns = turns;
                    }
                }
            }
            if (colony.pollution > POLLUTION_MIN && colony.pollution > polluted_value &&
                First_Buildable_(&colony, POLLUTION_BUILDINGS) >= 0) {
                polluted = i;
                polluted_value = colony.pollution;
            }
            if (colony.morale <= MORALE_LOW && colony.morale < gloomy_morale) {
                bool queued = false;
                const int16_t building = Candidate_(&colony, Morale_Buildings_(colony), &queued);
                if (building >= 0 && !queued) {
                    gloomy = i;
                    gloomy_morale = colony.morale;
                }
            }
        }
        // Buying: the item at the head of a queue, a key one, cheap, paid without touching the reserve (Best_Buy).
        const s_buy buy_pick = Best_Buy(player);
        const int32_t buy = buy_pick.colony;
        const int32_t buy_price = buy_pick.price;

        // Food.
        int32_t yard = -1;  // told to build freighters: not idle
        if (starving >= 0) {
            s_colony& colony = MOX::colony[starving];
            const int16_t building = First_Buildable_(&colony, FOOD_BUILDINGS);
            const t_args why = {{"star", Colony_Name_(colony)}, {"production", Num_(colony.production[ECON_FOOD])},
                {"need", Num_(colony.maintenance[ECON_FOOD])}, {"deficit", Num_(starving_deficit)}};
            if (building >= 0 && !Farmers_Feed_Now_(player, starving, starving_deficit)) {
                Add_(out, ADVICE_ECON_FOOD, 1, "colony", "food_build",
                    {{"star", Colony_Name_(colony)}, {"deficit", Num_(starving_deficit)}, {"building", Building_Name_(building)}}, why, "food");
            } else {
                s_food_fix fix = Food_Fix(player, starving, starving_deficit);
                yard = fix.yard;
                Add_(out, ADVICE_ECON_FOOD, 1, "colony", fix.name, std::move(fix.args), why, "food");
            }
        }
        // Research that is not set.
        const int32_t rp = me.research_produced == 0x7FFF ? 0 : me.research_produced;
        if (me.current_research_field == 0 && rp > 0) {
            Add_(out, ADVICE_ECON_NO_RESEARCH, 1, "science", "no_research", {}, {{"rp", Num_(rp)}});
        }
        if (idle >= 0 && !(idle == yard && idle_count == 1)) {
            const s_colony& colony = MOX::colony[idle];
            Add_(out, ADVICE_ECON_IDLE, 1, "colony", "idle", {{"star", Colony_Name_(colony)}, {"count", Num_(idle_count)}},
                {{"star", Colony_Name_(colony)}, {"industry", Num_(colony.production[ECON_INDUSTRY])}});
        }
        if (gloomy >= 0) {
            s_colony& colony = MOX::colony[gloomy];
            const int16_t building = First_Buildable_(&colony, Morale_Buildings_(colony));
            Add_(out, ADVICE_ECON_MORALE, 1, "colony", "morale",
                {{"star", Colony_Name_(colony)}, {"morale", Num_(gloomy_morale * 5)}, {"building", Building_Name_(building)}},
                {{"star", Colony_Name_(colony)}, {"morale", Num_(gloomy_morale * 5)}});
        }
        if (polluted >= 0) {
            s_colony& colony = MOX::colony[polluted];
            const int16_t building = First_Buildable_(&colony, POLLUTION_BUILDINGS);
            Add_(out, ADVICE_ECON_POLLUTION, 1, "colony", "pollution",
                {{"star", Colony_Name_(colony)}, {"pollution", Num_(polluted_value)}, {"building", Building_Name_(building)}},
                {{"star", Colony_Name_(colony)}, {"pollution", Num_(polluted_value)}});
        }
        // As many farmers as leave the empire FOOD_KEEP to spare ("some of the farmers", the Darlok game on turn 240: 5 food to
        // spare and ten farmers of 3 food each; half of them moved is a famine).
        const int32_t movable = surplus >= 0 ? Hands_To_Move_(MOX::colony[surplus], std::min<int32_t>(surplus_food, me.surplus_food) - FOOD_KEEP, false) : 0;
        if (movable > 0) {
            const s_colony& colony = MOX::colony[surplus];
            Add_(out, ADVICE_ECON_FOOD_SURPLUS, 2, "colony", "food_surplus",
                {{"star", Colony_Name_(colony)}, {"surplus", Num_(surplus_food)}, {"hands", Num_(movable)}},
                {{"star", Colony_Name_(colony)}, {"production", Num_(colony.production[ECON_FOOD])}, {"need", Num_(colony.maintenance[ECON_FOOD])},
                    {"empire", Num_(me.surplus_food)}, {"industry", Num_(colony.production[ECON_INDUSTRY])}},
                nullptr, {{.kind = ORDER_WORKERS, .colony = surplus, .count = movable}});
        }
        if (builder >= 0) {
            s_colony& colony = MOX::colony[builder];
            const int16_t building = First_Buildable_(&colony, PRODUCTION_BUILDINGS);
            Add_(out, ADVICE_ECON_BUILD, 2, "colony", "build_production",
                {{"star", Colony_Name_(colony)}, {"building", Building_Name_(building)}, {"turns", Num_(builder_turns)}},
                {{"building", Building_Name_(building)}, {"cost", Num_(COLCALC::Colony_Product_Cost(&colony, building))}, {"net", Num_(builder_net)}});
        }
        if (buy >= 0) {
            const s_colony& colony = MOX::colony[buy];
            const int16_t item = colony.producing[0];
            const std::string name = Product_Name(player, item);
            // What the purchase gains: the turns the colony's own industry would take, or that it would never finish.
            const int32_t net = colony.production[ECON_INDUSTRY] - colony.maintenance[ECON_INDUSTRY];
            const int32_t rest = COLCALC::Colony_Product_Cost(&MOX::colony[buy], item) - colony.production_spent;
            const int32_t turns = net > 0 ? (std::max(0, rest) + net - 1) / net : 0;
            Add_(out, ADVICE_ECON_BUY, 2, "colony", "buy", {{"star", Colony_Name_(colony)}, {"item", name}, {"price", Num_(buy_price)}},
                {{"price", Num_(buy_price)}, {"bc", Num_(me.bc)}, {"left", Num_(me.bc - buy_price)}, {"reserve", Num_(reserve)},
                    {"turns", Num_(turns)}},
                net > 0 ? "buy" : "buy_stalled", {{.kind = ORDER_BUY, .colony = buy, .product = item, .count = buy_price}});
        }

        // Research: the field that opens the building the empire needs first (Building_Needs), or the field the science
        // screen offers on the way to it; nothing when the screen offers no way there yet.
        if (me.current_research_field != 0) {
            const std::vector<s_building_need> needs = Building_Needs(player);
            const auto first = std::find_if(needs.begin(), needs.end(), [](const s_building_need& need) { return need.field >= 0; });
            // A building of the economy under research is finished first; only hunger changes the research (the author's game on
            // turns 116-120: the Hydroponic Farm under way, and every other turn the list asked for the Automated Factory).
            const bool keep = Economy_Application(static_cast<uint8_t>(me.current_research_application)) &&
                              first != needs.end() && std::strcmp(first->why, "research_need_food") != 0;
            if (first != needs.end() && !keep && first->path != static_cast<uint8_t>(me.current_research_field)) {
                const int16_t building = first->building;
                const int32_t field = first->field;
                const int32_t path = first->path;
                const char* why = first->why;
                const int32_t why_colony = first->colony;
                const char* field_name = TECHDATA::technology_fields[field].name;
                t_args why_args = {{"field", field_name != nullptr ? field_name : "?"}, {"building", Building_Name_(building)}};
                if (why_colony >= 0) why_args.emplace_back("star", Colony_Name_(MOX::colony[why_colony]));
                if (path == field) {
                    Add_(out, ADVICE_ECON_RESEARCH, 2, "science", "research_need", why_args, why_args, why);
                } else {
                    const char* path_name = TECHDATA::technology_fields[path].name;
                    t_args args = why_args;
                    args.emplace_back("path", path_name != nullptr ? path_name : "?");
                    Add_(out, ADVICE_ECON_RESEARCH, 2, "science", "research_need_path", args, why_args, why);
                }
            }
        }

        // Expansion: settling ships idle in orbit with a place to go (the planets the human has explored, in its reach). The
        // line names the free world of a waiting ship's kind nearest to it (advisor::Free_World_In_Reach, the rule the
        // counts come from; the author's game on turn 22: an outpost ship waited at Nazin and no star was named). A world in
        // the system where the ship stands is settled from the fleet window (FLEETPOP outpost_btn_active,
        // colonize_btn_active): the turn-start dialog, once closed, is not shown again for that star
        // (star.ignore_colony_ships; the author's game on turn 47: the ship stood at Galos and the line said "send"). With no
        // outpost site in reach an outpost ship holds a free planet, the one that brings the most unexplored stars within
        // range (Outpost_Planet_Target; the author's decision of 17.12.2026), and the line says how many.
        int32_t waiting = 0;
        int32_t nearest = -1;
        int32_t nearest_ship = -1;
        int32_t nearest_opens = 0;
        int64_t nearest_sq = 0;
        const game::s_view world = legacy_world::World();
        const auto consider = [&](int32_t planet, int32_t ship_index, int32_t opens) {  // more stars opened first, then nearer
            const s_star_data& star = MOX::star[MOX::planet[planet].star_index];
            const int64_t dx = static_cast<int64_t>(star.x) - MOX::ship[ship_index].x;
            const int64_t dy = static_cast<int64_t>(star.y) - MOX::ship[ship_index].y;
            if (nearest < 0 || opens > nearest_opens || (opens == nearest_opens && dx * dx + dy * dy < nearest_sq)) {
                nearest = planet;
                nearest_ship = ship_index;
                nearest_opens = opens;
                nearest_sq = dx * dx + dy * dy;
            }
        };
        for (int32_t i = 0; i < MOX::NUM_SHIPS; ++i) {
            const s_ship_data& ship = MOX::ship[i];
            if (ship.owner != player || ship.status != 0) continue;
            const bool outpost = ship.d.ship_type == SHIP_TYPE_OUTPOST && free_sites > 0;
            const bool outpost_planet = ship.d.ship_type == SHIP_TYPE_OUTPOST && free_sites <= 0 && free_planets > 0;
            if (!outpost && !outpost_planet && !(ship.d.ship_type == SHIP_TYPE_COLONY && free_planets > 0)) continue;
            ++waiting;
            if (outpost_planet) {
                // Not a planet a Colony Base can take (the base settles its own system with a colony, an outpost ship holds
                // a planet of another; the author's game on turn 67: the outpost ship bought for Galos I was sent to Nazin
                // II, the planet of the base queued at Nazin I); one there only when no other is left.
                int32_t opens = 0;
                int32_t planet = Outpost_Planet_Target(player, ship.x, ship.y, true, 0, &opens);
                if (planet < 0) planet = Outpost_Planet_Target(player, ship.x, ship.y, false, 0, &opens);
                if (planet >= 0) consider(planet, i, opens);
                continue;
            }
            for (int32_t p = 0; p < world.Planet_Count(); ++p) {
                if (advisor::Free_World_In_Reach(&world, static_cast<uint8_t>(player), p, outpost)) consider(p, i, 0);
            }
        }
        if (waiting > 0) {
            t_args args = {{"count", Num_(waiting)}};
            if (nearest >= 0) args.emplace_back("world", Planet_Name(nearest));
            const char* key = nearest >= 0 ? (nearest_opens > 0 ? "expand_to_opens" : "expand_to") : "expand";
            if (nearest >= 0 && MOX::planet[nearest].star_index == MOX::ship[nearest_ship].location) {
                key = MOX::ship[nearest_ship].d.ship_type == SHIP_TYPE_OUTPOST ? "expand_here_outpost" : "expand_here_colony";
                args.emplace_back("star", Star_Name(MOX::ship[nearest_ship].location));
            } else if (nearest_opens > 0) {
                args.emplace_back("stars", Num_(nearest_opens));
            }
            Add_(out, ADVICE_ECON_EXPAND, 2, "fleet", key, std::move(args),
                {{"planets", Num_(free_planets)}, {"sites", Num_(free_sites)}}, "expand");
        }

        // Exploration: in peace, ships idle in orbit while an unexplored star lies within the empire's reach (the author's
        // game on turn 25: 5 of 99 stars explored, no scout left, two frigates waiting at Nazin and nothing said). With an
        // empire met or a foreign warship near a colony the ships may be needed at home: no line. A star a ship of the
        // human already flies to is no target. The line says where the unexplored star nearest to a waiting ship lies from
        // the ship's star, in parsecs and a compass point: the map shows an unexplored star with no name.
        if (In_Peace(player)) {
            bool heading[MAX_STARS] = {};
            std::vector<const s_ship_data*> idle;
            for (int32_t i = 0; i < MOX::NUM_SHIPS; ++i) {
                s_ship_data& ship = MOX::ship[i];
                if (ship.owner != player || ship.d.ship_type != SHIP_TYPE_COMBAT) continue;
                if (ship.status == 0 && ship.location >= 0 && ship.location < MAX_STARS) {  // in orbit at a star
                    idle.push_back(&ship);
                } else if (ship.status == 1 || ship.status == 2) {  // on its way (shipmove Make_Ships_Move_To)
                    const int16_t to = SHIPMOVE::Ship_Destination_Star(&ship);
                    if (to >= 0 && to < MAX_STARS) heading[to] = true;
                }
            }
            int32_t explored = 0;
            int32_t unexplored = 0;
            int32_t target = -1;
            int32_t from = -1;
            int64_t target_sq = 0;
            for (int32_t s = 0; s < MOX::NUM_STARS && s < MAX_STARS && !idle.empty(); ++s) {
                s_star_data& star = MOX::star[s];
                if (((star.visited >> (player & 0x1F)) & 1) != 0) {
                    ++explored;
                    continue;
                }
                if (heading[s] || star.spectral_class == STAR_CLASS_BLACK_HOLE || !SHIPMOVE::Star_In_Normal_Range_Of_Player(&star, player)) {
                    continue;
                }
                ++unexplored;
                for (const s_ship_data* ship : idle) {
                    const int64_t dx = static_cast<int64_t>(star.x) - ship->x;
                    const int64_t dy = static_cast<int64_t>(star.y) - ship->y;
                    if (target < 0 || dx * dx + dy * dy < target_sq) {
                        target = s;
                        from = ship->location;
                        target_sq = dx * dx + dy * dy;
                    }
                }
            }
            if (target >= 0) {
                const s_star_data& start = MOX::star[from];
                const s_star_data& goal = MOX::star[target];
                const std::string direction = std::string("mentat.direction.") + Direction_(goal.x - start.x, goal.y - start.y);
                Add_(out, ADVICE_ECON_EXPLORE, 2, "fleet", "explore",
                    {{"count", Num_(static_cast<int32_t>(idle.size()))}, {"stars", Num_(unexplored)},
                        {"parsecs", Num_(GEO::Parsecs_Between_Points(start.x, start.y, goal.x, goal.y))},
                        {"direction", texts::Get(direction.c_str())}, {"from", Star_Name(from)}},
                    {{"explored", Num_(explored)}, {"total", Num_(MOX::NUM_STARS)}});
            }
        }

        // The advisor's research focus, in words (propulsion has its own advice since M2).
        if (research_focus >= 0 && research_focus < advisor::RESEARCH_COUNT && research_focus != advisor::RESEARCH_KEEP &&
            research_focus != advisor::RESEARCH_BALANCED && research_focus != advisor::RESEARCH_PROPULSION) {
            Add_(out, ADVICE_ECON_FOCUS, 4, "science", "focus", {{"focus", Focus_Name_(research_focus)}}, {{"focus", Focus_Name_(research_focus)}});
        }
    }

    int32_t Best_Build_Turns(int16_t player, int16_t product) {
        int32_t best = -1;
        int32_t best_net = 0;
        for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
            const s_colony& colony = MOX::colony[i];
            if (!Settled_(colony, player)) continue;
            const int32_t net = colony.production[ECON_INDUSTRY] - colony.maintenance[ECON_INDUSTRY];
            if (net > best_net) {
                best = i;
                best_net = net;
            }
        }
        if (best < 0) return INT32_MAX;
        s_colony& builder = MOX::colony[best];
        const int32_t cost = COLCALC::Colony_Product_Cost(&builder, product);
        return (Queue_Ahead(builder) + std::max(0, cost) + best_net - 1) / best_net;
    }

    s_base_site Colony_Base_Site(int16_t player) {
        s_base_site best;
        int32_t best_net = 0;
        for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
            s_colony& colony = MOX::colony[i];
            if (!Settled_(colony, player)) continue;
            const int32_t net = colony.production[ECON_INDUSTRY] - colony.maintenance[ECON_INDUSTRY];
            if (net <= best_net || COLCALC::Colony_Can_Build_Product(&colony, BUILDING_COLONY_BASE) != 1) continue;
            const s_star_data& star = MOX::star[MOX::planet[colony.planet].star_index];
            int32_t free = 0;
            int32_t first = -1;
            int32_t queued = 0;
            for (int32_t orbit = 0; orbit < 5; ++orbit) {
                const int16_t p = star.planet_index[orbit];
                if (p < 0 || p >= MAX_PLANETS || MOX::planet[p].planet_type != PLANET_TYPE_PLANET) continue;
                const int16_t other = MOX::planet[p].colony_index;
                if (other < 0) {
                    if (first < 0) first = p;
                    ++free;
                } else if (MOX::colony[other].owner == player) {
                    for (const int16_t item : MOX::colony[other].producing) queued += item == BUILDING_COLONY_BASE ? 1 : 0;
                }
            }
            if (first < 0 || queued >= free) continue;
            const int32_t cost = std::max(0, COLCALC::Colony_Product_Cost(&colony, BUILDING_COLONY_BASE));
            if (!Can_Spare_Trade(colony, std::min((cost + net - 1) / net, SHIP_TURNS)) && !Warships_Near_Colonies(player)) continue;
            best.colony = i;
            best.planet = first;
            best.turns = (Queue_Ahead(colony) + cost + net - 1) / net;
            best_net = net;
        }
        return best;
    }

    std::vector<s_building_need> Building_Needs(int16_t player) {
        std::vector<s_building_need> needs;
        if (player < 0 || player >= MAX_PLAYERS || MOX::player == nullptr) return needs;
        const s_player& me = MOX::player[player];
        bool starving = me.surplus_food < 0;
        int32_t gloomy = -1;  // the gloomiest settled colony at or under MORALE_LOW that no known building helps
        bool industry = false;
        bool settled = false;
        for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
            const s_colony& colony = MOX::colony[i];
            if (!Settled_(colony, player)) continue;
            settled = true;
            if (colony.maintenance[ECON_FOOD] - colony.production[ECON_FOOD] - colony.imports[ECON_FOOD] > 0) starving = true;
            if (colony.morale <= MORALE_LOW && (gloomy < 0 || colony.morale < MOX::colony[gloomy].morale) &&
                !Any_Known_(me, Morale_Buildings_(colony))) {
                gloomy = i;
            }
            if (colony.production[ECON_INDUSTRY] - colony.maintenance[ECON_INDUSTRY] >= PRODUCTION_NEED) industry = true;
        }
        const auto add = [&needs, &me](const char* why, const auto& list) {
            s_building_need need;
            need.why = why;
            need.buildings.assign(std::begin(list), std::end(list));
            need.field = Field_For_(me, list, &need.building, &need.path);
            for (int32_t f = need.path, steps = 0; f > 0 && f < TECH_FIELD_COUNT && steps < TECH_FIELD_COUNT; ++steps) {
                need.cost += static_cast<int32_t>(TECHDATA::technology_fields[f].cost);
                if (f == need.field) break;
                f = TECHDATA::technology_fields[f].next_field_id;
            }
            needs.push_back(std::move(need));
        };
        const bool food = starving && !Any_Known_(me, FOOD_BUILDINGS);
        if (food) add("research_need_food", FOOD_BUILDINGS);
        if (settled && !Any_Known_(me, RESEARCH_BUILDINGS)) add("research_need_science", RESEARCH_BUILDINGS);
        if (industry && !Any_Known_(me, PRODUCTION_BUILDINGS)) add("research_need_production", PRODUCTION_BUILDINGS);
        if (gloomy >= 0) {
            add("research_need_morale", Morale_Buildings_(MOX::colony[gloomy]));
            needs.back().colony = gloomy;
        }
        std::stable_sort(needs.begin() + (food ? 1 : 0), needs.end(), [](const s_building_need& a, const s_building_need& b) {
            if ((a.field < 0) != (b.field < 0)) return b.field < 0;
            return a.cost < b.cost;
        });
        return needs;
    }

    bool Economy_Application(int16_t app) {
        const auto opens = [app](const auto& list) {
            return std::any_of(std::begin(list), std::end(list),
                [app](int16_t building) { return TECHDATA::buildings[building].tech_app == static_cast<uint16_t>(app); });
        };
        return app > 0 && (opens(FOOD_BUILDINGS) || opens(PRODUCTION_BUILDINGS) || opens(MORALE_BUILDINGS) || opens(POLLUTION_BUILDINGS) ||
                              opens(RESEARCH_BUILDINGS) || opens(GROWTH_FULL_BUILDINGS) || opens(GROWTH_ROOM_BUILDINGS) ||
                              opens(INCOME_BUILDINGS));
    }

    bool Food_Application(int16_t app) {
        return app > 0 && std::any_of(std::begin(FOOD_BUILDINGS), std::end(FOOD_BUILDINGS),
                              [app](int16_t building) { return TECHDATA::buildings[building].tech_app == static_cast<uint16_t>(app); });
    }

    int32_t Research_Path_Field(const s_player& me, int32_t field) {
        if (field <= 0 || field >= TECH_FIELD_COUNT) return -1;
        for (int32_t group = 1; group <= SCIENCE_GROUPS; ++group) {
            int32_t offered = -1;
            int32_t f = MOX::first_field_in_group[group];
            for (int32_t steps = 0; f > 0 && f < TECH_FIELD_COUNT && steps < TECH_FIELD_COUNT; ++steps) {
                if (offered < 0 && me.tech_fields[f] == RESEARCH_FRONTIER) offered = f;
                if (f == field) return offered;
                f = TECHDATA::technology_fields[f].next_field_id;
            }
        }
        return -1;
    }

    int32_t Colony_Max_Population(const s_colony& colony) {
        if (colony.planet < 0 || colony.planet >= MAX_PLANETS) return 0;
        return COLCALC::Planet_Max_Population_For_Player(&MOX::planet[colony.planet], colony.owner);
    }

    std::vector<s_colony_plan> Colony_Plans(int16_t player) {
        std::vector<s_colony_plan> plans;
        if (player < 0 || player >= MAX_PLAYERS || MOX::player == nullptr) return plans;
        int64_t research_sum = 0;
        int32_t settled = 0;
        for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
            const s_colony& colony = MOX::colony[i];
            if (!Settled_(colony, player)) continue;
            research_sum += std::max<int32_t>(0, colony.production[ECON_RESEARCH]);
            ++settled;
        }
        const int32_t average = settled > 0 ? static_cast<int32_t>(research_sum / settled) : 0;
        // No food to spare, a colony that still grows, and no food building on its way: the idle colony (nothing but trade
        // goods or housing in hand) with the most industry builds one before the hunger comes (the author's game on turn 130).
        int32_t farm = -1;
        if (MOX::player[player].surplus_food <= 0) {
            int32_t farm_net = 0;
            bool growing = false;
            bool coming = false;
            for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                s_colony& colony = MOX::colony[i];
                if (!Settled_(colony, player)) continue;
                growing = growing || colony.n_pops < Colony_Max_Population(colony);
                const int16_t building = Candidate_(&colony, FOOD_BUILDINGS, &coming);
                const int16_t head = colony.producing[0];
                const int32_t net = colony.production[ECON_INDUSTRY] - colony.maintenance[ECON_INDUSTRY];
                if (building < 0 || net <= farm_net || (head != COLONY_PRODUCTION_NONE && head != BUILDING_NO_BUILDING &&
                                                           head != COLONY_PRODUCTION_TRADE_GOODS && head != COLONY_PRODUCTION_HOUSING)) {
                    continue;
                }
                farm = i;
                farm_net = net;
            }
            if (!growing || coming) farm = -1;
        }

        for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
            s_colony& colony = MOX::colony[i];
            if (!Settled_(colony, player)) continue;
            s_colony_plan plan;
            plan.colony = i;
            plan.net = colony.production[ECON_INDUSTRY] - colony.maintenance[ECON_INDUSTRY];
            plan.average = average;
            const int32_t unmet = colony.maintenance[ECON_FOOD] - colony.production[ECON_FOOD] - colony.imports[ECON_FOOD];
            const int32_t research = colony.production[ECON_RESEARCH];
            const int32_t max_population = Colony_Max_Population(colony);
            const bool full = colony.n_pops >= max_population;
            const int16_t head = colony.producing[0];
            const bool empty = head == COLONY_PRODUCTION_NONE || head == BUILDING_NO_BUILDING;
            // Nothing but trade goods or housing to give up: a building may take as long as a ship (the author's game on turn
            // 108: the science went for the Research Laboratory, and at 20 turns no colony was told to build it).
            const bool idle = empty || head == COLONY_PRODUCTION_TRADE_GOODS || head == COLONY_PRODUCTION_HOUSING;

            // The needs in order: the first that applies and has a building to build, or is met by the queue, decides.
            bool decided = false;
            for (uint8_t need = NEED_FOOD; need < NEED_IDLE && !decided; ++need) {
                bool applies = false;
                bool queued = false;
                int16_t building = -1;
                int32_t max_turns = INT32_MAX;
                switch (need) {
                    case NEED_FOOD:
                        applies = unmet > 0 || i == farm;
                        if (unmet <= 0) max_turns = SHIP_TURNS;
                        if (applies) building = Candidate_(&colony, FOOD_BUILDINGS, &queued);
                        break;
                    case NEED_MORALE:
                        applies = colony.morale <= MORALE_LOW;
                        if (applies) building = Candidate_(&colony, Morale_Buildings_(colony), &queued);
                        break;
                    case NEED_POLLUTION:
                        applies = colony.pollution > POLLUTION_MIN;
                        if (applies) building = Candidate_(&colony, POLLUTION_BUILDINGS, &queued);
                        break;
                    case NEED_PRODUCTION:
                        applies = plan.net > 0;
                        max_turns = PRODUCTION_TURNS;
                        if (applies) building = Candidate_(&colony, PRODUCTION_BUILDINGS, &queued);
                        break;
                    case NEED_RESEARCH: {
                        // Where scientists work, and in a colony that only trades (the author's game on turn 161: two of
                        // them, and a laboratory's own 5 points against the empire's 13).
                        const bool scientists = research > 0 && research >= average;
                        applies = scientists || Trades_(colony);
                        max_turns = PLAN_TURNS;
                        if (applies) building = Candidate_(&colony, RESEARCH_BUILDINGS, &queued);
                        if (!scientists && building >= 0) {
                            plan.points = Own_Research_(building);
                            if (plan.points <= 0) building = -1;
                        }
                        break;
                    }
                    case NEED_INCOME:
                        applies = true;
                        max_turns = PLAN_TURNS;
                        building = Candidate_(&colony, INCOME_BUILDINGS, &queued);
                        if (building >= 0) {
                            plan.gain = Income_Gain_(colony, building);
                            if (plan.gain < INCOME_GAIN_BC) building = -1;
                        }
                        break;
                    default:  // NEED_GROWTH
                        applies = full || max_population - colony.n_pops >= GROWTH_ROOM;
                        max_turns = PLAN_TURNS;
                        if (applies) {
                            building = full ? Candidate_(&colony, GROWTH_FULL_BUILDINGS, &queued)
                                            : Candidate_(&colony, GROWTH_ROOM_BUILDINGS, &queued);
                        }
                        break;
                }
                if (!applies) continue;
                // A colony that starves now does not wait for a farm in its queue: the farmers, as in Economy_Advice (the
                // author's save at turn 0: Hydroponic Farms second in the queue, a colonist starved on the first turn).
                // Nor for one to be built where the farmers can feed it at once; the farm comes after, when no food is spare.
                if (need == NEED_FOOD && unmet > 0 && (queued || Farmers_Feed_Now_(player, i, unmet))) building = -1;
                if (queued && !(need == NEED_FOOD && unmet > 0)) {
                    decided = true;  // the queue meets the need: in order
                    break;
                }
                if (need == NEED_FOOD && (building < 0 || plan.net <= 0)) {
                    plan.need = NEED_FOOD;  // no food building to build here: the farmers (M4's rule)
                    plans.push_back(plan);
                    decided = true;
                    break;
                }
                if (building < 0 || plan.net <= 0) continue;
                const int32_t cost = COLCALC::Colony_Product_Cost(&colony, building);
                const int32_t turns = cost > 0 ? (cost + plan.net - 1) / plan.net : 0;
                if (cost <= 0 || turns > (idle ? std::max(max_turns, SHIP_TURNS) : max_turns)) continue;
                decided = true;
                if (!empty && Head_Rank_(colony) <= need) break;  // the head is as urgent: the queue is in order
                plan.need = need;
                plan.product = building;
                plan.cost = cost;
                plan.turns = turns;
                plan.first = !empty;
                // What is bought, or done in a turn or two, is not pushed out: the building goes behind it (a new game of
                // 24.12.2026, turn 87: the Pollution Processor at the head in place of Biospheres done next turn). Only hunger
                // does not wait.
                const int32_t head_turns = Head_Turns_(colony);
                if (!empty && (colony.bought_outright != 0 || (head_turns <= HEAD_DONE_TURNS && !(need == NEED_FOOD && unmet > 0)))) {
                    plan.first = false;
                    plan.turns += head_turns;
                }
                plan.reserve = need == NEED_FOOD && unmet <= 0;
                plans.push_back(plan);
            }
            if (!decided && empty && colony.production[ECON_INDUSTRY] > 0) {
                plan.need = NEED_IDLE;
                plan.product = COLONY_PRODUCTION_TRADE_GOODS;
                plans.push_back(plan);
            }
        }
        std::stable_sort(plans.begin(), plans.end(), [](const s_colony_plan& a, const s_colony_plan& b) {
            return a.need != b.need ? a.need < b.need : a.turns < b.turns;
        });
        // A building in place of trade takes the colony's BC for as long as it is built: one after another, the plans go on
        // while the treasury lasts (the author's game on turn 139: two factories at once, -8 BC a turn with 69 BC). Hunger
        // and unrest do not wait.
        std::vector<s_colony_plan> kept;
        std::vector<s_colony_plan> poor;
        int32_t income = True_Income(player);
        for (s_colony_plan& plan : plans) {
            const s_colony& colony = MOX::colony[plan.colony];
            const int32_t trade = plan.product >= 0 && Trades_(colony) ? Trade_Income(colony) : 0;
            const bool waits = plan.need > NEED_MORALE || plan.reserve;
            if (trade > 0 && waits && !Treasury_Lasts_(player, income - trade, plan.turns)) {
                if (plan.first) continue;  // it trades on
                plan.need = NEED_IDLE;
                plan.product = COLONY_PRODUCTION_TRADE_GOODS;
                plan.poor = true;
                poor.push_back(plan);
                continue;
            }
            income -= trade;
            kept.push_back(plan);
        }
        kept.insert(kept.end(), poor.begin(), poor.end());
        return kept;
    }

} // namespace mentat
