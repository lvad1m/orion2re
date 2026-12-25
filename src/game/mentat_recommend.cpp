#include "pch.h"

#include "game/mentat.h"
#include "game/mentat_advice.h"
#include "game/mentat_economy.h"
#include "game/mentat_turn.h"
#include "game/texts.h"

#include "game/advisor.h"
#include "game/advisor_apply.h"
#include "game/advisor_directive.h"
#include "game/advisor_view.h"
#include "game/beasts.h"
#include "game/colbldg.h"
#include "game/colcalc.h"
#include "game/embargo.h"
#include "game/leader_rules.h"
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
            std::string name(d.name, strnlen(d.name, sizeof(d.name)));
            name.erase(name.find_last_not_of(' ') + 1);   // the game's own names may end in a space
            return name;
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

        // A design to explore with: unarmed, or with the fuel tanks the computer gives its scout (the command AD makes one).
        bool Scout_Design_(int16_t player, const s_ship_design& d) {
            return Design_Power(player, d).attack == 0 ||
                ((d.special_device_flags[SPECIAL_EXTENDED_FUEL_TANKS >> 3] >> (SPECIAL_EXTENDED_FUEL_TANKS & 7)) & 1) != 0;
        }

        // Such a ship made for a queue of the player's colonies: a scout on its way.
        bool Scout_Queued_(int16_t player) {
            for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                const s_colony& colony = MOX::colony[i];
                if (colony.owner != player) continue;
                for (const int16_t item : colony.producing) {
                    const s_ship_data* ship = Queued_Ship(item);
                    if (ship != nullptr && ship->d.ship_type == SHIP_TYPE_COMBAT && Scout_Design_(player, ship->d)) return true;
                }
            }
            return false;
        }

        // A live ship of the player of `ship_type`; `unarmed`: only a scout.
        bool Ship_Out_(int16_t player, int8_t ship_type, bool unarmed) {
            for (int32_t i = 0; i < MOX::NUM_SHIPS; ++i) {
                const s_ship_data& ship = MOX::ship[i];
                if (ship.owner != player || ship.status >= SHIP_STATUS_FIRST_NOT_ALIVE || ship.d.ship_type != ship_type) continue;
                if (!unarmed || Scout_Design_(player, ship.d)) return true;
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
                const auto unarmed = [&me, player](int32_t i) {
                    const s_ship_design& d = me.ship_designs[i];
                    return Design_Used_(d) && d.ship_type == SHIP_TYPE_COMBAT && Scout_Design_(player, d);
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

        // Whom to hire and where to post is the computer's own decision (leader_rules.h); here it gets its words.

        std::string Leader_Name_(const s_leader_data& leader) {
            return std::string(leader.name, strnlen(leader.name, sizeof(leader.name)));
        }

        // Where a pool leader is hired: the Leaders screen's tab of its kind, POOL, HIRE (officer.cpp: officer_button_mode 0),
        // then its portrait, which asks Ask_For_Hire. A portrait clicked before HIRE says the leader cannot be sent to the
        // Officers HQ (the author's game on turn 51: "hire Altos" took four tries to find).
        std::string Leader_Path_(const s_leader_data& leader) {
            return texts::Get(leader.type == LEADER_TYPE_SHIP ? "mentat.recommend.leader_path.ship" : "mentat.recommend.leader_path.colony");
        }

        // The sentence on what the leader does at that post: "food +5, pollution -3".
        s_text Post_Why_(const leader_rules::s_post& post) {
            const std::string prefix = "mentat.recommend_why.leaders.";
            static constexpr std::array<const char*, leader_rules::PART_COUNT> NAMES = {"part_food", "part_industry", "part_research", "part_money", "part_pollution"};
            std::string parts;
            for (size_t part = 0; part < NAMES.size(); ++part) {
                int32_t units = (std::abs(post.gain[part]) + 50) / 100;
                if (units == 0) continue;
                if ((post.gain[part] < 0) != (part == leader_rules::PART_POLLUTION)) units = -units;
                if (!parts.empty()) parts += ", ";
                parts += Game({prefix + NAMES[part], {{"n", (units > 0 ? "+" : "") + Num_(units)}}, {}});
            }
            const std::string star = Star_Name(post.star);
            if (parts.empty()) return {prefix + "where_pops", {{"star", star}}, {}};
            if (post.other < 0) return {prefix + "where_gain", {{"star", star}, {"parts", parts}}, {}};
            return {prefix + "where_swap", {{"star", star}, {"other", Leader_Name_(MOX::leaders[post.other])}, {"parts", parts}}, {}};
        }

        // Hired leaders idle in the Officers HQ, one line each: the HQ pays them for nothing (the author's game: Gelis, hired on
        // turn 35, sat there to turn 52 while the line spoke only of the pool).
        std::vector<s_recommendation> Post_Lines_(int16_t player) {
            std::vector<s_recommendation> lines;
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
            // The line of a ship leader names the ship: the grid does not show who commands what (a new game on turn 84: "a warship
            // in the grid", and of two frigates the one clicked already had Keirn).
            for (const leader_rules::s_posting& p : leader_rules::Postings(player)) {
                if (p.ship >= 0) {
                    line(p.leader, "post_ship", {{"ship", Design_Name_(MOX::ship[p.ship].d)}}, {{"ships", Num_(p.ships)}}, {}, ORDER_CAPTAIN, p.ship);
                    continue;
                }
                t_args extra = {{"star", Star_Name(p.post.star)}};
                if (p.post.other >= 0) extra.emplace_back("other", Leader_Name_(MOX::leaders[p.post.other]));
                line(p.leader, p.post.other >= 0 ? "post_swap" : "post_colony", std::move(extra), {}, Post_Why_(p.post), ORDER_GOVERN, p.post.star);
            }
            return lines;
        }

        // Why the computer would not pay for a leader (leader_rules::ANSWER_NO_USE).
        s_text No_Use_(int16_t player, int16_t index) {
            const std::string prefix = "mentat.recommend_why.leaders.payback_";
            if (MOX::leaders[index].type == LEADER_TYPE_SHIP) return {prefix + "ship", {}, {}};
            const int32_t turns = leader_rules::Payback(player, index);
            if (turns == 0) return {prefix + "never", {{"upkeep", Num_(OFFICER::Officer_Maintenance(player, index))}}, {}};
            return {prefix + "late", {{"payback", Num_(turns)}, {"limit", Num_(advisor::leader_payback_turns)}}, {}};
        }

        // The reason to hire, with what the leader brings by themselves and when that repays the price.
        s_text Leader_Why_(int16_t player, int16_t index, const std::string& key, const t_args& args) {
            const std::string prefix = "mentat.recommend_why.leaders.";
            const leader_rules::s_gain gain = leader_rules::Gain(player, index);
            s_text reason{prefix + key, args, {}};
            if (MOX::leaders[index].type != LEADER_TYPE_SHIP) {
                // What the skills do at the best post, when they do something there now.
                const leader_rules::s_post post = leader_rules::Post_If_Hired(player, index);
                if (post.star >= 0 && post.value > 0) {
                    reason = {prefix + "with_gain", {{"reason", Game(reason)}, {"gain", Game(Post_Why_(post))}}, {}};
                }
            }
            if (gain.money != 0 || gain.research != 0) {
                const char* name = gain.research == 0 ? "gain_money" : gain.money == 0 ? "gain_research" : "gain_both";
                const s_text brings{prefix + name, {{"money", Num_(gain.money)}, {"research", Num_(gain.research)}}, {}};
                reason = {prefix + "with_gain", {{"reason", Game(reason)}, {"gain", Game(brings)}}, {}};
            }
            const int32_t payback = leader_rules::Payback(player, index);
            if (payback == 0) return reason;
            return {prefix + "with_gain", {{"reason", Game(reason)}, {"gain", Game({prefix + "payback", {{"payback", Num_(payback)}}, {}})}}, {}};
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

        // The leader to hire (leader_rules::Answer and Pool), paid from what the purchases advised under Buildings leave (`buying`:
        // the author's game on turn 21 was advised both, 98 and 100 BC out of 154); else why not now.
        std::vector<s_recommendation> Leader_Lines_(int16_t player, const advisor::s_empire_view& view, int32_t buying) {
            const s_player& me = MOX::player[player];
            const int32_t reserve = Treasury_Reserve(player);  // as after a purchase
            const int32_t true_income = True_Income(player);
            const int32_t bc = me.bc - buying;
            const leader_rules::s_purse purse = {
                .bc = bc, .reserve = reserve, .income = true_income, .peace = In_Peace(player), .warships = view.self.combat_ships > 0};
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
                const int32_t net = leader_rules::Net_Upkeep(player, offered);
                const t_args args = {{"name", Leader_Name_(leader)},
                    {"kind", texts::Get(ship ? "mentat.recommend.leader_kind.ship" : "mentat.recommend.leader_kind.colony")},
                    {"cost", Num_(cost)}, {"upkeep", Num_(upkeep)}, {"pool", Num_(leader_rules::POOL_TURNS)}};  // turned down: eta 0
                const auto answer = [&](uint8_t order, const char* name, const std::string& why_key, t_args why_args) -> std::vector<s_recommendation> {
                    s_recommendation line = Line_(AREA_LEADERS, std::string("mentat.recommend.leaders.") + name, args, why_key, std::move(why_args));
                    line.orders = {{.kind = order, .count = order == ORDER_HIRE ? cost : 0, .leader = offered}};
                    return {line};
                };
                const leader_rules::e_answer decision = leader_rules::Answer(player, offered, purse);
                if (decision == leader_rules::ANSWER_NO_SHIPS) return answer(ORDER_REJECT, "offer_reject", "mentat.recommend_why.leaders.offer_no_ships", {});
                if (decision == leader_rules::ANSWER_NO_USE) {
                    const s_text why = No_Use_(player, offered);
                    return answer(ORDER_REJECT, "offer_reject", why.key, why.args);
                }
                if (decision == leader_rules::ANSWER_TOO_DEAR) {
                    return answer(ORDER_REJECT, "offer_reject",
                        buying > 0 ? "mentat.recommend_why.leaders.offer_dear_buy" : "mentat.recommend_why.leaders.offer_dear",
                        {{"bc", Num_(me.bc)}, {"buy", Num_(buying)}, {"reserve", Num_(reserve)}, {"income", Num_(true_income)},
                            {"outlook", Game(Leader_Outlook_(bc, reserve, true_income, cost, upkeep, net, leader_rules::POOL_TURNS))}});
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
                const leader_rules::s_pool found = leader_rules::Pool(player, purse);
                if (found.waiting == 0) return {None_(AREA_LEADERS, "leaders")};
                if (found.cheapest < 0 && found.unwanted >= 0) {
                    const s_text why = No_Use_(player, found.unwanted);
                    return {None_(AREA_LEADERS, "leaders_no_use", {{"name", Leader_Name_(MOX::leaders[found.unwanted])},
                        {"cost", Num_(OFFICER::Officer_Cost(player, found.unwanted))}}, why.key, why.args)};
                }
                if (found.cheapest < 0) return {None_(AREA_LEADERS, "leaders_no_ships", {{"count", Num_(found.waiting)}})};
                if (found.leaving >= 0) {
                    const int16_t leaving = found.leaving;
                    const int32_t leaving_cost = OFFICER::Officer_Cost(player, leaving);
                    const int32_t leaving_upkeep = OFFICER::Officer_Maintenance(player, leaving);
                    const s_leader_data& leader = MOX::leaders[leaving];
                    const int32_t left = bc - leaving_cost;
                    const int32_t income = true_income - leader_rules::Net_Upkeep(player, leaving);
                    const s_text why = Leader_Why_(player, leaving, buying > 0 ? "hire_leaving_buy" : "hire_leaving",
                        {{"left", Num_(left)}, {"reserve", Num_(reserve)}, {"income", Num_(income)},
                            {"refill", Num_((reserve - left + income - 1) / income)}});
                    s_recommendation line = Line_(AREA_LEADERS, "mentat.recommend.leaders.hire_leaving",
                        {{"screen", Screen_("leaders")}, {"name", Leader_Name_(leader)},
                            {"kind", texts::Get(leader.type == LEADER_TYPE_SHIP ? "mentat.recommend.leader_kind.ship" : "mentat.recommend.leader_kind.colony")},
                            {"cost", Num_(leaving_cost)}, {"upkeep", Num_(leaving_upkeep)},
                            {"turns", Num_(std::max<int32_t>(1, leader_rules::POOL_TURNS - leader.eta))},
                            {"path", Leader_Path_(leader)}},
                        why.key, why.args);
                    line.orders = {{.kind = ORDER_HIRE, .count = leaving_cost, .leader = leaving}};
                    return {line};
                }
                if (found.best < 0) {
                    const int16_t cheapest = found.cheapest;
                    const int32_t cheapest_cost = OFFICER::Officer_Cost(player, cheapest);
                    const int32_t upkeep = OFFICER::Officer_Maintenance(player, cheapest);
                    const int32_t turns_left = std::max<int32_t>(1, leader_rules::POOL_TURNS - MOX::leaders[cheapest].eta);
                    const s_text outlook = Leader_Outlook_(bc, reserve, true_income, cheapest_cost, upkeep,
                        leader_rules::Net_Upkeep(player, cheapest), turns_left);
                    return {None_(AREA_LEADERS, buying > 0 ? "leaders_wait_buy" : "leaders_wait",
                        {{"name", Leader_Name_(MOX::leaders[cheapest])}, {"cost", Num_(cheapest_cost)}, {"upkeep", Num_(upkeep)},
                            {"turns", Num_(turns_left)},  // the author's game: Garron left on turn 38
                            {"bc", Num_(me.bc)}, {"income", Num_(true_income)},
                            {"reserve", Num_(reserve)}, {"buy", Num_(buying)}},
                        outlook.key, outlook.args)};
                }
                const int16_t best = found.best;
                const int32_t best_cost = OFFICER::Officer_Cost(player, best);
                const int32_t best_upkeep = OFFICER::Officer_Maintenance(player, best);
                const s_leader_data& leader = MOX::leaders[best];
                const bool ship = leader.type == LEADER_TYPE_SHIP;
                const s_text why = Leader_Why_(player, best, ship ? "hire_ship" : "hire_colony",
                    {{"left", Num_(bc - best_cost)}, {"reserve", Num_(reserve)}, {"income", Num_(true_income - leader_rules::Net_Upkeep(player, best))},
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

        // ---- ship designs ----

        // One line: the command redoes all the designs.
        std::vector<s_recommendation> Design_Lines_(int16_t player, const s_computer_turn& turn) {
            if (turn.designs.empty()) return {};
            const s_text line = Design_Text(player, turn.designs[0]);
            const s_text why = Design_Why(turn.designs[0]);
            return {Line_(AREA_SHIPS, line.key, line.args, why.key, why.args)};
        }

        // ---- research ----

        // The present field and its turns, then the fields the computer would take after it (mentat_turn.h Research_*).
        std::vector<s_recommendation> Research_Lines_(int16_t player, const s_advice_input& in) {
            const s_computer_turn& turn = in.turn;
            const int32_t turns = turn.research_turns;
            const int32_t current = static_cast<uint8_t>(MOX::player[player].current_research_field);
            const std::string current_name = current > 0 && current < TECH_FIELD_COUNT ? Table_Name_(TECHDATA::technology_fields[current].name) : "";
            const std::string screen = Screen_("science");
            std::vector<s_recommendation> lines;
            const s_research_plan* change = Research_Change(player, turn);
            if (change != nullptr) {
                const s_text line = Research_Change_Text(player, turn, *change);
                const s_text why = Research_Change_Why(player, in, *change);
                lines.push_back(Line_(AREA_RESEARCH, line.key, line.args, why.key, why.args));
                lines.back().orders = {{.kind = ORDER_RESEARCH, .product = change->application, .target = change->field}};
            } else if (turn.research.empty()) {
                if (turns > 0) {
                    return {None_(AREA_RESEARCH, "research_running", {{"screen", screen}, {"field", current_name}, {"turns", Num_(turns)}})};
                }
                return {None_(AREA_RESEARCH, "research", {{"screen", screen}})};
            }
            for (const s_research_plan& plan : turn.research) {
                if (lines.size() >= RECOMMEND_LINES) break;
                if (change != nullptr && plan.field == change->field) continue;
                const bool first = lines.empty();
                t_args args = Research_Args(plan);
                const char* name = "research.also";
                bool urgent = false;
                if (first && turns == 0) {
                    name = "research.choose";
                    urgent = true;
                } else if (first && turns < 0) {
                    name = "research.next_stalled";
                    args.emplace_back("current", current_name);
                } else if (first) {
                    name = "research.next";
                    urgent = turns <= RESEARCH_SOON_TURNS;
                    args.emplace_back("current", current_name);
                    args.emplace_back("turns", Num_(turns));
                }
                const s_text why = Research_Why(player, in, plan, first);
                s_recommendation line = Line_(AREA_RESEARCH, std::string("mentat.recommend.") + name, std::move(args), why.key, why.args);
                line.urgent = urgent;
                if (first && turns == 0) line.orders = {{.kind = ORDER_RESEARCH, .product = plan.application, .target = plan.field}};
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
        areas[AREA_RESEARCH] = Research_Lines_(player, in);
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
        // Before a warship is built its design; in quiet times after the other steps.
        const bool warship = std::any_of(in.turn.queues.begin(), in.turn.queues.end(),
            [](const s_queue_plan& plan) { return COLBLDG::Colony_Production_Is_Ship_Design(plan.product); });
        for (s_recommendation& line : Design_Lines_(player, in.turn)) {
            areas[AREA_SHIPS].insert(warship ? areas[AREA_SHIPS].begin() : areas[AREA_SHIPS].end(), std::move(line));
        }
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
