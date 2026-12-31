#include "pch.h"

#include "game/mentat_turn.h"

#include "game/advisor.h"
#include "game/battle_lessons.h"
#include "game/colbldg.h"
#include "game/colcalc.h"
#include "game/defence_worth.h"
#include "game/fleet_worth.h"
#include "game/initship.h"
#include "game/mentat_computer.h"
#include "game/mentat_economy.h"
#include "game/mox.h"
#include "game/pop.h"
#include "game/refit_rules.h"
#include "game/steady_hands.h"
#include "game/techdata.h"
#include "game/texts.h"
#include "game/trade.h"

#include <array>

namespace mentat {
    namespace {
        using t_args = std::vector<std::pair<std::string, std::string>>;

        constexpr int32_t MORALE_STEP = 5;  // percent a step of s_colony::morale, as the colony screen shows it
        constexpr uint8_t URGENT = 1;       // s_advice::urgency: hunger, a colony that builds nothing
        constexpr uint8_t USUAL = 2;

        std::string Num_(int64_t value) {
            return std::to_string(value);
        }

        std::string Signed_(int32_t value) {
            return (value > 0 ? "+" : "") + std::to_string(value);
        }

        std::string Star_(int32_t colony) {
            return Planet_Name(MOX::colony[colony].planet);
        }

        // A part of a line, in the game's bytes as every value of a line (Utf8 converts the values).
        std::string Text_(const std::string& key, const t_args& args) {
            return texts::Expand(key.c_str(), args, false);
        }

        std::string Design_Name_(const s_ship_design& design) {
            std::string name(design.name, strnlen(design.name, sizeof(design.name)));
            name.erase(name.find_last_not_of(' ') + 1);   // the game's own names may end in a space
            return name;
        }

        bool Goods_(int16_t item) {
            return item == COLONY_PRODUCTION_TRADE_GOODS || item == COLONY_PRODUCTION_HOUSING;
        }

        bool Settled_(const s_colony& colony, int16_t player) {
            return colony.owner == player && colony.outpost_flag == 0 && colony.n_pops > 0 && colony.planet >= 0 && colony.planet < MAX_PLANETS;
        }

        // The food a colony under a blockade lacks: nothing is carried there, whatever the empire has to spare (the Alkari on turn 175:
        // Ogeima III starved while the next line named 3 food to spare).
        int32_t Siege_Hunger_(int32_t colony) {
            s_colony& c = MOX::colony[colony];
            return COLCALC::Colony_Is_Blockaded(&c) ? std::max(0, c.maintenance[ECON_FOOD] - c.production[ECON_FOOD]) : 0;
        }

        // The food the empire's colonies lack now: the most of the empire's own shortage and what is not carried where it is needed.
        // `carried`: only where it could be carried, without the colonies under a blockade.
        int32_t Food_Short_(int16_t player, bool carried) {
            int32_t unmet = 0;
            for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                const s_colony& colony = MOX::colony[i];
                if (Settled_(colony, player) && !(carried && Siege_Hunger_(i) > 0)) unmet += std::max(0, colony.maintenance[ECON_FOOD] - colony.production[ECON_FOOD] - colony.imports[ECON_FOOD]);
            }
            return std::max(unmet, -static_cast<int32_t>(MOX::player[player].surplus_food));
        }

        int32_t Settled_Colonies_(int16_t player) {
            int32_t count = 0;
            for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) count += Settled_(MOX::colony[i], player);
            return count;
        }

        // What the empire has more or less of with the building of `plan`, in words; *good: something grows.
        std::string Gains_(const s_queue_plan& plan, bool* good) {
            const struct {
                const char* name;
                int32_t value;
            } gains[] = {{"gain_food", plan.food}, {"gain_industry", plan.industry}, {"gain_research", plan.research},
                {"gain_morale", plan.morale * MORALE_STEP}, {"gain_population", plan.population}, {"gain_growth", plan.growth}, {"gain_command", plan.command},
                {"gain_bc", plan.bc}};
            std::string list;
            for (const auto& gain : gains) {
                if (gain.value == 0) continue;
                *good = *good || gain.value > 0;
                list += (list.empty() ? "" : ", ") + Text_(std::string("mentat.recommend_why.build.") + gain.name, {{"value", Signed_(gain.value)}});
            }
            return list;
        }

        // What an application gives, by the computer's group of it (s_tech_app_data::ai_group, newtech::Calc_Tech_Value).
        const char* Gives_(int16_t application) {
            switch (TECHDATA::technology_applications[application].ai_group) {
                case 0: return "food";
                case 1: return "industry";
                case 2: return "science";
                case 3: return "money";
                case 4: return "pollution";
                case 6:
                case 7: return "growth";
                case 8:
                case 15:
                case 16: return "troops";
                case 9:
                case 10: return "bases";
                case 12: return "spies";
                case 13: return "government";
                case 14: return "command";
                case 18:
                case 23: return "drive";
                case 19:
                case 20: return "bomb";
                case 21:
                case 29: return "missile";
                case 22: return "hull";
                case 24: return "scanner";
                case 25:
                case 27: return "aim";
                case 26:
                case 38: return "beam";
                case 28: return "screen";
                case 30: return "fighter";
                case 31:
                case 32: return "armor";
                case 33:
                case 34: return "shield";
                case 35: return "boarding";
                case 37: return "stealth";
                case 39: return "range";
                case 40: return "morale";
                default: return "special";
            }
        }

        std::string Name_Of_(const char* name) {
            return name != nullptr && name[0] != '\0' ? name : "?";
        }

        struct s_lines {
            int16_t player;
            std::vector<s_advice>* out;

            void Add(e_advice kind, uint8_t urgency, const std::string& key, t_args args, const std::string& why, t_args why_args, std::vector<s_order> orders) {
                s_advice line;
                line.kind = kind;
                line.urgency = urgency;
                if (args.empty() || args[0].first != "screen") args.emplace_back("screen", texts::Get("mentat.screen.colony"));
                line.text = {key, std::move(args), {}};
                line.why = {why, std::move(why_args), {}};
                line.orders = std::move(orders);
                out->push_back(std::move(line));
            }

            void Purchase(const s_purchase_plan& plan, const std::vector<s_purchase_plan>& all) {
                const int16_t item = MOX::colony[plan.colony].producing[0];
                const int32_t bc = MOX::player[player].bc;
                const bool stalled = plan.turns <= 0 || plan.turns > 500;  // Colony_N_Turns_To_Produce of a colony that makes nothing
                std::string worth;
                if (plan.unit > 0) worth = std::string(" ") + texts::Get(plan.unit <= 2 ? "mentat.advice_why.economy.buy_half" : "mentat.advice_why.economy.buy_early");
                if (plan.unit > 0 && plan.behind > 0) worth += " " + texts::Expand("mentat.advice_why.economy.buy_queue", {{"behind", Num_(plan.behind)}}, false);
                if (all.size() > 1) {
                    int32_t total = bc;
                    for (const s_purchase_plan& other : all) total -= other.price;
                    worth += " " + texts::Expand("mentat.advice_why.economy.buy_all", {{"count", Num_(static_cast<int32_t>(all.size()))}, {"total", Num_(total)}}, false);
                }
                Add(ADVICE_ECON_BUY, USUAL, "mentat.advice.economy.buy",
                    {{"star", Star_(plan.colony)}, {"item", Product_Name(player, item)}, {"price", Num_(plan.price)}},
                    stalled ? "mentat.advice_why.economy.buy_stalled" : "mentat.advice_why.economy.buy",
                    {{"price", Num_(plan.price)}, {"bc", Num_(bc)}, {"left", Num_(bc - plan.price)}, {"turns", Num_(plan.turns)}, {"worth", worth}},
                    {{.kind = ORDER_BUY, .colony = plan.colony, .product = item, .count = plan.price}});
            }

            void Tax(const tax_worth::s_choice& tax) {
                const int32_t now = MOX::player[player].tax_rate;
                if (!tax.made || tax.rate == now) return;
                const bool more = tax.rate > now, empty = tax.without < 0;
                const std::string mood = tax.mood <= 0 ? std::string() : " " + texts::Expand("mentat.advice_why.economy.tax_mood", {{"percent", Num_(tax.mood)}}, false);
                const std::string trade = tax.traded <= 0 ? std::string() : " " + texts::Expand("mentat.advice_why.economy.tax_trade", {{"trade", Num_(tax.traded)}}, false);
                Add(ADVICE_ECON_TAX, more && empty ? URGENT : USUAL, std::string("mentat.advice.economy.") + (more ? "tax_raise" : tax.rate > 0 ? "tax_lower" : "tax_end"),
                    {{"screen", texts::Get("mentat.screen.main")}, {"now", Num_(now)}, {"rate", Num_(tax.rate)}},
                    std::string("mentat.advice_why.economy.") + (!more ? tax.anger > 0 ? "tax_anger" : "tax_lower" : !empty ? "tax_cushion" : tax.left < 0 ? "tax_part" : "tax_raise"),
                    {{"left", Num_(tax.left)}, {"lacks", Num_(-tax.left)}, {"short", Num_(-tax.without)}, {"without", Num_(tax.without)}, {"income", Num_(tax.income)}, {"cost", Num_(tax.cost)},
                        {"anger", Num_(tax.anger)}, {"mood", trade + mood}},
                    {{.kind = ORDER_TAX, .count = tax.rate}});
            }

            // Trade goods or housing at the head and something behind them, in a colony the computer would have build: nothing to queue, only to
            // take the head out (the author's game on turn 57: the Colony Base went in behind trade goods). False when that is not so.
            bool Blocked(const s_queue_plan& plan) {
                const s_colony& colony = MOX::colony[plan.colony];
                if (!Goods_(colony.producing[0]) || Goods_(plan.product)) return false;
                for (const int16_t item : colony.producing) {
                    if (item == COLONY_PRODUCTION_NONE || Goods_(item) || item == COLONY_PRODUCTION_REPEAT) continue;
                    const std::string blocker = Product_Name(player, colony.producing[0]);
                    Add(ADVICE_ECON_BLOCKED, URGENT, "mentat.recommend.build.blocked",
                        {{"star", Star_(plan.colony)}, {"blocker", blocker}, {"item", Product_Name(player, item)}},
                        "mentat.recommend_why.build.blocked", {{"blocker", blocker}}, {{.kind = ORDER_UNBLOCK, .colony = plan.colony}});
                    return true;
                }
                return false;
            }

            // The line of a queue with the reason `why`: the item goes to the head, or into a queue that holds nothing.
            void Queue(const s_queue_plan& plan, e_advice kind, int16_t product, int32_t turns, const std::string& why, t_args why_args) {
                const s_colony& colony = MOX::colony[plan.colony];
                const int16_t head = colony.producing[0];
                const bool empty = head == COLONY_PRODUCTION_NONE || Goods_(head);
                if (plan.dropped != DROP_NONE && !empty) {
                    const std::string item = Product_Name(player, head);
                    Add(kind, USUAL, std::string("mentat.recommend.build.") + (colony.producing[1] == product ? "drop" : "instead"),
                        {{"star", Star_(plan.colony)}, {"head", item}, {"item", Product_Name(player, product)}},
                        plan.dropped == DROP_MONEY ? "mentat.recommend_why.build.drop_money" : "mentat.recommend_why.build.drop_siege",
                        {{"star", Star_(plan.colony)}, {"head", item}, {"bc", Num_(MOX::player[player].bc)}, {"upkeep", Num_(MOX::player[player].total_maintenance)}, {"why", Text_(why, why_args)}},
                        {{.kind = ORDER_BUILD_INSTEAD, .colony = plan.colony, .product = product}});
                    return;
                }
                const std::string key = std::string("mentat.recommend.build.") + (empty ? "add" : "first") + (turns > 0 ? "" : "_plain");
                t_args args = {{"star", Star_(plan.colony)}, {"item", Product_Name(player, product)}, {"turns", Num_(turns)}};
                if (!empty) args.emplace_back("head", Product_Name(player, head));
                Add(kind, head == COLONY_PRODUCTION_NONE ? URGENT : USUAL, key, std::move(args), why, std::move(why_args),
                    {{.kind = static_cast<uint8_t>(empty ? ORDER_BUILD : ORDER_BUILD_FIRST), .colony = plan.colony, .product = product}});
            }

            // What a building brings, from the empire worked out with it and without it; what cannot be counted so, by its purpose.
            void Building(const s_queue_plan& plan, int32_t food_short) {
                const std::string base = "mentat.recommend_why.build.";
                const std::string cost = Num_(plan.cost);
                bool good = false;
                const std::string list = Gains_(plan, &good);
                const e_advice kind = MOX::colony[plan.colony].producing[0] == COLONY_PRODUCTION_NONE ? ADVICE_ECON_IDLE : ADVICE_ECON_BUILD;
                t_args why = {{"cost", cost}, {"star", Star_(plan.colony)}, {"building", Product_Name(player, plan.product)}};
                const char* name = "computer";
                bool guards = false;
                {
                    switch (plan.product) {
                        case BUILDING_MARINE_BARRACKS:
                        case BUILDING_ARMOR_BARRACKS:
                        case BUILDING_STAR_BASE:
                        case BUILDING_BATTLESTATION:
                        case BUILDING_STAR_FORTRESS:
                        case BUILDING_MISSILE_BASE:
                        case BUILDING_GROUND_BATTERIES:
                        case BUILDING_FIGHTER_GARRISON:
                        case BUILDING_RADIATION_SHIELD:
                        case BUILDING_FLUX_SHIELD:
                        case BUILDING_BARRIER_SHIELD:
                        case BUILDING_ARTEMIS_SYSTEM_NET:
                        case BUILDING_STELLAR_CONVERTER:
                        case BUILDING_WARP_INTERDICTOR: name = "defence"; guards = true; break;
                        case BUILDING_TERRAFORMING:
                        case BUILDING_GAIA_TRANSFORMATION:
                        case BUILDING_SOIL_ENRICHMENT: name = "planet"; break;
                        case BUILDING_SPACE_ACADEMY: name = "academy"; break;
                        case BUILDING_ALIEN_CONTROL_CENTER: name = "aliens"; break;
                        case BUILDING_ARTIFICIAL_PLANET: name = "new_planet"; break;
                        case BUILDING_DIMENSIONAL_PORTAL: name = "portal"; break;
                        default: break;
                    }
                }
                if (good) {
                    const int32_t siege = Siege_Hunger_(plan.colony);
                    if (siege > 0) food_short = siege;
                    name = guards ? "gains_defence" : plan.food > 0 && food_short > 0 ? (siege > 0 ? "gains_siege" : "gains_food") : "gains";
                    why.emplace_back("gains", list);
                    why.emplace_back("deficit", Num_(food_short));
                    std::string pays = plan.payback > 0 ? " " + Text_(base + "pays", {{"turns", Num_(plan.payback)}}) : std::string();
                    if (plan.defence >= 0) {
                        pays += " " + Text_(base + (plan.defence_cut > 0 ? "defence_waits" : "defence_waits_little"),
                            {{"defence", Product_Name(player, plan.defence)}, {"cut", Num_(plan.defence_cut)}, {"turns", Num_(defence_worth::SPAN)}});
                    }
                    why.emplace_back("pays", std::move(pays));
                }
                if (guards && plan.guard >= 0) {
                    // What it is worth as a defence, by the recorded games, and why its turn has come.
                    name = good ? "gains_guard" : "guard";
                    std::string guard = Text_(base + (plan.guard > 0 ? "guard_cut" : "guard_little"),
                        {{"star", Star_(plan.colony)}, {"cut", Num_(plan.guard)}, {"turns", Num_(defence_worth::SPAN)}});
                    if (plan.last) guard += " " + Text_(base + "guard_last", {});
                    why.emplace_back("guard", std::move(guard));
                }
                why.emplace_back("upkeep", Num_(std::max(0, -plan.bc)));
                Queue(plan, kind, plan.product, plan.turns, base + name, std::move(why));
            }

            // The computer takes the player's best design of the hull it wants (Designs_By_Hull_).
            void Warship(const s_queue_plan& plan) {
                if (plan.design < 0 || plan.design >= static_cast<int32_t>(std::size(MOX::player[player].ship_designs))) return;
                const s_ship_design& design = MOX::player[player].ship_designs[plan.design];
                const s_design_power power = Design_Power(player, design);
                const bool tactical = MOX::settings.strategic_combat_flag == 0;
                t_args why = {{"design", Design_Name_(design)},
                    {"attack", Text_(tactical ? "mentat.recommend_why.ships.damage" : "mentat.recommend_why.ships.attack",
                        {{"value", Num_(tactical ? (refit_rules::Expected_Damage(player, design) + 5) / 10 : power.attack)}})},
                    {"hits", Num_(power.hits)}, {"cost", Num_(design.cost)}};
                std::string reason = Warships_Near_Colonies(player) ? "combat_threat" : "combat_peace";
                for (int32_t other = 0; other < MOX::NUM_PLAYERS && other < MAX_PLAYERS; ++other) {
                    if (other == player || !At_War_With(player, other)) continue;
                    reason = "combat_war";
                    why.emplace_back("name", std::string(MOX::player[other].race_name, strnlen(MOX::player[other].race_name, sizeof(MOX::player[other].race_name))));
                    break;
                }
                if (plan.adds > 0) {
                    reason = plan.instead >= 0 ? "combat_taste" : "combat_worth";
                    why.insert(why.end(), {{"share", Num_(plan.adds)}, {"points", Num_(MOX::player[player].command_points)},
                        {"used", Num_(fleet_worth::Command_Used(player) + (design.size >= 0 && design.size < SHIP_SIZE_COUNT ? COLCALC::ship_command_points_usage[design.size] : 0))}});
                }
                Queue(plan, ADVICE_ECON_WARSHIP, COLBLDG::Colony_Production_From_Ship_Design_Index(static_cast<int16_t>(plan.design)), plan.turns,
                    "mentat.recommend_why.ships." + reason, std::move(why));
            }

            // An old ship rebuilt to the player's design of its hull.
            void Refit(const s_queue_plan& plan) {
                if (plan.ship < 0 || plan.ship >= MOX::NUM_SHIPS || plan.design < 0 || plan.design >= static_cast<int32_t>(std::size(MOX::player[player].ship_designs))) return;
                const s_ship_design& ship = MOX::ship[plan.ship].d;
                const s_ship_design& design = MOX::player[player].ship_designs[plan.design];
                const s_design_power now = Design_Power(player, ship), then = Design_Power(player, design);
                const int16_t head = MOX::colony[plan.colony].producing[0];
                const bool empty = head == COLONY_PRODUCTION_NONE || Goods_(head);
                t_args args = {{"star", Star_(plan.colony)}, {"ship", Design_Name_(ship)}, {"design", Design_Name_(design)}, {"cost", Num_(plan.cost)}, {"turns", Num_(plan.turns)}};
                if (!empty) args.emplace_back("head", Product_Name(player, head));
                // Only the figures that change, and they are the computer's own (refit_rules::Fighting_Power): the damage over a whole
                // battle, since the sum of one volley said "attack 12 instead of 60" of a beam ship in place of one with rockets.
                const std::string base = "mentat.recommend_why.ships.refit";
                std::string changes;
                const auto change = [&changes, &base](const char* name, int32_t was, int32_t is) {
                    if (is != was) changes += (changes.empty() ? "" : ", ") + Text_(base + name, {{"was", Num_(was)}, {"is", Num_(is)}});
                };
                change("_damage", (refit_rules::Expected_Damage(player, ship) + 5) / 10, (refit_rules::Expected_Damage(player, design) + 5) / 10);
                change("_hits", now.hits, then.hits);
                if (changes.empty()) changes = texts::Get((base + "_devices").c_str());
                // The game asks whether the captain goes to the Officers HQ, and refits the ship either way (colrefit.cpp).
                const int16_t officer = MOX::ship[plan.ship].officer_index;
                std::string captain;
                if (officer >= 0 && officer < MAX_LEADERS) {
                    const s_leader_data& leader = MOX::leaders[officer];
                    captain = " " + Text_(base + "_captain", {{"name", std::string(leader.name, strnlen(leader.name, sizeof(leader.name)))}});
                }
                Add(ADVICE_ECON_WARSHIP, USUAL, std::string("mentat.recommend.build.refit") + (empty ? "" : "_first") + (plan.turns > 0 ? "" : "_plain"), std::move(args), base,
                    {{"ship", Design_Name_(ship)}, {"changes", changes}, {"value", Num_(refit_rules::Value(player, ship, design, plan.cost))}, {"captain", captain}},
                    {{.kind = ORDER_REFIT, .colony = plan.colony, .product = plan.ship, .target = plan.design}});
            }

            // Warships sent as the computer sends its own.
            void Fleet(const s_fleet_plan& plan) {
                const char* name = nullptr;
                switch (plan.mission) {
                    case FLEET_ATTACK:
                    case FLEET_RAID: name = "fleet_attack"; break;
                    case FLEET_BLOCKADE: name = "fleet_blockade"; break;
                    case FLEET_STAGE: name = "fleet_stage"; break;
                    case FLEET_INTERCEPT: name = "fleet_intercept"; break;
                    case FLEET_RETREAT: name = "fleet_retreat"; break;
                    case FLEET_LAND: name = "fleet_land"; break;
                    case FLEET_LAND_STAGE: name = "fleet_land_stage"; break;
                    case FLEET_GARRISON: name = "fleet_garrison"; break;
                    case FLEET_WATCH: name = "fleet_watch"; break;
                    case FLEET_ESCORT: name = "fleet_escort"; break;
                }
                if (name == nullptr || plan.ships.empty()) return;
                const bool threat = plan.mission == FLEET_INTERCEPT || plan.mission == FLEET_RETREAT;
                const std::string rival = plan.rival >= 0 && plan.rival < MAX_PLAYERS
                    ? std::string(MOX::player[plan.rival].race_name, strnlen(MOX::player[plan.rival].race_name, sizeof(MOX::player[plan.rival].race_name)))
                   : std::string(texts::Get("mentat.recommend.ships.fleet_monsters"));
                std::string why = std::string("mentat.recommend_why.ships.") + name;
                if (plan.mission == FLEET_STAGE && !At_War(player)) why += "_peace";
                if (plan.mission == FLEET_INTERCEPT && plan.percent > 100) why += "_weak";
                if (plan.mission == FLEET_RAID) why += plan.percent > 0 ? "_easy" : "_bare";
                if (plan.mission == FLEET_BLOCKADE && plan.percent <= 0) why += "_bare";
                std::vector<s_order> orders;
                const bool garrison = plan.mission == FLEET_GARRISON;
                if (garrison && plan.planet < 0) return;
                for (const int16_t ship : plan.ships) {
                    if (garrison) {
                        orders.push_back({.kind = ORDER_GARRISON, .colony = MOX::planet[plan.planet].colony_index, .product = ship});
                    } else {
                        orders.push_back({.kind = ORDER_FLEET, .product = ship, .target = plan.to});
                    }
                }
                const t_args args = {{"screen", texts::Get("mentat.screen.fleet")}, {"from", Star_Name(plan.from)}, {"to", plan.planet >= 0 ? Planet_Name(plan.planet) : Star_Name(plan.to)}, {"name", rival},
                    {"count", Num_(static_cast<int32_t>(plan.ships.size()))}, {"turns", Num_(plan.turns)}, {"percent", Num_(plan.percent)},
                    {"odds", plan.chance < 0 ? std::string() : " " + Text_(plan.mission == FLEET_RETREAT ? "mentat.recommend_why.ships.fleet_odds_stay"
                        : "mentat.recommend_why.ships.fleet_odds", {{"chance", Num_(plan.chance)}})}};
                Add(threat ? ADVICE_DEFEND : ADVICE_ECON_WARSHIP, threat ? 0 : USUAL, std::string("mentat.recommend.ships.") + name, args, why, args, std::move(orders));
                if (plan.left >= 0 && !threat) {
                    s_text& line = out->back().why;
                    line = {plan.mission == FLEET_STAGE ? "mentat.recommend_why.ships.fleet_leaves_home" : "mentat.recommend_why.ships.fleet_leaves",
                        {{"left", Planet_Name(plan.left)}, {"why", Text_(line.key, line.args)}}, {}};
                }
            }

            // A colony ship, or what takes a planet sooner: a Colony Base for a planet of its own system, an outpost ship.
            void Settlers(const s_queue_plan& plan, const advisor::s_view_self& self) {
                const std::string text = "mentat.recommend.ships.", why = "mentat.recommend_why.ships.";
                const std::string star = Star_(plan.colony), item = Product_Name(player, plan.product);
                const std::vector<s_order> orders = {{.kind = ORDER_BUILD_FIRST, .colony = plan.colony, .product = plan.product}};
                if (plan.product == BUILDING_COLONY_BASE && plan.planet >= 0) {
                    Add(ADVICE_COLONIZE, USUAL, text + "base", {{"item", item}, {"star", star}, {"cost", Num_(plan.cost)}, {"world", Planet_Name(plan.planet)}},
                        why + (plan.repaid > 0 ? "repaid" : plan.ship_turns > 0 ? "base" : "base_own"),
                        {{"ship_turns", Num_(plan.ship_turns)}, {"item", item}, {"turns", Num_(plan.turns)}, {"repaid", Num_(plan.repaid)}}, orders);
                } else if (plan.product == COLONY_PRODUCTION_OUTPOST_SHIP && plan.planet >= 0) {
                    t_args args = {{"star", star}, {"cost", Num_(plan.cost)}, {"world", Planet_Name(plan.planet)}, {"stars", Num_(plan.opens)}};
                    Add(ADVICE_COLONIZE, USUAL, text + (plan.ship_turns > 0 ? "outpost_planet" : "outpost_site") + (plan.opens > 0 ? "_opens" : ""), std::move(args),
                        why + (plan.ship_turns > 0 ? "outpost_planet" : "outpost_worth"), {{"ship_turns", Num_(plan.ship_turns)}, {"turns", Num_(plan.turns)}}, orders);
                } else if (plan.product == COLONY_PRODUCTION_COLONY_SHIP && plan.planet >= 0 && plan.repaid > 0) {
                    Add(ADVICE_COLONIZE, USUAL, text + "colony_planet", {{"star", star}, {"cost", Num_(plan.cost)}, {"world", Planet_Name(plan.planet)}},
                        why + "repaid", {{"turns", Num_(plan.turns)}, {"repaid", Num_(plan.repaid)}}, orders);
                } else {
                    const bool colony = plan.product != COLONY_PRODUCTION_OUTPOST_SHIP;
                    Queue(plan, ADVICE_COLONIZE, plan.product, plan.turns, why + (colony ? "colony" : "outpost"),
                        {{"planets", Num_(self.free_planets_in_reach)}, {"sites", Num_(self.free_outpost_sites_in_reach)},
                            {"ships", Num_(colony ? Settler_Ships(player, COLONY_PRODUCTION_COLONY_SHIP, SHIP_TYPE_COLONY)
                                                  : Settler_Ships(player, COLONY_PRODUCTION_OUTPOST_SHIP, SHIP_TYPE_OUTPOST))}});
                }
            }

            // The line just written is a defence the race likes: why it stands before a better building.
            void By_Taste(const s_queue_plan& plan) {
                s_text& why = out->back().why;
                why = {"mentat.recommend_why.build.by_taste", {{"why", Text_(why.key, why.args)}, {"item", Product_Name(player, plan.instead)}}, {}};
            }

            // The sums' answer after the race's, and what the race's choice costs. It carries no order: the first line is the computer's.
            void By_Sums(const s_queue_plan& sums, const s_queue_plan& races, const s_advice_input& in, int32_t food_short) {
                const std::string first = races.design >= 0 ? texts::Get("mentat.recommend.build.sums_warship") : Product_Name(player, races.product);
                const t_args cost = {{"item", Product_Name(player, sums.product)}, {"more", Num_(sums.more)}, {"first", first}};
                if (sums.product == sums.before) {
                    Add(ADVICE_ECON_BUILD, USUAL, "mentat.recommend.build.sums_keep", {{"star", Star_(sums.colony)}, {"item", Product_Name(player, sums.product)}},
                        "mentat.recommend_why.build.sums_keep", cost, {});
                    return;
                }
                const size_t before = out->size();
                Product(sums, in, food_short);
                if (out->size() == before) return;
                s_advice& line = out->back();
                line.text = {"mentat.recommend.build.sums", {{"line", Text_(line.text.key, line.text.args)}}, {}};
                t_args why = cost;
                why.emplace_back("why", Text_(line.why.key, line.why.args));
                line.why = {"mentat.recommend_why.build.sums", std::move(why), {}};
                line.orders.clear();
            }

            void Product(const s_queue_plan& plan, const s_advice_input& in, int32_t food_short) {
                const std::string why = "mentat.recommend_why.build.";
                const s_colony& colony = MOX::colony[plan.colony];
                const s_player& me = MOX::player[player];
                if (plan.target >= 0) {
                    Queue(plan, ADVICE_ECON_WARSHIP, plan.product, plan.turns,
                        why + (plan.product == BUILDING_MARINE_BARRACKS ? "barracks_troops" : plan.siege ? "transport_siege" : "transport_target"),
                        {{"world", Planet_Name(MOX::colony[plan.target].planet)}, {"ships", Num_(plan.troops)}, {"percent", Num_(plan.troops_chance)}});
                    return;
                }
                switch (plan.product) {
                    case COLONY_PRODUCTION_REFIT: Refit(plan); return;
                    case BUILDING_COLONY_BASE:
                    case COLONY_PRODUCTION_COLONY_SHIP:
                    case COLONY_PRODUCTION_OUTPOST_SHIP: Settlers(plan, in.view->self); return;
                    case COLONY_PRODUCTION_SPY: Queue(plan, ADVICE_ECON_BUILD, plan.product, plan.turns, why + "spy", {}); return;
                    case COLONY_PRODUCTION_TRANSPORT_SHIP: Queue(plan, ADVICE_ECON_WARSHIP, plan.product, plan.turns, why + "transport", {}); return;
                    case COLONY_PRODUCTION_FREIGHTERS: {
                        // Freighters bring food from another colony: the hunger of an only colony is not their reason, the settlers are.
                        const bool carried = food_short > 0 && Settled_Colonies_(player) > 1;
                        Queue(plan, carried ? ADVICE_ECON_FOOD : ADVICE_ECON_BUILD, plan.product, plan.turns, why + (carried ? "freighters_short" : "freighters"),
                            {{"deficit", Num_(food_short)}, {"free", Num_(std::max<int32_t>(0, me.surplus_freighters))}});
                        return;
                    }
                    case COLONY_PRODUCTION_HOUSING:
                        Queue(plan, ADVICE_ECON_IDLE, plan.product, 0, why + "housing",
                            {{"star", Star_(plan.colony)}, {"pops", Num_(colony.n_pops)}, {"max", Num_(Colony_Max_Population(colony))}});
                        return;
                    case COLONY_PRODUCTION_TRADE_GOODS: {
                        const int32_t income = True_Income(player);
                        Queue(plan, ADVICE_ECON_IDLE, plan.product, 0, why + (income < 0 || plan.dropped == DROP_MONEY ? "goods_poor" : "goods"),
                            {{"star", Star_(plan.colony)}, {"trade", Num_(Trade_Income(colony))}, {"income", Num_(income)}});
                        return;
                    }
                    default: break;
                }
                if (COLBLDG::Colony_Production_Is_Building(plan.product)) {
                    Building(plan, food_short);
                } else {
                    Warship(plan);
                }
            }

            void Jobs(const s_job_plan& plan, const std::vector<s_job_plan>& all, int32_t food_short, int32_t industry_for_10_research) {
                static constexpr const char* WORK[] = {"farmers", "workers", "scientists"};
                std::vector<s_order> orders;
                std::string moves;
                int32_t change[3];
                for (int32_t i = 0; i < 3; ++i) change[i] = plan.wanted[i] - plan.hands[i];
                for (int32_t from = 0; from < 3; ++from) {
                    for (int32_t to = 0; to < 3; ++to) {
                        const int32_t count = std::min(-change[from], change[to]);
                        if (count <= 0) continue;
                        change[from] += count;
                        change[to] -= count;
                        if (!moves.empty()) moves += texts::Get("mentat.recommend.build.move_and");
                        moves += Text_(std::string("mentat.recommend.build.move_") + WORK[from] + "_" + WORK[to], {{"count", Num_(count)}});
                        orders.push_back({.kind = ORDER_JOBS, .colony = plan.colony, .product = from, .count = count, .target = to});
                    }
                }
                if (orders.empty()) return;
                const struct {
                    const char* name;
                    const int32_t (&value)[2];
                } figures[] = {{"figure_food", plan.food}, {"figure_industry", plan.industry}, {"figure_research", plan.research}};
                std::string list;
                for (const auto& figure : figures) {
                    if (figure.value[0] == figure.value[1]) continue;
                    list += (list.empty() ? "" : ", ") +
                            Text_(std::string("mentat.recommend_why.build.") + figure.name, {{"before", Num_(figure.value[0])}, {"after", Num_(figure.value[1])}});
                }
                const int32_t siege = Siege_Hunger_(plan.colony);
                if (siege > 0) food_short = siege;
                const bool feeds = food_short > 0 && plan.wanted[POP::PROF_FARMER] > plan.hands[POP::PROF_FARMER];
                const int32_t spare = MOX::player[player].surplus_food;
                if (list.empty()) return;  // hands that change places and bring the same are no news
                // Everybody is fed and a farmer more is wanted here: the colony whose farmers go to other work, the most of them.
                const auto leaves = [](const s_job_plan& p) { return p.hands[POP::PROF_FARMER] - p.wanted[POP::PROF_FARMER]; };
                const auto other = std::max_element(all.begin(), all.end(), [&leaves](const s_job_plan& a, const s_job_plan& b) { return leaves(a) < leaves(b); });
                const bool instead = leaves(plan) < 0 && other != all.end() && leaves(*other) > 0;
                const char* why = "jobs";
                if (feeds) {
                    why = siege > 0 ? "jobs_siege" : "jobs_food";
                } else if (spare > 0 && plan.wanted[POP::PROF_FARMER] < plan.hands[POP::PROF_FARMER]) {
                    why = "jobs_spare";
                } else if (plan.wanted[POP::PROF_SCIENTIST] > plan.hands[POP::PROF_SCIENTIST] && Goods_(static_cast<int16_t>(plan.yard[1]))) {
                    why = "jobs_trade";
                } else if (plan.wanted[POP::PROF_WORKER] > plan.hands[POP::PROF_WORKER] && plan.wanted[POP::PROF_SCIENTIST] < plan.hands[POP::PROF_SCIENTIST] &&
                           Goods_(static_cast<int16_t>(plan.yard[0])) && !Goods_(static_cast<int16_t>(plan.yard[1])) && advisor::enabled &&
                           advisor::rules_building_worth && advisor::rules_steady_hands) {
                    why = "jobs_work";
                } else if (food_short > 0) {
                    // Somebody goes hungry: "everyone is fed" would be a lie (a new Human game on turn 13).
                    const bool fed = plan.food[1] >= static_cast<uint8_t>(MOX::colony[plan.colony].maintenance[ECON_FOOD]);
                    why = fed && siege <= 0 && MOX::player[player].n_freighters == 0 ? "jobs_carry" : "jobs_short";
                } else if (instead) {
                    why = "jobs_instead";
                }
                const s_player& me = MOX::player[player];
                const std::string share = Text_(std::string("mentat.recommend_why.build.") + (industry_for_10_research > 0 ? "jobs_share" : "jobs_share_done"),
                    {{"ratio", Num_(industry_for_10_research)}, {"research", Num_(me.research_produced)}, {"industry", Num_(me.industry_produced)}});
                Add(feeds ? ADVICE_ECON_FOOD : ADVICE_ECON_JOBS, feeds ? URGENT : USUAL, "mentat.recommend.build.jobs",
                    {{"star", Star_(plan.colony)}, {"moves", moves}}, std::string("mentat.recommend_why.build.") + why,
                    {{"figures", list}, {"deficit", Num_(food_short)}, {"surplus", Num_(spare)}, {"share", share}, {"other", instead ? Star_(other->colony) : std::string()},
                        {"limit", Num_(steady_hands::SHORT_WORK)}}, std::move(orders));
            }
        };
    } // namespace

    s_design_power Design_Power(int16_t player, const s_ship_design& design) {
        s_design_power power;
        const lessons::s_fighter_arms arms = {INITSHIP::Best_Point_Defense_Weapon(player), INITSHIP::Best_Bomb_Weapon(player)};
        for (const s_ship_weapons& mount : design.ship_weapon) {
            if (mount.type <= 0 || mount.type >= WEAPON_COUNT || mount.count <= 0) continue;
            const s_tech_weapon_data& w = TECHDATA::weapons[mount.type];
            if (w.type == WEAPON_TYPE_BEAM || w.type == WEAPON_TYPE_MISSILE || w.type == WEAPON_TYPE_TORPEDO) {
                power.attack += mount.count * w.max_damage;
            } else if (w.type == WEAPON_TYPE_FIGHTER) {
                // The craft carry the player's point defence beam or bomb; the table gives a bay no damage of its own.
                power.attack += std::max(lessons::Volley_Damage({mount.type, mount.count, mount.specials}, 0, arms) / 10, 1);
            }
        }
        power.hits = refit_rules::Design_Hits(design);
        return power;
    }

    s_treaty_offer Treaty_Offer(const s_neighbour_plan& with) {
        switch (with.offer) {
            case OFFER_ALLIANCE: return {ADVICE_ALLIANCE, "alliance", with.alliance};
            case OFFER_RESEARCH: return {ADVICE_RESEARCH_TREATY, "research_treaty", with.research};
            case OFFER_TRADE: return {ADVICE_TRADE, "trade", with.trade};
            case OFFER_PACT: return {ADVICE_PACT, "pact", with.pact};
            default: return {};
        }
    }

    std::string Treaty_Terms(int16_t player, const s_treaty_offer& offer) {
        const bool research = offer.kind == ADVICE_RESEARCH_TREATY;
        if (!research && offer.kind != ADVICE_TRADE) return {};
        const TRADE::s_terms terms = TRADE::Own_Terms(&MOX::player[player], research);
        const std::string key = std::string("mentat.advice_why.treaty_terms.") + offer.name;
        if (terms.first <= 0 || terms.goal <= 0) return Text_(key + "_little", {});
        return Text_(key, {{"first", Num_(terms.first)}, {"turns", Num_(terms.turns)}, {"goal", Num_(terms.goal)}});
    }

    void Turn_Advice(int16_t player, const s_advice_input& in, std::vector<s_advice>* out) {
        if (out == nullptr || !in.turn.valid || in.view == nullptr) return;
        s_lines lines{player, out};
        const int32_t food_short = Food_Short_(player, true);
        for (const s_fleet_plan& plan : in.turn.fleets) lines.Fleet(plan);
        lines.Tax(in.turn.tax);
        for (const s_purchase_plan& plan : in.turn.purchases) lines.Purchase(plan, in.turn.purchases);
        for (const s_queue_plan& plan : in.turn.queues) {
            const auto sums = std::find_if(in.turn.sums.begin(), in.turn.sums.end(), [&plan](const s_queue_plan& s) { return s.colony == plan.colony; });
            // The race's answer first, then the sums' where it differs; the player told to hear only one gets the engine's other answer
            // in the place of the first.
            const bool other = sums != in.turn.sums.end();
            const s_queue_plan& first = other && taste == TASTE_SUMS ? *sums : plan;
            if (other && taste == TASTE_SUMS && first.product == first.before) continue;  // it stands at the head already
            if (lines.Blocked(first)) continue;
            lines.Product(first, in, food_short);
            if (plan.instead >= 0 && taste != TASTE_SUMS && COLBLDG::Colony_Production_Is_Building(plan.product)) lines.By_Taste(plan);
            if (other && taste == TASTE_BOTH) lines.By_Sums(*sums, plan, in, food_short);
        }
        for (const s_job_plan& plan : in.turn.jobs) lines.Jobs(plan, in.turn.jobs, food_short, in.turn.industry_for_10_research);
        const s_research_plan* change = Research_Change(in.turn);
        const int32_t points = MOX::player[player].research_produced;
        if (change != nullptr) {
            const s_text line = Research_Change_Text(player, in.turn, *change);
            lines.Add(ADVICE_ECON_RESEARCH, USUAL, line.key, line.args, "mentat.recommend_why.research.change", Research_Change_Why(player, in, *change).args,
                {{.kind = ORDER_RESEARCH, .product = change->application, .target = change->field}});
        } else if (in.turn.research_turns == 0 && points > 0 && points != 0x7FFF && !in.turn.research.empty()) {
            const s_research_plan plan = Research_Told(in.turn)[0];
            s_text why = Research_Why(player, in, plan, true);
            lines.Add(ADVICE_ECON_NO_RESEARCH, URGENT, "mentat.recommend.research.choose", Research_Args(plan), why.key, std::move(why.args),
                {{.kind = ORDER_RESEARCH, .product = plan.application, .target = plan.field}});
        }
    }

    std::vector<std::pair<std::string, std::string>> Research_Args(const s_research_plan& plan) {
        return {{"screen", texts::Get("mentat.screen.science")}, {"field", Name_Of_(TECHDATA::technology_fields[plan.field].name)},
            {"tech", Name_Of_(TECHDATA::technology_applications[plan.application].name)}};
    }

    s_text Research_Why(int16_t player, const s_advice_input& in, const s_research_plan& plan, bool first) {
        const std::string base = "mentat.recommend_why.research.";
        const std::string tech = Name_Of_(TECHDATA::technology_applications[plan.application].name);
        if (plan.rule == RESEARCH_HYPER) return {base + "hyper", {}, {}};
        if (plan.rule == RESEARCH_FOOD) return {base + "food", {{"tech", tech}, {"deficit", Num_(Food_Short_(player, false))}}, {}};
        if (plan.rule == RESEARCH_BOXED) {
            return {base + "boxed", {{"tech", tech}, {"explored", Num_(in.view->self.stars_explored)}, {"total", Num_(in.view->self.stars_total)}}, {}};
        }
        bool good = false;
        const std::string gains = plan.building.measured ? Gains_(plan.building, &good) : std::string();
        const auto kind = [&base](int16_t application) { return std::string(texts::Get((base + "gives_" + Gives_(application)).c_str())); };
        const std::string gives = plan.leads > 0 ? Text_(base + "gives_lead", {{"tech", Name_Of_(TECHDATA::technology_applications[plan.leads].name)}, {"turns", Num_(plan.leads_turns)},
                                                       {"gives", kind(plan.leads)}})
            : plan.stronger > 0                  ? Text_(base + "gives_stronger", {{"percent", Num_(plan.stronger)}})
            : good                               ? Text_(base + "gives_building", {{"star", Star_(plan.building.colony)}, {"gains", gains}})
                                                 : kind(plan.application);
        s_text why = {base + "plain", {{"gives", gives}}, {}};
        if (plan.turns > 0) why = {base + (!first ? "also" : plan.most && plan.sums_field == 0 ? "first" : "usual"), {{"gives", gives}, {"turns", Num_(plan.turns)}}, {}};
        if (!first || plan.sums_field == 0 || taste != TASTE_BOTH) return why;
        return {base + "by_taste", {{"why", Text_(why.key, why.args)}, {"field", Name_Of_(TECHDATA::technology_fields[plan.sums_field].name)}, {"percent", Num_(plan.sums_percent)}}, {}};
    }

    std::vector<s_research_plan> Research_Told(const s_computer_turn& turn) {
        std::vector<s_research_plan> told = turn.research;
        const auto liked = std::find_if(told.begin(), told.end(), [](const s_research_plan& p) { return p.sums_field > 0; });
        if (taste != TASTE_SUMS || liked == told.end()) return told;
        const auto sums = std::find_if(told.begin(), told.end(), [&liked](const s_research_plan& p) { return p.field == liked->sums_field; });
        if (sums != told.end() && liked < sums) std::rotate(liked, sums, sums + 1);
        return told;
    }

    s_text Design_Text(int16_t player, const s_design_plan& plan) {
        std::string parts;
        const auto part = [&parts](const std::string& name) { parts += (parts.empty() ? "" : ", ") + name; };
        // Mounts of one weapon that differ in the arc or the refinements are one item; the number stands after the name, which then
        // needs no case or plural in any language.
        std::vector<std::pair<int32_t, int32_t>> weapons;
        for (const s_ship_weapons& mount : plan.design.ship_weapon) {
            if (mount.type <= WEAPON_NO_WEAPONS || mount.type >= WEAPON_COUNT || mount.count <= 0) continue;
            const auto same = std::find_if(weapons.begin(), weapons.end(), [&mount](const auto& seen) { return seen.first == mount.type; });
            if (same != weapons.end()) same->second += mount.count;
            else weapons.emplace_back(mount.type, mount.count);
        }
        for (const auto& [type, count] : weapons) part(Name_Of_(TECHDATA::weapons[type].name) + (count > 1 ? " x" + Num_(count) : ""));
        for (int32_t i = 1; i < SPECIAL_COUNT; ++i) {
            if ((plan.design.special_device_flags[i >> 3] >> (i & 7)) & 1) part(Name_Of_(TECHDATA::specials[i].name));
        }
        return {"mentat.recommend.ships.design",
            {{"design", Design_Name_(MOX::player[player].ship_designs[plan.slot])}, {"parts", std::move(parts)}}, {}};
    }

    s_text Design_Why(const s_design_plan& plan) {
        static constexpr const char* CLASSES[lessons::WEAPON_CLASSES] = {"beam", "missile", "torpedo", "bomb", "fighter", "special"};
        const auto name = [](int32_t weapon_class) { return Text_(std::string("mentat.recommend.weapon_class.") + CLASSES[weapon_class], {}); };
        const std::string key = std::string("mentat.recommend_why.ships.design_") +
            (plan.weapon_class[0] == plan.weapon_class[1] ? "same" : plan.battles > 0 ? "battles" : "usual");
        const t_args args = {{"before", Num_(plan.damage[0])}, {"after", Num_(plan.damage[1])}, {"battles", Num_(plan.battles)},
            {"hits_before", Num_(plan.hits[0])}, {"hits_after", Num_(plan.hits[1])},
            {"old", name(plan.weapon_class[0])}, {"old_yield", Num_(plan.yield[0])},
            {"new", name(plan.weapon_class[1])}, {"new_yield", Num_(plan.yield[1])}};
        if (plan.devices.empty()) return {key, args, {}};
        std::string devices;
        for (const int16_t device : plan.devices) devices += (devices.empty() ? "" : ", ") + Name_Of_(TECHDATA::specials[device].name);
        return {"mentat.recommend_why.ships.design_devices", {{"devices", std::move(devices)}, {"reason", Text_(key, args)}}, {}};
    }

    const s_research_plan* Research_Change(const s_computer_turn& turn) {
        return turn.research_change ? &turn.research_now[0] : nullptr;
    }

    s_text Research_Change_Text(int16_t player, const s_computer_turn& turn, const s_research_plan& to) {
        t_args args = Research_Args(to);
        args.emplace_back("current", Name_Of_(TECHDATA::technology_fields[static_cast<uint8_t>(MOX::player[player].current_research_field)].name));
        args.emplace_back("turns", Num_(turn.research_turns));
        args.emplace_back("other", Num_(to.turns));
        return {"mentat.recommend.research.change", std::move(args), {}};
    }

    s_text Research_Change_Why(int16_t player, const s_advice_input& in, const s_research_plan& to) {
        const s_text reason = Research_Why(player, in, to, true);
        return {"mentat.recommend_why.research.change",
            {{"current", Name_Of_(TECHDATA::technology_fields[static_cast<uint8_t>(MOX::player[player].current_research_field)].name)},
                {"more", Num_(in.turn.research_turns - to.turns)}, {"reason", Text_(reason.key, reason.args)}}, {}};
    }
} // namespace mentat
