#include "pch.h"

#include "game/decision_log.h"
#include "game/defence_worth.h"

#include <algorithm>
#include <cmath>

#include "game/advisor.h"
#include "game/advisor_apply.h"
#include "game/ai_prudence.h"
#include "game/aibuild.h"
#include "game/building_worth.h"
#include "game/race_taste.h"
#include "game/colony_worth.h"
#include "game/fleet_worth.h"
#include "game/tax_worth.h"

namespace defence_worth {
    namespace {
        bool Station_(int16_t building) {
            return building == BUILDING_STAR_BASE || building == BUILDING_BATTLESTATION || building == BUILDING_STAR_FORTRESS;
        }

        bool Has_Station_(const s_colony& colony) {
            return colony.buildings[BUILDING_STAR_BASE] != 0 || colony.buildings[BUILDING_BATTLESTATION] != 0 || colony.buildings[BUILDING_STAR_FORTRESS] != 0;
        }

        // Command points of the stations of a colony, the greatest one alone counting.
        int32_t Points_(const s_colony& colony, int16_t more) {
            const auto stands = [&](int16_t building) { return colony.buildings[building] != 0 || more == building; };
            if (stands(BUILDING_STAR_FORTRESS)) return COLCALC::command_points.star_fortress;
            if (stands(BUILDING_BATTLESTATION)) return COLCALC::command_points.battlestation;
            return stands(BUILDING_STAR_BASE) ? COLCALC::command_points.star_base : 0;
        }
    } // namespace

    double Risk(int32_t turn) {
        const double t = std::clamp(turn, 0, 200) / 100.0;  // later the risk rises no more
        return 1 / (1 + std::exp(6.02 - 5.32 * t + 1.24 * t * t));
    }

    double Cut(int16_t building, int32_t turn, bool station) {
        double cut = 0;
        switch (building) {
            case BUILDING_STAR_BASE: case BUILDING_BATTLESTATION: case BUILDING_STAR_FORTRESS:
                cut = station ? 0 : 0.085;  // a greater station took off no more than the first
                break;
            case BUILDING_MISSILE_BASE: cut = 0.06; break;
            case BUILDING_FIGHTER_GARRISON: cut = 0.035; break;
            case BUILDING_MARINE_BARRACKS: cut = 0.01; break;
            default: break;  // armor barracks, ground batteries, shields: within the error of the measure
        }
        return std::min(cut, Risk(turn));
    }

    int32_t Cut_Percent(const s_colony& colony, int16_t building) {
        return static_cast<int32_t>(std::lround(100 * Cut(building, MOX::stardate - 35000, Has_Station_(colony))));
    }

    bool Measured(const s_colony& colony, int16_t building) {
        switch (building) {
            case BUILDING_STAR_BASE: case BUILDING_BATTLESTATION: case BUILDING_STAR_FORTRESS: case BUILDING_MISSILE_BASE:
            case BUILDING_FIGHTER_GARRISON: case BUILDING_MARINE_BARRACKS: case BUILDING_ARMOR_BARRACKS: case BUILDING_GROUND_BATTERIES:
                return true;
            case BUILDING_RADIATION_SHIELD: case BUILDING_FLUX_SHIELD: case BUILDING_BARRIER_SHIELD:
                return colony.climate != PLANET_CLIMATE_RADIATED;
            default: return false;
        }
    }

    bool Enabled(int16_t player) {
        return building_worth::On_Trial(player, advisor::rules_defence_worth, building_worth::TRIAL_DEFENCE) && building_worth::Enabled(player);
    }

    double Of(s_colony* colony, int16_t building) {
        const int16_t player = colony->owner;
        const building_worth::s_worth own = building_worth::Reckon(colony, building);
        double more = Cut(building, MOX::stardate - 35000, Has_Station_(*colony)) * LOSS_COMES * colony_worth::Of_Enemy(player, *colony);
        if (Station_(building)) {
            // A point is worth what it saves: with the fleet at its limit, the upkeep of the ships over it or of the next one.
            const int32_t over = fleet_worth::Command_Used(player) - MOX::player[player].command_points + 1;
            const int32_t points = std::clamp(over, 0, std::max(0, Points_(*colony, building) - Points_(*colony, BUILDING_NO_BUILDING)));
            more += points * prudence::COMMAND_POINT_BC * tax_worth::Price(player) * advisor::building_horizon;
        }
        const double worth = own.worth + more * building_worth::Discount(own.turns) / std::max(1, COLCALC::Colony_Product_Cost(colony, building));
        return worth * advisor::Building_Weight_Percent(static_cast<uint8_t>(player), building) / 100;
    }

    int16_t Sooner(s_colony* colony, int16_t drawn, const uint16_t* can_build, bool arrivals, race_taste::s_favourite* favourite) {
        if (arrivals || !Measured(*colony, drawn) || !Enabled(colony->owner)) return BUILDING_NO_BUILDING;
        const building_worth::s_best best = building_worth::Best(colony, can_build);
        const double worth = Of(colony, drawn);
        const int16_t sooner = best.building != BUILDING_NO_BUILDING && race_taste::Defence_Share(colony->owner) * best.worth > worth ? best.building : static_cast<int16_t>(BUILDING_NO_BUILDING);
        if (favourite != nullptr && sooner == BUILDING_NO_BUILDING && best.building != BUILDING_NO_BUILDING && best.worth > worth) {
            *favourite = {best.building, building_worth::Percent_More(best.worth, worth)};
        }
        if (decision_log::Listens()) {
            decision_log::Why(colony->owner, decision_log::QUEUE, static_cast<int32_t>(colony - MOX::colony), decision_log::Print(
                "defence %d was drawn, worth %.2f; building %d is worth %.2f: %s", (int)drawn, worth, (int)best.building, best.worth,
                sooner != BUILDING_NO_BUILDING ? "the building first" : "the defence"));
        }
        if (!AIBUILD::best_play) {  // for the benches
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "defence worth: stardate %d, player %d, colony %d, drawn %d, worth %.2f, building %d, worth %.2f, built %d",
                (int)MOX::stardate, (int)colony->owner, (int)(colony - MOX::colony), (int)drawn, worth, (int)best.building, best.worth,
                (int)(sooner != BUILDING_NO_BUILDING ? sooner : drawn));
        }
        return sooner;
    }
} // namespace defence_worth
