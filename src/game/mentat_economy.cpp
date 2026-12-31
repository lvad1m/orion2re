#include "pch.h"

#include "game/mentat_economy.h"
#include "game/texts.h"

#include "game/colbldg.h"
#include "game/colcalc.h"
#include "game/colonize.h"
#include "game/diplomac.h"
#include "game/geo.h"
#include "game/mentat_computer.h"
#include "game/mox.h"
#include "game/shipmove.h"
#include "game/techdata.h"


// The settling ships and scouts of the computer's turn in words, and the names and figures the other lines share. Everything here reads
// stored fields or calls functions that only read (Colony_Calculation, Update_Player_Stats, the build-array builders write: not here).
namespace mentat {

    namespace {
        using t_args = std::vector<std::pair<std::string, std::string>>;

        std::string Num_(int64_t value) {
            return std::to_string(value);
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

    } // namespace

    bool Treaties_Possible(int16_t player, int32_t other) {
        return MOX::player[player].traits[TRAIT_REPULSIVE] == 0 && MOX::player[other].traits[TRAIT_REPULSIVE] == 0;
    }

    int32_t Audience_Turns(int16_t player, int32_t other) {
        if (MOX::game_type != 0 && MOX::game_type != 1) return 0;
        const int32_t worst = diplomac::Find_Worst_Modifier(player, static_cast<int16_t>(other));
        return worst <= AUDIENCE_CLOSED ? (AUDIENCE_CLOSED - worst) / MODIFIER_STEP + 1 : 0;
    }

    const s_ship_data* Queued_Warship(int16_t item) {
        const s_ship_data* ship = Queued_Ship(item);
        if (ship == nullptr || ship->d.ship_type != SHIP_TYPE_COMBAT) return nullptr;
        for (const s_ship_weapons& mount : ship->d.ship_weapon) {
            if (mount.type > 0 && mount.count > 0) return ship;
        }
        return nullptr;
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

    namespace {
        // What a free world gives the player's race: the figures of the game's own window "Colonize planet ...?".
        t_args World_Args_(int16_t player, int32_t index, int32_t planets) {
            s_planet_data& planet = MOX::planet[index];
            s_potential_colony_info info = {};
            COLCALC::Compute_Potential_Colony_Info(&MOX::player[player], &planet, &info);
            char food[16];
            COLCALC::Format_Food2(static_cast<uint16_t>(info.food), food, sizeof(food));
            return {{"world", Planet_Name(index)}, {"planets", Num_(planets)}, {"pop", Num_(COLCALC::Planet_Max_Population_For_Player(&planet, player))},
                {"ore", Num_(info.industry)}, {"food", food}};
        }
    } // namespace

    void Economy_Advice(int16_t player, int32_t free_planets, int32_t free_sites, const s_computer_turn& turn, std::vector<s_advice>* out) {
        if (out == nullptr || player < 0 || player >= MAX_PLAYERS || MOX::player == nullptr) return;

        // A finished colony base: the game's window asks for its planet and names no planet but the one under the mouse.
        for (const s_base_plan& plan : turn.bases) {
            s_planet_data& planet = MOX::planet[plan.planet];
            const int32_t choice = COLONIZE::Star_N_Colonizable_Planets_For_Player(&MOX::star[planet.star_index], player);
            Add_(out, ADVICE_ECON_EXPAND, 1, "colony", "expand_base", {{"world", Planet_Name(plan.planet)}, {"star", Star_Name(planet.star_index)}},
                World_Args_(player, plan.planet, choice),
                choice > 1 ? "expand_base" : "expand_base_only");
        }

        // Expansion: the settling ships in orbit, each where the computer lands or sends it. A world in the system where the ship stands is
        // settled from the fleet window (FLEETPOP outpost_btn_active, colonize_btn_active): the turn-start dialog, once closed, is not shown
        // again for that star (star.ignore_colony_ships; the author's game on turn 47: the ship stood at Galos and the line said "send").
        for (const s_settler_plan& plan : turn.settlers) {
            s_planet_data& planet = MOX::planet[plan.planet];
            const bool here = plan.star == plan.from;
            const bool site = planet.planet_type != PLANET_TYPE_PLANET;
            t_args args = {{"count", Num_(1)}, {"world", Planet_Name(plan.planet)}, {"star", Star_Name(plan.star)}, {"stars", Num_(plan.opens)}};
            std::vector<s_order> orders = {{.kind = ORDER_FLEET, .product = plan.ship, .target = plan.star}};
            if (plan.outpost) {
                const char* key = here ? "expand_here_outpost" : site ? "expand_site" : plan.opens > 0 ? "expand_to_opens" : "expand_to";
                Add_(out, ADVICE_ECON_EXPAND, 2, "fleet", key, std::move(args), {{"planets", Num_(free_planets)}, {"sites", Num_(free_sites)}},
                    here || !site ? "expand" : free_sites > 1 ? "expand_site" : "expand_site_only", std::move(orders));
            } else {
                Add_(out, ADVICE_ECON_EXPAND, 2, "fleet", here ? "expand_here_colony" : "expand_best", std::move(args),
                    World_Args_(player, plan.planet, free_planets),
                    free_planets > 1 ? "expand_best" : "expand_only", std::move(orders));
            }
        }

        // A colony ship the computer keeps in orbit: for want of a free planet the player knows of, until the scouts are done, or for want
        // of an escort.
        if (turn.settler_waits >= 0 && !turn.settler_scouts && free_planets > 0 && turn.settler_goal >= 0 && turn.settler_threat >= 0) {
            const s_player& threat = MOX::player[turn.settler_threat];
            Add_(out, ADVICE_ECON_EXPAND, 3, "fleet", "expand_wait", {{"star", Star_Name(turn.settler_waits)}},
                {{"goal", Star_Name(turn.settler_goal)}, {"star", Star_Name(turn.settler_waits)}, {"name", std::string(threat.race_name, strnlen(threat.race_name, sizeof(threat.race_name)))}},
                "expand_wait_escort");
        } else if (turn.settler_waits >= 0 && (turn.settler_scouts || free_planets == 0)) {
            Add_(out, ADVICE_ECON_EXPAND, 3, "fleet", "expand_wait", {{"star", Star_Name(turn.settler_waits)}}, {},
                free_planets == 0 ? "expand_wait" : "expand_wait_scouts");
        }

        // Exploration: where the computer in the human's seat sends the idle warships while nobody is met (AIMOVE::Move_To_Unexplored_Stars:
        // the nearest star first, none with an enemy at it). The line says where the star lies from the ship's star, in parsecs and a
        // compass point: the map shows an unexplored star with no name.
        const std::vector<s_fleet_plan>& scouts = turn.scouts;
        if (!scouts.empty()) {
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
            std::vector<s_order> orders;
            for (const s_fleet_plan& plan : scouts) {
                ships += static_cast<int32_t>(plan.ships.size());
                for (const int16_t ship : plan.ships) orders.push_back({.kind = ORDER_FLEET, .product = ship, .target = plan.to});
            }
            const s_star_data& start = MOX::star[scouts[0].from];
            const s_star_data& goal = MOX::star[scouts[0].to];
            const std::string direction = std::string("mentat.direction.") + Direction_(goal.x - start.x, goal.y - start.y);
            Add_(out, ADVICE_ECON_EXPLORE, 2, "fleet", "explore",
                {{"count", Num_(ships)}, {"stars", Num_(std::max(unexplored, static_cast<int32_t>(scouts.size())))},
                    {"parsecs", Num_(GEO::Parsecs_Between_Points(start.x, start.y, goal.x, goal.y))},
                    {"direction", texts::Get(direction.c_str())}, {"from", Star_Name(scouts[0].from)}},
                {{"explored", Num_(explored)}, {"total", Num_(MOX::NUM_STARS)}}, nullptr, std::move(orders));
        }
    }

    int32_t Colony_Max_Population(const s_colony& colony) {
        if (colony.planet < 0 || colony.planet >= MAX_PLANETS) return 0;
        return COLCALC::Planet_Max_Population_For_Player(&MOX::planet[colony.planet], colony.owner);
    }

} // namespace mentat
