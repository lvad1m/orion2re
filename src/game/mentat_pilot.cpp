#include "pch.h"

#include "game/mentat_pilot.h"

#if defined(ORION2RE_DEBUG_BUILD)
#include <fstream>
#include <set>

#include "game/advisor_sources.h"
#include "game/ai_compat.h"
#include "game/aibuild.h"
#include "game/build_queue.h"
#include "game/invasion.h"
#include "game/colbldg.h"
#include "game/mentat_advice.h"
#include "game/mentat_computer.h"
#include "game/mentat_economy.h"
#include "game/officer.h"
#include "game/pop.h"
#include "game/refit_rules.h"
#include "game/texts.h"

namespace mentat_pilot {
    namespace {
        constexpr int32_t QUEUE_SLOTS = 7;        // s_colony::producing
        constexpr uint8_t RESEARCH_DONE = 3;      // s_player::tech_fields
        constexpr int8_t LEADER_FOR_HIRE = 4;     // s_leader_data::status
        using refit_rules::SHIP_IN_REFIT;
        constexpr int8_t SHIP_STATUS_GONE = 5;    // s_ship_data::status, from this one up: not out

        bool enabled = false;
        uint32_t followers = 0;
        bool direct = false;  // the computer's turn itself in place of the list
        bool rehearsing = false;
        bool ungifted = false;
        bool reading = false;
        constexpr int32_t READ_TURNS = 10;
        std::ofstream record;

        bool Mine_(int16_t player, int32_t colony) {
            return colony >= 0 && colony < MOX::NUM_COLONIES && MOX::colony[colony].owner == player && MOX::colony[colony].outpost_flag == 0;
        }

        // The build queue's instruction for `product` (BUILD_QUEUE: the game's own checks of what may be built); END for none.
        uint8_t Instruction_(int32_t product) {
            if (product == COLONY_PRODUCTION_COLONY_SHIP) return BUILD_QUEUE::INSTRUCTION_COLONY_SHIP;
            if (product == COLONY_PRODUCTION_OUTPOST_SHIP) return BUILD_QUEUE::INSTRUCTION_OUTPOST_SHIP;
            if (product == COLONY_PRODUCTION_FREIGHTERS) return BUILD_QUEUE::INSTRUCTION_FREIGHTER_FLEET;
            if (product == COLONY_PRODUCTION_TRANSPORT_SHIP) return BUILD_QUEUE::INSTRUCTION_TRANSPORT;
            if (product == COLONY_PRODUCTION_SPY) return BUILD_QUEUE::INSTRUCTION_SPY;
            if (product == COLONY_PRODUCTION_TRADE_GOODS) return BUILD_QUEUE::INSTRUCTION_TRADE_GOODS;
            if (product == COLONY_PRODUCTION_HOUSING) return BUILD_QUEUE::INSTRUCTION_HOUSING;
            const int16_t item = static_cast<int16_t>(product);
            if (COLBLDG::Colony_Production_Is_Building(item)) return static_cast<uint8_t>(BUILD_QUEUE::INSTRUCTION_BUILDING_BASE + item);
            if (COLBLDG::Colony_Production_Is_Ship_Design(item)) {
                return static_cast<uint8_t>(BUILD_QUEUE::INSTRUCTION_DESIGN1 + COLBLDG::Colony_Production_Ship_Design_Index(item));
            }
            return BUILD_QUEUE::INSTRUCTION_END;
        }

        // As the build list does it: a new item takes trade goods and housing out of the queue (Handle_Queue_Blockers).
        bool Build_(int32_t index, const mentat::s_order& order) {
            const uint8_t item = Instruction_(order.product);
            if (item == BUILD_QUEUE::INSTRUCTION_END) return false;
            s_colony& colony = MOX::colony[index];
            if (direct) COLBLDG::Clear_Colony_Queue(static_cast<int16_t>(index));  // the computer plans one thing at a time
            const auto length = [&colony]() {
                int32_t n = 0;
                while (n < QUEUE_SLOTS && colony.producing[n] != COLONY_PRODUCTION_NONE) ++n;
                return n;
            };
            const bool trade = order.product == COLONY_PRODUCTION_TRADE_GOODS || order.product == COLONY_PRODUCTION_HOUSING;
            if (order.kind == mentat::ORDER_BUILD_INSTEAD) {
                COLBLDG::Delete_From_Colony_Queue(static_cast<int16_t>(index), 0);
                if (colony.producing[0] == order.product) return true;
            }
            if (trade && order.kind != mentat::ORDER_BUILD_FIRST) {
                const int32_t before = length();
                const uint8_t list[] = {BUILD_QUEUE::INSTRUCTION_APPEND, item, BUILD_QUEUE::INSTRUCTION_END};
                return BUILD_QUEUE::Apply_List(static_cast<int16_t>(index), list) && length() > before;
            }
            const uint8_t clear[] = {BUILD_QUEUE::INSTRUCTION_CLEAR_CONTINUOUS, BUILD_QUEUE::INSTRUCTION_END};
            if (!BUILD_QUEUE::Apply_List(static_cast<int16_t>(index), clear)) return false;
            const int32_t before = length();
            const bool first = order.kind == mentat::ORDER_BUILD_FIRST || order.kind == mentat::ORDER_BUILD_INSTEAD;
            if (first) {  // in the queue already, behind the head: moved up
                int32_t slot = 0;
                while (slot < before && colony.producing[slot] != order.product) ++slot;
                if (slot > 0 && slot < before) {
                    for (; slot > 0; --slot) colony.producing[slot] = colony.producing[slot - 1];
                    colony.producing[0] = order.product;
                    return true;
                }
            }
            const uint8_t place = first ? BUILD_QUEUE::INSTRUCTION_PREPEND : BUILD_QUEUE::INSTRUCTION_APPEND;
            const uint8_t list[] = {place, item, BUILD_QUEUE::INSTRUCTION_END};
            if (!BUILD_QUEUE::Apply_List(static_cast<int16_t>(index), list) || length() <= before) return false;
            if (order.kind == mentat::ORDER_BUILD_AFTER) {
                const int16_t added = colony.producing[before];
                for (int32_t slot = before; slot > 1; --slot) colony.producing[slot] = colony.producing[slot - 1];
                if (before >= 1) colony.producing[1] = added;
            }
            return true;
        }

        // As the refit popups and the computer do it: the ship's leader goes to the pool, the ship takes the design at the price of the refit
        // and stands at the head of the queue, in the place of trade goods or housing.
        bool Refit_(int16_t player, const mentat::s_order& order) {
            s_player& me = MOX::player[player];
            if (order.product < 0 || order.product >= MOX::NUM_SHIPS || order.target < 0 || order.target >= static_cast<int32_t>(std::size(me.ship_designs))) return false;
            s_ship_data& ship = MOX::ship[order.product];
            const s_ship_design& design = me.ship_designs[order.target];
            s_colony& colony = MOX::colony[order.colony];
            if (ship.owner != player || ship.status != 0 || ship.d.size != design.size || ship.location != MOX::planet[colony.planet].star_index) return false;
            const uint8_t clear[] = {BUILD_QUEUE::INSTRUCTION_CLEAR_CONTINUOUS, BUILD_QUEUE::INSTRUCTION_END};
            if (!BUILD_QUEUE::Apply_List(static_cast<int16_t>(order.colony), clear) || colony.producing[QUEUE_SLOTS - 1] != COLONY_PRODUCTION_NONE) return false;
            const int16_t cost = AIBUILD::Refit_Cost(&me, &ship.d, &design);
            if (ship.officer_index != -1) {
                OFFICER::Move_Officer_To_Pool(ship.officer_index);
                ship.officer_index = -1;
            }
            ship.d = design;
            ship.d.cost = cost;
            ship.status = SHIP_IN_REFIT;
            for (int32_t slot = QUEUE_SLOTS - 1; slot > 0; --slot) colony.producing[slot] = colony.producing[slot - 1];
            colony.producing[0] = COLBLDG::Colony_Production_From_Ship_Index(static_cast<int16_t>(order.product));
            return true;
        }

        // The colonists the advice counted (mentat_economy.cpp Hands_To_Move_), in the same order.
        bool Move_Hands_(int32_t index, int32_t count, bool to_farms) {
            s_colony& colony = MOX::colony[index];
            int32_t moved = 0;
            for (int32_t i = 0; i < colony.n_pops && moved < count; ++i) {
                const auto pop = POP::Load(&colony.pop[i]);
                if (!POP::Is_Assigned(pop) || POP::Is_Android_Or_Native(pop) || POP::Is_Farmer(pop) == to_farms) continue;
                POP::Set_Prof(&colony.pop[i], to_farms ? POP::PROF_FARMER : POP::PROF_WORKER);
                ++moved;
            }
            return moved > 0;
        }

        // From one work to another, the colonists who gain most by it first.
        bool Move_Jobs_(int32_t index, int32_t count, int32_t from, int32_t to) {
            if (from < 0 || from > 2 || to < 0 || to > 2 || from == to) return false;
            s_colony& colony = MOX::colony[index];
            int32_t moved = 0;
            while (moved < count) {
                int32_t best = -1, best_gain = 0;
                for (int32_t i = 0; i < colony.n_pops; ++i) {
                    const auto pop = POP::Load(&colony.pop[i]);
                    if (POP::Is_Android_Or_Native(pop) || static_cast<int32_t>(POP::Get_Prof(pop)) != from) continue;
                    const int32_t gain = COLCALC::Colony_Pop_Prod_Produced(&colony, &colony.pop[i], static_cast<int16_t>(to)) -
                                         COLCALC::Colony_Pop_Prod_Produced(&colony, &colony.pop[i], static_cast<int16_t>(from));
                    if (best >= 0 && gain <= best_gain) continue;
                    best = i;
                    best_gain = gain;
                }
                if (best < 0) break;
                POP::Set_Prof(&colony.pop[best], static_cast<POP::e_prof>(to));
                ++moved;
            }
            return moved > 0;
        }

        // The computer's turn as orders: the purchases, the queues, the colonists, the research.
        std::vector<mentat::s_order> Computer_Orders_(int16_t player) {
            const mentat::s_read_only_scope scope;
            mentat::s_advice_input in;
            if (!mentat::Advice_Input(player, &in)) return {};
            const mentat::s_computer_turn& turn = in.turn;
            std::vector<mentat::s_order> orders;
            for (const auto& buy : turn.purchases) orders.push_back({.kind = mentat::ORDER_BUY, .colony = buy.colony, .count = buy.price});
            for (const auto& queue : turn.queues) {
                if (queue.product == COLONY_PRODUCTION_REFIT) {
                    orders.push_back({.kind = mentat::ORDER_REFIT, .colony = queue.colony, .product = queue.ship, .target = queue.design});
                    continue;
                }
                const bool goods = queue.product == COLONY_PRODUCTION_TRADE_GOODS || queue.product == COLONY_PRODUCTION_HOUSING;
                orders.push_back({.kind = static_cast<uint8_t>(goods ? mentat::ORDER_BUILD : mentat::ORDER_BUILD_FIRST), .colony = queue.colony, .product = queue.product});
            }
            for (const auto& jobs : turn.jobs) {
                int32_t change[3];
                for (int32_t i = 0; i < 3; ++i) change[i] = jobs.wanted[i] - jobs.hands[i];
                for (int32_t from = 0; from < 3; ++from) {
                    for (int32_t to = 0; to < 3; ++to) {
                        const int32_t count = std::min(-change[from], change[to]);
                        if (count <= 0) continue;
                        change[from] += count;
                        change[to] -= count;
                        orders.push_back({.kind = mentat::ORDER_JOBS, .colony = jobs.colony, .product = from, .count = count, .target = to});
                    }
                }
            }
            if (turn.research_turns == 0 && !turn.research.empty()) {
                orders.push_back({.kind = mentat::ORDER_RESEARCH, .product = turn.research[0].application, .target = turn.research[0].field});
            }
            return orders;
        }

        bool Hire_(int16_t player, int32_t index) {
            if (index < 0 || index >= MAX_LEADERS) return false;
            const int16_t leader = static_cast<int16_t>(index);
            s_player& me = MOX::player[player];
            const bool offered = me.officer_for_hire == leader;
            if (!offered && (MOX::leaders[leader].player_index != player || MOX::leaders[leader].status != LEADER_FOR_HIRE)) return false;
            const int32_t cost = OFFICER::Officer_Cost(player, leader);
            if (cost > me.bc) return false;
            me.bc -= cost;
            OFFICER::Set_Officer_To_Player(leader, player, 1);
            if (offered) me.officer_for_hire = -1;
            return true;
        }

        bool Reject_(int16_t player, int32_t index) {
            s_player& me = MOX::player[player];
            if (index < 0 || me.officer_for_hire != index) return false;
            OFFICER::Set_Officer_To_Player(static_cast<int16_t>(index), player, 0);
            me.officer_for_hire = -1;
            return true;
        }

        std::string Quote_(const std::string& text) {
            std::string out = "\"";
            for (const char c : text) {
                if (c == '"' || c == '\\') out += '\\';
                out += static_cast<unsigned char>(c) < 0x20 ? ' ' : c;
            }
            return out + "\"";
        }

        void Write_Order_(int16_t player, int32_t pass, const mentat::s_recommendation& line, const mentat::s_order& order, bool done) {
            const int32_t head = Mine_(player, order.colony) ? MOX::colony[order.colony].producing[0] : -1;
            record << "{\"date\":" << MOX::stardate << ",\"player\":" << player << ",\"pass\":" << pass << ",\"key\":" << Quote_(line.text.key)
                   << ",\"kind\":" << static_cast<int32_t>(order.kind) << ",\"colony\":" << order.colony << ",\"product\":" << order.product
                   << ",\"count\":" << order.count << ",\"leader\":" << order.leader << ",\"target\":" << order.target << ",\"head\":" << head
                   << ",\"done\":" << (done ? 1 : 0) << ",\"text\":" << Quote_(texts::Expand(line.text.key.c_str(), line.text.args, true)) << "}\n";
        }
    } // namespace

    // What the mentat would say to a player in this seat: a JSON line a line.
    static void Read_Out_(int16_t player) {
        s_player& me = MOX::player[player];
        const auto objectives = me.objectives;
        me.objectives = PLAYER_OBJECTIVE_HUMAN;
        std::set<std::string> now;
        const auto line = [&](const char* part, int32_t level, int32_t kind, const mentat::s_text& text, const mentat::s_text* why) {
            const std::string said = mentat::Utf8(text);
            const std::string reason = why == nullptr || why->key.empty() ? std::string() : mentat::Utf8(*why);
            const std::string all = part + std::to_string(level) + said + reason;
            if (!now.insert(all).second) return;  // the summary's advice comes again in the list
            record << "{\"said\":" << Quote_(part) << ",\"date\":" << MOX::stardate << ",\"player\":" << player << ",\"level\":" << level << ",\"kind\":" << kind
                   << ",\"key\":" << Quote_(text.key) << ",\"why_key\":" << Quote_(why == nullptr ? std::string() : why->key) << ",\"text\":" << Quote_(said)
                   << ",\"why\":" << Quote_(reason) << "}\n";
        };
        for (const uint8_t level : {mentat::DETAIL_MEDIUM, mentat::DETAIL_DETAILED}) {
            mentat::s_summary summary;
            mentat::Build_Summary(player, level, &summary);
            for (const mentat::s_section& section : summary.sections) {
                for (const mentat::s_text& text : section.lines) line("summary", level, 0, text, nullptr);
            }
            for (const mentat::s_alert& alert : summary.alerts) line("alert", level, alert.kind, alert.text, &alert.why);
            std::vector<mentat::s_advice> advice;
            mentat::Build_Advice(player, level, &advice);
            for (const mentat::s_advice& a : advice) line("advice", level, a.kind, a.text, &a.why);
            mentat::s_recommendations list;
            mentat::Build_Recommendations(player, level, &list);
            for (const mentat::s_recommendation& r : list.lines) line(r.none ? "none" : "step", level, r.area, r.text, &r.why);
        }
        me.objectives = objectives;
    }

    void Prepare(uint32_t players, const std::filesystem::path& path) {
        followers = players & 0xFFu;
        direct = (players & 0x100u) != 0;
        rehearsing = (players & 0x200u) != 0;
        ungifted = (players & 0x400u) != 0;
        reading = (players & 0x800u) != 0;
        record.open(path, std::ios::binary | std::ios::trunc);
        enabled = record.is_open();
    }

    bool Follows(int32_t player) {
        return !ungifted && enabled && player >= 0 && player < MAX_PLAYERS && ((followers >> player) & 1u) != 0;
    }

    bool Anyone_Follows() {
        return enabled && followers != 0;
    }

    bool Sails_By_Words(int32_t player) {
        return !direct && Follows(player);
    }

    static std::set<std::pair<int32_t, int32_t>> landings;  // empire, star: this turn

    bool Keeps_Ship(int32_t player, int32_t star) {
        return Sails_By_Words(player) && !landings.contains({player, star});
    }

    bool Ungifted(int32_t player) {
        return enabled && ungifted && player >= 0 && player < 8 && (followers & (1u << player)) != 0;
    }

    void Rehearse(int16_t player) {
        if (enabled && rehearsing) Computer_Orders_(player);
    }

    bool Carry_Out(int16_t player, const mentat::s_order& order) {
        s_player& me = MOX::player[player];
        bool done = false;
        switch (order.kind) {
            case mentat::ORDER_BUILD:
            case mentat::ORDER_BUILD_FIRST:
            case mentat::ORDER_BUILD_AFTER:
            case mentat::ORDER_BUILD_INSTEAD:
                done = Mine_(player, order.colony) && Build_(order.colony, order);
                break;
            case mentat::ORDER_REFIT:
                done = Mine_(player, order.colony) && Refit_(player, order);
                break;
            case mentat::ORDER_FLEET: {
                if (order.product < 0 || order.product >= MOX::NUM_SHIPS || order.target < 0 || order.target >= MOX::NUM_STARS || MOX::ship[order.product].owner != player) break;
                const std::array<game::id_ship, 1> ships{legacy_world::Ship_Id(static_cast<int16_t>(order.product))};
                const s_ship_data& sent = MOX::ship[order.product];
                if (sent.status == 0 && sent.location == order.target && sent.d.ship_type != SHIP_TYPE_COMBAT) {  // the colonize button
                    done = landings.insert({player, order.target}).second;
                    break;
                }
                const game::id_star target = legacy_world::Star_Id(static_cast<int16_t>(order.target));
                s_ship_move_info info;
                ai_compat::Evaluate_Fleet_Move(ships, target, &info);
                done = info.moving != 0 && ai_compat::Order_Fleet_Move(ships, target, &info);
                break;
            }
            case mentat::ORDER_GARRISON: {
                if (!Mine_(player, order.colony) || order.product < 0 || order.product >= MOX::NUM_SHIPS) break;
                int16_t ship = static_cast<int16_t>(order.product);
                const s_ship_data& troops = MOX::ship[ship];
                if (troops.owner != player || troops.status != 0 || troops.location != MOX::planet[MOX::colony[order.colony].planet].star_index) break;
                done = invasion::Unload_Transports(&MOX::colony[order.colony], &ship, 1) == 1;
                break;
            }
            case mentat::ORDER_UNBLOCK: {
                if (!Mine_(player, order.colony)) break;
                const int16_t head = MOX::colony[order.colony].producing[0];
                const uint8_t list[] = {BUILD_QUEUE::INSTRUCTION_CLEAR_CONTINUOUS, BUILD_QUEUE::INSTRUCTION_END};
                done = BUILD_QUEUE::Apply_List(static_cast<int16_t>(order.colony), list) && MOX::colony[order.colony].producing[0] != head;
                break;
            }
            case mentat::ORDER_BUY: {
                if (!Mine_(player, order.colony) || MOX::colony[order.colony].bought_outright != 0) break;
                const uint8_t list[] = {BUILD_QUEUE::INSTRUCTION_BUY, BUILD_QUEUE::INSTRUCTION_END};
                done = BUILD_QUEUE::Apply_List(static_cast<int16_t>(order.colony), list) && MOX::colony[order.colony].bought_outright != 0;
                break;
            }
            case mentat::ORDER_FARMERS:
            case mentat::ORDER_WORKERS:
                done = Mine_(player, order.colony) && Move_Hands_(order.colony, order.count, order.kind == mentat::ORDER_FARMERS);
                break;
            case mentat::ORDER_JOBS:
                done = Mine_(player, order.colony) && Move_Jobs_(order.colony, order.count, order.product, order.target);
                break;
            case mentat::ORDER_RESEARCH:
                if (order.target <= 0 || order.target >= TECH_FIELD_COUNT || order.product <= 0 || order.product >= TECH_APP_COUNT) break;
                me.current_research_field = static_cast<decltype(me.current_research_field)>(order.target);
                me.current_research_application = static_cast<decltype(me.current_research_application)>(order.product);
                done = true;
                break;
            case mentat::ORDER_HIRE:
                done = Hire_(player, order.leader);
                break;
            case mentat::ORDER_REJECT:
                done = Reject_(player, order.leader);
                break;
            case mentat::ORDER_GOVERN:
                if (order.leader < 0 || order.leader >= MAX_LEADERS || order.target < 0 || order.target >= MOX::NUM_STARS) break;
                OFFICER::Ai_Assign_Leader_To_Star(&me, &MOX::leaders[order.leader], &MOX::star[order.target]);
                done = MOX::star[order.target].officer_index[player] == order.leader;
                break;
            case mentat::ORDER_CAPTAIN:
                if (order.leader < 0 || order.leader >= MAX_LEADERS || order.target < 0 || order.target >= MOX::NUM_SHIPS) break;
                OFFICER::Ai_Assign_Leader_To_Ship(&me, &MOX::leaders[order.leader], &MOX::ship[order.target]);
                done = MOX::ship[order.target].officer_index == order.leader;
                break;
            case mentat::ORDER_TAX:
                done = me.tax_rate != order.count;
                me.tax_rate = static_cast<decltype(me.tax_rate)>(order.count);
                break;
            default: break;
        }
        if (done) COLCALC::Do_Player_Colony_Calculations(player);
        return done;
    }

    void Play_Economy(int16_t player) {
        std::vector<mentat::s_order> refused;
        std::erase_if(landings, [player](const auto& landing) { return landing.first == player; });
        for (int32_t pass = 0; pass < PASSES; ++pass) {
            mentat::s_recommendations list;
            mentat::Build_Recommendations(player, mentat::DETAIL_DETAILED, &list);
            if (direct) {
                std::erase_if(list.lines, [](const mentat::s_recommendation& line) {
                    return line.area != mentat::AREA_LEADERS;
                });
                mentat::s_recommendation turn;
                turn.text.key = "computer";
                turn.orders = Computer_Orders_(player);
                list.lines.push_back(std::move(turn));
            }
            bool any = false;
            for (const mentat::s_recommendation& line : list.lines) {
                for (const mentat::s_order& order : line.orders) {
                    if (std::find(refused.begin(), refused.end(), order) != refused.end()) continue;
                    const bool done = Carry_Out(player, order);
                    if (!done) refused.push_back(order);
                    any = any || done;
                    Write_Order_(player, pass, line, order, done);
                }
            }
            if (!any) break;
        }
        s_player& me = MOX::player[player];
        // An offer the list did not answer: the window closed.
        if (me.officer_for_hire >= 0) Reject_(player, me.officer_for_hire);
        // The research goes on, or the list chose the next field: the computer's choice (aitech::AI_Tech_Select) is only for the
        // fields the list does not know (the hyper-advanced ones).
        const int32_t field = static_cast<uint8_t>(me.current_research_field);
        if (field > 0 && field < TECH_FIELD_COUNT && me.tech_fields[field] != RESEARCH_DONE) {
            me.got_new_app = 0;
            me.research_breakthrough = 0;
        } else {
            record << "{\"date\":" << MOX::stardate << ",\"player\":" << player << ",\"no_research\":1}\n";
        }
    }

    void Write_Turn(int32_t turn) {
        if (!enabled) return;
        for (int16_t p = 0; reading && turn % READ_TURNS == 0 && p < MOX::NUM_PLAYERS && p < 8; ++p) {
            if (MOX::player[p].eliminated == 0) Read_Out_(p);
        }
        record << "{\"turn\":" << turn << ",\"date\":" << MOX::stardate << ",\"empires\":[";
        for (int16_t p = 0; p < MOX::NUM_PLAYERS && p < MAX_PLAYERS; ++p) {
            const s_player& me = MOX::player[p];
            int32_t colonies = 0, outposts = 0, pops = 0, food = 0, industry = 0, hungry = 0, idle = 0, trade = 0, warships = 0, refits = 0, techs = 0, leaders = 0;
            int32_t transports[3] = {};  // at a star, flying, in the yards
            for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                const s_colony& colony = MOX::colony[i];
                if (colony.owner != p) continue;
                if (colony.outpost_flag != 0) {
                    ++outposts;
                    continue;
                }
                ++colonies;
                pops += colony.n_pops;
                food += colony.production[ECON_FOOD];
                industry += colony.production[ECON_INDUSTRY] - colony.maintenance[ECON_INDUSTRY];
                hungry += colony.maintenance[ECON_FOOD] - colony.production[ECON_FOOD] - colony.imports[ECON_FOOD] > 0 ? 1 : 0;
                idle += colony.producing[0] == COLONY_PRODUCTION_NONE ? 1 : 0;
                trade += colony.producing[0] == COLONY_PRODUCTION_TRADE_GOODS ? 1 : 0;
            }
            for (int32_t i = 0; i < MOX::NUM_SHIPS; ++i) {
                const s_ship_data& ship = MOX::ship[i];
                warships += ship.owner == p && ship.status >= 0 && ship.status < SHIP_STATUS_GONE && ship.d.ship_type == SHIP_TYPE_COMBAT ? 1 : 0;
                refits += ship.owner == p && ship.status == SHIP_IN_REFIT ? 1 : 0;
                if (ship.owner == p && ship.d.ship_type == SHIP_TYPE_TRANSPORT) {
                    if (ship.status == 0) ++transports[0];
                    else if (ship.status == 1 || ship.status == 2) ++transports[1];
                    else if (ship.status == 6) ++transports[2];
                }
            }
            for (int32_t i = 0; i < TECH_APP_COUNT; ++i) techs += me.tech_applications[i] == TECH_RESEARCH_STATUS_RESEARCHED ? 1 : 0;
            for (int32_t i = 0; i < MAX_LEADERS; ++i) {
                leaders += MOX::leaders[i].player_index == p && MOX::leaders[i].status >= 0 && MOX::leaders[i].status < LEADER_FOR_HIRE ? 1 : 0;
            }
            record << (p > 0 ? "," : "") << "{\"p\":" << p << ",\"alive\":" << (me.eliminated == 0 ? 1 : 0) << ",\"colonies\":" << colonies
                   << ",\"outposts\":" << outposts << ",\"pops\":" << pops << ",\"food\":" << food << ",\"spare\":" << me.surplus_food
                   << ",\"industry\":" << industry << ",\"research\":" << (me.research_produced == 0x7FFF ? 0 : me.research_produced)
                   << ",\"bc\":" << me.bc << ",\"income\":" << me.surplus_bc << ",\"techs\":" << techs << ",\"warships\":" << warships
                   << ",\"tech_cost\":" << me.total_known_tech_cost << ",\"refits\":" << refits
                   << ",\"hungry\":" << hungry << ",\"idle\":" << idle << ",\"trade\":" << trade << ",\"leaders\":" << leaders
                   << ",\"upkeep\":[" << me.maintenance[0] << "," << me.maintenance[1] << "," << me.maintenance[2] << "," << me.maintenance[3]
                   << "," << me.maintenance[4] << "," << me.maintenance[5] << "],\"command\":[" << me.command_points_used << "," << me.command_points << "]"
                   << ",\"freighters\":" << me.n_freighters << ",\"field\":" << static_cast<int32_t>(static_cast<uint8_t>(me.current_research_field))
                   << ",\"transports\":[" << transports[0] << "," << transports[1] << "," << transports[2] << "],\"war\":" << AIBUILD::Player_War_Level(&game::current, legacy_world::Player_Id(p))
                   << ",\"buildup\":" << static_cast<int32_t>(me.war_buildup_duration) << "}";
        }
        record << "],\"colonies\":[";
        bool first = true;
        for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
            const s_colony& colony = MOX::colony[i];
            if (!(followers == 0 ? colony.owner == 0 : Follows(colony.owner)) || colony.outpost_flag != 0 || colony.n_pops <= 0) continue;
            int32_t hands[3] = {};
            for (int32_t k = 0; k < colony.n_pops; ++k) {
                const uint32_t work = POP::Get_Prof(POP::Load(&colony.pop[k]));
                if (work < std::size(hands)) ++hands[work];
            }
            record << (first ? "" : ",") << "{\"i\":" << i << ",\"p\":" << static_cast<int32_t>(colony.owner) << ",\"pops\":" << static_cast<int32_t>(colony.n_pops)
                   << ",\"max\":" << mentat::Colony_Max_Population(colony) << ",\"farmers\":" << hands[0] << ",\"workers\":" << hands[1] << ",\"scientists\":" << hands[2]
                   << ",\"food\":" << static_cast<int32_t>(colony.production[ECON_FOOD]) << ",\"eats\":" << static_cast<int32_t>(colony.maintenance[ECON_FOOD])
                   << ",\"imports\":" << static_cast<int32_t>(colony.imports[ECON_FOOD]) << ",\"industry\":" << colony.production[ECON_INDUSTRY] - colony.maintenance[ECON_INDUSTRY]
                   << ",\"research\":" << static_cast<int32_t>(colony.production[ECON_RESEARCH]) << ",\"morale\":" << static_cast<int32_t>(colony.morale)
                   << ",\"pollution\":" << static_cast<int32_t>(colony.pollution) << ",\"head\":" << colony.producing[0] << ",\"spent\":" << static_cast<int32_t>(colony.production_spent) << ",\"built\":[";
            bool more = false;
            for (int32_t b = 0; b < BUILDING_COUNT; ++b) {
                if (colony.buildings[b] == 0) continue;
                record << (more ? "," : "") << b;
                more = true;
            }
            record << "]}";
            first = false;
        }
        record << "]}\n";
        record.flush();
    }
} // namespace mentat_pilot
#endif
