#include "pch.h"

#include "game/decision_log.h"

#include "game/aibuild.h"
#include "game/game_journal.h"
#include "game/legacy_location.h"
#include "game/mentat.h"
#include "game/text_language.h"

#include <SDL3/SDL_log.h>

#include <algorithm>
#include <array>
#include <cstdarg>
#include <cstring>
#include <map>
#include <tuple>

namespace decision_log {

    namespace {
        constexpr size_t REASONS = 5;  // kept for one thing

        struct s_colony_was {
            int8_t owner = -1;
            int16_t head = -1;
            int16_t bought = 0;
        };
        struct s_ship_was {
            int8_t owner = -1;
            int32_t star = -1;  // in orbit there and free to go; -1: under way
            int8_t mission = 0;
        };
        struct s_empire_was {
            int32_t bc = 0;
            int8_t field = 0;
            int8_t application = 0;
            uint8_t objective = 0;
            uint8_t tax = 0;
            std::array<uint8_t, MAX_PLAYERS> spies{};
            std::array<int32_t, MAX_PLAYERS> treaty{};
            std::array<int32_t, MAX_PLAYERS> trade{};
            std::array<int32_t, MAX_PLAYERS> research{};
            std::array<int32_t, MAX_PLAYERS> tribute{};
            std::array<s_ship_design, 6> designs{};
            int8_t offer = -1;  // the leader who asks for service
        };
        struct s_leader_was {
            int8_t owner = -1;
            int8_t status = 0;
            int16_t location = -1;
        };
        using s_line = game_journal::s_rival_line;
        bool g_open = false;
        std::vector<s_colony_was> g_colonies;
        std::vector<s_ship_was> g_ships;
        std::array<s_empire_was, MAX_PLAYERS> g_empires;
        std::vector<s_leader_was> g_leaders;
        std::map<std::tuple<int16_t, uint8_t, int32_t>, std::vector<std::string>> g_why;

        bool Computer_(int32_t player) {
            return player >= 0 && player < MOX::NUM_PLAYERS && MOX::player[player].eliminated == 0 && MOX::player[player].objectives != PLAYER_OBJECTIVE_HUMAN;
        }

        std::string Reasons_(int16_t player, e_topic topic, int32_t id) {
            const auto found = g_why.find({player, topic, id});
            if (found == g_why.end()) return "";
            std::string text;
            for (size_t i = 0; i < found->second.size(); ++i) text += (i ? " | " : "") + found->second[i];
            return text;
        }

        std::string Colony_(int32_t colony) {
            return std::to_string(colony) + " (" + mentat::Planet_Name(MOX::colony[colony].planet) + ")";
        }

        std::string Product_(int16_t product) {
            if (product == COLONY_PRODUCTION_NONE || product == COLONY_PRODUCTION_AI_UNASSIGNED) return "nothing";
            const char* const name = AIBUILD::Product_Name(product);
            return std::to_string(product) + (name == nullptr ? "" : std::string(" ") + name);
        }

        std::string Star_(int32_t star) {
            return std::to_string(star) + " (" + mentat::Star_Name(star) + ")";
        }

        int32_t Star_Of_(const s_ship_data& ship, bool* orbits) {
            const auto location = legacy_world::Read_Ship_Location(&ship);
            *orbits = location && location->kind == game::e_ship_location::at_star;
            return location ? static_cast<int32_t>(legacy_world::Slot(location->star_id)) : -1;
        }

        bool At_War_(int16_t player) {
            for (int16_t other = 0; other < MOX::NUM_PLAYERS; ++other) {
                if (other != player && MOX::player[other].eliminated == 0 && MOX::player[player].treaty[other] >= 4) return true;
            }
            return false;
        }

        const char* Mission_(int32_t type, int8_t mission) {
            if (type == SHIP_TYPE_COLONY) return "settlers";
            if (type == SHIP_TYPE_OUTPOST) return "an outpost";
            if (type == SHIP_TYPE_TRANSPORT) return "troops";
            constexpr const char* NAMES[] = {"no errand", "attack", "blockade", "gather", "escort", "intercept", "raid", "explore"};
            return mission >= 0 && mission < static_cast<int8_t>(std::size(NAMES)) ? NAMES[mission] : "?";
        }

        void Colonies_(bool stands, std::vector<s_line>* lines) {
            for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                const s_colony& colony = MOX::colony[i];
                if (!Computer_(colony.owner) || colony.outpost_flag != 0) continue;
                const s_colony_was was = static_cast<size_t>(i) < g_colonies.size() ? g_colonies[i] : s_colony_was{};
                const int16_t head = colony.producing[0];
                const std::string why = Reasons_(colony.owner, QUEUE, i);
                const bool idle = head == COLONY_PRODUCTION_NONE || head == COLONY_PRODUCTION_TRADE_GOODS || head == COLONY_PRODUCTION_HOUSING ||
                    head == COLONY_PRODUCTION_AI_TRADE_GOODS || head == COLONY_PRODUCTION_AI_UNASSIGNED;
                if (was.owner == colony.owner && was.head != head) {
                    lines->push_back({colony.owner, "queue", "colony " + Colony_(i) + " builds " + Product_(head) + " after " + Product_(was.head), why});
                } else if (idle && stands) {
                    lines->push_back({colony.owner, "queue", "colony " + Colony_(i) + " still builds " + Product_(head), why});
                }
                if (was.owner == colony.owner && was.bought == 0 && colony.bought_outright != 0) {
                    lines->push_back({colony.owner, "purchase", Product_(head) + " in colony " + Colony_(i), Reasons_(colony.owner, PURCHASE, i)});
                }
            }
        }

        void Ships_(bool stands, std::vector<s_line>* lines) {
            // From a star, of one kind: where to, on what errand; the ones that stay last.
            std::map<std::tuple<int8_t, int32_t, int32_t>, std::map<std::tuple<int32_t, int8_t, int32_t>, int32_t>> groups;
            for (int32_t i = 0; i < MOX::NUM_SHIPS && static_cast<size_t>(i) < g_ships.size(); ++i) {
                const s_ship_data& ship = MOX::ship[i];
                const s_ship_was& was = g_ships[i];
                if (was.star < 0 || ship.owner != was.owner || ship.status > 2) continue;
                bool orbits = false;
                const int32_t star = Star_Of_(ship, &orbits);
                const bool moves = !orbits || star != was.star;
                ++groups[{ship.owner, was.star, ship.d.ship_type}][{moves ? star : -1, ship.mission, moves ? ship.turns_left : 0}];
            }
            for (const auto& [group, parts] : groups) {
                const auto [owner, star, type] = group;
                const bool moves = std::any_of(parts.begin(), parts.end(), [](const auto& part) { return std::get<0>(part.first) >= 0; });
                if (!moves && !(stands && (type != SHIP_TYPE_COMBAT || At_War_(owner)))) continue;
                std::string line = "at star " + Star_(star) + ":";
                for (const auto& [errand, count] : parts) {
                    const auto [to, mission, turns] = errand;
                    line += " " + std::to_string(count) + (to >= 0 ? " to star " + Star_(to) + " in " + std::to_string(turns) + " turns" : " stay") + " (" + Mission_(type, mission) + ")";
                }
                std::string why = type == SHIP_TYPE_COMBAT ? Reasons_(owner, FLEET, star) : type == SHIP_TYPE_TRANSPORT ? "troops go where warships attack, else to where the fleet gathers"
                    : moves ? "the free planet worth most of those within reach" : "no free planet within reach, or it waits for the scouts";
                if (const std::string waits = moves || type != SHIP_TYPE_COLONY ? "" : Reasons_(owner, SETTLERS, star); !waits.empty()) why = waits;
                if (why.empty()) why = At_War_(owner) ? "no enemy colony within reach" : "at war with nobody";
                lines->push_back({owner, "fleet", line, why});
            }
        }

        // Taken into service, sent away, given a post. The reason is the engine's own (aileader.cpp): the post where it brings most.
        void Leaders_(std::vector<s_line>* lines) {
            for (int32_t i = 0; i < MAX_LEADERS && static_cast<size_t>(i) < g_leaders.size(); ++i) {
                const s_leader_data& leader = MOX::leaders[i];
                const s_leader_was& was = g_leaders[i];
                const std::string name = "leader " + std::to_string(i);
                // In an empire's service: one who only waits for hire there is not (officer.cpp Set_Officer_To_Player).
                constexpr int8_t WAITS = 4;
                const int32_t served = was.status >= 0 && was.status != WAITS ? was.owner : -1;
                const int32_t serves = leader.status >= 0 && leader.status != WAITS ? leader.player_index : -1;
                if (served != serves) {
                    if (Computer_(served)) lines->push_back({static_cast<int16_t>(served), "leaders", name + " leaves its service", ""});
                    if (Computer_(serves)) lines->push_back({static_cast<int16_t>(serves), "leaders", name + " is hired", ""});
                } else if (Computer_(serves) && leader.location >= 0 && (was.location != leader.location || was.status != leader.status)) {
                    if (leader.type == LEADER_TYPE_SHIP && leader.location < MOX::NUM_SHIPS) {
                        lines->push_back({leader.player_index, "leaders", name + " takes command of ship " + std::to_string(leader.location), ""});
                    } else if (leader.type != LEADER_TYPE_SHIP && leader.location < MOX::NUM_STARS) {
                        lines->push_back({leader.player_index, "leaders", name + " governs star " + Star_(leader.location), ""});
                    }
                }
            }
        }

        void Empire_(int16_t player, bool stands, std::vector<s_line>* lines) {
            const s_player& me = MOX::player[player];
            const s_empire_was& was = g_empires[player];
            const auto say = [&](const char* topic, std::string text, std::string why = {}) { lines->push_back({player, topic, std::move(text), std::move(why)}); };
            const std::string strategy = Reasons_(player, STRATEGY, 0);
            if (stands || was.objective != me.objectives || !strategy.empty()) {
                int32_t hands[4] = {};
                for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                    const s_colony& colony = MOX::colony[i];
                    if (colony.owner != player || colony.outpost_flag != 0) continue;
                    for (int32_t k = 0; k < colony.n_pops; ++k) {
                        const uint32_t pop = colony.pop[k];
                        ++hands[POP::Is_Farmer(pop) ? 0 : POP::Is_Worker(pop) ? 1 : POP::Is_Scientist(pop) ? 2 : 3];
                    }
                }
                say("empire", Print("race %d, objective %d, treasury %d (%+d a turn), food %+d, farmers %d, workers %d, scientists %d, others %d", (int)me.race,
                    (int)me.objectives, (int)me.bc, (int)me.surplus_bc, (int)me.surplus_food, (int)hands[0], (int)hands[1], (int)hands[2], (int)hands[3]), strategy);
            }
            if (was.field != me.current_research_field || was.application != me.current_research_application) {
                say("research", Print("field %d application %d after %d application %d", (int)me.current_research_field, (int)me.current_research_application,
                    (int)was.field, (int)was.application), Reasons_(player, RESEARCH, 0));
            }
            if (was.offer >= 0 && was.offer < MAX_LEADERS && me.officer_for_hire < 0 && MOX::leaders != nullptr &&
                (MOX::leaders[was.offer].player_index != player || MOX::leaders[was.offer].status == 4 || MOX::leaders[was.offer].status < 0)) {
                say("leaders", "leader " + std::to_string(was.offer) + " is refused");
            }
            // A rate that stays is a decision too; one that leaves the treasury empty says so (tax_worth.cpp Set).
            const std::string sums = Reasons_(player, STRATEGY, 1), empty = Reasons_(player, STRATEGY, 2), still = empty.empty() ? "" : ", " + empty;
            if (was.tax != me.tax_rate) say("taxes", Print("%d after %d", (int)me.tax_rate, (int)was.tax) + still, sums);
            else if (g_why.contains({player, STRATEGY, 2})) say("taxes", Print("%d stays", (int)me.tax_rate) + still, sums);
            for (int16_t other = 0; other < MOX::NUM_PLAYERS; ++other) {
                if (was.spies[other] != me.spies[other]) {
                    say("spies", Print("at player %d %d (mission %d) after %d (mission %d)", (int)other, me.spies[other] & 0x3F, me.spies[other] >> 6,
                        was.spies[other] & 0x3F, was.spies[other] >> 6));
                }
                if (other == player || MOX::player[other].eliminated != 0) continue;
                const std::string why = Reasons_(player, DIPLOMACY, other);
                if (was.treaty[other] != me.treaty[other]) {
                    say("diplomacy", Print("treaty %d with player %d after %d", (int)me.treaty[other], (int)other, (int)was.treaty[other]), why);
                } else if (!why.empty() && stands) {
                    say("diplomacy", Print("treaty %d with player %d stays", (int)me.treaty[other], (int)other), why);
                }
                // Both sides hold the same treaty: said once.
                if (other > player || !Computer_(other)) {
                    if (was.trade[other] != me.trade_treaty[other]) {
                        say("diplomacy", Print("%s with player %d", me.trade_treaty[other] != 0 ? "a trade treaty" : "no trade treaty any more", (int)other));
                    }
                    if (was.research[other] != me.research_treaty[other]) {
                        say("diplomacy", Print("%s with player %d", me.research_treaty[other] != 0 ? "a research treaty" : "no research treaty any more", (int)other));
                    }
                }
                if (was.tribute[other] != me.tribute_treaty[other]) {
                    say("diplomacy", Print("tribute with player %d: %d after %d", (int)other, (int)me.tribute_treaty[other], (int)was.tribute[other]));
                }
            }
            const std::string unspent = Reasons_(player, PURCHASE, -1);
            if (stands && !unspent.empty()) say("purchase", "nothing", unspent);
            for (size_t slot = 0; slot < was.designs.size(); ++slot) {
                const s_ship_design& design = me.ship_designs[slot];
                if (Same_Design(was.designs[slot], design) || design.cost <= 0) continue;
                std::string arms;
                for (const s_ship_weapons& weapon : design.ship_weapon) {
                    if (weapon.type > 0 && weapon.count > 0) arms += (arms.empty() ? "" : ", ") + Print("%d x weapon %d", (int)weapon.count, (int)weapon.type);
                }
                say("designs", Print("design %d: hull %d, armour %d, shield %d, computer %d, cost %d: ", (int)slot, (int)design.size, (int)design.armor_type,
                    (int)design.shield_type, (int)design.computer_type, (int)design.cost) + (arms.empty() ? "no arms" : arms));
            }
        }
    } // namespace

    void Turn_Starts() {
        game_journal::Seats_Start();
        g_open = Open();
        g_why.clear();
        if (!g_open) return;
        g_colonies.assign(static_cast<size_t>(std::max<int32_t>(0, MOX::NUM_COLONIES)), {});
        for (size_t i = 0; i < g_colonies.size(); ++i) g_colonies[i] = {MOX::colony[i].owner, MOX::colony[i].producing[0], MOX::colony[i].bought_outright};
        g_ships.assign(static_cast<size_t>(std::max<int32_t>(0, MOX::NUM_SHIPS)), {});
        for (size_t i = 0; i < g_ships.size(); ++i) {
            const s_ship_data& ship = MOX::ship[i];
            if (!Computer_(ship.owner) || ship.status > 2) continue;
            bool orbits = false;
            const int32_t star = Star_Of_(ship, &orbits);
            g_ships[i] = {ship.owner, orbits ? star : -1, ship.mission};
        }
        for (int16_t player = 0; player < std::min<int16_t>(MAX_PLAYERS, MOX::NUM_PLAYERS); ++player) {
            const s_player& me = MOX::player[player];
            s_empire_was& was = g_empires[player];
            was = {me.bc, me.current_research_field, me.current_research_application, me.objectives, me.tax_rate, {}, {}};
            for (int16_t other = 0; other < MAX_PLAYERS; ++other) {
                was.spies[other] = me.spies[other];
                was.treaty[other] = me.treaty[other];
                was.trade[other] = me.trade_treaty[other];
                was.research[other] = me.research_treaty[other];
                was.tribute[other] = me.tribute_treaty[other];
            }
            std::copy(std::begin(me.ship_designs), std::end(me.ship_designs), was.designs.begin());
            was.offer = me.officer_for_hire;
        }
        g_leaders.clear();
        if (MOX::leaders != nullptr) {
            for (int32_t i = 0; i < MAX_LEADERS; ++i) g_leaders.push_back({MOX::leaders[i].player_index, MOX::leaders[i].status, MOX::leaders[i].location});
        }
    }

    namespace {
        struct s_treasury {
            int32_t bc = 0, surplus = 0;
            int32_t ships = 0, ship_cost = 0;      // still in service
            int32_t buildings = 0, build_cost = 0;
        };
        std::array<s_treasury, MAX_PLAYERS> g_decided;  // as the computer left it
        std::array<s_treasury, MAX_PLAYERS> g_before;

        s_treasury Treasury_(int16_t player) {
            s_treasury now{MOX::player[player].bc, MOX::player[player].surplus_bc};
            for (int32_t i = 0; i < MOX::NUM_SHIPS; ++i) {
                if (MOX::ship[i].owner != player || MOX::ship[i].status < 0 || MOX::ship[i].status >= 5) continue;
                ++now.ships;
                now.ship_cost += MOX::ship[i].d.cost;
            }
            for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                if (MOX::colony[i].owner != player) continue;
                for (int32_t b = 1; b < BUILDING_COUNT; ++b) {
                    if (MOX::colony[i].buildings[b] == 0) continue;
                    ++now.buildings;
                    now.build_cost += TECHDATA::buildings[b].cost;
                }
            }
            return now;
        }
    } // namespace

    void Treasury_Before() {
        if (!Open() && game_journal::mode == game_journal::OFF) return;
        for (int16_t i = 0; i < MOX::NUM_PLAYERS && i < MAX_PLAYERS; ++i) g_before[i] = Treasury_(i);
    }

    void Treasury_After() {
        if (!Open() && game_journal::mode == game_journal::OFF) return;
        for (int16_t i = 0; i < MOX::NUM_PLAYERS && i < MAX_PLAYERS; ++i) {
            const s_player& me = MOX::player[i];
            if (me.eliminated != 0) continue;
            const s_treasury& was = g_before[i];
            const s_treasury now = Treasury_(i);
            if (now.ships < was.ships || now.buildings < was.buildings) {
                game_journal::Broke({.player = i, .stardate = MOX::stardate, .ships = was.ships - now.ships, .ship_cost = was.ship_cost - now.ship_cost,
                    .buildings = was.buildings - now.buildings, .build_cost = was.build_cost - now.build_cost});
            }
            if (!Open()) continue;
            int32_t trades = 0, traded = 0, taxed = 0, taxable = 0;
            for (int32_t k = 0; k < MOX::NUM_COLONIES; ++k) {
                const s_colony& c = MOX::colony[k];
                if (c.owner != i || c.outpost_flag != 0) continue;
                taxed += c.n_industry_taxed;
                taxable += std::max(0, c.production[ECON_INDUSTRY] + c.n_industry_taxed - static_cast<uint8_t>(c.maintenance[ECON_INDUSTRY]));
                if (c.producing[0] != COLONY_PRODUCTION_TRADE_GOODS && c.producing[0] != COLONY_PRODUCTION_AI_TRADE_GOODS) continue;
                ++trades;
                traded += std::max(0, c.production[ECON_INDUSTRY] - static_cast<uint8_t>(c.maintenance[ECON_INDUSTRY]));
            }
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "treasury: stardate %d, player %d: %d BC, %+d a turn (decided: %d, %+d; kept %+d), upkeep %d, tax %d, %d taxed of %d industry, "
                "%d colonies trade %d; scrapped %d ships of %d, %d buildings of %d; left %d BC, %+d a turn; command %d of %d", (int)MOX::stardate, (int)i, (int)was.bc,
                (int)was.surplus, (int)g_decided[i].bc, (int)g_decided[i].surplus, (int)g_decided[i].ships, (int)me.total_maintenance, (int)me.tax_rate, (int)taxed, (int)taxable, (int)trades, (int)traded,
                (int)(was.ships - now.ships), (int)(was.ship_cost - now.ship_cost), (int)(was.buildings - now.buildings), (int)(was.build_cost - now.build_cost),
                (int)me.bc, (int)me.surplus_bc, (int)me.command_points_used, (int)me.command_points);
        }
    }

    bool Open() { return level != NOTHING || game_journal::Wants_Rivals(); }

    bool Listens() {
        return g_open && !AIBUILD::best_play;
    }

    void Why(int16_t player, e_topic topic, int32_t id, const std::string& reason) {
        if (!Listens()) return;
        std::vector<std::string>& kept = g_why[{player, topic, id}];
        if (kept.size() < REASONS && std::find(kept.begin(), kept.end(), reason) == kept.end()) kept.push_back(reason);
    }

    std::string Print(const char* format, ...) {
        char text[512];
        va_list values;
        va_start(values, format);
        vsnprintf(text, sizeof(text), format, values);
        va_end(values);
        return text;
    }

    std::vector<std::string> Turn_Is_Decided() {
        game_journal::Seats_End();
        if (Open()) {
            const std::vector<s_colony> colonies(MOX::colony, MOX::colony + MOX::NUM_COLONIES);
            const std::vector<s_player> players(MOX::player, MOX::player + MOX::NUM_PLAYERS);
            for (int16_t i = 0; i < MOX::NUM_PLAYERS && i < MAX_PLAYERS; ++i) {
                COLCALC::Do_Player_Colony_Calculations(i);
                g_decided[i] = {MOX::player[i].bc, MOX::player[i].surplus_bc, players[i].surplus_bc};
            }
            std::copy(colonies.begin(), colonies.end(), MOX::colony);
            std::copy(players.begin(), players.end(), MOX::player);
        }
        std::vector<std::string> said;
        if (!g_open) return said;
        std::vector<s_line> lines;
        const bool stands = level == ALL || MOX::stardate % STAND == 0;
        for (int16_t player = 0; player < std::min<int16_t>(MAX_PLAYERS, MOX::NUM_PLAYERS); ++player) {
            if (Computer_(player)) Empire_(player, stands, &lines);
        }
        Colonies_(stands, &lines);
        Ships_(stands, &lines);
        Leaders_(&lines);
        if (level != NOTHING) {
            for (const s_line& line : lines) {
                said.push_back("decision: stardate " + std::to_string(MOX::stardate) + " player " + std::to_string(line.player) + " " + line.topic + ": " + line.text +
                    (line.why.empty() ? "" : "; why: " + line.why));
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "%s", text_language::To_Utf8(said.back()).c_str());
            }
        }
        game_journal::Rivals(lines);
        g_open = false;
        g_why.clear();
        return said;
    }

    bool Same_Design(const s_ship_design& a, const s_ship_design& b) {
        if (a.size != b.size || a.shield_type != b.shield_type || a.computer_type != b.computer_type || a.armor_type != b.armor_type ||
            std::memcmp(a.special_device_flags, b.special_device_flags, sizeof(a.special_device_flags)) != 0) {
            return false;
        }
        return std::equal(std::begin(a.ship_weapon), std::end(a.ship_weapon), std::begin(b.ship_weapon), [](const s_ship_weapons& x, const s_ship_weapons& y) {
            return x.count == y.count && (x.count <= 0 || (x.type == y.type && x.firing_arc == y.firing_arc && x.specials == y.specials));
        });
    }
} // namespace decision_log
