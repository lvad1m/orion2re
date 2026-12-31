#include "pch.h"

#include "game/decision_log.h"
#include "game/fleet_worth.h"

#include <algorithm>

#include "game/advisor.h"
#include "game/ai_prudence.h"
#include "game/aibuild.h"
#include "game/building_worth.h"
#include "game/race_taste.h"
#include "game/tax_worth.h"

namespace fleet_worth {
    namespace {
        constexpr int8_t SHIP_STATUS_GONE = 5;
        constexpr int8_t SHIP_STATUS_QUEUED = 6;  // build_queue.cpp, colbldg.cpp
    } // namespace

    double Share(int32_t turn) { return SHARE_A_TURN * std::clamp(turn, 0, SHARE_TURNS); }

    bool Enabled(int16_t player) { return building_worth::Seated(player, advisor::rules_fleet_worth, advisor::worth_scope); }

    double Economy(int16_t player) {
        double sum = 0;
        for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
            const s_colony& colony = MOX::colony[i];
            if (colony.owner != player || colony.outpost_flag != 0) continue;
            sum += colony.production[ECON_INDUSTRY] - static_cast<uint8_t>(colony.maintenance[ECON_INDUSTRY]) + colony.n_industry_taxed +
                building_worth::RESEARCH_RATE * colony.production[ECON_RESEARCH];
        }
        return std::max(0.0, sum);
    }

    int32_t Command_Used(int16_t player) {
        int32_t used = 0;
        for (int32_t i = 0; i < MOX::NUM_SHIPS; ++i) {
            const s_ship_data& ship = MOX::ship[i];
            if (ship.owner != player || ship.status < 0 || (ship.status >= SHIP_STATUS_GONE && ship.status != SHIP_STATUS_QUEUED)) continue;
            if (ship.d.size >= 0 && ship.d.size < SHIP_SIZE_COUNT) used += COLCALC::ship_command_points_usage[ship.d.size];
        }
        return used;
    }

    double Of(double share, double economy, int32_t cost, int32_t turns, int32_t overdrawn, double price) {
        if (cost <= 0) return 0;
        const double a_turn = share * economy - price * prudence::COMMAND_POINT_BC * overdrawn;
        return a_turn * advisor::building_horizon * building_worth::Discount(turns) / cost;
    }

    double Of_Ship(int16_t player, const s_colony& colony, int32_t hull) {
        const s_player& me = MOX::player[player];
        if (hull < 0 || hull >= SHIP_SIZE_DOOM_STAR || me.ship_designs[hull].cost <= 0) return 0;
        const int32_t making = colony.production[ECON_INDUSTRY] - static_cast<uint8_t>(colony.maintenance[ECON_INDUSTRY]);
        if (making <= 0) return 0;
        const int32_t cost = me.ship_designs[hull].cost;
        const int32_t over = Command_Used(player) - me.command_points;
        const int32_t overdrawn = std::max(0, over + COLCALC::ship_command_points_usage[hull]) - std::max(0, over);
        return Of(Share(MOX::stardate - 35000), Economy(player), cost, (cost + making - 1) / making, overdrawn, tax_worth::Price(player));
    }

    bool Before_Buildings(int16_t player, s_colony* colony, int32_t target_size, int32_t war_level, race_taste::s_favourite* favourite) {
        const s_player& me = MOX::player[player];
        if (COLCALC::Colony_Is_Blockaded(colony)) return false;
        const int32_t industry = AIBUILD::Industry_Worth(colony);
        const auto can_pay = [&](int32_t hull, int32_t turns) {
            return me.ship_designs[hull].cost > 0 && me.ship_designs[hull].cost <= (war_level * 2 + turns) * industry;
        };
        if (!can_pay(SHIP_SIZE_MEDIUM, 33)) return false;
        int32_t hull = SHIP_SIZE_MEDIUM;
        if (target_size >= SHIP_SIZE_LARGE && COLCALC::Colony_Can_Build_Large_Ships(colony) && can_pay(SHIP_SIZE_LARGE, 45)) {
            hull = target_size >= SHIP_SIZE_HUGE && can_pay(SHIP_SIZE_HUGE, 55) ? SHIP_SIZE_HUGE : SHIP_SIZE_LARGE;
        }
        const double worth = Of_Ship(player, *colony, hull);
        if (worth <= 1) return false;
        const building_worth::s_best best = building_worth::Best(colony, nullptr);
        const double building = std::max(1.0, best.worth);
        if (decision_log::Listens()) {
            decision_log::Why(player, decision_log::QUEUE, static_cast<int32_t>(colony - MOX::colony), decision_log::Print(
                "a warship of hull %d is worth %.2f, the best building %.2f, the race takes a warship from %.2f of it; command points %d of %d", (int)hull, worth, building,
                race_taste::Warship_Share(player), (int)Command_Used(player), (int)me.command_points));
        }
        if (!AIBUILD::best_play) {  // for the benches: how often a ship stands against the buildings, and at what worth
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "fleet worth: stardate %d, player %d, colony %d, hull %d, cost %d, worth %.2f, building %.2f, "
                "command %d of %d", (int)MOX::stardate, (int)player, (int)(colony - MOX::colony), (int)hull, (int)me.ship_designs[hull].cost, worth,
                building, (int)Command_Used(player), (int)me.command_points);
        }
        if (favourite != nullptr && worth < best.worth) *favourite = {best.building, building_worth::Percent_More(best.worth, worth)};
        return worth > race_taste::Warship_Share(player) * building;
    }
} // namespace fleet_worth
