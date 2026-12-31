#include "pch.h"

#include "game/decision_log.h"
#include "game/building_worth.h"

#include <algorithm>
#include <cmath>
#include <optional>

#include "game/advisor.h"
#include "game/advisor_apply.h"
#include "game/aibuild.h"
#include "game/defence_worth.h"

namespace building_worth {
    // One food costs the industry of the colonist who grows it, in the colony where that is cheapest. While the empire has food to
    // spare and nobody farms, more of it is only sold, two for a BC.
    s_rates Rates(int16_t player) {
        const s_player& me = MOX::player[player];
        s_rates rates;
        rates.research = me.do_not_research != 0 ? 0 : RESEARCH_RATE;
        rates.food = FOOD_MOST;
        bool farmers = false;
        for (int16_t i = 0; i < MOX::NUM_COLONIES; ++i) {
            const s_colony& colony = MOX::colony[i];
            if (colony.owner != player || colony.outpost_flag != 0 || colony.n_pops == 0) continue;
            for (int32_t k = 0; k < colony.n_pops && !farmers; ++k) farmers = POP::Is_Farmer(POP::Load(&colony.pop[k]));
            if (colony.food2_per_farmer != 0) {
                rates.food = std::min(rates.food, 2.0 * std::max<int32_t>(1, colony.industry_per_worker) / colony.food2_per_farmer);
            }
        }
        if (!farmers && me.surplus_food > 0) rates.food = MONEY_RATE / 2;
        return rates;
    }

    double Discount(double turns) { return std::exp(-turns / std::max(1, advisor::building_horizon)); }

    double Growth(double people, int32_t most, double times, double more) {
        if (people <= 0 || people >= most) return 0;
        return (std::sqrt(people * (most - people) * COLCALC::growth_formula_factor / most) * times + more) / 1000.0;
    }

    namespace {
        double Net_(const s_colony& colony, int32_t kind) {
            return static_cast<double>(colony.production[kind]) - static_cast<uint8_t>(colony.maintenance[kind]);
        }

        double Value_(const s_colony& colony, const s_rates& rates) {
            return Net_(colony, ECON_INDUSTRY) + rates.research * colony.production[ECON_RESEARCH] + MONEY_RATE * Net_(colony, ECON_BC) +
                rates.food * Net_(colony, ECON_FOOD) +
                (1 - MONEY_RATE) * colony.n_industry_taxed;  // a tax does not change what the industry is worth: it is in the money already, at MONEY_RATE
        }

        // The money an idle colony makes of its industry (COLCALC's trade goods, which an empty queue brings as well). Industry is weighed
        // as industry, so this is left out: with it a unit counted for 1.25, for the fantastic traders 1.5.
        double Trade_(const s_colony& colony) {
            const int16_t item = colony.producing[0];
            if (item != COLONY_PRODUCTION_NONE && item != COLONY_PRODUCTION_TRADE_GOODS && item != COLONY_PRODUCTION_AI_TRADE_GOODS) return 0;
            const int32_t ratio = MOX::player[colony.owner].traits[TRAIT_FANTASTIC_TRADERS] == 0 ? COLCALC::trade_goods_ratio.normal
                                                                                                 : COLCALC::trade_goods_ratio.fantastic_traders;
            const int32_t surplus = static_cast<int32_t>(Net_(colony, ECON_INDUSTRY));
            return surplus > 0 ? (surplus * ratio + 99) / 100 : 0;
        }

        // The colony and its planet as they were, whatever is tried on them.
        class s_kept {
        public:
            explicit s_kept(s_colony* colony) : colony_(colony), planet_(&MOX::planet[colony->planet]), was_(*colony), planet_was_(*planet_) {}
            ~s_kept() { Restore(); }
            s_kept(const s_kept&) = delete;
            s_kept& operator=(const s_kept&) = delete;
            void Restore() {
                *colony_ = was_;
                *planet_ = planet_was_;
            }

        private:
            s_colony* colony_;
            s_planet_data* planet_;
            s_colony was_;
            s_planet_data planet_was_;
        };

        void Climate_(s_colony* colony, uint8_t climate) {
            s_planet_data& planet = MOX::planet[colony->planet];
            planet.food_per_farmer += MOX::food_per_farmer_table[climate] - MOX::food_per_farmer_table[colony->climate];
            planet.climate = climate;
            colony->climate = climate;
        }

        int32_t Most_People_(const s_colony& colony) {
            return COLCALC::Planet_Max_Population_For_Player(&MOX::planet[colony.planet], colony.owner);
        }

        // The colonist-turns `building` brings, as of today: the same colony grown twice.
        double Colonists_(int32_t people, int32_t most, int32_t most_then, double times, double more, int32_t turns) {
            double without = people, with = people, sum = 0, weight = 1;
            const double fades = Discount(1);
            for (int32_t turn = 0; turn < 3 * advisor::building_horizon; ++turn, weight *= fades) {
                const bool stands = turn >= turns;
                without = std::min<double>(std::max<double>(most, without), without + Growth(without, most, times, 0));
                const int32_t limit = stands ? most_then : most;
                with = std::min<double>(std::max<double>(limit, with), with + Growth(with, limit, times, stands ? more : 0));
                sum += (with - without) * weight;
            }
            return sum;
        }

        // What one colonist more yields a turn, at the better of the two trades, fed.
        double Colonist_(s_colony* colony, const s_rates& rates) {
            if (colony->n_pops == 0 || colony->n_pops >= MAX_COLONY_POPULATION) return 0;
            const double without = Value_(*colony, rates);
            double best = 0;
            s_kept kept(colony);
            for (const POP::e_prof trade : {POP::PROF_WORKER, POP::PROF_SCIENTIST}) {
                kept.Restore();
                colony->pop[colony->n_pops] = colony->pop[0];
                POP::Set_Prof(&colony->pop[colony->n_pops], trade);
                ++colony->n_pops;
                COLCALC::Pre_Import_Computing(colony);
                best = std::max(best, Value_(*colony, rates) - without);
            }
            return best;
        }

        // The colony without any new building: the same for each that is weighed in it.
        struct s_before {
            s_colony colony;      // with its figures, at SOME_WORK
            double value = 0;
            int32_t most = 0;     // people
            int32_t making = 1;   // industry a turn
            double times = 1;     // growth as it goes now, against the bare formula: what race, leaders and technology make of it
            double colonist = 0;  // Colonist_
        };

        s_before Before_(s_colony* colony, const s_rates& rates) {
            s_kept kept(colony);
            // Trade goods, housing and an empty queue turn the industry into something else: the colony is weighed as one with a work.
            colony->producing[0] = SOME_WORK;
            COLCALC::Pre_Import_Computing(colony);
            s_before before{.colony = *colony};
            before.value = Value_(*colony, rates);
            before.most = Most_People_(*colony);
            before.making = std::max<int32_t>(1, static_cast<int32_t>(Net_(*colony, ECON_INDUSTRY)));
            int32_t grows = 0;
            for (const int16_t part : colony->pop_growth) grows += part;
            const double bare = Growth(colony->n_pops, before.most, 1, 0) * 1000;
            before.times = bare > 0 && grows > 0 ? std::clamp(grows / bare, 0.25, 4.0) : 1.0;
            before.colonist = Colonist_(colony, rates);
            return before;
        }

        s_worth Reckon_(s_colony* colony, int16_t building, const s_rates& rates, const s_before& before) {
            s_worth out;
            s_kept kept(colony);
            *colony = before.colony;
            const int32_t cost = std::max(1, COLCALC::Colony_Product_Cost(colony, building));
            const int32_t left = std::max(0, cost - colony->production_spent);
            out.turns = std::max(1, (left + before.making - 1) / before.making);

            Finish(colony, building);
            COLCALC::Pre_Import_Computing(colony);
            out.gain = Value_(*colony, rates) - before.value;
            const auto more_of = [&](int32_t kind) { return static_cast<int32_t>(Net_(*colony, kind) - Net_(before.colony, kind)); };
            out.industry = more_of(ECON_INDUSTRY);
            out.research = more_of(ECON_RESEARCH);
            out.food = more_of(ECON_FOOD);
            out.money = more_of(ECON_BC);
            const int32_t most_then = Most_People_(*colony);
            const double more = building == BUILDING_CLONING_CENTER ? COLCALC::cloning_center_growth_bonus : 0;
            if (most_then != before.most || more > 0) out.colonists = Colonists_(colony->n_pops, before.most, most_then, before.times, more, out.turns);

            const double stands = advisor::building_horizon * Discount(out.turns);
            const double total = out.gain * stands + out.colonists * before.colonist;
            out.yields = total / Discount(out.turns);
            out.worth = total / cost;
            if (total > 0) out.payback = static_cast<int32_t>(std::clamp(std::ceil(cost * stands / total), 1.0, 999.0));
            return out;
        }
    } // namespace

    void Finish(s_colony* colony, int16_t building) {
        switch (building) {
            case BUILDING_SOIL_ENRICHMENT:
                MOX::planet[colony->planet].food_per_farmer += COLCALC::food_farmer_bonus.soil_enrichment;
                break;
            case BUILDING_GAIA_TRANSFORMATION:
                Climate_(colony, PLANET_CLIMATE_GAIA);
                break;
            case BUILDING_TERRAFORMING:
                switch (colony->climate) {
                    case PLANET_CLIMATE_BARREN: Climate_(colony, PLANET_CLIMATE_DESERT); break;
                    case PLANET_CLIMATE_DESERT: Climate_(colony, PLANET_CLIMATE_ARID); break;
                    case PLANET_CLIMATE_TUNDRA: Climate_(colony, PLANET_CLIMATE_SWAMP); break;
                    default: Climate_(colony, PLANET_CLIMATE_TERRAN); break;
                }
                break;
            default:
                colony->buildings[building] = 1;
                break;
        }
    }

    bool Seated(int16_t player, bool rule, int32_t scope) {
        if (!advisor::enabled || !rule || player < 0 || player >= MAX_PLAYERS) return false;
        if (AIBUILD::best_play) return true;  // the computer in the player's seat (mentat_computer.cpp)
        if (((advisor::active_players >> player) & 1) == 0 || MOX::player[player].objectives == PLAYER_OBJECTIVE_HUMAN) return false;
        return scope == 0 || (player % 2 == 0) == (scope == 1);
    }

    bool On_Trial(int16_t player, bool rule, e_trial which) {
        return Seated(player, rule, 0) && (AIBUILD::best_play || advisor::trial_scope == 0 || ((advisor::trial_scope >> (8 * which + player)) & 1) != 0);
    }

    bool Enabled(int16_t player) { return Seated(player, advisor::rules_building_worth, advisor::building_worth_scope); }

    bool Of_Economy(int16_t building) {
        switch (building) {
            case BUILDING_AUTOMATED_FACTORY: case BUILDING_ROBO_MINER_PLANT: case BUILDING_DEEP_CORE_MINE: case BUILDING_ROBOTIC_FACTORY:
            case BUILDING_RECYCLOTRON: case BUILDING_SPACEPORT: case BUILDING_STOCK_EXCHANGE:
            case BUILDING_RESEARCH_LAB: case BUILDING_SUPERCOMPUTER: case BUILDING_AUTOLAB: case BUILDING_GALACTIC_CYBERNET:
            case BUILDING_ASTRO_UNIVERSITY:
            case BUILDING_HYDROPONIC_FARM: case BUILDING_SUBTERRANEAN_FARMS: case BUILDING_WEATHER_CONTROLLER: case BUILDING_SOIL_ENRICHMENT:
            case BUILDING_BIOSPHERES: case BUILDING_CLONING_CENTER: case BUILDING_TERRAFORMING: case BUILDING_GAIA_TRANSFORMATION:
            case BUILDING_HOLO_SIMULATOR: case BUILDING_PLEASURE_DOME: case BUILDING_GRAVITY_GENERATOR:
            case BUILDING_POLLUTION_PROCESSOR: case BUILDING_ATMOSPHERE_RENEWER: case BUILDING_CORE_WASTE_DUMP:
                return true;
            default: return false;
        }
    }

    s_worth Reckon(s_colony* colony, int16_t building) {
        const s_rates rates = Rates(colony->owner);
        return Reckon_(colony, building, rates, Before_(colony, rates));
    }

    std::vector<s_work> Works(s_colony* colony, const s_rates& rates) {
        std::vector<s_work> works;
        std::optional<s_before> before;
        for (int16_t building = BUILDING_NO_BUILDING + 1; building < BUILDING_COUNT; ++building) {
            // What is being built already is no longer in the list of what can be.
            if (!Of_Economy(building) || (building != colony->producing[0] && COLCALC::Colony_Can_Build_Product(colony, building) != 1)) continue;
            if (!before) before = Before_(colony, rates);
            const double cost = std::max(1, COLCALC::Colony_Product_Cost(colony, building));
            works.push_back({building, cost, Reckon_(colony, building, rates, *before).yields});
        }
        return works;
    }

    double Of_Technology(int16_t player, int16_t application, int16_t building, int32_t government) {
        s_player& me = MOX::player[player];
        auto& known = me.tech_applications[application];
        const auto was = known;
        auto& rule = me.traits[TRAIT_CURRENT_GOVERNMENT];
        const auto rule_was = rule;
        const s_rates rates = Rates(player);
        double sum = 0;
        for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
            s_colony* colony = &MOX::colony[i];
            if (colony->owner != player || colony->outpost_flag != 0 || colony->n_pops == 0) continue;
            if (building != BUILDING_NO_BUILDING) {
                known = TECH_RESEARCH_STATUS_RESEARCHED;
                const bool can = COLCALC::Colony_Can_Build_Product(colony, building) == 1;
                if (can) sum += std::max(0.0, Reckon_(colony, building, rates, Before_(colony, rates)).worth - 1) * std::max(1, COLCALC::Colony_Product_Cost(colony, building));
                known = was;
                continue;
            }
            s_kept kept(colony);
            colony->producing[0] = SOME_WORK;
            COLCALC::Pre_Import_Computing(colony);
            const double without = Value_(*colony, rates);
            const int32_t most = Most_People_(*colony);
            const double colonist = Colonist_(colony, rates);
            known = TECH_RESEARCH_STATUS_RESEARCHED;
            if (government >= 0) rule = static_cast<std::remove_reference_t<decltype(rule)>>(government);
            COLCALC::Pre_Import_Computing(colony);
            sum += (Value_(*colony, rates) - without) * advisor::building_horizon;
            const int32_t most_then = Most_People_(*colony);
            if (most_then > most) sum += Colonists_(colony->n_pops, most, most_then, 1, 0, 0) * colonist;
            known = was;
            rule = rule_was;
        }
        return std::max(0.0, sum);
    }

    double Makes(int16_t player, const s_colony& colony) { return std::max(0.0, Value_(colony, Rates(player)) - MONEY_RATE * Trade_(colony)); }

    s_best Best(s_colony* colony, const uint16_t* can_build) {
        const s_rates rates = Rates(colony->owner);
        s_best best;
        best.worth = 1;  // what is worth no more than its cost is not built
        std::optional<s_before> before;
        for (int16_t building = BUILDING_NO_BUILDING + 1; building < BUILDING_COUNT; ++building) {
            if (!Of_Economy(building)) continue;
            if (can_build != nullptr ? can_build[building] == 0 : COLCALC::Colony_Can_Build_Product(colony, building) != 1) continue;
            if (!before) before = Before_(colony, rates);
            const s_worth reckoned = Reckon_(colony, building, rates, *before);
            const double worth = reckoned.worth * advisor::Building_Weight_Percent(static_cast<uint8_t>(colony->owner), building) / 100;
            if (worth <= best.worth) continue;
            best = {building, worth, reckoned};
        }
        return best;
    }

    int32_t Percent_More(double better, double worth) {
        return worth > 0 ? std::max(1, static_cast<int32_t>(std::lround(100 * (better / worth - 1)))) : 0;
    }

    int16_t Instead_Of(int16_t drawn, s_colony* colony, const uint16_t* can_build, bool arrivals, race_taste::s_favourite* favourite) {
        if (!Of_Economy(drawn)) {
            const int16_t sooner = defence_worth::Sooner(colony, drawn, can_build, arrivals, favourite);
            return sooner != BUILDING_NO_BUILDING ? sooner : drawn;
        }
        const s_best chosen = Best(colony, can_build);
        const s_worth& of_best = chosen.of;
        const int16_t best = chosen.building != BUILDING_NO_BUILDING ? chosen.building
            : COLCALC::Colony_Can_Build_Product(colony, COLONY_PRODUCTION_TRADE_GOODS) == 1 ? COLONY_PRODUCTION_TRADE_GOODS : drawn;
        if (decision_log::Listens()) {
            decision_log::Why(colony->owner, decision_log::QUEUE, static_cast<int32_t>(colony - MOX::colony), decision_log::Print(
                "building %d has the greatest worth %.2f (%d turns; a turn: industry %d, research %d, food %d, money %d); the dice drew %d", (int)best, of_best.worth,
                (int)of_best.turns, (int)of_best.industry, (int)of_best.research, (int)of_best.food, (int)of_best.money, (int)drawn));
        }
        if (!AIBUILD::best_play) {  // for the benches: what was promised, to hold against what came of it
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "worth: stardate %d, player %d, colony %d, drawn %d, built %d, worth %.2f, turns %d, industry %d, "
                "research %d, food %d, money %d, colonist-turns %.0f", (int)MOX::stardate, (int)colony->owner, (int)(colony - MOX::colony), (int)drawn,
                (int)best, of_best.worth, (int)of_best.turns, (int)of_best.industry, (int)of_best.research, (int)of_best.food, (int)of_best.money,
                of_best.colonists);
        }
        return best;
    }
} // namespace building_worth
