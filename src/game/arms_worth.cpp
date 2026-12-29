#include "pch.h"

#include "game/arms_worth.h"

#include <algorithm>
#include <cmath>

#include "game/advisor.h"
#include "game/aidesign.h"
#include "game/cmbtmis.h"
#include "game/fleet_worth.h"
#include "game/race_taste.h"
#include "legacy_world.h"

namespace arms_worth {
    namespace {
        constexpr int16_t HULL = SHIP_SIZE_LARGE;            // enough room for the shares of a design to show
        constexpr double SHIELD_SIDES = 2.0;                 // of the four arcs of the shield, those that are worn down in a battle
        constexpr double LEAST_HARM = 0.25;                  // a shield that stops today's weapons does not stop a war
        constexpr double LEAST_HIT = 0.05, MOST_HIT = 0.95;  // cmbtfire.cpp: 5 in a hundred always hit

        bool Knows_(int16_t player, int16_t application) { return MOX::player[player].tech_applications[application] == TECH_RESEARCH_STATUS_RESEARCHED; }

        s_craft Craft_(int16_t player, int16_t rival) {
            s_craft craft;
            const game::s_view world = legacy_world::World();
            const auto id = legacy_world::Player_Id(player);
            const int16_t kind = aidesign::Lesson_Class(&world, id, HULL, rival, aidesign::SHIP_DESIGN_ALLOCATION_STANDARD_BEAM_MISSILE_X2);
            aidesign::Design_Ship_Of_Class(&world, id, &craft.design, HULL, kind, nullptr, false);
            s_ship_design& d = craft.design;
            craft.arms = {INITSHIP::Best_Point_Defense_Weapon(player), INITSHIP::Best_Bomb_Weapon(player)};
            craft.shield = TECHDATA::shields[d.shield_type].shield_class;
            INITSHIP::Get_Design_Combat_Bonuses(d, &craft.attack, &craft.defense, &craft.evasion);
            craft.scanner = Knows_(player, TECH_APP_SENSORS) ? CMBTMIS::missile_defense.sensors
                : Knows_(player, TECH_APP_NEUTRON_SCANNER)   ? CMBTMIS::missile_defense.neutron_scanner
                : Knows_(player, TECH_APP_TACHYON_SCANNER)   ? CMBTMIS::missile_defense.tachyon_scanner
                                                             : 0;
            const int32_t armor = TECHDATA::hull_data[d.size].armor_hp * (100 + TECHDATA::armor[d.armor_type].ships_bonus) / 100 *
                (struct_::Test_Bit_Field(d.special_device_flags, SPECIAL_HEAVY_ARMOR) != 0 ? 3 : 1);
            craft.hits = INITSHIP::Get_Design_Structure(d) + armor + SHIELD_SIDES * (d.shield_type > 0 ? TECHDATA::Shield_Strength(d.size, d.shield_type) : 0);
            return craft;
        }

        // Damage over a battle. `usual`: the beams' attack less the defence at which the yield was seen.
        double Harm_(const s_craft& from, const s_craft& to, int16_t shooter, int16_t target, double usual) {
            const lessons::s_power power = lessons::Power(from.design, to.shield, from.arms);
            double sum = 0;
            for (int32_t c = 0; c < lessons::WEAPON_CLASSES; ++c) {
                double yield = lessons::Yield(c, shooter, target) / 1000.0;
                if (c == lessons::BEAM) yield = std::clamp(yield + (from.attack - to.defense - usual) / 100.0, LEAST_HIT, MOST_HIT);
                if (c == lessons::MISSILE || c == lessons::TORPEDO) yield *= std::clamp(100 - std::max(0, to.evasion - from.scanner), 5, 100) / 100.0;
                sum += power.volley[c] * lessons::Volley_Quarters(c, lessons::WEIGHED_ROUNDS, power.ammo) * yield * lessons::WIN_WORTH[c];
            }
            return sum;
        }

        int32_t Warships_(int16_t player) {
            int32_t count = 0;
            for (int16_t i = 0; i < MOX::NUM_SHIPS; ++i) {
                const s_ship_data& ship = MOX::ship[i];
                count += ship.owner == player && ship.status <= 2 && ship.d.ship_type == SHIP_TYPE_COMBAT ? 1 : 0;
            }
            return count;
        }
    } // namespace

    double Ratio(const s_craft& then, const s_craft& now, int16_t player, int16_t rival) {
        if (then.design.cost <= 0 || now.design.cost <= 0 || then.hits <= 0 || now.hits <= 0) return 1;
        const double usual = now.attack - now.defense;
        const double even = Harm_(now, now, rival, player, usual);
        const double does = std::max(Harm_(then, now, player, rival, usual), LEAST_HARM * even);
        const double takes = std::max(Harm_(now, then, rival, player, usual), LEAST_HARM * even);
        if (does <= 0 || takes <= 0) return 1;
        return std::sqrt(does / takes * then.hits / now.hits) * now.design.cost / then.design.cost;
    }

    s_yard::s_yard(int16_t player, bool taste) :
        player_(player), rival_(std::max<int16_t>(0, static_cast<int16_t>(lessons::Rival(player)))), seed_(game_random::Get_Random_Seed()),
        warship_(std::max(1, Warships_(player)) * fleet_worth::Share(MOX::stardate - 35000) * fleet_worth::Economy(player) * advisor::building_horizon /
            (taste ? race_taste::Warship_Share(player) : 1.0)),
        now_(Craft_(player_, rival_)) {
        game_random::Set_Random_Seed(seed_);
    }

    double s_yard::Stronger(int16_t application) const {
        if (application <= 0 || application >= TECH_APP_BIOLOGY) return 1;
        s_player& me = MOX::player[player_];
        auto& known = me.tech_applications[application];
        auto& field = me.tech_fields[TECHDATA::technology_applications[application].tech_field_id];
        const auto known_was = known;
        const auto field_was = field;
        known = TECH_RESEARCH_STATUS_RESEARCHED;
        field = 3;
        const s_craft then = Craft_(player_, rival_);
        known = known_was;
        field = field_was;
        game_random::Set_Random_Seed(seed_);
        return std::max(1.0, Ratio(then, now_, player_, rival_));
    }
} // namespace arms_worth
