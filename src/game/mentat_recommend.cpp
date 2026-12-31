#include "pch.h"

#include "game/game_journal.h"
#include "game/mentat.h"
#include "game/mentat_advice.h"
#include "game/mentat_economy.h"
#include "game/mentat_turn.h"
#include "game/texts.h"

#include "game/advisor.h"
#include "game/advisor_apply.h"
#include "game/advisor_directive.h"
#include "game/advisor_view.h"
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
                case ADVICE_ECON_TAX:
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
                case ADVICE_SABOTEUR:
                case ADVICE_NET_SABOTAGE:
                case ADVICE_NET_UNREST:
                case ADVICE_NET_DATA:
                case ADVICE_COUNTER_HEIGHTEN:
                case ADVICE_COUNTER_NORMAL:
                case ADVICE_SMEAR:
                case ADVICE_SECRET_PUBLIC:
                case ADVICE_SECRET_BLACKMAIL:
                case ADVICE_SECRET_SELL_THIRD:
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

        // ---- ships ----

        int32_t Queued_Count_(int16_t player, int16_t product) {
            int32_t count = 0;
            for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                const s_colony& colony = MOX::colony[i];
                if (colony.owner == player) count += static_cast<int32_t>(std::count(std::begin(colony.producing), std::end(colony.producing), product));
            }
            return count;
        }

        // The numbers of a fleet over its command points. The computer weighs an orbital base by the missing points itself; more weight for
        // the payment they cost did not help it (bench base, 25.12.2026).
        std::vector<s_recommendation> Command_Lines_(int16_t player, const s_computer_turn& turn) {
            const s_player& me = MOX::player[player];
            const int32_t over = me.command_points_used - me.command_points;
            if (over <= 0 || Fleet_Affordable(player, 0, false)) return {};
            const t_args args = {{"used", Num_(me.command_points_used)}, {"points", Num_(me.command_points)}, {"price", Num_(COMMAND_POINT_BC)},
                {"income", Num_(True_Income(player))}, {"building", Table_Name_(TECHDATA::buildings[BUILDING_STAR_BASE].name)}};
            // Star Bases on their way that cover it, or a base among the computer's orders: nothing more to say.
            if (Queued_Count_(player, BUILDING_STAR_BASE) * COLCALC::command_points.star_base >= over) return {};
            if (std::any_of(turn.queues.begin(), turn.queues.end(), [](const s_queue_plan& plan) { return plan.command > 0; })) return {};
            // The income would carry the ship but for the trade goods its builder makes now: say so.
            const int32_t trade = prudence::Builder_Trade(player);
            if (trade > 0 && True_Income(player) >= COMMAND_POINT_BC) {
                t_args with_trade = args;
                with_trade.emplace_back("trade", Num_(trade));
                return {None_(AREA_SHIPS, "ships_command_trade", with_trade)};
            }
            return {None_(AREA_SHIPS, "ships_command", args)};
        }

        // An armed design of the player's that a colony can build now.
        bool Can_Arm_(int16_t player) {
            const s_player& me = MOX::player[player];
            for (int32_t i = 0; i < static_cast<int32_t>(std::size(me.ship_designs)); ++i) {
                const s_ship_design& d = me.ship_designs[i];
                if (d.name[0] == 0 || d.cost <= 0 || d.ship_type != SHIP_TYPE_COMBAT || Design_Power(player, d).attack <= 0) continue;
                const int16_t product = COLBLDG::Colony_Production_From_Ship_Design_Index(static_cast<int16_t>(i));
                for (int32_t c = 0; c < MOX::NUM_COLONIES; ++c) {
                    s_colony& colony = MOX::colony[c];
                    if (colony.owner == player && colony.outpost_flag == 0 && colony.n_pops > 0 && COLCALC::Colony_Can_Build_Product(&colony, product) == 1) return true;
                }
            }
            return false;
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
            if (war && !Can_Arm_(player)) return None_(AREA_SHIPS, "ships_unarmed");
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

        // Some skill of a colony leader counts only in the system they govern: the colony skills, and Commando, for its defence.
        // The others (Diplomat, Famous, Megawealth, Spy Master...) count from the headquarters too, and so does the experience.
        bool Post_Matters_(const s_leader_data& leader) {
            return leader.special_skills != 0 || (leader.general_skills & (LEADER_GENERAL_SKILL_COMMANDO | LEADER_GENERAL_SKILL_COMMANDO2)) != 0;
        }

        // Hired leaders idle in the Officers HQ, one line each: the HQ pays them for nothing (the author's game: Gelis, hired on
        // turn 35, sat there to turn 52 while the line spoke only of the pool).
        std::vector<s_recommendation> Post_Lines_(int16_t player) {  // of those who have something to do at a post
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
                if (!Post_Matters_(MOX::leaders[p.leader])) continue;  // the Alkari on turn 162: Garron, a diplomat, "loses the skills in the HQ"
                t_args extra = {{"star", Star_Name(p.post.star)}};
                if (p.post.other >= 0) extra.emplace_back("other", Leader_Name_(MOX::leaders[p.post.other]));
                line(p.leader, p.post.other >= 0 ? "post_swap" : "post_colony", std::move(extra), {}, Post_Why_(p.post), ORDER_GOVERN, p.post.star);
            }
            return lines;
        }

        // `reason` with the technologies the leader hands over, when the player has them not. The computer does not count them in its
        // choice (leader_rules.h): the player hears of them and decides (a new game on turn 48: Sparky's repair unit, 900 research
        // points at 12 a turn, went unmentioned beside the advice to turn the captain down).
        s_text With_Technologies_(int16_t player, int16_t index, s_text reason, const char* name) {
            const std::vector<int16_t> technologies = leader_rules::Technologies(player, index);
            if (technologies.empty()) return reason;
            std::string names;
            for (const int16_t application : technologies) {
                names += (names.empty() ? "" : ", ") + std::string(TECHDATA::technology_applications[application].name);
            }
            const std::string prefix = "mentat.recommend_why.leaders.";
            const int32_t points = leader_rules::Technology_Worth(player, index);
            const int32_t a_turn = std::max<int32_t>(1, MOX::player[player].research_produced);
            const s_text brings{prefix + name, {{"tech", names}, {"points", Num_(points)}, {"turns", Num_((points + a_turn - 1) / a_turn)}}, {}};
            return {prefix + "with_gain", {{"reason", Game(reason)}, {"gain", Game(brings)}}, {}};
        }

        // Why the computer would not pay for a leader (leader_rules::ANSWER_NO_USE).
        s_text No_Use_(int16_t player, int16_t index) {
            const std::string prefix = "mentat.recommend_why.leaders.payback_";
            const int32_t turns = leader_rules::Payback(player, index);
            s_text why{prefix + "late", {{"payback", Num_(turns)}, {"limit", Num_(advisor::leader_payback_turns)}}, {}};
            if (MOX::leaders[index].type == LEADER_TYPE_SHIP) {
                why = {prefix + "ship", {}, {}};
            } else if (turns == 0) {
                why = {prefix + "never", {{"upkeep", Num_(OFFICER::Officer_Maintenance(player, index))}}, {}};
            }
            return With_Technologies_(player, index, why, "skip_tech");
        }

        // The reason to hire, with what the leader brings by themselves and when that repays the price.
        s_text Leader_Why_(int16_t player, int16_t index, const std::string& key, const t_args& args) {
            const std::string prefix = "mentat.recommend_why.leaders.";
            const leader_rules::s_gain gain = leader_rules::Gain(player, index);
            const bool anywhere = key == "hire_colony" && !Post_Matters_(MOX::leaders[index]);
            s_text reason{prefix + (anywhere ? "hire_anywhere" : key), args, {}};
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
            reason = With_Technologies_(player, index, reason, "gain_tech");
            const int32_t payback = leader_rules::Payback(player, index);
            if (payback == 0) return reason;
            return {prefix + "with_gain", {{"reason", Game(reason)}, {"gain", Game({prefix + "payback", {{"payback", Num_(payback)}}, {}})}}, {}};
        }

        // A leader not to be hired now: whether waiting helps. In how many turns the present income brings the price above the
        // reserve, against the turns the leader waits in the pool (a new game on turns 66-69: "wait" with 33 BC short, and
        // "beyond your means" with 5 BC short, one turn), or that the income carries neither the price nor the upkeep. 
        s_text Leader_Outlook_(int32_t bc, int32_t reserve, int32_t income, int32_t cost, int32_t upkeep, int32_t net, int32_t turns_left) {
            const std::string prefix = "mentat.recommend_why.leaders.wait_";
            if (income <= 0 || income < net) return {prefix + "income", {{"income", Num_(income)}, {"upkeep", Num_(upkeep)}}, {}};
            const int32_t ready = std::max(1, (cost + reserve - bc + income - 1) / income);
            return {prefix + (ready < turns_left ? "soon" : "late"), {{"ready", Num_(ready)}}, {}};
        }

        // The leader the computer hires (leader_rules::Answer and Pool); else why not now.
        std::vector<s_recommendation> Leader_Lines_(int16_t player, const advisor::s_empire_view& view) {
            const s_player& me = MOX::player[player];
            const prudence::s_seat seat(player, 0);
            const leader_rules::s_purse purse = leader_rules::Purse(player);
            const int32_t reserve = purse.reserve;
            const int32_t true_income = purse.income;
            const int32_t bc = purse.bc;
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
                // The Alkari on turn 169: Sparky for 0 BC, with a technology they do not have, "no warships: reject" and not a word of it.
                const auto refuse = [&](s_text why) {
                    if (me.bc >= cost) why = With_Technologies_(player, offered, why, "skip_tech");
                    return answer(ORDER_REJECT, "offer_reject", why.key, why.args);
                };
                if (decision == leader_rules::ANSWER_NO_SHIPS) return refuse({"mentat.recommend_why.leaders.offer_no_ships", {}, {}});
                if (decision == leader_rules::ANSWER_NO_USE) {
                    const s_text why = No_Use_(player, offered);
                    return answer(ORDER_REJECT, "offer_reject", why.key, why.args);
                }
                if (decision == leader_rules::ANSWER_TOO_DEAR) {
                    return refuse({"mentat.recommend_why.leaders.offer_dear",
                        {{"bc", Num_(me.bc)}, {"reserve", Num_(reserve)}, {"income", Num_(true_income)},
                            {"outlook", Game(Leader_Outlook_(bc, reserve, true_income, cost, upkeep, net, leader_rules::POOL_TURNS))}}, {}});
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
                    const s_text why = Leader_Why_(player, leaving, "hire_leaving",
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
                    return {None_(AREA_LEADERS, "leaders_wait",
                        {{"name", Leader_Name_(MOX::leaders[cheapest])}, {"cost", Num_(cheapest_cost)}, {"upkeep", Num_(upkeep)},
                            {"turns", Num_(turns_left)},  // the author's game: Garron left on turn 38
                            {"bc", Num_(me.bc)}, {"income", Num_(true_income)},
                            {"reserve", Num_(reserve)}},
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
            const s_research_plan* change = Research_Change(turn);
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
            for (const s_research_plan& plan : Research_Told(turn)) {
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

        // The treaties the computer proposes this turn, one to a neighbour, to the friendliest first.
        std::vector<s_recommendation> Treaty_Lines_(int16_t player, const advisor::s_empire_view& view, const s_diplomacy_plan& plan) {
            std::vector<std::pair<int32_t, s_recommendation>> offers;
            for (int32_t i = 0; i < view.contact_count && i < MAX_PLAYERS; ++i) {
                const advisor::s_view_contact& c = view.contacts[i];
                const s_treaty_offer offer = Treaty_Offer(plan.with[c.player]);
                if (offer.name == nullptr) continue;
                offers.emplace_back(c.relations.value, Line_(AREA_TREATIES, std::string("mentat.advice.") + offer.name,
                    {{"screen", Screen_("diplomacy")}, {"name", Name_(c.player)}}, std::string("mentat.advice_why.") + offer.name,
                    {{"name", Name_(c.player)}, {"relations", Num_(c.relations.value)}, {"chance", Num_(offer.chance)},
                        {"terms", Treaty_Terms(player, offer)}}));
            }
            std::stable_sort(offers.begin(), offers.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
            std::vector<s_recommendation> lines;
            for (auto& offer : offers) lines.push_back(std::move(offer.second));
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

        s_recommendation Treaty_None_(int16_t player, const advisor::s_empire_view& view, const s_diplomacy_plan& plan) {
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
            const int32_t need = plan.with[best->player].next;
            const bool held = best->treaty.value != TREATY_NONE && best->trade_treaty.value != 0 && best->research_treaty.value != 0;
            return None_(AREA_TREATIES, need > 0 && need <= 100 ? "treaties" : held ? "treaties_held" : "treaties_early",
                {{"name", Name_(best->player)}, {"relations", Num_(best->relations.value)}, {"need", Num_(need)}});
        }

        // ---- spies ----

        int32_t Spies_At_(int16_t player, int32_t target) {
            return MOX::player[player].spies[target] & 0x3F;
        }

        // Nothing to do with the spies, and why: nobody met, or how many more the computer would train.
        s_recommendation Spies_None_(int16_t player, const advisor::s_empire_view& view, const s_computer_turn& turn) {
            if (view.contact_count <= 0) return None_(AREA_SPIES, "spies_nobody");
            int32_t abroad = 0;
            for (int16_t t = 0; t < Players_(); ++t) {
                if (t != player) abroad += Spies_At_(player, t);
            }
            const int32_t home = Spies_At_(player, player);
            const bool queued = std::any_of(turn.queues.begin(), turn.queues.end(), [](const s_queue_plan& plan) { return plan.product == COLONY_PRODUCTION_SPY; });
            return None_(AREA_SPIES, "spies", {{"abroad", Num_(abroad)}, {"home", Num_(home)}},
                turn.spies_wanted <= 0 ? "mentat.recommend_why.spies.none_enough"
                                       : queued ? "mentat.recommend_why.spies.none_build" : "mentat.recommend_why.spies.none_later",
                {{"count", Num_(turn.spies_wanted)}});
        }
    } // namespace

    static void Recommendations_(int16_t player, uint8_t detail_level, const s_advice_input& in, size_t most, s_recommendations* out);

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
        Recommendations_(player, detail_level, in, detail_level >= DETAIL_DETAILED ? static_cast<size_t>(RECOMMEND_LINES) : 1, out);
        for (const s_recommendation& line : out->lines) {
            for (const s_order& order : line.orders) game_journal::Shown({player, order.kind, order.colony, order.product, order.leader, order.target});
        }
    }

    void Every_Recommendation(int16_t player, const s_advice_input& in, s_recommendations* out) {
        *out = s_recommendations{};
        out->stardate = MOX::stardate;
        out->player = player;
        out->detail = DETAIL_DETAILED;
        Recommendations_(player, DETAIL_DETAILED, in, SIZE_MAX, out);
    }

    // `most`: the lines of an area.
    static void Recommendations_(int16_t player, uint8_t detail_level, const s_advice_input& in, size_t most, s_recommendations* out) {
        const advisor::s_empire_view& view = *in.view;

        std::vector<s_advice> advice;
        Collect_Advice(player, detail_level, in, &advice);
        std::stable_sort(advice.begin(), advice.end(), [](const s_advice& a, const s_advice& b) { return a.urgency < b.urgency; });

        // Within an area the ranked lines come before the advice of that area.
        std::vector<s_recommendation> areas[AREA_COUNT];
        areas[AREA_TREATIES] = Treaty_Lines_(player, view, in.turn.diplomacy);
        areas[AREA_RESEARCH] = Research_Lines_(player, in);
        areas[AREA_LEADERS] = Leader_Lines_(player, view);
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
        for (s_recommendation& line : Command_Lines_(player, in.turn)) areas[AREA_SHIPS].push_back(std::move(line));
        // Before a warship is built its design; in quiet times after the other steps.
        const bool warship = std::any_of(in.turn.queues.begin(), in.turn.queues.end(),
            [](const s_queue_plan& plan) { return COLBLDG::Colony_Production_Is_Ship_Design(plan.product); });
        for (s_recommendation& line : Design_Lines_(player, in.turn)) {
            areas[AREA_SHIPS].insert(warship ? areas[AREA_SHIPS].begin() : areas[AREA_SHIPS].end(), std::move(line));
        }
        if (areas[AREA_THREATS].empty()) areas[AREA_THREATS].push_back(Threat_None_(view));
        if (areas[AREA_BUILD].empty()) {
            const bool ship = std::any_of(areas[AREA_SHIPS].begin(), areas[AREA_SHIPS].end(),
                [](const s_recommendation& line) { return line.text.key.starts_with("mentat.recommend.build."); });
            areas[AREA_BUILD].push_back(None_(AREA_BUILD, ship ? "build_ship" : "build"));
        }
        if (areas[AREA_SHIPS].empty()) areas[AREA_SHIPS].push_back(Ships_None_(player, view));
        if (areas[AREA_TREATIES].empty()) areas[AREA_TREATIES].push_back(Treaty_None_(player, view, in.turn.diplomacy));
        if (areas[AREA_SPIES].empty()) areas[AREA_SPIES].push_back(Spies_None_(player, view, in.turn));

        const bool detailed = detail_level >= DETAIL_DETAILED;
        for (uint8_t area = 0; area < AREA_COUNT; ++area) {
            std::vector<s_recommendation>& lines = areas[area];
            const size_t limit = area == AREA_BUILD ? (detailed ? lines.size() : static_cast<size_t>(RECOMMEND_BUILD_LINES))
                                                    : most;
            for (size_t i = 0; i < lines.size() && i < limit; ++i) out->lines.push_back(std::move(lines[i]));
        }
        // M2c: the panel's "?" after a line of a new mechanic (the keys only; nothing the line says changes).
        for (s_recommendation& line : out->lines) line.text.mechanic = Mechanic_For_Key(line.text.key);
    }

} // namespace mentat
