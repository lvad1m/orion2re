#include "pch.h"

#include "game/mentat.h"
#include "game/mentat_advice.h"
#include "game/mentat_economy.h"
#include "game/mentat_turn.h"
#include "game/texts.h"

#include "game/advisor_apply.h"
#include "game/advisor_directive.h"
#include "game/advisor_view.h"
#include "game/beasts.h"
#include "game/colbldg.h"
#include "game/colcalc.h"
#include "game/embargo.h"
#include "game/mox.h"
#include "game/officer.h"
#include "game/techdata.h"

#include <numeric>

// "Recommend" (docs/LocalLLM/mentat.md section 10): the next step in every area, worked out when the human asks. It reads
// what the advice reads (mentat_advice.h: the same view and directive, every advice line before the cut) and adds:
// - the research ranker: the fields the science screen offers now (TECH::Init_Entry_Data's rule: in each of the eight groups
//   the first field in progress, status 2, that is not the current one) and their applications not yet known (status 1),
//   ranked by the empire's needs; the computer's own choice (aitech::AI_Tech_Select) is not used: it draws from game_random
//   and writes the player;
// - the treaty ranking: the best partner for a trade and for a research treaty;
// - the counter-spies at home (s_player::spies of the player itself, the low six bits);
// - R2: the builds, the purchases and the colonists are the lines of the computer's turn (mentat_turn.h);
// - R2: the ships the computer's turn does not name - the cheapest unarmed design while less than half the galaxy is explored, a ship
//   against the harvesters, a Star Base for the command points. Only the human's own designs; none is invented or changed;
// - R3: the leaders waiting in the human's pool for hire (s_leader_data::status 4: an offer turned down at the start of a
//   turn - the offer itself, s_player::officer_for_hire, is cleared as soon as its window closes - and the leaders of the
//   game's start); the Leaders screen hires them. A leader offering service in the window at the start of the turn
//   (s_player::officer_for_hire) is answered first: HIRE on the pool's rules, else REJECT, which sends the leader to the
//   pool (OFFICER::Set_Officer_To_Player with is_instant 0). OFFICER::Officer_Cost and Officer_Maintenance read the leader, the skill
//   table and the player's other leaders (the famous heroes' discount).
// Engine functions called, each read for writes and draws while writing this module: COLCALC::Player_Research_Cost (the
// field's cost in the table, the hyper-advanced increment) and Player_N_Turns_Until_Research_Complete (arithmetic over the
// player's research fields; called only with research points and a cost above zero, where its loop ends);
// embargo::Blocks_Treaty (the embargo table); advisor::Is_Range_Application (a switch); COLCALC::Colony_Can_Build_Product
// and Colony_Product_Cost (as M4 reads them, mentat_economy.cpp; for ships: the design, the range, the colony's star base
// - Colony_Can_Build_Large_Ships reads three buildings - and the government's cost reduction on a local). The rest are
// the TECHDATA tables.
namespace mentat {

    namespace {
        using t_args = std::vector<std::pair<std::string, std::string>>;

        constexpr int32_t TREATY_NONE = 0;
        constexpr int32_t TREATY_PACT = 1;
        constexpr int32_t TREATY_PEACE = 3;
        constexpr int32_t TREATY_WAR_FIRST = 4;
        constexpr int32_t TREATY_WAR_LAST = 6;
        constexpr uint8_t AREA_LEFT_OUT = AREA_COUNT;  // advice the areas rank themselves
        constexpr int32_t SCIENCE_GROUPS = 8;          // the science screen's groups: MOX::first_field_in_group[1..8]
        constexpr int32_t RESEARCH_DONE = 3;           // a field researched (s_player::tech_fields)
        constexpr int32_t RESEARCH_FRONTIER = 2;       // the field of its group being worked on, offered on the science screen

        int16_t Players_() {
            return static_cast<int16_t>(std::min<int32_t>(MOX::NUM_PLAYERS, MAX_PLAYERS));
        }

        std::string Num_(int64_t value) {
            return std::to_string(value);
        }

        std::string Name_(int32_t p) {
            if (p < 0 || p >= Players_()) return "?";
            const s_player& player = MOX::player[p];
            return std::string(player.race_name, strnlen(player.race_name, sizeof(player.race_name)));
        }

        std::string Screen_(const char* screen) {
            return texts::Get((std::string("mentat.screen.") + screen).c_str());
        }

        std::string Table_Name_(const char* name) {
            return name != nullptr ? std::string(name) : std::string("?");
        }

        bool At_War_(const advisor::s_view_contact& c) {
            return c.treaty.value >= TREATY_WAR_FIRST && c.treaty.value <= TREATY_WAR_LAST;
        }

        s_recommendation Line_(uint8_t area, const std::string& key, t_args args, const std::string& why_key, t_args why_args) {
            s_recommendation line;
            line.area = area;
            line.text.key = key;
            line.text.args = std::move(args);
            line.why.key = why_key;
            line.why.args = std::move(why_args);
            return line;
        }

        // No step to take. A line that does not say why itself gets the reason too (the author's word of 24.12.2026: the mentat
        // explains everything it says to do or not to do).
        s_recommendation None_(uint8_t area, const char* name, t_args args = {}, const std::string& why_key = std::string(), t_args why_args = {}) {
            s_recommendation line = Line_(area, std::string("mentat.recommend.none.") + name, std::move(args), why_key, std::move(why_args));
            line.none = true;
            return line;
        }

        // The area of each advice kind; the treaty proposals and the research advice are left to the areas' own ranking.
        uint8_t Area_Of_(uint8_t kind) {
            switch (kind) {
                case ADVICE_DEFEND:
                case ADVICE_HARVESTERS:
                case ADVICE_RESCUE:
                case ADVICE_SWARM_BACK:
                case ADVICE_UNREST:
                case ADVICE_PEACE:
                case ADVICE_CHOICES:
                case ADVICE_FAMINE:
                case ADVICE_BANKRUPT:
                    return AREA_THREATS;
                case ADVICE_ECON_FOOD:
                case ADVICE_ECON_JOBS:
                case ADVICE_ECON_IDLE:
                case ADVICE_ECON_BUILD:
                case ADVICE_ECON_BLOCKED:
                case ADVICE_ECON_BUY:
                    return AREA_BUILD;
                case ADVICE_COLONIZE:
                case ADVICE_ECON_WARSHIP:
                case ADVICE_ECON_EXPAND:
                case ADVICE_ECON_EXPLORE:
                    return AREA_SHIPS;
                case ADVICE_SPY_SEND:
                case ADVICE_SPY_STEAL:
                case ADVICE_SPY_SABOTAGE:
                case ADVICE_COUNTER_AGENT:
                case ADVICE_RESIDENT:
                case ADVICE_NET_SABOTAGE:
                case ADVICE_NET_UNREST:
                case ADVICE_NET_DATA:
                case ADVICE_COUNTER_HEIGHTEN:
                case ADVICE_COUNTER_NORMAL:
                case ADVICE_SMEAR:
                case ADVICE_SECRET_PUBLIC:
                case ADVICE_SECRET_BLACKMAIL:
                case ADVICE_SECRET_STALE:
                case ADVICE_SECRET_SELL:
                    return AREA_SPIES;
                case ADVICE_FOCUS:
                case ADVICE_ECON_NO_RESEARCH:
                case ADVICE_ECON_RESEARCH:
                case ADVICE_ECON_FOCUS:
                case ADVICE_PACT:
                case ADVICE_TRADE:
                case ADVICE_RESEARCH_TREATY:
                case ADVICE_ALLIANCE:
                    return AREA_LEFT_OUT;
                default:
                    return AREA_TREATIES;  // the other acts of diplomacy: rivals, pacts, embargoes, marriages, pirates
            }
        }

        // ---- names ----

        // The name of the human's colony `index` (its planet's, as the game writes it); "?" when out of the tables.
        std::string Colony_Star_(int32_t index) {
            if (index < 0 || index >= MOX::NUM_COLONIES) return "?";
            return Planet_Name(MOX::colony[index].planet);
        }

        std::string Design_Name_(const s_ship_design& d) {
            return std::string(d.name, strnlen(d.name, sizeof(d.name)));
        }

        // ---- buildings (R2) ----

        // ---- ships (R2) ----

        constexpr int32_t SHIP_STATUS_FIRST_NOT_ALIVE = 5;  // as mentat.cpp and news.cpp

        bool Design_Used_(const s_ship_design& d) {
            return d.name[0] != 0 && d.cost > 0;
        }

        // The colony may build `product` now: the colony and outpost ships by the build list's rule (COLBLDG's list: range,
        // speed and the technology; Colony_Can_Build_Product does not know them), the rest by Colony_Can_Build_Product.
        bool Can_Build_(s_colony* colony, int16_t product) {
            const s_player& owner = MOX::player[colony->owner];
            if (product == COLONY_PRODUCTION_COLONY_SHIP || product == COLONY_PRODUCTION_OUTPOST_SHIP) {
                const int32_t app = product == COLONY_PRODUCTION_COLONY_SHIP ? TECH_APP_COLONY_SHIP : TECH_APP_OUTPOST_SHIP;
                return owner.ship_range > 0 && owner.ship_speed != 0 && owner.tech_applications[app] == TECH_RESEARCH_STATUS_RESEARCHED;
            }
            return COLCALC::Colony_Can_Build_Product(colony, product) == 1;
        }

        bool Queued_(const s_colony& colony, int16_t product) {
            return std::find(std::begin(colony.producing), std::end(colony.producing), product) != std::end(colony.producing);
        }

        // The settled colony that can build `product` now and brings it out first: the fewest turns at its industry after
        // upkeep with its queue ahead counted (Queue_Ahead), more industry on a tie (the author's game on turn 58: Nazin I,
        // the most industry, had a Colony Base ahead and would give an outpost ship in 48 turns, while the queue of Nazin
        // III held only trade goods). -1 when none. With `star` >= 0 only a colony at that star. A colony whose trade the
        // treasury cannot do without goes on trading (turn 146: a Star Base with 1 BC left), unless the enemy is here.
        int32_t Builder_(int16_t player, int16_t product, int32_t star = -1) {
            int32_t best = -1;
            int32_t best_net = 0;
            int64_t best_turns = 0;
            for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                s_colony& colony = MOX::colony[i];
                if (colony.owner != player || colony.outpost_flag != 0 || colony.n_pops <= 0 || colony.planet < 0 || colony.planet >= MAX_PLANETS) continue;
                if (star >= 0 && MOX::planet[colony.planet].star_index != star) continue;
                const int32_t net = colony.production[ECON_INDUSTRY] - colony.maintenance[ECON_INDUSTRY];
                if (net <= 0 || !Can_Build_(&colony, product)) continue;
                if (COLBLDG::Colony_Production_Is_Building(product) && product != BUILDING_COLONY_BASE && Queued_(colony, product)) continue;
                const int64_t turns =
                    (static_cast<int64_t>(Queue_Ahead(colony)) + std::max(0, COLCALC::Colony_Product_Cost(&colony, product)) + net - 1) / net;
                if (best >= 0 && (turns > best_turns || (turns == best_turns && net <= best_net))) continue;
                if (!Can_Spare_Trade(colony, static_cast<int32_t>(std::min<int64_t>(turns, SHIP_TURNS))) && !Warships_Near_Colonies(player)) continue;
                best = i;
                best_net = net;
                best_turns = turns;
            }
            return best;
        }

        // A ship line at `builder`. A ship that comes out after more than SHIP_TURNS turns at its industry after upkeep is
        // no next step: the line says how long and asks for industry first (the author's game on turn 10 was told to build
        // a colony ship of 500 production at a colony making 1 a turn). The turns count the builder's queue ahead of the
        // ship (on turn 13 a second outpost ship was advised at a colony 33 turns into the first); when only the queue
        // makes it slow, the line says so. The reason stays: the need is real.
        s_recommendation Ship_Line_(int16_t player, int32_t builder, int16_t product, const std::string& key, t_args args,
                                    const std::string& why_key, t_args why) {
            s_colony& colony = MOX::colony[builder];
            const int32_t net = colony.production[ECON_INDUSTRY] - colony.maintenance[ECON_INDUSTRY];  // > 0 (Builder_)
            const int32_t cost = COLCALC::Colony_Product_Cost(&colony, product);
            const int32_t ahead = Queue_Ahead(colony);
            const int32_t turns = net > 0 ? (cost + net - 1) / net : INT32_MAX;
            const int32_t ready = net > 0 ? (ahead + cost + net - 1) / net : INT32_MAX;
            if (ready <= SHIP_TURNS) {
                s_recommendation line = Line_(AREA_SHIPS, key, std::move(args), why_key, std::move(why));
                line.orders = {{.kind = ORDER_BUILD, .colony = builder, .product = product}};
                return line;
            }
            if (turns <= SHIP_TURNS) {
                return Line_(AREA_SHIPS, "mentat.recommend.ships.slow_queue",
                    {{"screen", Screen_("colony")}, {"item", Product_Name(player, product)}, {"star", Colony_Star_(builder)},
                        {"turns", Num_(ready)}, {"ahead", Num_(ahead)}},
                    why_key, std::move(why));
            }
            return Line_(AREA_SHIPS, "mentat.recommend.ships.slow",
                {{"screen", Screen_("colony")}, {"item", Product_Name(player, product)}, {"star", Colony_Star_(builder)},
                    {"turns", Num_(net > 0 ? turns : 0)}, {"cost", Num_(cost)}},
                why_key, std::move(why));
        }

        // The queue slots of the player's colonies that hold `product`.
        // With `ship_type` >= 0, a ship of that type made for a queue counts too (Queued_Ship: how the game queues ships).
        int32_t Queued_Count_(int16_t player, int16_t product, int32_t ship_type = -1) {
            int32_t count = 0;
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

        bool Queued_Anywhere_(int16_t player, int16_t product) {
            return Queued_Count_(player, product) > 0;
        }

        // An unarmed combat ship made for a queue of the player's colonies: a scout on its way.
        bool Scout_Queued_(int16_t player) {
            for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                const s_colony& colony = MOX::colony[i];
                if (colony.owner != player) continue;
                for (const int16_t item : colony.producing) {
                    const s_ship_data* ship = Queued_Ship(item);
                    if (ship != nullptr && ship->d.ship_type == SHIP_TYPE_COMBAT && Design_Power(ship->d).attack == 0) return true;
                }
            }
            return false;
        }

        // A live ship of the player of `ship_type`; `unarmed`: only one without a ship weapon.
        bool Ship_Out_(int16_t player, int8_t ship_type, bool unarmed) {
            for (int32_t i = 0; i < MOX::NUM_SHIPS; ++i) {
                const s_ship_data& ship = MOX::ship[i];
                if (ship.owner != player || ship.status >= SHIP_STATUS_FIRST_NOT_ALIVE || ship.d.ship_type != ship_type) continue;
                if (!unarmed || Design_Power(ship.d).attack == 0) return true;
            }
            return false;
        }

        // The turns `product` takes at `colony`'s industry after upkeep, alone or after its queue (Queue_Ahead); INT32_MAX
        // with no industry.
        int32_t Build_Turns_(s_colony& colony, int16_t product, bool after_queue) {
            const int32_t net = colony.production[ECON_INDUSTRY] - colony.maintenance[ECON_INDUSTRY];
            if (net <= 0) return INT32_MAX;
            const int32_t ahead = after_queue ? Queue_Ahead(colony) : 0;
            return (ahead + std::max(0, COLCALC::Colony_Product_Cost(&colony, product)) + net - 1) / net;
        }

        // The fleet against its command points: a Star Base when a colony brings one out within SHIP_TURNS and the fleet is over
        // the limit; else the numbers. The computer pays nothing for a fleet over the limit, a player does.
        std::vector<s_recommendation> Command_Lines_(int16_t player) {
            const s_player& me = MOX::player[player];
            const int32_t over = me.command_points_used - me.command_points;
            if (over <= 0) return {};
            const std::string base = Table_Name_(TECHDATA::buildings[BUILDING_STAR_BASE].name);
            const t_args args = {{"used", Num_(me.command_points_used)}, {"points", Num_(me.command_points)}, {"price", Num_(COMMAND_POINT_BC)},
                {"over", Num_(std::max(0, over) * COMMAND_POINT_BC)}, {"income", Num_(True_Income(player))}, {"building", base}};
            // Star Bases on their way that cover it: nothing more to do (the first automatic games named a colony that builds one
            // already, turn after turn).
            if (Queued_Count_(player, BUILDING_STAR_BASE) * COLCALC::command_points.star_base >= over) return {};
            const int32_t builder = Builder_(player, BUILDING_STAR_BASE);
            if (builder >= 0 && Build_Turns_(MOX::colony[builder], BUILDING_STAR_BASE, true) <= SHIP_TURNS) {
                s_recommendation line = Line_(AREA_SHIPS, "mentat.recommend.ships.command_base",
                    {{"screen", Screen_("colony")}, {"star", Colony_Star_(builder)}, {"building", base},
                        {"cost", Num_(COLCALC::Colony_Product_Cost(&MOX::colony[builder], BUILDING_STAR_BASE))},
                        {"bonus", Num_(COLCALC::command_points.star_base)}},
                    "mentat.recommend_why.ships.command_base", args);
                line.orders = {{.kind = ORDER_BUILD, .colony = builder, .product = BUILDING_STAR_BASE}};
                return {line};
            }
            // The income would carry the ship but for the trade goods its builder makes now: say so.
            const int32_t trade = Builder_Trade(player);
            if (trade > 0 && True_Income(player) >= COMMAND_POINT_BC) {
                t_args with_trade = args;
                with_trade.emplace_back("trade", Num_(trade));
                return {None_(AREA_SHIPS, "ships_command_trade", with_trade)};
            }
            return {None_(AREA_SHIPS, "ships_command", args)};
        }

        // Harvesters at a star of the human's colony and no ship of the human there (mentat.md 11.2, B3): the design with the
        // most size points for its price (every ship in orbit wears the swarm down by its size points), built in a colony at
        // that star when one can build it (the ship appears among the harvesters), else where the most industry is.
        std::vector<s_recommendation> Harvester_Ship_Lines_(int16_t player) {
            std::vector<s_recommendation> lines;
            const beasts::s_state* state = beasts::State();
            if (!beasts::enabled || state == nullptr) return lines;
            const s_player& me = MOX::player[player];
            for (int32_t r = 0; r < state->count && r < beasts::MAX_RECORDS; ++r) {
                const int32_t star = state->record[r].kind == beasts::KIND_HARVESTERS ? state->record[r].target : -1;
                if (star < 0 || star >= MAX_STARS) continue;
                bool colony_here = false;
                for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                    const s_colony& c = MOX::colony[i];
                    colony_here = colony_here || (c.owner == player && c.planet >= 0 && c.planet < MAX_PLANETS && MOX::planet[c.planet].star_index == star);
                }
                bool ship_here = false;
                for (int32_t i = 0; i < MOX::NUM_SHIPS; ++i) {
                    ship_here = ship_here || (MOX::ship[i].owner == player && MOX::ship[i].status == 0 && MOX::ship[i].location == star);
                }
                // A ship on its way in a queue there: the advice is being followed.
                for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                    const s_colony& c = MOX::colony[i];
                    if (c.owner != player || c.planet < 0 || c.planet >= MAX_PLANETS || MOX::planet[c.planet].star_index != star) continue;
                    for (const int16_t item : c.producing) ship_here = ship_here || Queued_Ship(item) != nullptr;
                }
                if (!colony_here || ship_here) continue;
                int32_t best = -1;
                int32_t builder = -1;
                int64_t best_score = 0;
                for (int32_t i = 0; i < static_cast<int32_t>(std::size(me.ship_designs)); ++i) {
                    const s_ship_design& d = me.ship_designs[i];
                    if (!Design_Used_(d)) continue;
                    const int64_t score = static_cast<int64_t>(d.size + 1) * 1000 / d.cost;
                    if (best >= 0 && score <= best_score) continue;
                    const int16_t product = COLBLDG::Colony_Production_From_Ship_Design_Index(static_cast<int16_t>(i));
                    int32_t colony = Builder_(player, product, star);
                    if (colony < 0) colony = Builder_(player, product);
                    if (colony < 0) continue;
                    best = i;
                    builder = colony;
                    best_score = score;
                }
                if (best < 0) continue;
                const s_ship_design& d = me.ship_designs[best];
                const std::string name = Design_Name_(d);
                const std::string target = std::string(MOX::star[star].name, strnlen(MOX::star[star].name, sizeof(MOX::star[star].name)));
                const bool here = MOX::planet[MOX::colony[builder].planet].star_index == star;  // appears among them
                s_recommendation line = Line_(AREA_SHIPS, here ? "mentat.recommend.ships.harvesters_here" : "mentat.recommend.ships.harvesters",
                    {{"screen", Screen_("colony")}, {"design", name}, {"star", Colony_Star_(builder)}, {"target", target}},
                    "mentat.recommend_why.ships.harvesters", {{"design", name}, {"points", Num_(d.size + 1)}, {"cost", Num_(d.cost)}});
                line.orders = {{.kind = ORDER_BUILD, .colony = builder,
                    .product = COLBLDG::Colony_Production_From_Ship_Design_Index(static_cast<int16_t>(best))}};
                line.urgent = true;
                lines.push_back(std::move(line));
            }
            return lines;
        }

        // Less than half the galaxy explored and no unarmed ship out: the human's cheapest unarmed design. The computer knows no scouts
        // (its warships explore), so this line is the mentat's own until the movement of ships comes to 12.7.
        std::vector<s_recommendation> Scout_Lines_(int16_t player, const advisor::s_empire_view& view) {
            std::vector<s_recommendation> lines;
            const std::string screen = Screen_("colony");
            const advisor::s_view_self& self = view.self;
            if (self.stars_total > 0 && 2 * self.stars_explored < self.stars_total && !Ship_Out_(player, SHIP_TYPE_COMBAT, true)) {
                const s_player& me = MOX::player[player];
                const int32_t designs = static_cast<int32_t>(std::size(me.ship_designs));
                const auto unarmed = [&me](int32_t i) {
                    const s_ship_design& d = me.ship_designs[i];
                    return Design_Used_(d) && d.ship_type == SHIP_TYPE_COMBAT && Design_Power(d).attack == 0;
                };
                bool queued = Scout_Queued_(player);  // a scout is on its way
                for (int32_t i = 0; i < designs && !queued; ++i) {
                    queued = unarmed(i) && Queued_Anywhere_(player, COLBLDG::Colony_Production_From_Ship_Design_Index(static_cast<int16_t>(i)));
                }
                int32_t best = -1;
                int32_t builder = -1;
                for (int32_t i = 0; i < designs && !queued; ++i) {
                    if (!unarmed(i) || (best >= 0 && me.ship_designs[i].cost >= me.ship_designs[best].cost)) continue;
                    const int32_t colony = Builder_(player, COLBLDG::Colony_Production_From_Ship_Design_Index(static_cast<int16_t>(i)));
                    if (colony < 0) continue;
                    best = i;
                    builder = colony;
                }
                if (best >= 0) {
                    const s_ship_design& d = me.ship_designs[best];
                    lines.push_back(Ship_Line_(player, builder, COLBLDG::Colony_Production_From_Ship_Design_Index(static_cast<int16_t>(best)),
                        "mentat.recommend.ships.scout",
                        {{"screen", screen}, {"design", Design_Name_(d)}, {"star", Colony_Star_(builder)}, {"cost", Num_(d.cost)}},
                        "mentat.recommend_why.ships.scout", {{"explored", Num_(self.stars_explored)}, {"total", Num_(self.stars_total)}}));
                }
            }
            return lines;
        }

        // No ship to build: at war the warship on its way, or that no colony can build an armed design; else the numbers behind "not needed".
        s_recommendation Ships_None_(int16_t player, const advisor::s_empire_view& view) {
            const bool war = At_War(player);
            for (int32_t i = 0; war && i < MOX::NUM_COLONIES; ++i) {
                const s_colony& colony = MOX::colony[i];
                if (colony.owner != player) continue;
                for (const int16_t item : colony.producing) {
                    const s_ship_data* ship = Queued_Warship(item);
                    if (ship != nullptr) return None_(AREA_SHIPS, "ships_warship", {{"design", Design_Name_(ship->d)}, {"star", Colony_Star_(i)}});
                }
            }
            if (war && Best_Warship(player, -1).design < 0) return None_(AREA_SHIPS, "ships_unarmed");
            const advisor::s_view_self& self = view.self;
            const int32_t settlers = Settler_Ships(player, COLONY_PRODUCTION_COLONY_SHIP, SHIP_TYPE_COLONY) +
                                     Settler_Ships(player, COLONY_PRODUCTION_OUTPOST_SHIP, SHIP_TYPE_OUTPOST);
            const bool planets = self.free_planets_in_reach > Planets_Covered(player, self.free_outpost_sites_in_reach);
            return None_(AREA_SHIPS, "ships", {},
                std::string("mentat.recommend_why.ships.") + (planets ? "none_planets" : war ? "none_war" : "none"),
                {{"planets", Num_(self.free_planets_in_reach)}, {"sites", Num_(self.free_outpost_sites_in_reach)}, {"ships", Num_(settlers)},
                    {"explored", Num_(self.stars_explored)}, {"total", Num_(self.stars_total)}});
        }

        // ---- leaders (R3) ----

        constexpr int8_t LEADER_FOR_HIRE = 4;        // s_leader_data::status: waits in its player's pool for hire
        constexpr int32_t LEADER_POOL_TURNS = 30;    // OFFICER::Decrement_Officer_ETA: a pool leader's eta counts up; at 30 it leaves
        constexpr int32_t LEADER_LEAVING_TURNS = 3;  // a pool leader leaving within this many turns may be hired below the reserve,
        constexpr int32_t LEADER_REFILL_TURNS = 10;  // in peace, if the income refills the reserve within this many turns

        std::string Leader_Name_(const s_leader_data& leader) {
            return std::string(leader.name, strnlen(leader.name, sizeof(leader.name)));
        }

        // Where a pool leader is hired: the Leaders screen's tab of its kind, POOL, HIRE (officer.cpp: officer_button_mode 0),
        // then its portrait, which asks Ask_For_Hire. A portrait clicked before HIRE says the leader cannot be sent to the
        // Officers HQ (the author's game on turn 51: "hire Altos" took four tries to find).
        std::string Leader_Path_(const s_leader_data& leader) {
            return texts::Get(leader.type == LEADER_TYPE_SHIP ? "mentat.recommend.leader_path.ship" : "mentat.recommend.leader_path.colony");
        }

        constexpr int8_t LEADER_IN_HQ = 0;   // s_leader_data::status: hired, waits in the Officers HQ until posted

        // Hired leaders idle in the Officers HQ (OFFICER::Set_Officer_To_Player: status 0, no location): a colony leader's
        // skills count only in the system it governs (COLCALC::Colony_Officer reads the star's officer_index), a ship
        // leader's only on the ship it commands, and the HQ pays the upkeep for nothing (the author's game: Gelis, hired on
        // turn 35, sat in the HQ to turn 52 while the line spoke only of the pool). A colony leader goes to the most
        // populous of the systems without a leader, a ship leader to a warship without one; one line per leader.
        constexpr int32_t POST_GAIN_MIN = 100;  // hundredths of a unit a turn: a smaller gain does not choose a post

        // The player's settled colony `index` lies at `star`: the leader of the star governs it.
        bool Governed_(int16_t player, int32_t index, int16_t star) {
            const s_colony& colony = MOX::colony[index];
            return colony.owner == player && colony.outpost_flag == 0 && colony.n_pops > 0 && colony.planet >= 0 && colony.planet < MAX_PLANETS
                && MOX::planet[colony.planet].star_index == star;
        }

        // What a colony leader's skills add to the player's colonies at a star in a turn, in hundredths of a unit: the percentages
        // of colcalc_main.cpp on what the colonies make now (money: one BC a colonist), so about right, not to the unit.
        enum e_post_part : uint8_t { PART_FOOD, PART_INDUSTRY, PART_RESEARCH, PART_MONEY, PART_POLLUTION, PART_COUNT };
        using t_post_gain = std::array<int32_t, PART_COUNT>;
        t_post_gain Post_Gain_(int16_t player, int16_t index, int16_t star) {
            const s_leader_data& leader = MOX::leaders[index];
            const bool pooled = leader.status == LEADER_FOR_HIRE || leader.player_index != player;
            const int32_t level = 1 + (pooled ? OFFICER::Get_Officer_Level(index) : OFFICER::Owned_Officer_Level(index));
            const auto percent = [&leader, level](uint32_t skill, uint32_t better) {
                return leader.special_skills & better ? 15 * level : leader.special_skills & skill ? 10 * level : 0;
            };
            // Morale moves food, industry, research and money by five percent a step, except under Unification.
            int32_t morale = 0;
            if (MOX::player[player].traits[TRAIT_CURRENT_GOVERNMENT] / 2 != GOVERNMENT_UNIFICATION / 2) {
                if (leader.special_skills & LEADER_COLONY_SKILL_SPIRITUAL_LEADER2) {
                    morale = (3 * (level - 1) + 4) / 2 * 5;
                } else if (leader.special_skills & LEADER_COLONY_SKILL_SPIRITUAL_LEADER) {
                    morale = level * 5;
                }
            }
            const int32_t food = morale + percent(LEADER_COLONY_SKILL_FARMING_LEADER, LEADER_COLONY_SKILL_FARMING_LEADER2);
            const int32_t industry = morale + percent(LEADER_COLONY_SKILL_LABOR_LEADER, LEADER_COLONY_SKILL_LABOR_LEADER2);
            const int32_t research = morale + percent(LEADER_COLONY_SKILL_SCIENCE_LEADER, LEADER_COLONY_SKILL_SCIENCE_LEADER2);
            const int32_t money = morale + percent(LEADER_COLONY_SKILL_FINANCIAL_LEADER, LEADER_COLONY_SKILL_FINANCIAL_LEADER2);
            const int32_t pollution = percent(LEADER_COLONY_SKILL_ENVIRONMENTALIST, LEADER_COLONY_SKILL_ENVIRONMENTALIST2);
            t_post_gain gain{};
            for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                if (!Governed_(player, i, star)) continue;
                s_colony colony = MOX::colony[i];
                gain[PART_FOOD] += food * COLCALC::Colony_Job_Production(&colony, ECON_FOOD, nullptr);
                gain[PART_INDUSTRY] += industry * COLCALC::Colony_Job_Production(&colony, ECON_INDUSTRY, nullptr);
                gain[PART_RESEARCH] += research * COLCALC::Colony_Job_Production(&colony, ECON_RESEARCH, nullptr);
                gain[PART_MONEY] += money * colony.n_pops;
                gain[PART_POLLUTION] += pollution * colony.pollution;
            }
            return gain;
        }

        // Where a colony leader does the most good: the system where their skills add the most over the leader who governs it now,
        // else the most populous one without a leader (a new game on turn 90: Filaina, a farming leader, was told to govern
        // Ptolemy, one colonist and no farms, while the farms were at Sol under a weaker one). star -1: nowhere.
        struct s_post {
            int16_t star = -1;
            int16_t other = -1;   // the leader replaced there, or -1
            t_post_gain gain{};   // over that leader
            int32_t value = 0;    // the gain's sum, 0 below POST_GAIN_MIN
        };
        s_post Best_Post_(int16_t player, int16_t index, const std::vector<int16_t>& taken) {
            s_post best;
            int32_t best_pops = 0;
            for (int32_t c = 0; c < MOX::NUM_COLONIES; ++c) {
                const int16_t planet = MOX::colony[c].planet;
                const int16_t at = planet >= 0 && planet < MAX_PLANETS ? MOX::planet[planet].star_index : static_cast<int16_t>(-1);
                if (at < 0 || at >= MOX::NUM_STARS || !Governed_(player, c, at) || at == best.star) continue;
                if (std::find(taken.begin(), taken.end(), at) != taken.end()) continue;
                s_post post;
                post.star = at;
                post.other = MOX::star[at].officer_index[player];
                if (post.other >= MAX_LEADERS) continue;
                post.gain = Post_Gain_(player, index, at);
                if (post.other >= 0) {
                    const t_post_gain now = Post_Gain_(player, post.other, at);
                    for (size_t part = 0; part < now.size(); ++part) post.gain[part] -= now[part];
                }
                post.value = std::accumulate(post.gain.begin(), post.gain.end(), 0);
                if (post.value < POST_GAIN_MIN) post.value = 0;
                if (post.other >= 0 && post.value == 0) continue;  // no better than the leader there
                // Nor in place of a leader who feeds the empire (a new game on turn 109: Brainac for Filaina at Sol, industry +14
                // and research +5, but food -5 with none to spare).
                if (post.gain[PART_FOOD] < 0 && MOX::player[player].surplus_food * 100 + post.gain[PART_FOOD] < 0) continue;
                int32_t pops = 0;
                for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) pops += Governed_(player, i, at) ? MOX::colony[i].n_pops : 0;
                if (best.star >= 0 && (post.value != best.value ? post.value < best.value : pops <= best_pops)) continue;
                best = post;
                best_pops = pops;
            }
            return best;
        }

        // The sentence on what the leader does at that post: "food +5, pollution -3".
        s_text Post_Why_(const s_post& post) {
            const std::string prefix = "mentat.recommend_why.leaders.";
            static constexpr std::array<const char*, PART_COUNT> NAMES = {"part_food", "part_industry", "part_research", "part_money", "part_pollution"};
            std::string parts;
            for (size_t part = 0; part < NAMES.size(); ++part) {
                int32_t units = (std::abs(post.gain[part]) + 50) / 100;
                if (units == 0) continue;
                if ((post.gain[part] < 0) != (part == PART_POLLUTION)) units = -units;
                if (!parts.empty()) parts += ", ";
                parts += Game({prefix + NAMES[part], {{"n", (units > 0 ? "+" : "") + Num_(units)}}, {}});
            }
            const std::string star = Star_Name(post.star);
            if (parts.empty()) return {prefix + "where_pops", {{"star", star}}, {}};
            if (post.other < 0) return {prefix + "where_gain", {{"star", star}, {"parts", parts}}, {}};
            return {prefix + "where_swap", {{"star", star}, {"other", Leader_Name_(MOX::leaders[post.other])}, {"parts", parts}}, {}};
        }

        std::vector<s_recommendation> Post_Lines_(int16_t player) {
            std::vector<s_recommendation> lines;
            std::vector<int16_t> taken;  // systems advised to an idle leader above
            // Armed ships without a leader, the dearest first. The line names one: the grid does not show who commands what (a
            // new game on turn 84: "a warship in the grid", and of two frigates the one clicked already had Keirn).
            std::vector<int16_t> ships;
            for (int16_t i = 0; i < MOX::NUM_SHIPS; ++i) {
                const s_ship_data& ship = MOX::ship[i];
                if (ship.owner != player || ship.status < 0 || ship.status >= 5 || ship.officer_index >= 0 || ship.d.ship_type != SHIP_TYPE_COMBAT) continue;
                if (std::any_of(std::begin(ship.d.ship_weapon), std::end(ship.d.ship_weapon), [](const s_ship_weapons& w) { return w.count > 0; })) {
                    ships.push_back(i);
                }
            }
            std::stable_sort(ships.begin(), ships.end(), [](int16_t a, int16_t b) { return MOX::ship[a].d.cost > MOX::ship[b].d.cost; });
            const auto line = [&](int16_t i, const char* name, t_args extra, t_args why, const s_text& where, uint8_t order, int32_t target) {
                const s_leader_data& leader = MOX::leaders[i];
                const bool ship = leader.type == LEADER_TYPE_SHIP;
                t_args args = {{"screen", Screen_("leaders")}, {"name", Leader_Name_(leader)},
                    {"kind", texts::Get(ship ? "mentat.recommend.leader_kind.ship" : "mentat.recommend.leader_kind.colony")}};
                args.insert(args.end(), extra.begin(), extra.end());
                const int32_t upkeep = OFFICER::Officer_Maintenance(player, i);
                why.emplace_back("upkeep", Num_(upkeep));
                // Some skills draw no pay.
                s_text reason{std::string("mentat.recommend_why.leaders.") + (ship ? "post_ship" : "post_colony") + (upkeep > 0 ? "" : "_free"), why, {}};
                if (!where.key.empty()) {
                    reason = {"mentat.recommend_why.leaders.with_gain", {{"reason", Game(reason)}, {"gain", Game(where)}}, {}};
                }
                lines.push_back(Line_(AREA_LEADERS, std::string("mentat.recommend.leaders.") + name, args, reason.key, reason.args));
                lines.back().orders = {{.kind = order, .leader = i, .target = target}};
            };
            std::vector<int16_t> governors, captains;
            for (int16_t i = 0; i < MAX_LEADERS; ++i) {
                const s_leader_data& leader = MOX::leaders[i];
                if (leader.player_index != player || leader.status != LEADER_IN_HQ) continue;
                (leader.type == LEADER_TYPE_SHIP ? captains : governors).push_back(i);
            }
            // The leader who adds the most chooses first (a new game on turn 116: Kimbazzi, of no use at Ptolemy, took it, and
            // nothing was said of Brainac, whose industry and research skills count there).
            while (!governors.empty()) {
                size_t first = 0;
                s_post post = Best_Post_(player, governors[0], taken);
                for (size_t k = 1; k < governors.size(); ++k) {
                    const s_post next = Best_Post_(player, governors[k], taken);
                    if (next.star < 0 || (post.star >= 0 && next.value <= post.value)) continue;
                    first = k;
                    post = next;
                }
                if (post.star < 0) break;
                taken.push_back(post.star);
                t_args extra = {{"star", Star_Name(post.star)}};
                if (post.other >= 0) extra.emplace_back("other", Leader_Name_(MOX::leaders[post.other]));
                line(governors[first], post.other >= 0 ? "post_swap" : "post_colony", std::move(extra), {}, Post_Why_(post),
                    ORDER_GOVERN, post.star);
                governors.erase(governors.begin() + static_cast<std::ptrdiff_t>(first));
            }
            for (size_t k = 0; k < captains.size() && k < ships.size(); ++k) {
                const s_ship_design& design = MOX::ship[ships[k]].d;
                line(captains[k], "post_ship", {{"ship", std::string(design.name, strnlen(design.name, sizeof(design.name)))}},
                    {{"ships", Num_(static_cast<int32_t>(ships.size() - k))}}, {}, ORDER_CAPTAIN, ships[k]);
            }
            return lines;
        }

        // What a leader brings the empire from the moment of the hire, even idle in the HQ: money (Megawealth) and research
        // (Researcher), as colcalc_main.cpp counts them for every leader owned. A new game on turn 82: Slag was advised with
        // "the income will be 30 a turn", and it became 40.
        struct s_leader_gain {
            int32_t money = 0;
            int32_t research = 0;
        };
        s_leader_gain Leader_Gain_(int16_t player, int16_t index) {
            const s_leader_data& leader = MOX::leaders[index];
            const bool own = leader.player_index == player;
            if (own && (leader.status == 0 || leader.status == 1)) return {};  // in the income already
            s_leader_gain gain;
            if (leader.general_skills & LEADER_GENERAL_SKILL_MEGAWEALTH2) {
                gain.money = 15;
            } else if (leader.general_skills & LEADER_GENERAL_SKILL_MEGAWEALTH) {
                gain.money = 10;
            }
            const int32_t points = 5 * (own ? OFFICER::Owned_Officer_Level(index) : OFFICER::Get_Officer_Level(index)) + 5;
            if (leader.general_skills & LEADER_GENERAL_SKILL_RESEARCHER2) {
                gain.research = points * 15 / 10;
            } else if (leader.general_skills & LEADER_GENERAL_SKILL_RESEARCHER) {
                gain.research = points;
            }
            return gain;
        }

        // The upkeep less the money the leader brings: below zero, the hire raises the income.
        int32_t Leader_Net_Upkeep_(int16_t player, int16_t index) {
            return OFFICER::Officer_Maintenance(player, index) - Leader_Gain_(player, index).money;
        }

        // The reason to hire, with what the leader brings by themselves.
        s_text Leader_Why_(int16_t player, int16_t index, const std::string& key, const t_args& args) {
            const std::string prefix = "mentat.recommend_why.leaders.";
            const s_leader_gain gain = Leader_Gain_(player, index);
            s_text reason{prefix + key, args, {}};
            if (MOX::leaders[index].type != LEADER_TYPE_SHIP) {
                // What the skills do at the best post, when they do something there now.
                const s_post post = Best_Post_(player, index, {});
                if (post.star >= 0 && post.value > 0) {
                    reason = {prefix + "with_gain", {{"reason", Game(reason)}, {"gain", Game(Post_Why_(post))}}, {}};
                }
            }
            if (gain.money == 0 && gain.research == 0) return reason;
            const char* name = gain.research == 0 ? "gain_money" : gain.money == 0 ? "gain_research" : "gain_both";
            const s_text brings{prefix + name, {{"money", Num_(gain.money)}, {"research", Num_(gain.research)}}, {}};
            return {prefix + "with_gain", {{"reason", Game(reason)}, {"gain", Game(brings)}}, {}};
        }

        // A leader not to be hired now: whether waiting helps. In how many turns the present income brings the price above the
        // reserve, against the turns the leader waits in the pool (a new game on turns 66-69: "wait" with 33 BC short, and
        // "beyond your means" with 5 BC short, one turn), or that the income carries neither the price nor the upkeep. `bc` is
        // the treasury after the advised purchase.
        s_text Leader_Outlook_(int32_t bc, int32_t reserve, int32_t income, int32_t cost, int32_t upkeep, int32_t net, int32_t turns_left) {
            const std::string prefix = "mentat.recommend_why.leaders.wait_";
            if (income <= 0 || income < net) return {prefix + "income", {{"income", Num_(income)}, {"upkeep", Num_(upkeep)}}, {}};
            const int32_t ready = std::max(1, (cost + reserve - bc + income - 1) / income);
            return {prefix + (ready < turns_left ? "soon" : "late"), {{"ready", Num_(ready)}}, {}};
        }

        // The most skilled leader of the pool that is of use (a ship leader only with a warship to command) and affordable:
        // the treasury keeps its reserve after the price and the purchases advised under Buildings (`buying`: the author's
        // game on turn 21 was advised both, 98 and 100 BC out of 154), and the income stays at zero or above after the
        // upkeep. Else a leader about to leave the pool, below the reserve on the author's rule (Leaving_ below). Else
        // "nothing urgent" with the reason.
        std::vector<s_recommendation> Leader_Lines_(int16_t player, const advisor::s_empire_view& view, int32_t buying) {
            const s_player& me = MOX::player[player];
            const int32_t reserve = Treasury_Reserve(player);  // as after a purchase
            const int32_t true_income = True_Income(player);
            const int32_t bc = me.bc - buying;
            // A leader offers service in the window at the start of the turn (report.cpp Has_Officer_For_Hire, the same
            // price, OFFICER::Calculate_Officer_Cost = Officer_Cost): the line answers that window first, on the rules of
            // the pool below (the author's game on turn 35: Gelis offered service for 30 BC and the line spoke only of
            // Garron in the pool). Turned down, the leader waits in the pool, to be hired from the Leaders screen.
            const int16_t offered = me.officer_for_hire;
            if (offered >= 0 && offered < MAX_LEADERS) {
                const s_leader_data& leader = MOX::leaders[offered];
                const bool ship = leader.type == LEADER_TYPE_SHIP;
                const int32_t cost = OFFICER::Officer_Cost(player, offered);
                const int32_t upkeep = OFFICER::Officer_Maintenance(player, offered);
                const int32_t net = Leader_Net_Upkeep_(player, offered);
                const t_args args = {{"name", Leader_Name_(leader)},
                    {"kind", texts::Get(ship ? "mentat.recommend.leader_kind.ship" : "mentat.recommend.leader_kind.colony")},
                    {"cost", Num_(cost)}, {"upkeep", Num_(upkeep)}, {"pool", Num_(LEADER_POOL_TURNS)}};  // turned down: eta 0
                const auto answer = [&](uint8_t order, const char* name, const std::string& why_key, t_args why_args) -> std::vector<s_recommendation> {
                    s_recommendation line = Line_(AREA_LEADERS, std::string("mentat.recommend.leaders.") + name, args, why_key, std::move(why_args));
                    line.orders = {{.kind = order, .count = order == ORDER_HIRE ? cost : 0, .leader = offered}};
                    return {line};
                };
                if (ship && view.self.combat_ships <= 0) return answer(ORDER_REJECT, "offer_reject", "mentat.recommend_why.leaders.offer_no_ships", {});
                if (bc - cost < reserve || true_income - net < 0) {
                    return answer(ORDER_REJECT, "offer_reject",
                        buying > 0 ? "mentat.recommend_why.leaders.offer_dear_buy" : "mentat.recommend_why.leaders.offer_dear",
                        {{"bc", Num_(me.bc)}, {"buy", Num_(buying)}, {"reserve", Num_(reserve)}, {"income", Num_(true_income)},
                            {"outlook", Game(Leader_Outlook_(bc, reserve, true_income, cost, upkeep, net, LEADER_POOL_TURNS))}});
                }
                const s_text why = Leader_Why_(player, offered, ship ? "hire_ship" : "hire_colony",
                    {{"left", Num_(bc - cost)}, {"reserve", Num_(reserve)}, {"income", Num_(true_income - net)},
                        {"ships", Num_(view.self.combat_ships)}});
                return answer(ORDER_HIRE, "offer_hire", why.key, why.args);
            }
            // Hired leaders idle in the HQ first: posting costs nothing. The pool's line follows, unless it only says
            // there is nothing to hire.
            std::vector<s_recommendation> lines = Post_Lines_(player);
            const std::vector<s_recommendation> pool = [&]() -> std::vector<s_recommendation> {
                // The author's rule (17.12.2026; the author's game: Garron left the pool on turn 38 while the line said "wait"):
                // a leader leaving within LEADER_LEAVING_TURNS may break into the reserve, in peace only, when the price is in
                // the treasury after the advised purchase and the income after the upkeep stays positive and refills the
                // reserve within LEADER_REFILL_TURNS. Never into a deficit: at bc + surplus_bc < 0 the game scraps buildings
                // and ships (maintain.cpp); research is not paid from the treasury.
                const bool peace = In_Peace(player);
                int16_t leaving = -1;
                int32_t leaving_cost = 0;
                int32_t leaving_upkeep = 0;
                int32_t waiting = 0;
                int16_t best = -1;
                int32_t best_cost = 0;
                int32_t best_upkeep = 0;
                int16_t cheapest = -1;  // the cheapest leader of use: the reason when none is affordable
                int32_t cheapest_cost = 0;
                for (int16_t i = 0; i < MAX_LEADERS; ++i) {
                    const s_leader_data& leader = MOX::leaders[i];
                    if (leader.player_index != player || leader.status != LEADER_FOR_HIRE) continue;
                    ++waiting;
                    if (leader.type == LEADER_TYPE_SHIP && view.self.combat_ships <= 0) continue;
                    const int32_t cost = OFFICER::Officer_Cost(player, i);
                    const int32_t upkeep = OFFICER::Officer_Maintenance(player, i);
                    const int32_t net = Leader_Net_Upkeep_(player, i);
                    if (cheapest < 0 || cost < cheapest_cost) {
                        cheapest = i;
                        cheapest_cost = cost;
                    }
                    if (bc - cost < reserve || true_income - net < 0) {
                        const int32_t left = bc - cost;
                        const int32_t income = true_income - net;
                        if (peace && LEADER_POOL_TURNS - leader.eta <= LEADER_LEAVING_TURNS && left >= 0 && income > 0
                            && (reserve - left + income - 1) / income <= LEADER_REFILL_TURNS
                            && (leaving < 0 || leader.skill_value > MOX::leaders[leaving].skill_value
                                || (leader.skill_value == MOX::leaders[leaving].skill_value && cost < leaving_cost))) {
                            leaving = i;
                            leaving_cost = cost;
                            leaving_upkeep = upkeep;
                        }
                        continue;
                    }
                    if (best >= 0) {
                        const int16_t best_skill = MOX::leaders[best].skill_value;
                        if (leader.skill_value < best_skill || (leader.skill_value == best_skill && cost >= best_cost)) continue;
                    }
                    best = i;
                    best_cost = cost;
                    best_upkeep = upkeep;
                }
                if (waiting == 0) return {None_(AREA_LEADERS, "leaders")};
                if (cheapest < 0) return {None_(AREA_LEADERS, "leaders_no_ships", {{"count", Num_(waiting)}})};
                if (best < 0 && leaving >= 0) {
                    const s_leader_data& leader = MOX::leaders[leaving];
                    const int32_t left = bc - leaving_cost;
                    const int32_t income = true_income - Leader_Net_Upkeep_(player, leaving);
                    const s_text why = Leader_Why_(player, leaving, buying > 0 ? "hire_leaving_buy" : "hire_leaving",
                        {{"left", Num_(left)}, {"reserve", Num_(reserve)}, {"income", Num_(income)},
                            {"refill", Num_((reserve - left + income - 1) / income)}});
                    s_recommendation line = Line_(AREA_LEADERS, "mentat.recommend.leaders.hire_leaving",
                        {{"screen", Screen_("leaders")}, {"name", Leader_Name_(leader)},
                            {"kind", texts::Get(leader.type == LEADER_TYPE_SHIP ? "mentat.recommend.leader_kind.ship" : "mentat.recommend.leader_kind.colony")},
                            {"cost", Num_(leaving_cost)}, {"upkeep", Num_(leaving_upkeep)},
                            {"turns", Num_(std::max<int32_t>(1, LEADER_POOL_TURNS - leader.eta))},
                            {"path", Leader_Path_(leader)}},
                        why.key, why.args);
                    line.orders = {{.kind = ORDER_HIRE, .count = leaving_cost, .leader = leaving}};
                    return {line};
                }
                if (best < 0) {
                    const int32_t upkeep = OFFICER::Officer_Maintenance(player, cheapest);
                    const int32_t turns_left = std::max<int32_t>(1, LEADER_POOL_TURNS - MOX::leaders[cheapest].eta);
                    const s_text outlook = Leader_Outlook_(bc, reserve, true_income, cheapest_cost, upkeep,
                        Leader_Net_Upkeep_(player, cheapest), turns_left);
                    return {None_(AREA_LEADERS, buying > 0 ? "leaders_wait_buy" : "leaders_wait",
                        {{"name", Leader_Name_(MOX::leaders[cheapest])}, {"cost", Num_(cheapest_cost)}, {"upkeep", Num_(upkeep)},
                            {"turns", Num_(turns_left)},  // the author's game: Garron left on turn 38
                            {"bc", Num_(me.bc)}, {"income", Num_(true_income)},
                            {"reserve", Num_(reserve)}, {"buy", Num_(buying)}},
                        outlook.key, outlook.args)};
                }
                const s_leader_data& leader = MOX::leaders[best];
                const bool ship = leader.type == LEADER_TYPE_SHIP;
                const s_text why = Leader_Why_(player, best, ship ? "hire_ship" : "hire_colony",
                    {{"left", Num_(bc - best_cost)}, {"reserve", Num_(reserve)}, {"income", Num_(true_income - Leader_Net_Upkeep_(player, best))},
                        {"ships", Num_(view.self.combat_ships)}});
                s_recommendation line = Line_(AREA_LEADERS, "mentat.recommend.leaders.hire",
                    {{"screen", Screen_("leaders")}, {"name", Leader_Name_(leader)},
                        {"kind", texts::Get(ship ? "mentat.recommend.leader_kind.ship" : "mentat.recommend.leader_kind.colony")},
                        {"cost", Num_(best_cost)}, {"upkeep", Num_(best_upkeep)}, {"path", Leader_Path_(leader)}},
                    why.key, why.args);
                line.orders = {{.kind = ORDER_HIRE, .count = best_cost, .leader = best}};
                return {line};
            }();
            if (lines.empty() || !pool.front().none) lines.insert(lines.end(), pool.begin(), pool.end());
            return lines;
        }

        // ---- research ----

        enum e_app_kind : uint8_t { KIND_OTHER, KIND_WEAPON, KIND_ARMOR, KIND_SHIELD, KIND_RANGE };

        // A ship weapon (beams, missiles, torpedoes, fighters; not bombs, which hit planets, nor the special devices), armour,
        // shields or range (fuel cells, the advisor's range applications). A drive is none of them: SHIPMOVE takes the range
        // from the fuel cells only (shipmove.cpp:332).
        e_app_kind App_Kind_(int16_t app) {
            for (const s_tech_weapon_data& w : TECHDATA::weapons) {
                if (w.tech_app_id != app) continue;
                if (w.type == WEAPON_TYPE_BEAM || w.type == WEAPON_TYPE_MISSILE || w.type == WEAPON_TYPE_TORPEDO || w.type == WEAPON_TYPE_FIGHTER) {
                    return KIND_WEAPON;
                }
            }
            for (const s_tech_armor_data& a : TECHDATA::armor) {
                if (a.tech_app_id == app) return KIND_ARMOR;
            }
            for (const s_tech_shield_data& s : TECHDATA::shields) {
                if (s.tech_app_id == app) return KIND_SHIELD;
            }
            for (const s_tech_fuel_data& f : TECHDATA::fuel) {
                if (f.tech_app_id == app) return KIND_RANGE;
            }
            return advisor::Is_Range_Application(app) ? KIND_RANGE : KIND_OTHER;
        }

        struct s_research_pick {
            int16_t field = 0;
            int16_t app = 0;
            int32_t rank = 0;  // lower first: RANK_* (a needed building by need, war, range, the cheapest)
            bool direct = false;  // the needed building's own application (else an application on the way to its field)
            bool food = false;    // makes food while the empire has none to spare: first among the fields of one cost
            int32_t cost = 0;
            std::string why_key;
            t_args why_args;
        };

        // The research ranks, lower first. A needed building ranks by its need's place in Building_Needs, ten apart (food,
        // first when the empire starves, on its own). While the empire's ships reach no unexplored star (Boxed_In), at
        // peace and under half the galaxy explored, range is the need right after food: the author's decision of
        // 09.12.2026 (their game on turn 13: the scout at Galos reached no star, and the line chose the long way to a
        // morale building). War ranks as the fourth need did before (weapons tie with it).
        constexpr int32_t RANK_FOOD = 10;
        constexpr int32_t RANK_RANGE_BOXED = 15;
        constexpr int32_t RANK_NEED = 20;      // + 10 a need's place
        constexpr int32_t RANK_WAR = 50;       // weapons; armour + 10, shields + 20
        constexpr int32_t RANK_RANGE = 80;
        constexpr int32_t RANK_CHEAPEST = 90;

        // A way to the range that takes longer than this at the present research is no way yet: the cheap fields first (a new
        // game of 24.12.2026: 200 turns of two fields "for range" at 9 points a turn).
        constexpr int32_t RANGE_PATH_TURNS = 2 * SHIP_TURNS;

        // The field the science screen offers once the current one is done: `field` itself, or the next of its group when it
        // is the current one; 0 when none.
        int32_t After_Current_(const s_player& me, int32_t field) {
            if (field <= 0 || field != static_cast<uint8_t>(me.current_research_field)) return std::max(0, field);
            const int32_t next = TECHDATA::technology_fields[field].next_field_id;
            return next > 0 && next < TECH_FIELD_COUNT && next != field && me.tech_fields[next] != RESEARCH_DONE ? next : 0;
        }

        // The field of `group` the science screen offers now (After_Current_); 0 when none.
        int16_t Frontier_Field_(const s_player& me, int32_t group) {
            int32_t field = MOX::first_field_in_group[group];
            for (int32_t steps = 0; field > 0 && field < TECH_FIELD_COUNT && steps < TECH_FIELD_COUNT; ++steps) {
                if (me.tech_fields[field] == RESEARCH_FRONTIER) return static_cast<int16_t>(After_Current_(me, field));
                field = TECHDATA::technology_fields[field].next_field_id;
            }
            return 0;
        }

        // The research under way opens a building of the need (the author's game on turn 115: with the Hydroponic Farm under
        // way the next field still answered the food).
        bool Need_Under_Way_(const s_player& me, const s_building_need& need) {
            const int32_t current = static_cast<uint8_t>(me.current_research_field);
            if (current == 0 || current >= TECH_FIELD_COUNT || me.tech_fields[current] == RESEARCH_DONE) return false;
            for (const int16_t building : need.buildings) {
                const uint16_t app = TECHDATA::buildings[building].tech_app;
                if (app == 0 || app >= TECH_APP_COUNT || me.tech_applications[app] != TECH_RESEARCH_STATUS_AVAILABLE) continue;
                if (TECHDATA::technology_applications[app].tech_field_id != current) continue;
                if (me.traits[TRAIT_CREATIVE] == 1 || app == static_cast<uint8_t>(me.current_research_application)) return true;
            }
            return false;
        }

        // The first range application the player can still learn in the fields after `field` in its group; 0 when none.
        int16_t Range_Further_On_(const s_player& me, int32_t field) {
            int32_t f = TECHDATA::technology_fields[field].next_field_id;
            for (int32_t steps = 0; f > 0 && f < TECH_FIELD_COUNT && steps < TECH_FIELD_COUNT; ++steps) {
                for (const int16_t app : TECHDATA::technology_fields[f].tech) {
                    if (app > 0 && app < TECH_APP_COUNT && App_Kind_(app) == KIND_RANGE &&
                        me.tech_applications[app] == TECH_RESEARCH_STATUS_AVAILABLE) return app;
                }
                const int32_t next = TECHDATA::technology_fields[f].next_field_id;
                if (next == f) break;
                f = next;
            }
            return 0;
        }

        // What the fields from `field` to the one of `app`, further on in its group, cost together.
        int64_t Path_Cost_(s_player& me, int32_t field, int16_t app) {
            int64_t cost = 0;
            for (int32_t f = field, steps = 0; f > 0 && f < TECH_FIELD_COUNT && steps < TECH_FIELD_COUNT; ++steps) {
                cost += COLCALC::Player_Research_Cost(&me, static_cast<int16_t>(f));
                if (f == TECHDATA::technology_applications[app].tech_field_id) break;
                f = TECHDATA::technology_fields[f].next_field_id;
            }
            return cost;
        }

        // The fields to take, the best first; `me` is the player's own record, or a copy of it with another field in work.
        std::vector<s_research_pick> Research_Picks_(int16_t player, s_player& me, const advisor::s_empire_view& view,
            const advisor::s_directive& d, bool has_directive) {
            const std::vector<s_building_need> needs = Building_Needs(player);
            std::string enemy;
            for (int32_t i = 0; i < view.contact_count && i < MAX_PLAYERS && enemy.empty(); ++i) {
                if (At_War_(view.contacts[i])) enemy = Name_(view.contacts[i].player);
            }
            const bool explore = 2 * view.self.stars_explored < view.self.stars_total ||
                (has_directive && d.research_focus == advisor::RESEARCH_PROPULSION);
            const bool boxed = enemy.empty() && 2 * view.self.stars_explored < view.self.stars_total && Boxed_In(player);

            std::vector<s_research_pick> picks;
            for (int32_t group = 1; group <= SCIENCE_GROUPS; ++group) {
                const int16_t field = Frontier_Field_(me, group);
                if (field <= 0) continue;
                const s_tech_field_data& data = TECHDATA::technology_fields[field];
                const int32_t cost = COLCALC::Player_Research_Cost(&me, field);
                int16_t range_further = explore ? Range_Further_On_(me, field) : 0;
                const int32_t rp = me.research_produced == 0x7FFF ? 0 : me.research_produced;
                if (range_further > 0 && rp > 0 && Path_Cost_(me, field, range_further) > static_cast<int64_t>(RANGE_PATH_TURNS) * rp) range_further = 0;
                for (const int16_t app : data.tech) {
                    if (app <= 0 || app >= TECH_APP_COUNT || me.tech_applications[app] != TECH_RESEARCH_STATUS_AVAILABLE) continue;
                    s_research_pick pick;
                    pick.field = field;
                    pick.app = app;
                    pick.cost = cost;
                    pick.rank = -1;
                    pick.food = me.surplus_food <= 0 && Food_Application(app);
                    // A building the empire needs: its own application when its field is offered, any application of the
                    // field offered on the way to it otherwise.
                    for (size_t n = 0; n < needs.size() && pick.rank < 0; ++n) {
                        if (Need_Under_Way_(me, needs[n])) continue;
                        for (const int16_t building : needs[n].buildings) {
                            const uint16_t building_app = TECHDATA::buildings[building].tech_app;
                            if (building_app == 0 || building_app >= TECH_APP_COUNT ||
                                me.tech_applications[building_app] != TECH_RESEARCH_STATUS_AVAILABLE) continue;
                            const int32_t target = TECHDATA::technology_applications[building_app].tech_field_id;
                            // Another building of the current field is not on the way anywhere: the field is done with one.
                            if (target == static_cast<uint8_t>(me.current_research_field)) continue;
                            if (After_Current_(me, Research_Path_Field(me, target)) != field) continue;
                            if (target == field && building_app != static_cast<uint16_t>(app)) continue;
                            pick.rank = std::strcmp(needs[n].why, "research_need_food") == 0 ? RANK_FOOD
                                                                                             : RANK_NEED + 10 * static_cast<int32_t>(n);
                            pick.direct = target == field;
                            const std::string building_name = Table_Name_(TECHDATA::buildings[building].name);
                            const std::string target_name = Table_Name_(TECHDATA::technology_fields[target].name);
                            if (target == field) {
                                pick.why_key = std::string("mentat.advice_why.economy.") + needs[n].why;
                                pick.why_args = {{"field", target_name}, {"building", building_name}};
                            } else {
                                // research_need_food -> mentat.recommend_why.research.path_food
                                pick.why_key = std::string("mentat.recommend_why.research.path_") + (needs[n].why + std::strlen("research_need_"));
                                pick.why_args = {{"target", target_name}, {"building", building_name}, {"field", Table_Name_(data.name)}};
                            }
                            if (needs[n].colony >= 0) pick.why_args.emplace_back("star", Colony_Star_(needs[n].colony));
                            break;
                        }
                    }
                    const e_app_kind kind = App_Kind_(app);
                    if (pick.rank < 0 && !enemy.empty() && (kind == KIND_WEAPON || kind == KIND_ARMOR || kind == KIND_SHIELD)) {
                        pick.rank = RANK_WAR + (kind == KIND_WEAPON ? 0 : kind == KIND_ARMOR ? 10 : 20);
                        const char* what = kind == KIND_WEAPON ? "weapon" : kind == KIND_ARMOR ? "armor" : "shield";
                        pick.why_key = std::string("mentat.recommend_why.research.war_") + what;
                        pick.why_args = {{"name", enemy}};
                    }
                    // Range is the fuel cells, not a drive (the author's game on turn 156 was told to take Ion Drive, 900
                    // points, "for range"); a field on the way to them comes after them and after the needs, boxed in or not.
                    if (pick.rank < 0 && explore && (kind == KIND_RANGE || range_further > 0)) {
                        const bool offered = kind == KIND_RANGE;
                        pick.rank = offered && boxed ? RANK_RANGE_BOXED : RANK_RANGE;
                        pick.direct = offered;
                        pick.why_key = !offered ? "mentat.recommend_why.research.path_range"
                                     : boxed    ? "mentat.recommend_why.research.boxed"
                                                : "mentat.advice_why.focus";
                        pick.why_args = {{"explored", Num_(view.self.stars_explored)}, {"total", Num_(view.self.stars_total)}};
                        if (offered) {
                            pick.why_args.emplace_back("tech", Table_Name_(TECHDATA::technology_applications[app].name));
                        } else {
                            const auto& further = TECHDATA::technology_applications[range_further];
                            pick.why_args.emplace_back("target", Table_Name_(TECHDATA::technology_fields[further.tech_field_id].name));
                            pick.why_args.emplace_back("tech", Table_Name_(further.name));
                            pick.why_args.emplace_back("field", Table_Name_(data.name));
                        }
                    }
                    if (pick.rank < 0) {
                        pick.rank = RANK_CHEAPEST;
                        pick.why_key = pick.food ? "mentat.recommend_why.research.cheapest_food" : "mentat.recommend_why.research.cheapest";
                        pick.why_args = {{"cost", Num_(cost)}, {"tech", Table_Name_(TECHDATA::technology_applications[app].name)}};
                    }
                    picks.push_back(std::move(pick));
                }
            }
            // A field that opens the needed building itself is answered by that building's application: another one of the
            // same field, ranked by a building further on (the author's game: Biospheres "on the way to" Subterranean
            // Farms in the field of the Hydroponic Farm), comes after it, and the line a field keeps is the first.
            std::stable_sort(picks.begin(), picks.end(), [](const s_research_pick& a, const s_research_pick& b) {
                if (a.rank != b.rank) return a.rank < b.rank;
                if (a.direct != b.direct) return a.direct;
                if (a.cost != b.cost) return a.cost < b.cost;
                if (a.food != b.food) return a.food;
                // Within a field a player without the creative trait keeps one application: a building of the economy.
                return Economy_Application(a.app) && !Economy_Application(b.app);
            });
            // One line a field: the player picks one application in it.
            std::vector<s_research_pick> distinct;
            for (s_research_pick& pick : picks) {
                bool seen = false;
                for (const s_research_pick& kept : distinct) seen = seen || kept.field == pick.field;
                if (!seen) distinct.push_back(std::move(pick));
            }
            return distinct;
        }

        // Turns until the current field is done (the science screen's estimate); 0 when no field is in progress, -1 when it
        // gets no research points.
        int32_t Turns_Left_(s_player& me) {
            const int32_t field = static_cast<uint8_t>(me.current_research_field);
            if (field <= 0 || field >= TECH_FIELD_COUNT || me.tech_fields[field] == RESEARCH_DONE) return 0;
            if (me.research_produced <= 0 || me.research_produced == 0x7FFF) return -1;
            if (COLCALC::Player_Research_Cost(&me, static_cast<int16_t>(field)) <= 0) return -1;
            return COLCALC::Player_N_Turns_Until_Research_Complete(&me);
        }

        // A field to change to now: the one in work takes more than SHIP_TURNS turns, and the field you would choose today, were
        // none in work, is done in half of them or fewer. False when the field in work is that choice itself. The points gathered
        // are one sum for all fields (research_accumulated), so a change loses none; `turns` counts them. The author's save of
        // turn 0: Ion Fission, 325 turns at 3 points, and Neobiology at less than half its cost; their word of 24.12.2026 is
        // that the mentat advises the change and says why and how many turns more the present field takes.
        bool Research_Switch_(int16_t player, const advisor::s_empire_view& view, const advisor::s_directive& d, bool has_directive,
            int32_t turns_left, s_research_pick* to, int32_t* turns) {
            const s_player& me = MOX::player[player];
            if (turns_left <= SHIP_TURNS) return false;
            s_player other = me;
            other.current_research_field = 0;
            other.current_research_application = 0;
            std::vector<s_research_pick> picks = Research_Picks_(player, other, view, d, has_directive);
            if (picks.empty() || picks[0].field == static_cast<uint8_t>(me.current_research_field)) return false;
            other.current_research_field = static_cast<decltype(other.current_research_field)>(picks[0].field);
            *turns = Turns_Left_(other);
            if (*turns <= 0 || 2 * *turns > turns_left) return false;
            *to = std::move(picks[0]);
            return true;
        }

        std::vector<s_recommendation> Research_Lines_(int16_t player, const advisor::s_empire_view& view, const advisor::s_directive& d,
            bool has_directive) {
            s_player& me = MOX::player[player];
            std::vector<s_research_pick> picks = Research_Picks_(player, me, view, d, has_directive);
            const int32_t turns = Turns_Left_(me);
            const int32_t current = static_cast<uint8_t>(me.current_research_field);
            const std::string current_name = current > 0 && current < TECH_FIELD_COUNT ? Table_Name_(TECHDATA::technology_fields[current].name) : "";
            const std::string screen = Screen_("science");
            std::vector<s_recommendation> lines;
            s_research_pick to;
            int32_t to_turns = 0;
            const bool change = Research_Switch_(player, view, d, has_directive, turns, &to, &to_turns);
            if (change) {
                lines.push_back(Line_(AREA_RESEARCH, "mentat.recommend.research.change",
                    {{"screen", screen}, {"current", current_name}, {"turns", Num_(turns)},
                        {"field", Table_Name_(TECHDATA::technology_fields[to.field].name)}, {"other", Num_(to_turns)},
                        {"tech", Table_Name_(TECHDATA::technology_applications[to.app].name)}},
                    "mentat.recommend_why.research.change",
                    {{"current", current_name}, {"more", Num_(turns - to_turns)}, {"reason", texts::Expand(to.why_key.c_str(), to.why_args, false)}}));
                lines.back().orders = {{.kind = ORDER_RESEARCH, .product = to.app, .target = to.field}};
                std::erase_if(picks, [&to](const s_research_pick& pick) { return pick.field == to.field; });
            } else if (picks.empty()) {
                if (turns > 0) {
                    lines.push_back(None_(AREA_RESEARCH, "research_running", {{"screen", screen}, {"field", current_name}, {"turns", Num_(turns)}}));
                } else {
                    lines.push_back(None_(AREA_RESEARCH, "research", {{"screen", screen}}));
                }
                return lines;
            }
            for (size_t i = 0; i < picks.size(); ++i) {
                const s_research_pick& pick = picks[i];
                t_args args = {{"screen", screen}, {"field", Table_Name_(TECHDATA::technology_fields[pick.field].name)},
                    {"tech", Table_Name_(TECHDATA::technology_applications[pick.app].name)}};
                const char* name = "research.also";
                bool urgent = false;
                if (i == 0 && !change) {
                    if (turns == 0) {
                        name = "research.choose";
                        urgent = true;
                    } else if (turns < 0) {
                        name = "research.next_stalled";
                        args.emplace_back("current", current_name);
                    } else {
                        name = "research.next";
                        urgent = turns <= RESEARCH_SOON_TURNS;
                        args.emplace_back("current", current_name);
                        args.emplace_back("turns", Num_(turns));
                    }
                }
                // Only the first line can be "the cheapest field": the picks come by cost, so a later one is the cheapest of the
                // rest (the new game on turn 71 called both 400 and 650 points the cheapest).
                std::string why_key = pick.why_key;
                if (why_key == "mentat.recommend_why.research.cheapest" && !lines.empty()) why_key += "_rest";
                s_recommendation line = Line_(AREA_RESEARCH, std::string("mentat.recommend.") + name, std::move(args), why_key, pick.why_args);
                line.urgent = urgent;
                if (i == 0 && !change && turns == 0) line.orders = {{.kind = ORDER_RESEARCH, .product = pick.app, .target = pick.field}};
                lines.push_back(std::move(line));
            }
            return lines;
        }

        // ---- treaties ----

        // The best partner for each treaty: the highest relations among the empires that would take it from you by the
        // classic thresholds; none at war with you, your rival, under an embargo between you, or one the advisor is wary of,
        // and none where the diplomacy screen offers no treaty or turns your ambassador away.
        std::vector<s_recommendation> Treaty_Lines_(int16_t player, const advisor::s_empire_view& view, const advisor::s_directive& d,
            bool has_directive) {
            const advisor::s_view_contact* trade = nullptr;
            const advisor::s_view_contact* research = nullptr;
            const advisor::s_view_contact* alliance = nullptr;
            const advisor::s_view_contact* pact = nullptr;
            const auto better = [](const advisor::s_view_contact* best, const advisor::s_view_contact& c) {
                return best == nullptr || c.relations.value > best->relations.value;
            };
            for (int32_t i = 0; i < view.contact_count && i < MAX_PLAYERS; ++i) {
                const advisor::s_view_contact& c = view.contacts[i];
                if (At_War_(c) || c.our_rival != 0 || !Treaties_Possible(player, c.player) || Audience_Turns(player, c.player) > 0) continue;
                if (has_directive) {
                    const uint8_t attitude = d.attitude[c.player];
                    if (attitude == advisor::ATTITUDE_WARY || attitude == advisor::ATTITUDE_HOSTILE || attitude == advisor::ATTITUDE_WAR) continue;
                }
                const int32_t relations = c.relations.value;
                const int32_t treaty = c.treaty.value;
                const bool blocked = embargo::Blocks_Treaty(player, c.player);
                if (!blocked && treaty != TREATY_NONE && c.trade_treaty.value == 0 && relations >= TRADE_RELATIONS && better(trade, c)) trade = &c;
                if (!blocked && treaty != TREATY_NONE && c.research_treaty.value == 0 && relations >= RESEARCH_RELATIONS && better(research, c)) research = &c;
                if ((treaty == TREATY_PACT || treaty == TREATY_PEACE) && relations >= ALLIANCE_RELATIONS && better(alliance, c)) alliance = &c;
                if (treaty == TREATY_NONE && relations >= PACT_RELATIONS && better(pact, c)) pact = &c;
            }
            const std::string screen = Screen_("diplomacy");
            const auto proposal = [&screen](const char* kind, const advisor::s_view_contact& c) {
                return Line_(AREA_TREATIES, std::string("mentat.advice.") + kind, {{"screen", screen}, {"name", Name_(c.player)}},
                    std::string("mentat.advice_why.") + kind, {{"name", Name_(c.player)}, {"relations", Num_(c.relations.value)}});
            };
            std::vector<s_recommendation> lines;
            if (trade != nullptr && research != nullptr) {
                lines.push_back(Line_(AREA_TREATIES, "mentat.recommend.treaties.both",
                    {{"screen", screen}, {"trade", Name_(trade->player)}, {"research", Name_(research->player)}},
                    "mentat.recommend_why.treaties.both",
                    {{"trade", Name_(trade->player)}, {"trade_relations", Num_(trade->relations.value)},
                        {"research", Name_(research->player)}, {"research_relations", Num_(research->relations.value)}}));
            } else if (trade != nullptr) {
                lines.push_back(proposal("trade", *trade));
            } else if (research != nullptr) {
                lines.push_back(proposal("research_treaty", *research));
            }
            if (alliance != nullptr) lines.push_back(proposal("alliance", *alliance));
            if (pact != nullptr) lines.push_back(proposal("pact", *pact));
            return lines;
        }

        // No threat to act on; at war the line names the enemies instead of saying that nothing threatens.
        s_recommendation Threat_None_(const advisor::s_empire_view& view) {
            std::string names;
            for (int32_t i = 0; i < view.contact_count && i < MAX_PLAYERS; ++i) {
                if (At_War_(view.contacts[i])) names += (names.empty() ? "" : ", ") + Name_(view.contacts[i].player);
            }
            if (names.empty()) return None_(AREA_THREATS, "threats");
            return None_(AREA_THREATS, "threats_war", {{"names", names}});
        }

        s_recommendation Treaty_None_(int16_t player, const advisor::s_empire_view& view) {
            if (view.contact_count > 0 && MOX::player[player].traits[TRAIT_REPULSIVE] != 0) return None_(AREA_TREATIES, "treaties_own_race");
            bool closed = false;  // an empire at peace with you that makes no treaties
            const advisor::s_view_contact* best = nullptr;
            for (int32_t i = 0; i < view.contact_count && i < MAX_PLAYERS; ++i) {
                const advisor::s_view_contact& c = view.contacts[i];
                if (At_War_(c)) continue;
                if (!Treaties_Possible(player, c.player)) {
                    closed = true;
                    continue;
                }
                if (best == nullptr || c.relations.value > best->relations.value) best = &c;
            }
            if (view.contact_count <= 0) return None_(AREA_TREATIES, "treaties_nobody");
            if (best == nullptr) return None_(AREA_TREATIES, closed ? "treaties_closed" : "treaties_war");
            const int32_t closed_turns = Audience_Turns(player, best->player);
            if (closed_turns > 0) {
                return None_(AREA_TREATIES, "treaties_audience", {{"name", Name_(best->player)}, {"turns", Num_(closed_turns)}});
            }
            return None_(AREA_TREATIES, "treaties",
                {{"name", Name_(best->player)}, {"relations", Num_(best->relations.value)}, {"need", Num_(TRADE_RELATIONS)}});
        }

        // ---- spies ----

        int32_t Spies_At_(int16_t player, int32_t target) {
            return MOX::player[player].spies[target] & 0x3F;
        }

        // Nothing to do with the spies, and why: nobody met, no enemy or rival, or the empire is guarded already.
        s_recommendation Spies_None_(int16_t player, const advisor::s_empire_view& view) {
            if (view.contact_count <= 0) return None_(AREA_SPIES, "spies_nobody");
            int32_t abroad = 0;
            for (int16_t t = 0; t < Players_(); ++t) {
                if (t != player) abroad += Spies_At_(player, t);
            }
            const int32_t home = Spies_At_(player, player);
            bool enemy = false;
            for (int32_t i = 0; i < view.contact_count && i < MAX_PLAYERS; ++i) {
                enemy = enemy || At_War_(view.contacts[i]) || view.contacts[i].our_rival != 0;
            }
            return None_(AREA_SPIES, "spies", {{"abroad", Num_(abroad)}, {"home", Num_(home)}},
                !enemy ? "mentat.recommend_why.spies.none_peace" : home > 0 ? "mentat.recommend_why.spies.none_guarded" : "");
        }

        // No counter-spy at home while at war or with a declared rival: build a spy in the colony with the most industry
        // (a new spy stays at home and guards the empire).
        void Counter_Spy_Line_(int16_t player, const advisor::s_empire_view& view, std::vector<s_recommendation>* lines) {
            if (Spies_At_(player, player) > 0) return;
            std::string threat;
            for (int32_t i = 0; i < view.contact_count && i < MAX_PLAYERS && threat.empty(); ++i) {
                const advisor::s_view_contact& c = view.contacts[i];
                if (At_War_(c) || c.our_rival != 0) threat = Name_(c.player);
            }
            if (threat.empty()) return;
            int32_t best = -1;
            int32_t best_net = 0;
            for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                const s_colony& colony = MOX::colony[i];
                if (colony.owner != player || colony.outpost_flag != 0 || colony.n_pops <= 0) continue;
                const int32_t net = colony.production[ECON_INDUSTRY] - colony.maintenance[ECON_INDUSTRY];
                if (best < 0 || net > best_net) {
                    best = i;
                    best_net = net;
                }
            }
            if (best < 0) return;
            lines->push_back(Line_(AREA_SPIES, "mentat.recommend.spies.counter", {{"screen", Screen_("colony")}, {"star", Colony_Star_(best)}},
                "mentat.recommend_why.spies.counter", {{"name", threat}}));
        }
    } // namespace

    void Build_Recommendations(int16_t player, uint8_t detail_level, s_recommendations* out) {
        if (out == nullptr) return;
        *out = s_recommendations{};
        out->stardate = MOX::stardate;
        out->player = player;
        out->detail = detail_level;
        if (player < 0 || player >= Players_() || MOX::player == nullptr) return;
        const s_read_only_scope read_only;
        s_advice_input in;
        if (!Advice_Input(player, &in)) return;
        const advisor::s_empire_view& view = *in.view;

        std::vector<s_advice> advice;
        Collect_Advice(player, detail_level, in, &advice);
        std::stable_sort(advice.begin(), advice.end(), [](const s_advice& a, const s_advice& b) { return a.urgency < b.urgency; });

        // Within an area the evaluators' lines come before the advice of that area (buying, spare food; the settling ships
        // waiting in orbit), the new settling ships and scouts after them.
        std::vector<s_recommendation> areas[AREA_COUNT];
        areas[AREA_SHIPS] = Harvester_Ship_Lines_(player);
        areas[AREA_TREATIES] = Treaty_Lines_(player, view, in.directive, in.has_directive);
        areas[AREA_RESEARCH] = Research_Lines_(player, view, in.directive, in.has_directive);
        int32_t buying = 0;
        for (const s_purchase_plan& plan : in.turn.purchases) buying += plan.price;
        areas[AREA_LEADERS] = Leader_Lines_(player, view, buying);
        for (const s_advice& a : advice) {
            const uint8_t area = Area_Of_(a.kind);
            if (area >= AREA_COUNT) continue;
            s_recommendation line;
            line.area = area;
            line.estimate = a.estimate;
            line.text = a.text;
            line.why = a.why;
            line.orders = a.orders;
            line.urgent = a.kind == ADVICE_ECON_FOOD || a.kind == ADVICE_ECON_IDLE;
            areas[area].push_back(std::move(line));
        }
        Counter_Spy_Line_(player, view, &areas[AREA_SPIES]);
        for (s_recommendation& line : Scout_Lines_(player, view)) areas[AREA_SHIPS].push_back(std::move(line));
        for (s_recommendation& line : Command_Lines_(player)) areas[AREA_SHIPS].push_back(std::move(line));
        // A ship too slow to build is no next step: it comes after the others, so the brief list (one line an area) shows a
        // ship that can be built (the author's game on turn 11: the slow colony ship hid the outpost ship).
        std::stable_partition(areas[AREA_SHIPS].begin(), areas[AREA_SHIPS].end(),
            [](const s_recommendation& line) {
                return line.text.key != "mentat.recommend.ships.slow" && line.text.key != "mentat.recommend.ships.slow_queue";
            });

        if (areas[AREA_THREATS].empty()) areas[AREA_THREATS].push_back(Threat_None_(view));
        if (areas[AREA_BUILD].empty()) areas[AREA_BUILD].push_back(None_(AREA_BUILD, "build"));
        if (areas[AREA_SHIPS].empty()) areas[AREA_SHIPS].push_back(Ships_None_(player, view));
        if (areas[AREA_TREATIES].empty()) areas[AREA_TREATIES].push_back(Treaty_None_(player, view));
        if (areas[AREA_SPIES].empty()) areas[AREA_SPIES].push_back(Spies_None_(player, view));

        const bool detailed = detail_level >= DETAIL_DETAILED;
        for (uint8_t area = 0; area < AREA_COUNT; ++area) {
            std::vector<s_recommendation>& lines = areas[area];
            const size_t limit = area == AREA_BUILD ? (detailed ? lines.size() : static_cast<size_t>(RECOMMEND_BUILD_LINES))
                                                    : (detailed ? static_cast<size_t>(RECOMMEND_LINES) : 1);
            for (size_t i = 0; i < lines.size() && i < limit; ++i) out->lines.push_back(std::move(lines[i]));
        }
        // M2c: the panel's "?" after a line of a new mechanic (the keys only; nothing the line says changes).
        for (s_recommendation& line : out->lines) line.text.mechanic = Mechanic_For_Key(line.text.key);
    }

} // namespace mentat
