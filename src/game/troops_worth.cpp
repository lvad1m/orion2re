#include "pch.h"

#include "game/decision_log.h"
#include "game/troops_worth.h"

#include <algorithm>
#include <cmath>

#include "legacy_world.h"
#include "game/advisor.h"
#include "game/ai_prudence.h"
#include "game/aibuild.h"
#include "game/aimove.h"
#include "game/building_worth.h"
#include "game/colony_worth.h"
#include "game/tax_worth.h"
#include "game/war_odds.h"

namespace troops_worth {
    namespace {
        constexpr int8_t SHIP_IN_ORBIT = 0;
        constexpr int8_t SHIP_ON_ITS_WAY = 2;  // 1 and 2
        constexpr int8_t SHIP_QUEUED = 6;
        constexpr int8_t MISSION_ATTACK = 1;
        constexpr int8_t MISSION_HOLD = 6;
        constexpr int32_t FLIGHT = 5;          // turns to a target when nothing nearer is known
        constexpr double SURE = 0.7;           // the bar of aibomb::AI_Invasion_Will_Succeed, which counts the troops twice
        constexpr int32_t RESERVE_TURNS = 25;  // a transport longer in the yard than this is not begun

        bool Settled_(const s_colony& colony) { return colony.owner >= 0 && colony.owner < MAX_PLAYERS && colony.outpost_flag == 0 && colony.n_pops != 0; }

        bool Knows_(int16_t player) { return MOX::player[player].tech_applications[TECH_APP_TRANSPORT] == TECH_RESEARCH_STATUS_RESEARCHED; }

        bool In_Reach_(int16_t player, int32_t star) { return SHIPMOVE::Star_In_Normal_Range_Of_Player(&MOX::star[star], player); }

        int32_t Cost_(int16_t player) { return std::max<int32_t>(1, COLCALC::Ship_Type_Cost_For_Player(SHIP_TYPE_TRANSPORT, player)); }

        // With what its command points cost over the limit until it lands. That is a price and no ban: an empire at war is short of money, and
        // a colony is worth thousands.
        int32_t Price_(int16_t player) {
            const s_player& me = MOX::player[player];
            const int32_t points = COLCALC::ship_command_points_usage[INITSHIP::landers_size_class];
            const int32_t over = std::clamp(me.command_points_used + points - me.command_points, 0, points);
            return Cost_(player) + static_cast<int32_t>(over * prudence::COMMAND_POINT_BC * WAIT * tax_worth::Price(player));
        }

        // The telepaths take it with a great ship.
        bool Needs_Troops_(int16_t player, int32_t colony) { return ERIC::Player_Can_Mind_Control_Colony(player, static_cast<int16_t>(colony)) == 0; }

        // The garrison `turns` turns from now (COLCALC::Produce_Ground_Military: a marine every five turns).
        void Grow_(const s_colony& colony, int32_t turns, s_invasion_side_info* defender) {
            if (colony.buildings[BUILDING_MARINE_BARRACKS] == 0) return;
            const int32_t limit = invasion::Colony_Infantry_Barracks_Limit(&MOX::colony[&colony - MOX::colony]);
            const int32_t more = std::clamp(limit - colony.military[0], 0, (turns + colony.infantry_roundoff) / 5);
            defender->unit_counts[UNIT_MARINES] = static_cast<int16_t>(defender->unit_counts[UNIT_MARINES] + more);
        }

        // What the colony yields to the empire that takes it `turns` from now.
        double Prize_(int16_t player, const s_colony& colony, int32_t turns) {
            return colony_worth::Of_Enemy(player, colony) * KEPT * building_worth::Discount(turns);
        }

        // An enemy whose colonies the empire may attack, or the one it is about to fall upon.
        bool Foe_(const game::s_view& world, int16_t player, int32_t other) {
            if (other < 0 || other >= MOX::NUM_PLAYERS || other == player) return false;
            if (AIMOVE::AI_May_Attack_Player(&world, legacy_world::Player_Id(player), legacy_world::Player_Id(other)) != 0) return true;
            return MOX::player[player].sneak_attack_planet != -1 && MOX::player[player].sneak_attack_player == other;
        }

        bool Held_(int16_t player, const s_colony& colony) {
            const s_star_data& star = MOX::star[MOX::planet[colony.planet].star_index];
            return ((star.blockaded_by[colony.owner] >> player) & 1) != 0;
        }

        bool Transport_(const s_ship_data& ship, int16_t player) {
            return ship.owner == player && ship.d.ship_type == SHIP_TYPE_TRANSPORT &&
                ((ship.status >= SHIP_IN_ORBIT && ship.status <= SHIP_ON_ITS_WAY) || ship.status == SHIP_QUEUED);
        }

        int32_t Star_Of_(const s_colony& colony) { return MOX::planet[colony.planet].star_index; }

        bool Yard_(s_colony& colony, int16_t player) {
            return colony.owner == player && Settled_(colony) && !COLCALC::Colony_Is_Blockaded(&colony) && colony.buildings[BUILDING_MARINE_BARRACKS] != 0;
        }

        int32_t Flight_(int16_t player, int32_t from, int32_t to) {
            return std::max<int32_t>(1, SHIPMOVE::Player_N_Turns_From_Star_To_Star(player, static_cast<int16_t>(from), static_cast<int16_t>(to)));
        }

        struct s_plan {
            int32_t ships = 0;
            int32_t turns = 0;
            double chance = 0;
            double worth = 0;
        };

        // Both sides at a colony of an enemy, whether ships are there or not; the attacker's marines are yet to be counted.
        void Sides_(int16_t player, int32_t colony, s_invasion_side_info* attacker, s_invasion_side_info* defender) {
            invasion::Get_Rebellion_Info(player, 0, &MOX::colony[colony], attacker, defender);  // the same bonuses, without a leader aboard
        }

        // The best number of the transports arriving (`arrivals`: turns, the first first), landed together when the last of them is there. The
        // fleet comes in `fleet` turns and waits from then on.
        s_plan Plan_(int16_t player, const s_colony& colony, const s_invasion_side_info& attacker, const s_invasion_side_info& defender,
            const std::vector<int32_t>& arrivals, int32_t fleet) {
            s_plan best;
            const int32_t price = Price_(player);
            const double prize = Prize_(player, colony, 0);
            for (int32_t n = 1; n <= MOST && n <= static_cast<int32_t>(arrivals.size()); ++n) {
                const int32_t turns = std::max(arrivals[n - 1], fleet);
                s_invasion_side_info ours = attacker;
                s_invasion_side_info theirs = defender;
                ours.unit_counts[UNIT_MARINES] = static_cast<int16_t>(MARINES * n);
                Grow_(colony, turns, &theirs);
                const double chance = Chance(ours, theirs);
                const double worth = chance * std::pow(STAYS, turns - fleet) * prize * building_worth::Discount(turns) - price * n;
                if (worth > best.worth) best = {n, turns, chance, worth};
            }
            return best;
        }

        // One colony at a time of a star that a fleet of the empire holds or flies to, and the transports for it.
        struct s_siege {
            int32_t star = -1;
            int32_t colony = -1;
            int32_t fleet = 0;  // turns until it is there
            s_need need;
            s_plan plan;
            int32_t served = 0;  // transports that come in time: those of the plan, and those no other siege needs
            std::vector<int32_t> ships;  // those of the plan, their indices; a ship still in its yard is in the plan and not here
        };

        // The worth of the whole siege or landing for a unit of the price of all its transports.
        double Whole_(int16_t player, const s_need& need) {
            const double price = 1.0 * Price_(player) * need.ships;
            return (need.worth + price) / price;
        }

        // A transport that comes in `comes` turns, per unit of its price. Troops that find the siege over serve the next one.
        double Each_(double whole, bool siege, int32_t comes) {
            const double stays = siege && comes <= WAIT ? std::pow(STAYS, comes) : 0.0;
            return whole * building_worth::Discount(comes) * (stays + (1 - stays) * COMES);
        }

        // What the yard would build otherwise.
        double Instead_(int16_t player, int32_t yard) {
            return building_worth::Enabled(player) ? std::max(1.0, building_worth::Best(&MOX::colony[yard], nullptr).worth) : 1.0;
        }

        // Which of the yards' transports a siege may count on. An order is given only where it beats the yard's best building (Orders), so a
        // yard that would refuse is not counted: until 31.12.2026 102 of 331 fleets waited for troops nobody had ordered.
        enum e_yards {
            BEGUN,  // the transport in work
            GO_ON,  // ... and those the same yard builds after it, while the siege still needs them
            ALL     // ... and what the other yards begin next turn: the sky was won just now, they have not heard of it yet
        };

        // The turns until the transport is at `star`, where the fleet is in `fleet` turns; -1: it does not come, or too late.
        int32_t Comes_In_(int16_t player, const s_unit& t, int32_t star, int32_t fleet, const s_need& need) {
            if (t.at != star && (t.bound || !In_Reach_(player, star))) return -1;
            const int32_t flight = t.at == star ? 0 : Flight_(player, t.at, star);
            if (t.turns + flight > fleet + WAIT) return -1;
            if (t.builds > 0 && Each_(Whole_(player, need), true, t.builds + flight) <= t.instead) return -1;
            return t.turns + flight;
        }

        // Every transport serves one siege, shared out so that all sieges together gain the most.
        // `now`: a star whose sky was won this turn; `spare`: takes those that are left, for a siege to come.
        std::vector<s_siege> Sieges_(int16_t player, int32_t now, e_yards yards, std::vector<s_unit>* spare = nullptr) {
            const game::s_view world = legacy_world::World();
            std::vector<int32_t> fleet(MOX::NUM_STARS, -1);
            for (int32_t i = 0; i < MOX::NUM_SHIPS; ++i) {
                s_ship_data& ship = MOX::ship[i];
                if (ship.owner != player || ship.d.ship_type != SHIP_TYPE_COMBAT || ship.status <= SHIP_IN_ORBIT || ship.status > SHIP_ON_ITS_WAY) continue;
                if (ship.mission != MISSION_ATTACK && ship.mission != MISSION_HOLD) continue;
                const int32_t star = SHIPMOVE::Ship_Destination_Star(&ship);
                if (star >= 0 && star < MOX::NUM_STARS && (fleet[star] < 0 || ship.turns_left < fleet[star])) fleet[star] = ship.turns_left;
            }
            if (now >= 0) fleet[now] = 0;
            std::vector<s_siege> open;
            for (int32_t c = 0; c < MOX::NUM_COLONIES; ++c) {
                const s_colony& colony = MOX::colony[c];
                if (!Settled_(colony) || !Foe_(world, player, colony.owner)) continue;
                const int32_t star = Star_Of_(colony);
                const bool held = Held_(player, colony);
                if (fleet[star] < 0 && !held) continue;
                s_siege siege{.star = star, .colony = c, .fleet = held ? 0 : fleet[star], .need = Need(player, c, FLIGHT)};
                if (siege.need.ships == 0) continue;
                const auto same = std::find_if(open.begin(), open.end(), [star](const s_siege& x) { return x.star == star; });
                if (same == open.end()) open.push_back(std::move(siege));
                else if (same->need.worth < siege.need.worth) *same = std::move(siege);
            }

            std::vector<s_unit> pool;
            for (int32_t i = 0; i < MOX::NUM_SHIPS; ++i) {
                s_ship_data& ship = MOX::ship[i];
                if (!Transport_(ship, player) || ship.status == SHIP_QUEUED) continue;
                const bool flies = ship.status != SHIP_IN_ORBIT;
                const int32_t star = flies ? SHIPMOVE::Ship_Destination_Star(&ship) : ship.location;
                const bool bound = flies && std::any_of(open.begin(), open.end(), [star](const s_siege& x) { return x.star == star; });
                if (star >= 0 && star < MOX::NUM_STARS) pool.push_back({i, star, flies ? ship.turns_left : 0, bound});
            }
            const int32_t cost = Cost_(player);
            for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                s_colony& colony = MOX::colony[i];
                if (!Yard_(colony, player)) continue;
                const s_ship_data* const begun = prudence::Queued_Ship(colony.producing[0]);
                const int32_t first = prudence::Queue_Turns(colony, cost, true);
                if (first <= 0 || (begun != nullptr && begun->d.ship_type != SHIP_TYPE_TRANSPORT)) continue;
                if (begun != nullptr) pool.push_back({-1, Star_Of_(colony), first, false});
                if (yards == BEGUN || (begun == nullptr && yards != ALL) || (open.empty() && spare == nullptr) || !Knows_(player)) continue;
                const int32_t net = colony.production[ECON_INDUSTRY] - colony.maintenance[ECON_INDUSTRY];  // above 0: `first` is
                const int32_t each = std::max(1, (cost + net - 1) / net);
                const int32_t next = begun != nullptr ? first + each : 1 + first;
                if (next > WAIT) continue;
                const double instead = Instead_(player, i);
                for (int32_t t = next; t <= WAIT; t += each) {
                    pool.push_back({.at = Star_Of_(colony), .turns = t, .builds = begun != nullptr ? each : first, .instead = instead});
                }
            }

            const auto comes_in = [player](const s_unit& t, const s_siege& siege) { return Comes_In_(player, t, siege.star, siege.fleet, siege.need); };
            // The sieges in the order in which they take their transports, by the gain of each of them or by the whole gain.
            const auto share = [&](std::vector<s_siege> left, std::vector<s_unit>* free, bool by_each) {
                std::vector<s_siege> served;
                while (!left.empty()) {
                    size_t best = 0;
                    double most = -1;
                    std::vector<int32_t> taken;
                    for (size_t k = 0; k < left.size(); ++k) {
                        s_siege& siege = left[k];
                        std::vector<std::pair<int32_t, int32_t>> comes;  // turns, its place in the pool
                        for (int32_t i = 0; i < static_cast<int32_t>(free->size()); ++i) {
                            const int32_t turns = comes_in((*free)[i], siege);
                            if (turns >= 0) comes.push_back({turns, i});
                        }
                        std::sort(comes.begin(), comes.end());
                        std::vector<int32_t> arrivals;
                        for (const auto& [turns, i] : comes) arrivals.push_back(turns);
                        s_invasion_side_info attacker;
                        s_invasion_side_info defender;
                        Sides_(player, siege.colony, &attacker, &defender);
                        siege.plan = Plan_(player, MOX::colony[siege.colony], attacker, defender, arrivals, siege.fleet);
                        const double gain = by_each ? siege.plan.worth / std::max(1, siege.plan.ships) : siege.plan.worth;
                        if (gain <= most) continue;
                        most = gain;
                        best = k;
                        taken.clear();
                        for (int32_t i = 0; i < siege.plan.ships; ++i) taken.push_back(comes[i].second);
                    }
                    std::sort(taken.rbegin(), taken.rend());
                    for (const int32_t i : taken) {
                        if ((*free)[i].ship >= 0) left[best].ships.push_back((*free)[i].ship);
                        free->erase(free->begin() + i);
                    }
                    left[best].served = static_cast<int32_t>(taken.size());
                    served.push_back(std::move(left[best]));
                    left.erase(left.begin() + static_cast<std::ptrdiff_t>(best));
                }
                return served;
            };
            const auto gain = [](const std::vector<s_siege>& sieges) {
                double sum = 0;
                for (const s_siege& siege : sieges) sum += siege.plan.worth;
                return sum;
            };
            std::vector<s_unit> rest = pool;
            std::vector<s_siege> served = share(open, &rest, false);
            if (open.size() > 1) {  // too few for all: seven for a great colony may be worse spent than four for one nearly as great
                std::vector<s_siege> by_each = share(open, &pool, true);
                if (gain(by_each) > gain(served)) served = std::move(by_each), rest = std::move(pool);
            }
            // Too few for a landing are a beginning: a siege that needs more counts those nobody else takes.
            for (s_siege& siege : served) {
                for (size_t i = 0; i < rest.size() && siege.served < siege.need.ships;) {
                    if (comes_in(rest[i], siege) < 0) {
                        ++i;
                        continue;
                    }
                    ++siege.served;
                    rest.erase(rest.begin() + static_cast<std::ptrdiff_t>(i));
                }
            }
            if (spare != nullptr) *spare = std::move(rest);
            return served;
        }
    } // namespace

    bool Enabled(int16_t player) { return building_worth::Seated(player, advisor::rules_troops_worth, advisor::troops_worth_scope); }

    s_landing Landing(int16_t player, int32_t colony, int32_t fleet, s_reserve* reserve) {
        if (!reserve->known) {
            reserve->known = true;
            Sieges_(player, -1, ALL, &reserve->free);
            reserve->landings.assign(MOX::NUM_COLONIES, {});
            reserve->reckoned.assign(MOX::NUM_COLONIES, {});
        }
        const int32_t kind = fleet == 0 ? 0 : 1;
        s_landing& landing = reserve->landings[colony][kind];
        if (reserve->reckoned[colony][kind]) return landing;
        reserve->reckoned[colony][kind] = true;
        const s_colony& target = MOX::colony[colony];
        if (!Settled_(target)) return landing;
        if (!Needs_Troops_(player, colony)) return landing = {Prize_(player, target, 0), 0};
        const int32_t there = kind == 0 ? 0 : FLIGHT;
        const s_need need = Need(player, colony, there);
        if (need.ships == 0) return landing;
        std::vector<int32_t> arrivals;
        for (const s_unit& unit : reserve->free) {
            const int32_t turns = Comes_In_(player, unit, Star_Of_(target), there, need);
            if (turns >= 0) arrivals.push_back(turns);
        }
        std::sort(arrivals.begin(), arrivals.end());
        s_invasion_side_info attacker;
        s_invasion_side_info defender;
        Sides_(player, colony, &attacker, &defender);
        const s_plan plan = Plan_(player, target, attacker, defender, arrivals, there);
        return landing = {plan.worth, std::max(0, plan.turns - there)};
    }

    int32_t Target_At(int16_t player, int32_t star, bool served) {
        for (const s_siege& siege : Sieges_(player, star, BEGUN)) {
            if (siege.star == star && (!served || siege.served > 0)) return siege.colony;
        }
        return -1;
    }

    double Chance(const s_invasion_side_info& attacker, const s_invasion_side_info& defender) {
        const int32_t ours = attacker.unit_counts[UNIT_MARINES] * std::max<int32_t>(1, attacker.unit_hps[UNIT_MARINES]);
        if (ours <= 0) return 0;
        // won[a]: the chance with `a` hits of ours left against the hits of theirs counted so far, from the last of them to the first.
        std::vector<double> won(ours + 1, 1.0);
        won[0] = 0;
        for (int32_t type = 2; type >= 0; --type) {
            const int32_t hits = defender.unit_counts[type] * std::max<int32_t>(1, defender.unit_hps[type]);
            // Both roll 1 to 100 and add their strength; the lower takes a hit, equal ones both.
            const int32_t ahead = attacker.unit_strengths[UNIT_MARINES] - defender.unit_strengths[type];
            const int32_t rest = std::max(0, 100 - std::abs(ahead));
            const double tie = rest / 1e4;
            const double less = rest * (rest - 1) / 2 / 1e4;
            const double win = ahead >= 0 ? 1 - tie - less : less;
            const double lose = 1 - tie - win;
            for (int32_t i = 0; i < hits; ++i) {
                double before = won[0];  // won[a - 1] of the row below
                for (int32_t a = 1; a <= ours; ++a) {
                    const double below = won[a];
                    won[a] = win * below + tie * before + lose * won[a - 1];
                    before = below;
                }
            }
        }
        return won[ours];
    }

    s_need Need(int16_t player, int32_t colony, int32_t turns) {
        s_need need;
        const s_colony& target = MOX::colony[colony];
        if (!Settled_(target) || !Needs_Troops_(player, colony)) return need;
        s_invasion_side_info attacker;
        s_invasion_side_info defender;
        Sides_(player, colony, &attacker, &defender);
        Grow_(target, turns, &defender);
        const int32_t price = Price_(player);
        const double prize = Prize_(player, target, turns);
        for (int32_t n = 1; n <= MOST; ++n) {
            attacker.unit_counts[UNIT_MARINES] = static_cast<int16_t>(MARINES * n);
            const double chance = Chance(attacker, defender);
            if (chance * prize - price * n > need.worth) need = {n, static_cast<int32_t>(std::lround(100 * chance)), chance * prize - price * n};
        }
        return need;
    }

    std::vector<s_order> Orders(int16_t player, std::vector<int32_t> idle, const std::vector<int32_t>& busy, bool poor) {
        std::vector<s_order> orders;
        const s_player& me = MOX::player[player];
        if (!Knows_(player) || me.ship_range == 0 || me.ship_speed == 0) return orders;
        const game::s_view world = legacy_world::World();

        struct s_target {
            int32_t colony = -1;
            s_need need;
            int32_t own = 0;      // transports it can count on
            int32_t missing = 0;
        };
        const std::vector<s_siege> sieges = Sieges_(player, -1, BEGUN);
        s_target next;
        int32_t unseen = 0, far = 0, cheap = 0;  // the enemies' colonies that are no targets
        for (int32_t c = 0; c < MOX::NUM_COLONIES; ++c) {
            const s_colony& colony = MOX::colony[c];
            if (!Settled_(colony) || colony.owner == player || !Foe_(world, player, colony.owner)) continue;
            const int32_t star = Star_Of_(colony);
            // A computer's fleet attacks stars it never visited; in the player's seat nothing unseen is spoken of.
            const bool seen = !AIBUILD::best_play || ((MOX::star[star].visited >> player) & 1) != 0;
            const bool reach = In_Reach_(player, star);
            unseen += !seen;
            far += seen && !reach;
            if (!seen || !reach) continue;
            const s_target target{c, Need(player, c, FLIGHT)};
            if (target.need.ships == 0) {
                ++cheap;
                continue;
            }
            if (next.colony < 0 || next.need.worth < target.need.worth) next = target;
        }
        int32_t own = 0;
        for (int32_t i = 0; i < MOX::NUM_SHIPS; ++i) own += Transport_(MOX::ship[i], player);
        // Each siege is asked for what it lacks itself: a transport too far away or bound elsewhere is no help to it.
        std::vector<s_target> targets;
        int32_t spare = own;  // of all of them against all that is wanted
        for (const s_siege& siege : sieges) {
            targets.push_back({siege.colony, siege.need, siege.served, siege.need.ships - siege.served});
            spare -= siege.need.ships;
        }
        const bool siege = !targets.empty();
        if (!siege && next.colony >= 0) targets.push_back({next.colony, next.need, own, next.need.ships - own});
        std::stable_sort(targets.begin(), targets.end(), [](const s_target& a, const s_target& b) {
            return a.need.worth * std::max(1, b.missing) > b.need.worth * std::max(1, a.missing);  // by the gain of each that is missing
        });
        if (targets.empty()) {
            if (unseen + far + cheap > 0 && !AIBUILD::best_play && decision_log::Open()) {
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "troops: stardate %d, player %d has no target (none): %d colonies of its enemies at unseen stars, %d out of reach, %d not worth it",
                    (int)MOX::stardate, (int)player, (int)unseen, (int)far, (int)cheap);
            }
            return orders;
        }
        std::vector<int32_t> yards = std::move(idle);
        if (siege) yards.insert(yards.end(), busy.begin(), busy.end());
        std::vector<double> best_building(MOX::NUM_COLONIES, 0.0);  // 0: not reckoned yet
        for (const s_target& target : targets) {
            int32_t missing = target.missing;
            if (missing <= 0) continue;
            const size_t before = orders.size();
            const int32_t to = Star_Of_(MOX::colony[target.colony]);
            double refused = 0;  // the best offer that a building of its yard beats, and what that building is worth
            double beaten_by = 0;
            const double whole = Whole_(player, target.need);
            while (missing > 0 && !yards.empty() && (siege || !poor)) {
                s_order best;
                size_t of_yard = 0;
                const auto offer = [&](size_t i, int16_t product, int32_t cost) {
                    s_colony& yard = MOX::colony[yards[i]];
                    const int32_t turns = prudence::Queue_Turns(yard, cost, true);
                    if (turns <= 0 || turns > RESERVE_TURNS) return;
                    const int32_t comes = turns + Flight_(player, Star_Of_(yard), to);
                    if (siege && comes > WAIT && spare >= 0) return;  // too late for this siege, and there are enough for the next
                    const double worth = Each_(whole, siege, comes);
                    double& instead = best_building[yards[i]];
                    if (instead == 0) instead = Instead_(player, yards[i]);
                    if (worth <= instead && worth > refused) refused = worth, beaten_by = instead;
                    if (worth <= instead || worth <= best.worth) return;
                    best = {yards[i], product, target.colony, siege, target.need.ships, target.need.percent, turns, worth, instead};
                    of_yard = i;
                };
                for (size_t i = 0; i < yards.size(); ++i) {
                    if (MOX::colony[yards[i]].buildings[BUILDING_MARINE_BARRACKS] != 0) offer(i, COLONY_PRODUCTION_TRANSPORT_SHIP, Cost_(player));
                }
                if (best.colony < 0 && orders.empty()) {  // no yard can train marines yet
                    for (size_t i = 0; i < yards.size(); ++i) {
                        s_colony& yard = MOX::colony[yards[i]];
                        if (COLCALC::Colony_Can_Build_Product(&yard, BUILDING_MARINE_BARRACKS) != 1) continue;
                        offer(i, BUILDING_MARINE_BARRACKS, Cost_(player) + COLCALC::Colony_Product_Cost(&yard, BUILDING_MARINE_BARRACKS));
                    }
                }
                if (best.colony < 0) break;
                yards.erase(yards.begin() + static_cast<std::ptrdiff_t>(of_yard));
                --missing;
                ++spare;
                if (decision_log::Listens()) {
                    decision_log::Why(player, decision_log::QUEUE, best.colony, decision_log::Print(
                        "troops for colony %d of player %d, %s: %d transports take it %d times in 100, %d at hand; worth %.2f, more than the best building's %.2f",
                        (int)best.target, (int)MOX::colony[best.target].owner, siege ? "a siege" : "the next target", (int)target.need.ships, (int)best.percent, (int)target.own,
                        best.worth, best.instead));
                }
                if (!AIBUILD::best_play) {  // for the benches
                    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "troops: stardate %d, player %d, colony %d builds %d for colony %d (%s): wanted %d, own %d, %d in 100, turns %d, "
                        "worth %.2f, instead of %.2f", (int)MOX::stardate, (int)player, (int)best.colony, (int)best.product, (int)best.target, siege ? "siege" : "next",
                        (int)target.need.ships, (int)target.own, (int)best.percent, (int)best.turns, best.worth, best.instead);
                }
                orders.push_back(best);
                if (best.product == BUILDING_MARINE_BARRACKS) break;
            }
            if (orders.size() == before && !AIBUILD::best_play && decision_log::Open()) {
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "troops: stardate %d, player %d needs %d more for colony %d (%s) and begins none: %s; %d yards, worth %.2f against %.2f",
                    (int)MOX::stardate, (int)player, (int)missing, (int)target.colony, siege ? "siege" : "next", yards.empty() ? "no yard is free"
                        : !siege && poor ? "the treasury is empty" : refused > 0 ? "a building is worth more" : "it would take too long",
                    (int)yards.size(), refused, beaten_by);
            }
            if (!orders.empty() && orders.back().product == BUILDING_MARINE_BARRACKS) break;
        }
        return orders;
    }

    std::vector<s_errand> Errands(int16_t player) {
        std::vector<s_errand> errands;
        for (const s_siege& siege : Sieges_(player, -1, GO_ON)) {
            for (const int32_t ship : siege.ships) errands.push_back({ship, siege.star});
        }
        return errands;
    }

    bool At_War(int16_t player) {
        const game::s_view world = legacy_world::World();
        for (int32_t i = 0; i < MOX::NUM_PLAYERS; ++i) {
            if (Foe_(world, player, i)) return true;
        }
        return false;
    }

    e_siege Siege(int16_t player, int16_t* ships, int32_t count, int32_t colony) {
        s_colony& target = MOX::colony[colony];
        s_invasion_side_info attacker;
        s_invasion_side_info defender;
        invasion::Get_Invasion_Info(ships, static_cast<int16_t>(count), &target, &attacker, &defender);
        const int32_t here = attacker.unit_counts[UNIT_MARINES] / MARINES;
        // On the first turn the yards have not heard of the siege yet: what they will build in time counts. Later only the yards at work do.
        s_plan later;
        for (const s_siege& siege : Sieges_(player, Star_Of_(target), Held_(player, target) ? GO_ON : ALL)) {
            if (siege.star == Star_Of_(target) && siege.colony == colony && siege.plan.turns > 0) later = siege.plan;
        }
        const double now = here > 0 ? Chance(attacker, defender) * Prize_(player, target, 0) - Price_(player) * here : 0.0;
        const e_siege siege = later.worth > std::max(0.0, now) ? WAITS : now > 0 && Will_Win(ships, count, colony) ? LANDS : BOMBS;
        if (decision_log::Open()) {
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "troops: stardate %d, player %d over colony %d of player %d: %d transports here, worth landing %.0f; %d in %d turns, "
                "worth %.0f: %s", (int)MOX::stardate, (int)player, (int)colony, (int)target.owner, (int)here, now, (int)later.ships, (int)later.turns, later.worth,
                siege == WAITS ? "waits for them" : siege == LANDS ? "lands" : "bombs");
        }
        return siege;
    }

    bool Will_Win(int16_t* ships, int32_t count, int32_t colony) {
        s_invasion_side_info attacker;
        s_invasion_side_info defender;
        invasion::Get_Invasion_Info(ships, static_cast<int16_t>(count), &MOX::colony[colony], &attacker, &defender);
        return Chance(attacker, defender) >= SURE;
    }

    bool Worth_Trying(int16_t* ships, int32_t count, int32_t colony) {
        s_invasion_side_info attacker;
        s_invasion_side_info defender;
        s_colony& target = MOX::colony[colony];
        invasion::Get_Invasion_Info(ships, static_cast<int16_t>(count), &target, &attacker, &defender);
        return Chance(attacker, defender) * Prize_(attacker.player_id, target, 0) > Price_(attacker.player_id) * (attacker.unit_counts[UNIT_MARINES] / MARINES);
    }

    bool Worth_Landing(int16_t* ships, int32_t count, int32_t colony) {
        s_invasion_side_info attacker;
        s_invasion_side_info defender;
        s_colony& target = MOX::colony[colony];
        invasion::Get_Invasion_Info(ships, static_cast<int16_t>(count), &target, &attacker, &defender);
        const int16_t player = attacker.player_id;
        const double chance = Chance(attacker, defender);
        return chance >= SURE && chance * Prize_(player, target, 0) > Price_(player) * (attacker.unit_counts[UNIT_MARINES] / MARINES);
    }

    bool Stays(int16_t player, int32_t colony) {
        const s_colony& target = MOX::colony[colony];
        if (!Settled_(target) || !Held_(player, target) || !Needs_Troops_(player, colony)) return false;
        s_plan plan;
        for (const s_siege& siege : Sieges_(player, -1, GO_ON)) {
            if (siege.colony == colony) plan = siege.plan;
        }
        if (plan.ships == 0) return false;
        const game::s_view world = legacy_world::World();
        double other = 0;
        for (int32_t c = 0; c < MOX::NUM_COLONIES; ++c) {
            const s_colony& next = MOX::colony[c];
            if (c != colony && Settled_(next) && Foe_(world, player, next.owner)) other = std::max(other, colony_worth::Of_Enemy(player, next));
        }
        return plan.worth > other * war_odds::CHANGES_HANDS * (1 - building_worth::Discount(plan.turns));
    }
} // namespace troops_worth
