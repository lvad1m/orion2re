#include "pch.h"

#include "game/building_worth.h"

#include <algorithm>
#include <cmath>

#include "game/advisor.h"
#include "game/advisor_apply.h"
#include "game/aibuild.h"

namespace building_worth {
    namespace {
        struct s_rates {
            double research = 0;
            double food = 0;
        };

        double Net_(const s_colony& colony, int32_t kind) {
            return static_cast<double>(colony.production[kind]) - static_cast<uint8_t>(colony.maintenance[kind]);
        }

        double Value_(const s_colony& colony, const s_rates& rates) {
            return Net_(colony, ECON_INDUSTRY) + rates.research * colony.production[ECON_RESEARCH] + MONEY_RATE * Net_(colony, ECON_BC) +
                rates.food * Net_(colony, ECON_FOOD);
        }

        // One food costs the industry of the colonist who grows it, in the colony where that is cheapest. While the empire has food to
        // spare and nobody farms, more of it is only sold, two for a BC.
        s_rates Rates_(int16_t player) {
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

        // What the finished building does (ericnet.cpp Add_Building), of what the colony's figures go by.
        void Finish_(s_colony* colony, int16_t building) {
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

        int32_t Most_People_(const s_colony& colony) {
            return COLCALC::Planet_Max_Population_For_Player(&MOX::planet[colony.planet], colony.owner);
        }

        // Colonists a turn by the game's growth formula (COLCALC::Colony_Pop_Grows), times what race, leaders and technology make of it.
        double Growth_(double people, int32_t most, double times, double more) {
            if (people <= 0 || people >= most) return 0;
            return (std::sqrt(people * (most - people) * COLCALC::growth_formula_factor / most) * times + more) / 1000.0;
        }

        // The colonist-turns `building` brings within the horizon: the same colony grown twice.
        double Colonists_(int32_t people, int32_t most, int32_t most_then, double times, double more, int32_t turns) {
            double without = people, with = people, sum = 0;
            for (int32_t turn = 0; turn < advisor::building_horizon; ++turn) {
                const bool stands = turn >= turns;
                without = std::min<double>(std::max<double>(most, without), without + Growth_(without, most, times, 0));
                const int32_t limit = stands ? most_then : most;
                with = std::min<double>(std::max<double>(limit, with), with + Growth_(with, limit, times, stands ? more : 0));
                sum += with - without;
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

        s_worth Reckon_(s_colony* colony, int16_t building, const s_rates& rates) {
            s_worth out;
            s_kept kept(colony);
            // Trade goods and housing turn the industry into something else: the queue stands empty while the colony is weighed.
            colony->producing[0] = COLONY_PRODUCTION_NONE;
            COLCALC::Pre_Import_Computing(colony);
            const double without = Value_(*colony, rates);
            const s_colony before = *colony;
            const int32_t most = Most_People_(*colony);
            const int32_t cost = std::max(1, COLCALC::Colony_Product_Cost(colony, building));
            const int32_t left = std::max(0, cost - colony->production_spent);
            const int32_t making = std::max<int32_t>(1, static_cast<int32_t>(Net_(*colony, ECON_INDUSTRY)));
            out.turns = std::max(1, (left + making - 1) / making);

            // Growth as it goes now, against the bare formula: what race, leaders and technology make of it.
            int32_t grows = 0;
            for (const int16_t part : colony->pop_growth) grows += part;
            const double bare = Growth_(colony->n_pops, most, 1, 0) * 1000;
            const double times = bare > 0 && grows > 0 ? std::clamp(grows / bare, 0.25, 4.0) : 1.0;

            const double colonist = Colonist_(colony, rates);
            Finish_(colony, building);
            COLCALC::Pre_Import_Computing(colony);
            out.gain = Value_(*colony, rates) - without;
            const auto more_of = [&](int32_t kind) { return static_cast<int32_t>(Net_(*colony, kind) - Net_(before, kind)); };
            out.industry = more_of(ECON_INDUSTRY);
            out.research = more_of(ECON_RESEARCH);
            out.food = more_of(ECON_FOOD);
            out.money = more_of(ECON_BC);
            const int32_t most_then = Most_People_(*colony);
            const double more = building == BUILDING_CLONING_CENTER ? COLCALC::cloning_center_growth_bonus : 0;
            if (most_then != most || more > 0) out.colonists = Colonists_(colony->n_pops, most, most_then, times, more, out.turns);

            const int32_t stands = std::max(0, advisor::building_horizon - out.turns);
            const double total = out.gain * stands + out.colonists * colonist;
            out.worth = total / cost;
            if (total > 0 && stands > 0) out.payback = std::max(1, static_cast<int32_t>(std::ceil(cost * stands / total)));
            return out;
        }
    } // namespace

    bool Enabled(int16_t player) {
        if (!advisor::enabled || !advisor::rules_building_worth || player < 0 || player >= MAX_PLAYERS) return false;
        if (AIBUILD::best_play) return true;  // the computer in the player's seat (mentat_computer.cpp)
        if (((advisor::active_players >> player) & 1) == 0 || MOX::player[player].objectives == PLAYER_OBJECTIVE_HUMAN) return false;
        return advisor::building_worth_scope == 0 || (player % 2 == 0) == (advisor::building_worth_scope == 1);
    }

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

    s_worth Reckon(s_colony* colony, int16_t building) { return Reckon_(colony, building, Rates_(colony->owner)); }

    int16_t Instead_Of(int16_t drawn, s_colony* colony, const uint16_t* can_build) {
        if (!Of_Economy(drawn)) return drawn;
        const s_rates rates = Rates_(colony->owner);
        int16_t best = COLCALC::Colony_Can_Build_Product(colony, COLONY_PRODUCTION_TRADE_GOODS) == 1 ? COLONY_PRODUCTION_TRADE_GOODS : drawn;
        s_worth of_best;
        double most = 1;  // what is worth no more than its cost is not built
        for (int16_t building = BUILDING_NO_BUILDING + 1; building < BUILDING_COUNT; ++building) {
            if (can_build[building] == 0 || !Of_Economy(building)) continue;
            const s_worth reckoned = Reckon_(colony, building, rates);
            const double worth = reckoned.worth * advisor::Building_Weight_Percent(static_cast<uint8_t>(colony->owner), building) / 100;
            if (worth <= most) continue;
            most = worth;
            best = building;
            of_best = reckoned;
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
