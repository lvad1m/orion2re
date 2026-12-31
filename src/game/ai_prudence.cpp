#include "pch.h"

#include "game/ai_prudence.h"

#include "game/advisor.h"
#include "game/advisor_apply.h"
#include "game/advisor_directive.h"
#include "game/advisor_view.h"
#include "game/aibuild.h"
#include "game/aimove.h"
#include "game/colbldg.h"
#include "game/colcalc.h"
#include "game/counterspy.h"
#include "game/crises.h"
#include "game/espionage.h"
#include "game/legacy_world.h"
#include "game/mox.h"
#include "game/newtech.h"
#include "game/pacts.h"
#include "game/research_worth.h"
#include "game/shipmove.h"
#include "game/shipstak.h"
#include "game/struct.h"
#include "game/tax_worth.h"
#include "game/techdata.h"
#include "game/world_events.h"

#include <algorithm>
#include <limits>

namespace prudence {
    namespace {
        constexpr int32_t RESERVE_BC = 100;
        constexpr int32_t RESERVE_PEACE_BC = 50;
        constexpr int32_t RESERVE_DEFICIT_TURNS = 5;
        constexpr int8_t SHIP_STATUS_QUEUED = 6;           // build_queue.cpp, colbldg.cpp
        constexpr int8_t SHIP_STATUS_FIRST_NOT_ALIVE = 5;  // a queued ship is 6
        constexpr int8_t TREATY_ALLIED = 2;                // npcdiplo.cpp

        constexpr int16_t FOOD_BUILDINGS[] = {BUILDING_HYDROPONIC_FARM, BUILDING_SUBTERRANEAN_FARMS, BUILDING_SOIL_ENRICHMENT,
            BUILDING_WEATHER_CONTROLLER, BUILDING_FOOD_REPLICATORS};

        // A colony with people and a planet.
        bool Settled_(const s_colony& colony, int16_t player) {
            return colony.owner == player && colony.outpost_flag == 0 && colony.n_pops > 0 && colony.planet >= 0 && colony.planet < MAX_PLANETS;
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

    int16_t seated = -1;
    uint32_t seat_offers = 0;

    bool Enabled(int16_t player) {
        if (player >= 0 && player == seated) return advisor::rules_prudence;
        if (!advisor::enabled || !advisor::rules_prudence || player < 0 || player >= MAX_PLAYERS) return false;
        if (((advisor::active_players >> player) & 1) == 0 || MOX::player[player].objectives == PLAYER_OBJECTIVE_HUMAN) return false;
        return advisor::prudence_scope == 0 || (player % 2 == 0) == (advisor::prudence_scope == 1);
    }

    // ---- war and peace ----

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

    bool Warships_Near_Colonies(int16_t player) {
        if (MOX::ship == nullptr) return false;
        for (int32_t c = 0; c < MOX::NUM_COLONIES; ++c) {
            const s_colony& colony = MOX::colony[c];
            if (colony.owner != player || colony.planet < 0 || colony.planet >= MAX_PLANETS) continue;
            const s_star_data& star = MOX::star[MOX::planet[colony.planet].star_index];
            for (int32_t i = 0; i < MOX::NUM_SHIPS; ++i) {
                const s_ship_data& ship = MOX::ship[i];
                if (ship.owner < 0 || ship.owner > MAX_PLAYERS || ship.owner == player || ship.status >= SHIP_STATUS_FIRST_NOT_ALIVE) continue;
                if (ship.d.ship_type != SHIP_TYPE_COMBAT) continue;
                const int32_t dx = ship.x - star.x;
                const int32_t dy = ship.y - star.y;
                if (dx * dx + dy * dy > NEAR_UNITS * NEAR_UNITS) continue;
                if (SHIPSTAK::Is_Ship_Detected_By(static_cast<int16_t>(i), static_cast<uint8_t>(player))) return true;
            }
        }
        return false;
    }

    bool In_Peace(int16_t player) {
        const s_player& me = MOX::player[player];
        for (int32_t i = 0; i < MOX::NUM_PLAYERS && i < MAX_PLAYERS; ++i) {
            if (i != player && me.contact[i] != 0 && MOX::player[i].eliminated == 0) return false;
        }
        return !Warships_Near_Colonies(player);
    }

    bool Defender(int16_t player, int16_t other) {
        if (other < 0 || other >= MOX::NUM_PLAYERS || At_War_With(player, other)) return false;
        return pacts::Has_Pact(player, other) || pacts::Guarantees(other, player) || MOX::player[player].treaty[other] == TREATY_ALLIED;
    }

    bool Spares(int16_t player, int16_t other) {
        if (!Enabled(player) || other < 0 || other >= MOX::NUM_PLAYERS) return false;
        return Defender(player, other) || (player == seated && ((seat_offers >> other) & 1) != 0);
    }

    bool Provokes(int16_t player, int16_t other) {
        if (!Enabled(player) || other < 0 || other >= MOX::NUM_PLAYERS) return false;
        if (Spares(player, other)) return true;
        if (At_War_With(player, other)) return false;
        const int64_t theirs = MOX::player[other].total_ship_strength[player];
        if (theirs <= 0) return player == seated;
        return 2 * theirs > 3 * static_cast<int64_t>(MOX::player[player].total_ship_strength[other]);
    }

    bool Losing(int16_t player, int16_t other) {
        if (!Enabled(player) || other < 0 || other >= MOX::NUM_PLAYERS || !At_War_With(player, other)) return false;
        const s_player& me = MOX::player[player];
        const s_player& they = MOX::player[other];
        return 2 * static_cast<int64_t>(they.total_ship_strength[player]) > 3 * static_cast<int64_t>(me.total_ship_strength[other]) ||
            me.ship_war_losses[other] >= 2 * std::max<int32_t>(1, they.ship_war_losses[player]);
    }

    // ---- the treasury ----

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
        // A colony the computer has just taken from its trade: the income is counted without it already.
        if (colony.producing[0] == COLONY_PRODUCTION_AI_UNASSIGNED) return Treasury_Lasts_(colony.owner, True_Income(colony.owner), turns);
        return !Trades_(colony) || Treasury_Lasts_(colony.owner, True_Income(colony.owner) - Trade_Income(colony), turns);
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
        return rise <= 0 || True_Income(player) - tax_worth::Raised(player) - (queued ? 0 : Builder_Trade(player)) - rise >= 0 || Warships_Near_Colonies(player);
    }

    int32_t Reserve(int16_t player) {
        const int32_t income = True_Income(player);
        if (income < 0) return RESERVE_BC + RESERVE_DEFICIT_TURNS * -income;
        return In_Peace(player) ? RESERVE_PEACE_BC : RESERVE_BC;
    }

    // ---- queues ----

    const s_ship_data* Queued_Ship(int16_t item) {
        if (!COLBLDG::Colony_Production_Is_Queued_Ship(item)) return nullptr;
        const int32_t index = COLBLDG::Colony_Production_Ship_Index(item);
        if (index < 0 || index >= MOX::NUM_SHIPS) return nullptr;
        const s_ship_data& ship = MOX::ship[index];
        return ship.status == SHIP_STATUS_QUEUED ? &ship : nullptr;
    }

    int32_t Queue_Ahead(s_colony& colony) {
        int32_t ahead = 0;
        for (const int16_t item : colony.producing) {
            if (item == COLONY_PRODUCTION_NONE || item == COLONY_PRODUCTION_TRADE_GOODS || item == COLONY_PRODUCTION_HOUSING) continue;
            if (item == COLONY_PRODUCTION_AI_UNASSIGNED || item == COLONY_PRODUCTION_AI_TRADE_GOODS) continue;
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

    // ---- settlers ----

    int32_t Free_Planets(int16_t player, bool outpost_sites) {
        const game::s_view world = legacy_world::World();
        int32_t count = 0;
        for (int32_t p = 0; p < world.Planet_Count(); ++p) count += advisor::Free_World_In_Reach(&world, static_cast<uint8_t>(player), p, outpost_sites);
        return count;
    }

    int32_t Settler_Ships(int16_t player, int16_t product, int8_t ship_type) {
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

    bool Star_Known(int16_t player, int32_t star) {
        return player != seated || ((MOX::star[star].visited >> (player & 0x1F)) & 1) != 0;
    }

    bool Can_Settle(int16_t player, int32_t planet) {
        const s_planet_data& p = MOX::planet[planet];
        if (p.planet_type != PLANET_TYPE_PLANET) return false;
        if (!Star_Known(player, p.star_index)) return false;
        if (p.colony_index == -1) return true;
        const s_colony& colony = MOX::colony[p.colony_index];
        return colony.owner == player && colony.outpost_flag != 0 && Enabled(player);
    }

    bool Settlers_Wanted(int16_t player) {
        int32_t planets = Free_Planets(player, false);
        for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
            const s_colony& colony = MOX::colony[i];
            planets += colony.owner == player && colony.outpost_flag != 0 && colony.planet >= 0 && Can_Settle(player, colony.planet);
        }
        return Planets_Covered(player, Free_Planets(player, true)) < planets;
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
            if (!Can_Spare_Trade(colony, std::min((cost + net - 1) / net, LONG_TURNS)) && !Warships_Near_Colonies(player)) continue;
            best.colony = i;
            best.planet = first;
            best.turns = Queue_Turns(colony, cost, false);
            best_net = net;
        }
        return best;
    }

    bool Colony_Ship_Waits(int16_t player, int32_t star) {
        if (player < 0 || player != seated || !Enabled(player) || !Base_System_(player, static_cast<int16_t>(star))) return false;
        const s_player& me = MOX::player[player];
        for (int32_t other = 0; other < MOX::NUM_PLAYERS && other < MAX_PLAYERS; ++other) {
            if (other != player && me.contact[other] != 0) return false;
        }
        const bool scouts = std::any_of(MOX::ship, MOX::ship + MOX::NUM_SHIPS, [player](const s_ship_data& ship) {
            return ship.owner == player && ship.d.ship_type == SHIP_TYPE_COMBAT && ship.status >= 0 && ship.status <= 2;
        });
        for (int32_t i = 0; scouts && i < MOX::NUM_STARS; ++i) {
            s_star_data& there = MOX::star[i];
            if (there.spectral_class == STAR_CLASS_BLACK_HOLE || ((there.visited >> (player & 0x1F)) & 1) != 0) continue;
            if (SHIPMOVE::Star_In_Normal_Range_Of_Player(&there, player)) return true;
        }
        return false;
    }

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

    s_settling Instead_Of_Colony_Ship(int16_t player, int32_t colony) {
        s_settling found;
        s_colony& yard = MOX::colony[colony];
        found.ship_turns = Queue_Turns(yard, COLCALC::Colony_Product_Cost(&yard, COLONY_PRODUCTION_COLONY_SHIP), true);
        found.slow = found.ship_turns <= 0 || found.ship_turns > LONG_TURNS;
        if (!found.slow) return found;
        const s_base_site base = Colony_Base_Site(player);
        if (base.colony >= 0 && base.turns <= LONG_TURNS && MOX::colony[base.colony].producing[0] != BUILDING_COLONY_BASE) {
            found.colony = base.colony;
            found.product = BUILDING_COLONY_BASE;
            found.planet = base.planet;
            return found;
        }
        const s_star_data& at = MOX::star[MOX::planet[yard.planet].star_index];
        const int32_t ships = Settler_Ships(player, COLONY_PRODUCTION_OUTPOST_SHIP, SHIP_TYPE_OUTPOST);
        const int32_t planet = Outpost_Planet_Target(player, at.x, at.y, true, std::max(0, ships - Free_Planets(player, true)), &found.opens);
        if (planet < 0 || COLCALC::Colony_Can_Build_Product(&yard, COLONY_PRODUCTION_OUTPOST_SHIP) != 1) return found;
        const int32_t turns = Queue_Turns(yard, COLCALC::Colony_Product_Cost(&yard, COLONY_PRODUCTION_OUTPOST_SHIP), true);
        if (turns <= 0 || turns > LONG_TURNS) return found;
        found.colony = colony;
        found.product = COLONY_PRODUCTION_OUTPOST_SHIP;
        found.planet = planet;
        return found;
    }

    // ---- research ----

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

    bool Food_Building_Known(int16_t player) {
        const s_player& me = MOX::player[player];
        return std::any_of(std::begin(FOOD_BUILDINGS), std::end(FOOD_BUILDINGS), [&me](int16_t building) {
            const int32_t app = TECHDATA::buildings[building].tech_app;
            return app > 0 && app < TECH_APP_COUNT && me.tech_applications[app] == TECH_RESEARCH_STATUS_RESEARCHED;
        });
    }

    bool Food_Application(int16_t app) {
        return app > 0 && std::any_of(std::begin(FOOD_BUILDINGS), std::end(FOOD_BUILDINGS),
                              [app](int16_t building) { return TECHDATA::buildings[building].tech_app == static_cast<uint16_t>(app); });
    }

    std::vector<s_choice> Research_First(int16_t player) {
        constexpr int32_t OFFERED = 2;  // s_player::tech_fields: on the science screen now
        const s_player& me = MOX::player[player];
        const auto cheapest = [&me](int32_t most, const auto& fits) {
            int16_t best = 0;
            int32_t cost = 0;
            for (int16_t app = 1; app < TECH_APP_COUNT; ++app) {
                const s_tech_app_data& data = TECHDATA::technology_applications[app];
                const int16_t field = data.tech_field_id;
                if (me.tech_applications[app] != TECH_RESEARCH_STATUS_AVAILABLE || field <= 0 || field >= TECH_FIELD_COUNT) continue;
                if (me.tech_fields[field] != OFFERED || !fits(app)) continue;
                if (MOX::settings.strategic_combat_flag != 0 && data.in_strategic == 0) continue;
                const int32_t price = static_cast<int32_t>(TECHDATA::technology_fields[field].cost);
                if (price > most || (best != 0 && price >= cost)) continue;
                best = app;
                cost = price;
            }
            return best;
        };
        std::vector<s_choice> first;
        const auto field = [](int16_t app) { return TECHDATA::technology_applications[app].tech_field_id; };
        if (me.surplus_food < 0 && !Food_Building_Known(player)) {
            const int16_t app = cheapest(std::numeric_limits<int32_t>::max(), Food_Application);
            if (app != 0) first.push_back({app, field(app), NEED_FOOD});
        }
        int32_t explored = 0;
        for (int32_t i = 0; i < MOX::NUM_STARS; ++i) explored += (MOX::star[i].visited >> (player & 0x1F)) & 1;
        if (2 * explored < MOX::NUM_STARS && !At_War(player) && Boxed_In(player)) {
            const int16_t app = cheapest(RANGE_TURNS * std::max<int32_t>(me.research_produced, 1), advisor::Is_Range_Application);
            if (app != 0 && (first.empty() || first[0].field != field(app))) first.push_back({app, field(app), NEED_RANGE});
        }
        return first;
    }

    void Peaceful_First(std::vector<newtech::s_tech_choice>* choices) {
        const auto rank = [](int16_t application) {
            for (int16_t building = 1; building < BUILDING_COUNT; ++building) {
                if (TECHDATA::buildings[building].tech_app != static_cast<uint16_t>(application)) continue;
                const int32_t kind = advisor::Building_Kind(building);
                return kind == advisor::WEIGHT_DEFENSE ? 2 : kind < 0 ? 1 : 0;
            }
            return 1;
        };
        std::stable_sort(choices->begin(), choices->end(), [&rank](const newtech::s_tech_choice& a, const newtech::s_tech_choice& b) {
            return a.weight != b.weight ? a.weight > b.weight : rank(a.application) < rank(b.application);
        });
    }

    std::vector<s_choice> Research_Order(int16_t player) {
        std::vector<s_choice> order = Research_First(player);
        std::vector<newtech::s_tech_choice> choices = newtech::Tech_Choices(player);
        if (In_Peace(player)) Peaceful_First(&choices);
        for (const newtech::s_tech_choice& choice : choices) {
            if (std::any_of(order.begin(), order.end(), [&choice](const s_choice& s) { return s.field == choice.field; })) continue;
            order.push_back({choice.application, choice.field, NEED_NONE});
        }
        if (research_worth::Enabled(player)) research_worth::Arrange(player, choices, &order);
        return order;
    }

    int32_t Research_Turns(int16_t player, int32_t field) {
        constexpr int32_t DONE = 3;
        s_player& me = MOX::player[player];
        if (field <= 0 || field >= TECH_FIELD_COUNT || me.tech_fields[field] == DONE) return 0;
        if (me.research_produced <= 0 || me.research_produced == 0x7FFF) return -1;
        if (COLCALC::Player_Research_Cost(&me, static_cast<int16_t>(field)) <= 0) return -1;
        const auto present = me.current_research_field;
        me.current_research_field = static_cast<decltype(me.current_research_field)>(field);
        const int32_t turns = COLCALC::Player_N_Turns_Until_Research_Complete(&me);
        me.current_research_field = present;
        return turns;
    }

    bool Worth_Changing(int16_t player, int32_t other) {
        const int32_t field = static_cast<uint8_t>(MOX::player[player].current_research_field);
        if (other == field) return false;
        const int32_t left = Research_Turns(player, field), then = Research_Turns(player, other);
        return left > LONG_TURNS && then > 0 && 2 * then <= left;
    }
} // namespace prudence
