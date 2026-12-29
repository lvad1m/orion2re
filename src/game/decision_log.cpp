#include "pch.h"

#include "game/decision_log.h"

#include "game/aibuild.h"
#include "game/legacy_location.h"
#include "game/mentat.h"
#include "game/text_language.h"

#include <SDL3/SDL_log.h>

#include <algorithm>
#include <array>
#include <cstdarg>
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
        };
        bool g_open = false;
        std::vector<s_colony_was> g_colonies;
        std::vector<s_ship_was> g_ships;
        std::array<s_empire_was, MAX_PLAYERS> g_empires;
        std::map<std::tuple<int16_t, uint8_t, int32_t>, std::vector<std::string>> g_why;

        bool Computer_(int32_t player) {
            return player >= 0 && player < MOX::NUM_PLAYERS && MOX::player[player].eliminated == 0 && MOX::player[player].objectives != PLAYER_OBJECTIVE_HUMAN;
        }

        std::string Reasons_(int16_t player, e_topic topic, int32_t id) {
            const auto found = g_why.find({player, topic, id});
            if (found == g_why.end()) return "";
            std::string text = "; why: ";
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

        void Colonies_(const std::string& stamp, bool stands, std::vector<std::string>* lines) {
            for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                const s_colony& colony = MOX::colony[i];
                if (!Computer_(colony.owner) || colony.outpost_flag != 0) continue;
                const s_colony_was was = static_cast<size_t>(i) < g_colonies.size() ? g_colonies[i] : s_colony_was{};
                const int16_t head = colony.producing[0];
                const std::string who = stamp + " player " + std::to_string(colony.owner);
                const std::string why = Reasons_(colony.owner, QUEUE, i);
                const bool idle = head == COLONY_PRODUCTION_NONE || head == COLONY_PRODUCTION_TRADE_GOODS || head == COLONY_PRODUCTION_HOUSING ||
                    head == COLONY_PRODUCTION_AI_TRADE_GOODS || head == COLONY_PRODUCTION_AI_UNASSIGNED;
                if (was.owner == colony.owner && was.head != head) {
                    lines->push_back(who + " queue: colony " + Colony_(i) + " builds " + Product_(head) + " after " + Product_(was.head) + why);
                } else if (idle && stands) {
                    lines->push_back(who + " queue: colony " + Colony_(i) + " still builds " + Product_(head) + why);
                }
                if (was.owner == colony.owner && was.bought == 0 && colony.bought_outright != 0) {
                    lines->push_back(who + " purchase: " + Product_(head) + " in colony " + Colony_(i) + Reasons_(colony.owner, PURCHASE, i));
                }
            }
        }

        void Ships_(const std::string& stamp, bool stands, std::vector<std::string>* lines) {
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
                std::string line = stamp + " player " + std::to_string(owner) + " fleet: at star " + Star_(star) + ":";
                for (const auto& [errand, count] : parts) {
                    const auto [to, mission, turns] = errand;
                    line += " " + std::to_string(count) + (to >= 0 ? " to star " + Star_(to) + " in " + std::to_string(turns) + " turns" : " stay") + " (" + Mission_(type, mission) + ")";
                }
                std::string why = type == SHIP_TYPE_COMBAT ? Reasons_(owner, FLEET, star) : type == SHIP_TYPE_TRANSPORT ? "; why: troops go where warships attack, else to where the fleet gathers"
                    : moves ? "; why: the free planet worth most of those within reach" : "; why: no free planet within reach, or it waits for the scouts";
                if (why.empty()) why = At_War_(owner) ? "; why: no enemy colony within reach" : "; why: at war with nobody";
                lines->push_back(line + why);
            }
        }

        void Empire_(const std::string& stamp, int16_t player, bool stands, std::vector<std::string>* lines) {
            const s_player& me = MOX::player[player];
            const s_empire_was& was = g_empires[player];
            const std::string who = stamp + " player " + std::to_string(player);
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
                lines->push_back(who + Print(" empire: race %d, objective %d, treasury %d (%+d a turn), food %+d, farmers %d, workers %d, scientists %d, others %d", (int)me.race,
                    (int)me.objectives, (int)me.bc, (int)me.surplus_bc, (int)me.surplus_food, (int)hands[0], (int)hands[1], (int)hands[2], (int)hands[3]) + strategy);
            }
            if (was.field != me.current_research_field || was.application != me.current_research_application) {
                lines->push_back(who + Print(" research: field %d application %d after %d application %d", (int)me.current_research_field, (int)me.current_research_application,
                    (int)was.field, (int)was.application) + Reasons_(player, RESEARCH, 0));
            }
            if (was.tax != me.tax_rate) lines->push_back(who + Print(" taxes: %d after %d", (int)me.tax_rate, (int)was.tax));
            for (int16_t other = 0; other < MOX::NUM_PLAYERS; ++other) {
                if (was.spies[other] != me.spies[other]) {
                    lines->push_back(who + Print(" spies: at player %d %d (mission %d) after %d (mission %d)", (int)other, me.spies[other] & 0x3F, me.spies[other] >> 6,
                        was.spies[other] & 0x3F, was.spies[other] >> 6));
                }
                if (other == player || MOX::player[other].eliminated != 0) continue;
                const std::string why = Reasons_(player, DIPLOMACY, other);
                if (was.treaty[other] != me.treaty[other]) {
                    lines->push_back(who + Print(" diplomacy: treaty %d with player %d after %d", (int)me.treaty[other], (int)other, (int)was.treaty[other]) + why);
                } else if (!why.empty() && stands) {
                    lines->push_back(who + Print(" diplomacy: treaty %d with player %d stays", (int)me.treaty[other], (int)other) + why);
                }
            }
            const std::string unspent = Reasons_(player, PURCHASE, -1);
            if (stands && !unspent.empty()) lines->push_back(who + " purchase: nothing" + unspent);
        }
    } // namespace

    void Turn_Starts() {
        g_open = level != NOTHING;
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
            }
        }
    }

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
        std::vector<std::string> lines;
        if (!g_open) return lines;
        const std::string stamp = "decision: stardate " + std::to_string(MOX::stardate);
        const bool stands = level == ALL || MOX::stardate % STAND == 0;
        for (int16_t player = 0; player < std::min<int16_t>(MAX_PLAYERS, MOX::NUM_PLAYERS); ++player) {
            if (Computer_(player)) Empire_(stamp, player, stands, &lines);
        }
        Colonies_(stamp, stands, &lines);
        Ships_(stamp, stands, &lines);
        for (const std::string& line : lines) SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "%s", text_language::To_Utf8(line).c_str());
        g_open = false;
        g_why.clear();
        return lines;
    }

} // namespace decision_log
