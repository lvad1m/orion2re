#include "pch.h"

#include "game/decision_log.h"
#include "game/colony_worth.h"

#include <algorithm>
#include <cmath>

#include "legacy_world.h"
#include "game/advisor.h"
#include "game/advisor_apply.h"
#include "game/advisor_directive.h"
#include "game/aibuild.h"
#include "game/advisor_view.h"
#include "game/ai_prudence.h"
#include "game/aimove.h"
#include "game/building_worth.h"

namespace colony_worth {
    namespace {
        // A free planet goes to another empire with this chance a turn: 10 colonies on the map at turn 25 and 31 at turn 175 of 2,550
        // recorded games, some 50 planets free.
        constexpr int8_t SHIP_STATUS_FIRST_NOT_ALIVE = 5;  // a queued ship is 6
        constexpr double TAKEN_A_TURN = 0.003;
        constexpr double SETTLING_SHARE = 0.5;  // of the empire's industry, when it settles planet after planet
        constexpr int32_t FLIGHT = 5;           // turns to a planet not chosen yet
        constexpr double WORKING_SHARE = 0.3;   // of a grown colony's people at a building's trade
        constexpr int32_t FLAT = 5;             // what an Automated Factory or a Research Laboratory makes by itself

        struct s_site {
            int32_t planet = -1;
            int16_t star = -1;
            double worth = 0;
        };

        struct s_colonist {
            double yield = 0;     // a turn, fed
            double industry = 0;  // of a worker
        };

        s_colonist Colonist_(const s_player& me, const s_potential_colony_info& info, const building_worth::s_rates& rates) {
            const double force = 1 + info.worker_bonus / 100.0;  // gravity
            s_colonist out;
            out.industry = info.industry * force;
            const double trade = std::max(out.industry, rates.research * info.research * force);
            const double eats = me.traits[TRAIT_EATS_MINERALS] != 0 ? 0.0 : me.traits[TRAIT_CYBERNETIC] != 0 ? 0.5 : 1.0;
            const double grows = info.food * force / 2;
            out.yield = trade - eats * rates.food;                                             // fed from elsewhere
            if (grows > eats) out.yield = std::max(out.yield, trade * (1 - eats / grows));     // or by farmers of its own
            if (me.traits[TRAIT_CYBERNETIC] != 0) out.yield -= 0.5;
            out.yield = std::max(0.0, out.yield) + building_worth::MONEY_RATE * (1 + me.traits[TRAIT_TAX_BONUS] / 2.0);
            return out;
        }

        // The colony grown turn by turn from its first colonist. `cost` > 0: the turns until it is given back, instead of the worth.
        double Grown_(int16_t player, int32_t planet, const building_worth::s_rates& rates, int32_t cost) {
            s_player& me = MOX::player[player];
            s_planet_data& world = MOX::planet[planet];
            const int32_t most = COLCALC::Planet_Max_Population_For_Player(&world, player);
            if (most <= 0) return 0;
            s_potential_colony_info info = {};
            COLCALC::Compute_Potential_Colony_Info(&me, &world, &info);
            const s_colonist colonist = Colonist_(me, info, rates);
            const double times = std::max(0.1, (100 + me.traits[TRAIT_POP_GROWTH_BONUS] + COLCALC::growth_rate_bonus.general_modifier) / 100.0);
            const double flat = world.planet_special == SYSTEM_SPECIAL_GOLD_DEPOSITS  ? 5 * building_worth::MONEY_RATE
                              : world.planet_special == SYSTEM_SPECIAL_GEM_DEPOSITS ? 10 * building_worth::MONEY_RATE
                                                                                    : 0;
            // Its first two buildings, made of its own industry when it is half grown.
            const double making = std::max(1.0, colonist.industry * most / 12);
            double buildings = 0;
            double their_gain = 0;
            for (const int16_t building : {BUILDING_AUTOMATED_FACTORY, BUILDING_RESEARCH_LAB}) {
                const s_tech_building_data& data = TECHDATA::buildings[building];
                if (data.tech_app == 0 || data.tech_app >= TECH_APP_COUNT || me.tech_applications[data.tech_app] != TECH_RESEARCH_STATUS_RESEARCHED) continue;
                const double rate = building == BUILDING_RESEARCH_LAB ? rates.research : 1.0;
                const double gain = (FLAT + WORKING_SHARE * most) * rate - building_worth::MONEY_RATE;
                const double net = gain * advisor::building_horizon * building_worth::Discount(data.cost / making) - data.cost;
                if (net <= 0) continue;
                buildings += net;
                their_gain += gain;
            }
            double people = world.planet_special == SYSTEM_SPECIAL_NATIVES ? std::min(4, most) : 1;
            double sum = 0, weight = 1;
            const double fades = building_worth::Discount(1);
            const int32_t built = static_cast<int32_t>(2 * TECHDATA::buildings[BUILDING_AUTOMATED_FACTORY].cost / making);
            for (int32_t turn = 0; turn < 3 * advisor::building_horizon; ++turn) {
                const double yields = std::floor(people) * colonist.yield + flat;
                sum += yields * weight;
                if (cost > 0) {
                    if (turn >= built) sum += their_gain;
                    if (sum >= cost) return turn + 1;
                } else {
                    weight *= fades;
                }
                if (people < most) people = std::min<double>(most, people + building_worth::Growth(std::floor(people), most, times, 0));
            }
            return cost > 0 ? 0 : sum + buildings;
        }

        bool Visited_(int32_t star, int16_t player) { return ((MOX::star[star].visited >> (player & 0x1F)) & 1) != 0; }

        // The present worth with its neighbours: a system shared with another empire is held as often as the original's score has it.
        double Held_(int16_t player, int32_t planet, const building_worth::s_rates& rates) {
            const double worth = Grown_(player, planet, rates, 0);
            int32_t others = 0;
            for (const int16_t p : MOX::star[MOX::planet[planet].star_index].planet_index) {
                if (p < 0 || p == planet || MOX::planet[p].colony_index < 0) continue;
                others += MOX::colony[MOX::planet[p].colony_index].owner != player ? 1 : 0;
            }
            return others > 0 ? worth / (others + 2) : worth;
        }

        // The planets a settler can take now, the best first, less those the settlers under way take: a ship that flies takes the best of
        // its star, a base the best of its system, a ship that waits or is being built the best of all. `but_for`: the settler this colony
        // is building takes none, its site is asked for.
        std::vector<s_site> Sites_(int16_t player, const building_worth::s_rates& rates, int32_t* under_way, int32_t but_for = -1) {
            const game::s_view world = legacy_world::World();
            std::vector<s_site> sites;
            for (int32_t p = 0; p < world.Planet_Count(); ++p) {
                const int16_t star = MOX::planet[p].star_index;
                if (!prudence::Can_Settle(player, p) || star < 0) continue;
                if (MOX::planet[p].colony_index < 0 && !advisor::Free_World_In_Reach(&world, static_cast<uint8_t>(player), p, false)) continue;
                if (AIMOVE::Star_Has_Monster(&world, legacy_world::Star_Id(star))) continue;
                const double worth = Held_(player, p, rates);
                if (worth > 0) sites.push_back({p, star, worth});
            }
            std::stable_sort(sites.begin(), sites.end(), [](const s_site& a, const s_site& b) { return a.worth > b.worth; });
            const auto take = [&sites](int16_t star) {
                const auto it = std::find_if(sites.begin(), sites.end(), [star](const s_site& s) { return star < 0 || s.star == star; });
                if (it != sites.end()) sites.erase(it);
            };
            int32_t waiting = 0;
            for (int32_t i = 0; i < MOX::NUM_SHIPS; ++i) {
                s_ship_data& ship = MOX::ship[i];
                if (ship.owner != player || ship.d.ship_type != SHIP_TYPE_COLONY || ship.status >= SHIP_STATUS_FIRST_NOT_ALIVE) continue;
                ++*under_way;
                if (ship.status == 1) take(SHIPMOVE::Ship_Destination_Star(&ship));
                else ++waiting;
            }
            for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                const s_colony& colony = MOX::colony[i];
                if (colony.owner != player || colony.planet < 0) continue;
                int32_t bases = colony.buildings[BUILDING_COLONY_BASE] != 0 ? 1 : 0;
                for (const int16_t& item : colony.producing) {
                    if (i == but_for && &item == &colony.producing[0]) continue;
                    bases += item == BUILDING_COLONY_BASE ? 1 : 0;
                    const s_ship_data* ship = prudence::Queued_Ship(item);
                    if (item == COLONY_PRODUCTION_COLONY_SHIP || (ship != nullptr && ship->d.ship_type == SHIP_TYPE_COLONY)) {
                        ++waiting;
                        ++*under_way;
                    }
                }
                *under_way += bases;
                for (; bases > 0; --bases) take(MOX::planet[colony.planet].star_index);
            }
            for (; waiting > 0; --waiting) take(-1);
            return sites;
        }

        // What an outpost is worth: how much more the planets give that the empire can settle one after another.
        class s_range {
        public:
            s_range(int16_t player, const std::vector<s_site>& sites, const building_worth::s_rates& rates, int32_t ship_cost)
                : player_(player), ship_cost_(ship_cost) {
                const s_player& me = MOX::player[player];
                every_ = std::max(1.0, ship_cost / std::max(1.0, SETTLING_SHARE * me.industry_produced));
                for (const s_site& site : sites) Add_(&now_, site.worth);
                const game::s_view world = legacy_world::World();
                int32_t seen = 0;
                double found = 0;
                at_star_.resize(MOX::NUM_STARS);
                for (int32_t s = 0; s < MOX::NUM_STARS; ++s) {
                    if (!Visited_(s, player)) continue;
                    const bool in_reach = SHIPMOVE::Star_In_Extended_Range_Of_Player(&MOX::star[s], player);
                    bool ours = false;
                    double here = 0;
                    for (const int16_t p : MOX::star[s].planet_index) {
                        if (p < 0 || MOX::planet[p].planet_type != PLANET_TYPE_PLANET) continue;
                        const int16_t colony = MOX::planet[p].colony_index;
                        ours = ours || (colony >= 0 && MOX::colony[colony].owner == player);
                        std::vector<double> one;
                        Add_(&one, Grown_(player, p, rates, 0));
                        if (one.empty()) continue;
                        here += one[0];
                        if (colony < 0 && !in_reach) at_star_[s].push_back(one[0]);
                    }
                    if (ours) continue;  // the home system is no sample of the stars out there
                    ++seen;
                    found += here;
                }
                star_gives_ = seen > 0 ? found / seen : 0;
                for (int32_t s = 0; s < MOX::NUM_STARS; ++s) {
                    if (MOX::star[s].spectral_class == STAR_CLASS_BLACK_HOLE || SHIPMOVE::Star_In_Extended_Range_Of_Player(&MOX::star[s], player)) continue;
                    if (!Visited_(s, player) || !at_star_[s].empty()) beyond_.push_back(s);
                }
                base_ = Sum_(now_);
            }

            double Of(int32_t planet, int32_t* opens) const {
                const int16_t star = MOX::planet[planet].star_index;
                const s_star_data& from = MOX::star[star];
                const int64_t reach = (static_cast<int64_t>(MOX::player[player_].ship_range) * 3 + 1) / 2 * 30;
                std::vector<double> then = now_;
                *opens = 0;
                for (const int32_t s : beyond_) {
                    const int64_t dx = static_cast<int64_t>(MOX::star[s].x) - from.x, dy = static_cast<int64_t>(MOX::star[s].y) - from.y;
                    if (dx * dx + dy * dy > reach * reach || struct_::Read_Bit_Field(from.black_hole_blocks, static_cast<uint16_t>(s)) != 0) continue;
                    if (Visited_(s, player_)) {
                        then.insert(then.end(), at_star_[s].begin(), at_star_[s].end());
                    } else {
                        ++*opens;
                        if (star_gives_ > 0) then.push_back(star_gives_);
                    }
                }
                double worth = then.size() > now_.size() ? Sum_(then) - base_ : 0;
                // The planet it stands on is kept for the settler who comes when its turn is there.
                if (MOX::planet[planet].planet_type == PLANET_TYPE_PLANET) {
                    std::vector<double> own;
                    Add_(&own, Of_Planet(player_, planet));
                    if (!own.empty()) {
                        const auto turn = every_ * static_cast<double>(std::count_if(now_.begin(), now_.end(), [&own](double x) { return x > own[0]; }));
                        worth += own[0] * building_worth::Discount(turn) * (1 - std::exp(-TAKEN_A_TURN * turn));
                    }
                }
                return worth;
            }

        private:
            // What a planet gives beyond the ship that takes it.
            void Add_(std::vector<double>* to, double worth) const {
                const double more = worth * building_worth::Discount(FLIGHT) - ship_cost_;
                if (more > 0) to->push_back(more);
            }
            double Sum_(std::vector<double> all) const {
                std::sort(all.begin(), all.end(), std::greater<>());
                double sum = 0;
                for (size_t k = 0; k < all.size(); ++k) sum += all[k] * building_worth::Discount(every_ * static_cast<double>(k));
                return sum;
            }

            int16_t player_;
            int32_t ship_cost_;
            double every_ = 1;  // turns between two colony ships
            double star_gives_ = 0;
            double base_ = 0;
            std::vector<double> now_;
            std::vector<std::vector<double>> at_star_;  // the free planets of explored stars out of reach
            std::vector<int32_t> beyond_;
        };

        // Where an outpost may stand: an asteroid field, a gas giant or a planet at an explored star without a colony of the empire.
        std::vector<int32_t> Outpost_Sites_(int16_t player) {
            const game::s_view world = legacy_world::World();
            std::vector<uint8_t> ours(MOX::NUM_STARS, 0);
            for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                const s_colony& colony = MOX::colony[i];
                if (colony.owner == player && colony.planet >= 0) ours[MOX::planet[colony.planet].star_index] = 1;
            }
            std::vector<int32_t> sites;
            for (int32_t p = 0; p < world.Planet_Count(); ++p) {
                const int16_t star = MOX::planet[p].star_index;
                if (star < 0 || ours[star] != 0 || AIMOVE::Star_Has_Monster(&world, legacy_world::Star_Id(star))) continue;
                if (advisor::Free_World_In_Reach(&world, static_cast<uint8_t>(player), p, true) ||
                    advisor::Free_World_In_Reach(&world, static_cast<uint8_t>(player), p, false)) {
                    sites.push_back(p);
                }
            }
            return sites;
        }

        int32_t Ship_Cost_(int16_t player) {
            for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                if (MOX::colony[i].owner == player && MOX::colony[i].outpost_flag == 0) return COLCALC::Colony_Product_Cost(&MOX::colony[i], COLONY_PRODUCTION_COLONY_SHIP);
            }
            return 0;
        }
    } // namespace

    bool Enabled(int16_t player) { return building_worth::Seated(player, advisor::rules_colony_worth, advisor::worth_scope); }

    // Nobody lives in an asteroid field or on a gas giant (AIDATA::Uncolonized_Planet_Worth_To_Player gives them 0 as well): a colony ship
    // or a base would land there when the figures of the giant are the best of the system.
    double Of_Planet(int16_t player, int32_t planet) {
        return MOX::planet[planet].planet_type == PLANET_TYPE_PLANET ? Held_(player, planet, building_worth::Rates(player)) : 0;
    }

    double Of_Enemy(int16_t player, const s_colony& colony) {
        const building_worth::s_rates rates = building_worth::Rates(player);
        // A young colony makes little yet: at least what the planet would give our own settlers.
        const double grown = colony.planet >= 0 && MOX::planet[colony.planet].planet_type == PLANET_TYPE_PLANET ? Grown_(player, colony.planet, rates, 0) : 0;
        if (colony.outpost_flag != 0) return std::max<double>(grown, COLCALC::Colony_Product_Cost(&MOX::colony[&colony - MOX::colony], COLONY_PRODUCTION_OUTPOST_SHIP));
        return std::max(grown, building_worth::Makes(player, colony) * advisor::building_horizon);
    }

    int32_t Repaid_In(int16_t player, int32_t planet, int32_t cost) {
        return static_cast<int32_t>(Grown_(player, planet, building_worth::Rates(player), std::max(1, cost)));
    }

    std::vector<s_order> Orders(int16_t player, std::vector<int32_t> yards, bool ships, bool at_war) {
        std::vector<s_order> orders;
        if (yards.empty()) return orders;
        const building_worth::s_rates rates = building_worth::Rates(player);
        int32_t under_way = 0;
        std::vector<s_site> sites = Sites_(player, rates, &under_way);
        const double leaning = advisor::Weight_Percent(static_cast<uint8_t>(player), advisor::WEIGHT_COLONIZATION) / 100.0;
        // One outpost ship at a time: the next one is worth what it is when the first has landed.
        bool outposts = ships && prudence::Settler_Ships(player, COLONY_PRODUCTION_OUTPOST_SHIP, SHIP_TYPE_OUTPOST) == 0;
        const std::vector<int32_t> outpost_sites = outposts ? Outpost_Sites_(player) : std::vector<int32_t>();
        std::vector<double> instead(yards.size(), 1.0);
        for (size_t i = 0; i < yards.size(); ++i) {
            if (building_worth::Enabled(player)) instead[i] = std::max(1.0, building_worth::Best(&MOX::colony[yards[i]], nullptr).worth);
        }

        // COLCALC::Colony_Can_Build_Product knows a colony ship only as a design, not by its code in the build list.
        const auto known = [player](int16_t application) {
            return MOX::player[player].tech_applications[application] == TECH_RESEARCH_STATUS_RESEARCHED;
        };
        while (!yards.empty() && !(at_war && under_way > 0)) {
            s_order best;
            size_t of_yard = 0;
            size_t of_site = sites.size();
            const auto offer = [&](size_t yard, int16_t product, int32_t planet, double worth, int32_t cost, int32_t turns, int32_t flight, int32_t opens) {
                const double per_unit = leaning * worth * building_worth::Discount(turns + flight) / std::max(1, cost);
                if (per_unit <= instead[yard] || per_unit <= best.worth) return false;
                best = {.colony = yards[yard], .product = product, .planet = planet, .turns = turns, .opens = opens, .worth = per_unit, .instead = instead[yard]};
                of_yard = yard;
                return true;
            };
            const s_range range(player, sites, rates, std::max(1, Ship_Cost_(player)));
            std::vector<std::pair<double, int32_t>> outpost_worth;
            if (outposts) {
                for (const int32_t p : outpost_sites) {
                    int32_t opens = 0;
                    outpost_worth.emplace_back(range.Of(p, &opens), opens);
                }
            }
            for (size_t i = 0; i < yards.size(); ++i) {
                s_colony& yard = MOX::colony[yards[i]];
                const int16_t from = MOX::planet[yard.planet].star_index;
                if (COLCALC::Colony_Can_Build_Product(&yard, BUILDING_COLONY_BASE) == 1 && yard.buildings[BUILDING_COLONY_BASE] == 0) {
                    const int32_t cost = COLCALC::Colony_Product_Cost(&yard, BUILDING_COLONY_BASE);
                    const int32_t turns = prudence::Queue_Turns(yard, cost, true);
                    for (size_t s = 0; turns > 0 && s < sites.size(); ++s) {
                        if (sites[s].star != from) continue;
                        if (offer(i, BUILDING_COLONY_BASE, sites[s].planet, sites[s].worth, cost, turns, 1, 0)) of_site = s;
                        break;  // the best of the system is the one a base settles
                    }
                }
                if (ships && known(TECH_APP_COLONY_SHIP)) {
                    const int32_t cost = COLCALC::Colony_Product_Cost(&yard, COLONY_PRODUCTION_COLONY_SHIP);
                    const int32_t turns = prudence::Queue_Turns(yard, cost, true);
                    for (size_t s = 0; turns > 0 && turns <= prudence::LONG_TURNS && s < sites.size(); ++s) {
                        const int32_t flight = std::max<int32_t>(1, SHIPMOVE::Player_N_Turns_From_Star_To_Star(player, from, sites[s].star));
                        if (offer(i, COLONY_PRODUCTION_COLONY_SHIP, sites[s].planet, sites[s].worth, cost, turns, flight, 0)) of_site = s;
                    }
                }
                if (outposts && known(TECH_APP_OUTPOST_SHIP)) {
                    const int32_t cost = COLCALC::Colony_Product_Cost(&yard, COLONY_PRODUCTION_OUTPOST_SHIP);
                    const int32_t turns = prudence::Queue_Turns(yard, cost, true);
                    for (size_t s = 0; turns > 0 && turns <= prudence::LONG_TURNS && s < outpost_sites.size(); ++s) {
                        const int32_t p = outpost_sites[s];
                        const int32_t flight = std::max<int32_t>(1, SHIPMOVE::Player_N_Turns_From_Star_To_Star(player, from, MOX::planet[p].star_index));
                        if (offer(i, COLONY_PRODUCTION_OUTPOST_SHIP, p, outpost_worth[s].first, cost, turns, flight, outpost_worth[s].second)) of_site = sites.size();
                    }
                }
            }
            if (best.colony < 0) break;
            if (best.product == COLONY_PRODUCTION_OUTPOST_SHIP) {
                outposts = false;
            } else {
                best.repaid = Repaid_In(player, best.planet, COLCALC::Colony_Product_Cost(&MOX::colony[best.colony], best.product));
                sites.erase(sites.begin() + static_cast<std::ptrdiff_t>(of_site));
                ++under_way;
            }
            if (decision_log::Listens()) {
                decision_log::Why(player, decision_log::QUEUE, best.colony, decision_log::Print("settles planet %d: worth %.2f, more than the best building's %.2f; repaid in %d turns",
                    (int)best.planet, best.worth, best.instead, (int)best.repaid));
            }
            if (!AIBUILD::best_play) {
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "settle: stardate %d, player %d, colony %d, product %d, planet %d, worth %.2f, instead of %.2f, "
                    "turns %d, opens %d, repaid %d", (int)MOX::stardate, (int)player, (int)best.colony, (int)best.product, (int)best.planet,
                    best.worth, best.instead, (int)best.turns, (int)best.opens, (int)best.repaid);
            }
            orders.push_back(best);
            yards.erase(yards.begin() + static_cast<std::ptrdiff_t>(of_yard));
            instead.erase(instead.begin() + static_cast<std::ptrdiff_t>(of_yard));
        }
        return orders;
    }

    double In_Yard(int32_t colony) {
        const s_colony& yard = MOX::colony[colony];
        const auto player = static_cast<int16_t>(yard.owner);
        const int16_t item = yard.producing[0], from = MOX::planet[yard.planet].star_index;
        const s_ship_data* ship = prudence::Queued_Ship(item);
        const bool outpost = item == COLONY_PRODUCTION_OUTPOST_SHIP || (ship != nullptr && ship->d.ship_type == SHIP_TYPE_OUTPOST);
        const building_worth::s_rates rates = building_worth::Rates(player);
        int32_t under_way = 0;
        const std::vector<s_site> sites = Sites_(player, rates, &under_way, colony);
        const auto after = [&](double worth, int16_t to) {
            return worth * building_worth::Discount(std::max<int32_t>(1, SHIPMOVE::Player_N_Turns_From_Star_To_Star(player, from, to)));
        };
        double best = 0;
        if (outpost) {
            const s_range range(player, sites, rates, std::max(1, Ship_Cost_(player)));
            for (const int32_t p : Outpost_Sites_(player)) {
                int32_t opens = 0;
                best = std::max(best, after(range.Of(p, &opens), MOX::planet[p].star_index));
            }
        } else {
            for (const s_site& site : sites) {
                if (item == BUILDING_COLONY_BASE) {
                    if (site.star == from) best = std::max(best, site.worth * building_worth::Discount(1));
                } else {
                    best = std::max(best, after(site.worth, site.star));
                }
            }
        }
        return best * advisor::Weight_Percent(static_cast<uint8_t>(player), advisor::WEIGHT_COLONIZATION) / 100.0;
    }

    int32_t Outpost_Site(int16_t player, int16_t star, const std::vector<uint8_t>& spoken_for) {
        const building_worth::s_rates rates = building_worth::Rates(player);
        int32_t under_way = 0;
        const s_range range(player, Sites_(player, rates, &under_way), rates, std::max(1, Ship_Cost_(player)));
        int32_t best = -1;
        double most = 0;
        for (const int32_t p : Outpost_Sites_(player)) {
            const int16_t to = MOX::planet[p].star_index;
            if (to < static_cast<int32_t>(spoken_for.size()) && spoken_for[to] != 0) continue;
            int32_t opens = 0;
            const int32_t flight = star < 0 ? 1 : SHIPMOVE::Player_N_Turns_From_Star_To_Star(player, star, to);
            const double worth = range.Of(p, &opens) * building_worth::Discount(flight);
            if (worth <= most) continue;
            most = worth;
            best = p;
        }
        return best;
    }
} // namespace colony_worth
