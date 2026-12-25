#include "pch.h"

#include "game/refit_rules.h"

#include "game/advisor.h"
#include "game/battle_lessons.h"
#include "game/initship.h"
#include "game/special.h"
#include "game/tactical_battles.h"
#include "game/techdata.h"

#include <algorithm>

namespace refit_rules {
    int32_t Design_Hits(const s_ship_design& design) {
        if (design.size < 0 || design.size >= HULL_CLASS_COUNT) return 0;
        const s_tech_hull_data& hull = TECHDATA::hull_data[design.size];
        int32_t base = hull.strat_hits;
        if (MOX::settings.strategic_combat_flag == 0) {   // as initship.cpp builds the ship for a tactical battle
            base = hull.structure_hp * (struct_::Read_Bit_Field(design.special_device_flags, SPECIAL_REINFORCED_HULL) ? 3 : 1) +
                hull.armor_hp * (struct_::Read_Bit_Field(design.special_device_flags, SPECIAL_HEAVY_ARMOR) ? 3 : 1);
        }
        const int32_t bonus = design.armor_type >= 0 && design.armor_type < ARMOR_COUNT ? TECHDATA::armor[design.armor_type].ships_bonus : 0;
        return base + base * bonus / 100;
    }

    int32_t Expected_Damage(int16_t player, const s_ship_design& design) {
        const int32_t rival = lessons::Rival(player);
        const int32_t seen = lessons::Seen_Shield(player, rival);
        const int32_t shield = seen >= 0 ? seen : TECHDATA::shields[INITSHIP::Best_Ship_Shield(player)].shield_class;
        const lessons::s_fighter_arms arms = {INITSHIP::Best_Point_Defense_Weapon(player), INITSHIP::Best_Bomb_Weapon(player)};
        return std::max(0, lessons::Battle_Damage(lessons::Power(design, shield, arms), player, rival));
    }

    int32_t Fighting_Power(int16_t player, const s_ship_design& design) {
        const int64_t product = static_cast<int64_t>(Expected_Damage(player, design)) * Design_Hits(design);
        return static_cast<int32_t>(special::isqrt(static_cast<uint32_t>(std::min<int64_t>(product, INT32_MAX))));
    }

    bool Weighed(int16_t player) {
        return MOX::settings.strategic_combat_flag == 0 && advisor::enabled && advisor::rules_refits && tacbattle::Improved(player) &&
            ((advisor::active_players >> player) & 1) != 0;
    }

    int32_t Value(int16_t player, const s_ship_design& ship, const s_ship_design& design, int32_t cost) {
        const int64_t now = Fighting_Power(player, ship), then = Fighting_Power(player, design);
        if (then <= now || cost <= 0 || design.cost <= 0) return 0;
        return static_cast<int32_t>(std::min<int64_t>((then - now) * design.cost * 100 / (then * cost), 1000));
    }
} // namespace refit_rules
