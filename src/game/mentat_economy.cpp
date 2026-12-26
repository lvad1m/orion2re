#include "pch.h"

#include "game/mentat_economy.h"
#include "game/texts.h"

#include "game/advisor_directive.h"
#include "game/advisor_view.h"
#include "game/aidata.h"
#include "game/aimove.h"
#include "game/colbldg.h"
#include "game/colcalc.h"
#include "game/counterspy.h"
#include "game/crises.h"
#include "game/diplomac.h"
#include "game/espionage.h"
#include "game/geo.h"
#include "game/legacy_world.h"
#include "game/mentat_computer.h"
#include "game/mox.h"
#include "game/pop.h"
#include "game/shipmove.h"
#include "game/struct.h"
#include "game/techdata.h"
#include "game/world_events.h"

#include <limits>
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
        constexpr int32_t TAX_MAX = 50;              // the highest tax rate of the game's popup, percent
        constexpr int32_t TAX_STEP = 10;             // ... and its step
        constexpr int32_t RESERVE_BC = 100;          // the treasury kept after a purchase or a hire
        constexpr int32_t RESERVE_PEACE_BC = 50;     // ... in peace (Treasury_Reserve)
        constexpr int32_t RESERVE_DEFICIT_TURNS = 5; // ... plus this many turns of a deficit, if the income is negative

        constexpr int16_t FOOD_BUILDINGS[] = {BUILDING_HYDROPONIC_FARM, BUILDING_SUBTERRANEAN_FARMS, BUILDING_SOIL_ENRICHMENT,
            BUILDING_WEATHER_CONTROLLER, BUILDING_FOOD_REPLICATORS};
        constexpr int16_t MORALE_BUILDINGS[] = {BUILDING_HOLO_SIMULATOR, BUILDING_PLEASURE_DOME};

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

        // The colony trades now: trade goods at the head of the queue, or an empty queue (COLCALC counts both alike).
        bool Trades_(const s_colony& colony) {
            const int16_t head = colony.producing[0];
            return head == COLONY_PRODUCTION_NONE || head == COLONY_PRODUCTION_TRADE_GOODS || head == COLONY_PRODUCTION_AI_TRADE_GOODS;
        }

        // `turns` of building at an income of `income` leave the treasury more than BANKRUPTCY_TURNS from empty.
        bool Treasury_Lasts_(int16_t player, int32_t income, int32_t turns) {
            return income >= 0 || MOX::player[player].bc + (turns + BANKRUPTCY_TURNS) * income >= 0;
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

    bool At_War_With(int16_t player, int32_t other) {
        const s_player& me = MOX::player[player];
        return other != player && me.contact[other] != 0 && MOX::player[other].eliminated == 0 && me.treaty[other] >= 4 && me.treaty[other] <= 6;
    }

    bool At_War(int16_t player) {
        for (int32_t i = 0; i < MOX::NUM_PLAYERS && i < MAX_PLAYERS; ++i) {
            if (At_War_With(player, i)) return true;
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
        return ahead - colony.production_spent - colony.bought_outright;
    }

    int32_t Queue_Turns(s_colony& colony, int32_t cost, bool at_head) {
        const int32_t net = colony.production[ECON_INDUSTRY] - colony.maintenance[ECON_INDUSTRY];
        if (net <= 0 || cost <= 0) return 0;
        const int32_t left = cost + (at_head ? -colony.production_spent : Queue_Ahead(colony));
        return std::max(1, (left + net - 1) / net);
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

    void Economy_Advice(int16_t player, int32_t free_planets, int32_t free_sites, const std::vector<s_fleet_plan>& scouts, std::vector<s_advice>* out) {
        if (out == nullptr || player < 0 || player >= MAX_PLAYERS || MOX::player == nullptr) return;
        const s_player& me = MOX::player[player];

        // Expansion: settling ships idle in orbit with a place to go (the planets the human has explored, in its reach, with
        // no monster there). A colony ship goes where the computer would send it: to the planet of the highest value for the
        // race (AIDATA::Free_Planet_Value). So does an outpost ship: to a site in the system where it stands, else to the free site
        // farthest from the empire's colonies, which extends its reach the most (AIMOVE::Dispatch_Advisor_Outpost_Ships). A world
        // another ship already flies to is no target. A world in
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
        int32_t best = -1;       // the colony ships' planet, and the ship nearest to it
        int32_t best_ship = -1;
        int32_t best_value = -1;
        int64_t best_sq = 0;
        const game::s_view world = legacy_world::World();
        std::vector<bool> taken(std::max(0, static_cast<int32_t>(world.Planet_Count())));
        const auto free_world = [&world, &taken, player](int32_t planet, bool sites) {
            return !taken[planet] && advisor::Free_World_In_Reach(&world, static_cast<uint8_t>(player), planet, sites) &&
                !AIMOVE::Star_Has_Monster(&world, legacy_world::Star_Id(MOX::planet[planet].star_index));
        };
        // As the computer counts them: the best planet of the star a colony ship flies to, every site of the star of an outpost ship.
        for (int32_t i = 0; i < MOX::NUM_SHIPS; ++i) {
            s_ship_data& ship = MOX::ship[i];
            const bool outpost = ship.d.ship_type == SHIP_TYPE_OUTPOST;
            if (ship.owner != player || (ship.status != 1 && ship.status != 2) || (!outpost && ship.d.ship_type != SHIP_TYPE_COLONY)) continue;
            const int16_t to = SHIPMOVE::Ship_Destination_Star(&ship);
            int32_t planet = -1;
            for (int32_t p = 0; p < world.Planet_Count(); ++p) {
                if (MOX::planet[p].star_index != to || !free_world(p, outpost)) continue;
                if (outpost) {
                    taken[p] = true;
                } else if (planet < 0 || AIDATA::Free_Planet_Value(&world, static_cast<int16_t>(p), player) >
                                             AIDATA::Free_Planet_Value(&world, static_cast<int16_t>(planet), player)) {
                    planet = p;
                }
            }
            if (planet >= 0) taken[planet] = true;
        }
        const bool any_taken = std::find(taken.begin(), taken.end(), true) != taken.end();
        bool sites_left = free_sites > 0 && !any_taken;
        for (int32_t p = 0; free_sites > 0 && !sites_left && p < world.Planet_Count(); ++p) sites_left = free_world(p, true);
        int64_t site_far = -1;  // the outpost ships' site: in the ship's own system, else the farthest from the colonies
        int32_t site = -1;
        int32_t site_ship = -1;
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
            const bool outpost = ship.d.ship_type == SHIP_TYPE_OUTPOST && sites_left;
            const bool outpost_planet = ship.d.ship_type == SHIP_TYPE_OUTPOST && !sites_left && free_planets > 0;
            if (!outpost && !outpost_planet && !(ship.d.ship_type == SHIP_TYPE_COLONY && free_planets > 0)) continue;
            // A hyperspace flux or a storm at the star holds the ship: only its own system is left (a new game on turn 71: two frigates
            // were sent exploring every turn of the flux).
            const bool held = SHIPMOVE::Cannot_Leave(&ship);
            const auto reached = [&ship, held](int32_t planet) { return !held || MOX::planet[planet].star_index == ship.location; };
            bool target = false;
            for (int32_t p = 0; held && p < world.Planet_Count() && !target; ++p) target = reached(p) && free_world(p, outpost);
            if (held && !target) continue;
            ++waiting;
            if (outpost_planet) {
                // Not a planet a Colony Base can take (the base settles its own system with a colony, an outpost ship holds
                // a planet of another; the author's game on turn 67: the outpost ship bought for Galos I was sent to Nazin
                // II, the planet of the base queued at Nazin I); one there only when no other is left.
                int32_t opens = 0;
                int32_t planet = Outpost_Planet_Target(player, ship.x, ship.y, true, 0, &opens);
                if (planet < 0) planet = Outpost_Planet_Target(player, ship.x, ship.y, false, 0, &opens);
                if (planet >= 0 && reached(planet)) consider(planet, i, opens);
                continue;
            }
            for (int32_t p = 0; p < world.Planet_Count(); ++p) {
                if (!reached(p) || !free_world(p, outpost)) continue;
                if (outpost) {
                    const int16_t star = MOX::planet[p].star_index;
                    const int64_t far = star == ship.location ? std::numeric_limits<int64_t>::max() : AIMOVE::Distance_From_Colonies(&world, star, player);
                    if (site >= 0 && far <= site_far) continue;
                    site = p;
                    site_ship = i;
                    site_far = far;
                    continue;
                }
                const int32_t value = AIDATA::Free_Planet_Value(&world, static_cast<int16_t>(p), player);
                const s_star_data& star = MOX::star[MOX::planet[p].star_index];
                const int64_t dx = static_cast<int64_t>(star.x) - ship.x;
                const int64_t dy = static_cast<int64_t>(star.y) - ship.y;
                const int64_t sq = dx * dx + dy * dy;
                if (value < best_value || (value == best_value && sq >= best_sq)) continue;
                best = p;
                best_ship = i;
                best_value = value;
                best_sq = sq;
            }
        }
        if (best >= 0) {  // people before outposts
            const s_ship_data& ship = MOX::ship[best_ship];
            s_planet_data& planet = MOX::planet[best];
            const bool here = planet.star_index == ship.location;
            Add_(out, ADVICE_ECON_EXPAND, 2, "fleet", here ? "expand_here_colony" : "expand_best",
                {{"count", Num_(waiting)}, {"world", Planet_Name(best)}, {"star", Star_Name(planet.star_index)}},
                {{"world", Planet_Name(best)}, {"planets", Num_(free_planets)},
                    {"pop", Num_(COLCALC::Planet_Max_Population_For_Player(&planet, player))},
                    {"ore", Num_(COLCALC::minerals_per_mine[planet.mineral_class])}, {"food", Num_(planet.food_per_farmer)}},
                free_planets > 1 ? "expand_best" : "expand_only");
        } else if (site >= 0) {
            const bool here = MOX::planet[site].star_index == MOX::ship[site_ship].location;
            Add_(out, ADVICE_ECON_EXPAND, 2, "fleet", here ? "expand_here_outpost" : "expand_site",
                {{"count", Num_(waiting)}, {"world", Planet_Name(site)}, {"star", Star_Name(MOX::planet[site].star_index)}},
                {{"planets", Num_(free_planets)}, {"sites", Num_(free_sites)}}, here ? "expand" : free_sites > 1 ? "expand_site" : "expand_site_only");
        } else if (waiting > 0 && (nearest >= 0 || !any_taken)) {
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

        // Exploration: where the computer in the human's seat sends the idle warships while nobody is met (AIMOVE::Move_To_Unexplored_Stars:
        // the nearest star first, none with an enemy at it), and only while no foreign warship is near a colony. The line says where the
        // star lies from the ship's star, in parsecs and a compass point: the map shows an unexplored star with no name.
        if (!scouts.empty() && In_Peace(player)) {
            bool heading[MAX_STARS] = {};
            for (int32_t i = 0; i < MOX::NUM_SHIPS; ++i) {
                s_ship_data& ship = MOX::ship[i];
                if (ship.owner != player || (ship.status != 1 && ship.status != 2)) continue;
                const int16_t to = SHIPMOVE::Ship_Destination_Star(&ship);
                if (to >= 0 && to < MAX_STARS) heading[to] = true;
            }
            int32_t explored = 0;
            int32_t unexplored = 0;
            for (int32_t i = 0; i < MOX::NUM_STARS && i < MAX_STARS; ++i) {
                s_star_data& star = MOX::star[i];
                if (((star.visited >> (player & 0x1F)) & 1) != 0) {
                    ++explored;
                } else if (!heading[i] && star.spectral_class != STAR_CLASS_BLACK_HOLE && SHIPMOVE::Star_In_Normal_Range_Of_Player(&star, player)) {
                    ++unexplored;
                }
            }
            int32_t ships = 0;
            for (const s_fleet_plan& plan : scouts) ships += static_cast<int32_t>(plan.ships.size());
            const s_star_data& start = MOX::star[scouts[0].from];
            const s_star_data& goal = MOX::star[scouts[0].to];
            const std::string direction = std::string("mentat.direction.") + Direction_(goal.x - start.x, goal.y - start.y);
            Add_(out, ADVICE_ECON_EXPLORE, 2, "fleet", "explore",
                {{"count", Num_(ships)}, {"stars", Num_(std::max(unexplored, static_cast<int32_t>(scouts.size())))},
                    {"parsecs", Num_(GEO::Parsecs_Between_Points(start.x, start.y, goal.x, goal.y))},
                    {"direction", texts::Get(direction.c_str())}, {"from", Star_Name(scouts[0].from)}},
                {{"explored", Num_(explored)}, {"total", Num_(MOX::NUM_STARS)}});
        }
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
            best.turns = Queue_Turns(colony, cost, false);
            best_net = net;
        }
        return best;
    }

    bool Food_Building_Known(int16_t player) {
        return Any_Known_(MOX::player[player], FOOD_BUILDINGS);
    }

    bool Food_Application(int16_t app) {
        return app > 0 && std::any_of(std::begin(FOOD_BUILDINGS), std::end(FOOD_BUILDINGS),
                              [app](int16_t building) { return TECHDATA::buildings[building].tech_app == static_cast<uint16_t>(app); });
    }

    int32_t Colony_Max_Population(const s_colony& colony) {
        if (colony.planet < 0 || colony.planet >= MAX_PLANETS) return 0;
        return COLCALC::Planet_Max_Population_For_Player(&MOX::planet[colony.planet], colony.owner);
    }

} // namespace mentat
