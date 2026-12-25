#include "pch.h"

#include "game/battle_lessons.h"

#include "game/advisor.h"
#include "game/cmbtfire.h"
#include "game/cmbtmis.h"
#include "game/combat1.h"
#include "game/techdata.h"

#include <SDL3/SDL_log.h>

// The counting of the lessons; the memory and its save section are in battle_lessons_state.cpp. Reads the
// battle only: no draw from game_random, no change of the battle.
namespace lessons {

    namespace {
        s_record battle[MAX_PLAYERS][MAX_PLAYERS];
        bool active = false;
        int32_t shot_owner = -1;
        int32_t shot_class = -1;

        int32_t Percent_(int32_t value, int32_t percent) {
            return value * percent / 100;
        }

        int32_t Past_Shield_(int32_t tenths, int32_t shield) {
            return std::max(0, tenths - shield * 10);
        }

        // The average damage of one shot of a weapon past the shield, in tenths.
        int32_t Shot_Damage_(int16_t weapon, uint16_t specials, int32_t shield, int32_t percent) {
            if (weapon <= WEAPON_NO_WEAPONS || weapon >= WEAPON_COUNT) return 0;
            const s_tech_weapon_data& data = TECHDATA::weapons[weapon];
            const bool pierces = (specials & WEAPON_MOD_FLAG_SHIELD_PIERCING) != 0 ||
                (data.natural_mods & WEAPON_NATURAL_FLAG_IGNORES_SHIELDS) != 0;
            const int32_t average = (data.min_damage + data.max_damage) * 5;
            const int32_t sides = (specials & WEAPON_MOD_FLAG_ENVELOPING) != 0 ||
                    (data.natural_mods & WEAPON_NATURAL_FLAG_ENVELOPING) != 0 ? 4 : 1;
            return sides * Past_Shield_(Percent_(average, percent), pierces ? 0 : shield);
        }

        bool In_Fight_(int16_t slot) {
            const s_combat_data& ship = MOX::combat_data[slot];
            return ship.ship_idx != -1 && ship.owner >= 0 && ship.owner < MAX_PLAYERS && ship.is_retreating == 0 &&
                COMBAT1::Combat_Ship_Is_Functional(slot) != 0;
        }
    } // namespace

    int32_t Volley_Damage(const s_mount& mount, int32_t shield, const s_fighter_arms& arms) {
        if (mount.count <= 0 || mount.weapon <= WEAPON_NO_WEAPONS || mount.weapon >= WEAPON_COUNT) return 0;
        if ((mount.specials & WEAPON_MOD_FLAG_POINT_DEFENSE) != 0 || mount.weapon == WEAPON_ANTI_MISSILE_ROCKET) return 0;
        const CMBTFIRE::s_mount_damage& mounts = CMBTFIRE::mount_dmg[CMBTFIRE::HIGH_ENERGY_FOCUS_ABSENT];
        switch (TECHDATA::weapons[mount.weapon].type) {
            case WEAPON_TYPE_BEAM: {
                const int32_t percent = (mount.specials & WEAPON_MOD_FLAG_HEAVY_MOUNT) != 0 ? mounts.heavy : mounts.nomod;
                const int32_t shots = (mount.specials & WEAPON_MOD_FLAG_AUTO_FIRE) != 0 ? 3 : 1;
                return mount.count * shots * Shot_Damage_(mount.weapon, mount.specials, shield, percent);
            }
            case WEAPON_TYPE_MISSILE:
            case WEAPON_TYPE_TORPEDO: {
                const int32_t percent = (mount.specials & WEAPON_MOD_FLAG_OVERLOADED) != 0 ? 150 : 100;
                const int32_t heads = (mount.specials & WEAPON_MOD_FLAG_MIRV) != 0 ? 4 : 1;
                return mount.count * heads * Shot_Damage_(mount.weapon, mount.specials, shield, percent);
            }
            case WEAPON_TYPE_FIGHTER: {
                // Four craft in a bay; interceptors shoot, bombers bomb, heavy fighters do both and keep a bomb.
                const int32_t craft = mount.count * 4;
                const int32_t beam = Shot_Damage_(arms.beam, 0, shield, mounts.pd);
                const int32_t bomb = Shot_Damage_(arms.bomb, 0, shield, 100);
                if (mount.weapon == WEAPON_INTERCEPTOR) return craft * CMBTMIS::fighter_shots.interceptor * beam;
                if (mount.weapon == WEAPON_BOMBER) return craft * CMBTMIS::fighter_shots.bomber * bomb;
                if (mount.weapon == WEAPON_HEAVY_FIGHTER) return craft * CMBTMIS::fighter_shots.heavy_fighter * (beam + bomb);
                return 0;
            }
            default:
                return 0;
        }
    }

    int32_t Volley_Quarters(int32_t weapon_class, int32_t rounds, int32_t ammo) {
        if (rounds <= 0) return 0;
        switch (weapon_class) {
            case BEAM: return rounds * 4;
            case MISSILE: return std::min(rounds, std::max(0, ammo)) * 4;
            case TORPEDO: return rounds * 2;
            case FIGHTER: return rounds;
            default: return 0;
        }
    }

    s_power Power(const s_ship_design& design, int32_t shield, const s_fighter_arms& arms) {
        s_power power;
        for (const s_ship_weapons& mount : design.ship_weapon) {
            if (mount.type <= WEAPON_NO_WEAPONS || mount.type >= WEAPON_COUNT || mount.count <= 0) continue;
            if (mount.type == WEAPON_ANTI_MISSILE_ROCKET || (mount.specials & WEAPON_MOD_FLAG_POINT_DEFENSE) != 0) power.screen += mount.count;
            const int32_t weapon_class = TECHDATA::weapons[mount.type].type;
            if (weapon_class >= WEAPON_CLASSES) continue;
            power.volley[weapon_class] += Volley_Damage({mount.type, mount.count, mount.specials}, shield, arms);
            if (weapon_class == MISSILE) power.ammo = std::max<int32_t>(power.ammo, mount.ammo);
        }
        return power;
    }

    namespace {
        int64_t Class_Damage_(const s_power& power, int32_t weapon_class, int32_t shooter, int32_t target) {
            return static_cast<int64_t>(power.volley[weapon_class]) * Volley_Quarters(weapon_class, WEIGHED_ROUNDS, power.ammo) *
                Yield(weapon_class, shooter, target);
        }
    } // namespace

    int32_t Main_Class(const s_power& power, int32_t shooter, int32_t target) {
        int32_t main = -1;
        int64_t most = 0;
        for (int32_t c = 0; c < WEAPON_CLASSES; ++c) {
            const int64_t damage = Class_Damage_(power, c, shooter, target);
            if (damage <= most) continue;
            most = damage;
            main = c;
        }
        return main;
    }

    int32_t Battle_Damage(const s_power& power, int32_t shooter, int32_t target) {
        int64_t sum = 0;
        for (int32_t c = 0; c < WEAPON_CLASSES; ++c) sum += Class_Damage_(power, c, shooter, target);
        return static_cast<int32_t>(std::min<int64_t>(sum / 4000, INT32_MAX));
    }

    int32_t Battle_Worth(const s_power& power, int32_t shooter, int32_t target) {
        int64_t sum = 0;
        for (int32_t c = 0; c < WEAPON_CLASSES; ++c) sum += Class_Damage_(power, c, shooter, target) * WIN_WORTH[c] / 1000;
        return static_cast<int32_t>(std::min<int64_t>(sum / 4000, INT32_MAX));
    }

    bool Counting() {
        return active;
    }

    void Begin_Battle() {
        for (auto& row : battle) {
            for (s_record& r : row) r = s_record{};
        }
        shot_owner = -1;
        shot_class = -1;
        // A battle over the network is fought on the players' own computers: the host sees none of it.
        active = advisor::enabled && advisor::rules_battle_lessons && MOX::net_flag == 0;
        if (!active) return;
        for (int16_t i = 1; i < MOX::combat_total_ship_count; ++i) {
            if (!In_Fight_(i)) continue;
            const int32_t owner = MOX::combat_data[i].owner;
            const int32_t enemy = owner == MOX::combat_attacker_player ? MOX::combat_defender_player : MOX::combat_attacker_player;
            if (enemy < 0 || enemy >= MAX_PLAYERS) continue;
            ++battle[owner][enemy].ships;
            battle[owner][enemy].battles = 1;
        }
    }

    void Count_Round() {
        if (!active) return;
        const int32_t sides[2] = {MOX::combat_attacker_player, MOX::combat_defender_player};
        int32_t ships[2] = {};
        int32_t shields[2] = {};
        for (int16_t i = 1; i < MOX::combat_total_ship_count; ++i) {
            if (!In_Fight_(i)) continue;
            const s_combat_data& ship = MOX::combat_data[i];
            const int32_t side = ship.owner == sides[0] ? 0 : 1;
            ++ships[side];
            if (ship.shield_type > 0 && ship.shield_current_hits > 0) shields[side] += TECHDATA::shields[ship.shield_type].shield_class;
        }
        for (int32_t side = 0; side < 2; ++side) {
            const int32_t owner = sides[side];
            const int32_t enemy = sides[1 - side];
            if (owner < 0 || owner >= MAX_PLAYERS || enemy < 0 || enemy >= MAX_PLAYERS || ships[1 - side] == 0) continue;
            s_record& r = battle[owner][enemy];
            const int32_t shield = (shields[1 - side] + ships[1 - side] / 2) / ships[1 - side];
            const s_fighter_arms arms = {MOX::fighter_beam_type[owner], MOX::fighter_bomb_type[owner]};
            ++r.rounds;
            r.shield_rounds += static_cast<uint32_t>(shield);
            for (int16_t i = 1; i < MOX::combat_total_ship_count; ++i) {
                if (!In_Fight_(i) || MOX::combat_data[i].owner != owner) continue;
                ++r.ship_rounds;
                for (const s_combat_weapon_slot& slot : MOX::combat_data[i].weapons) {
                    if (slot.weapon_id <= WEAPON_NO_WEAPONS || slot.weapon_id >= WEAPON_COUNT) continue;
                    const int32_t weapon_class = TECHDATA::weapons[slot.weapon_id].type;
                    if (weapon_class >= WEAPON_CLASSES) continue;
                    const int32_t volley = Volley_Damage({slot.weapon_id, slot.count, slot.specials}, shield, arms);
                    r.possible[weapon_class] += static_cast<uint32_t>(volley * Volley_Quarters(weapon_class, 1, slot.ammo) / 4);
                }
            }
        }
    }

    void Hit(int16_t target, int32_t damage, int32_t durability_before) {
        if (!active || target <= 0 || damage <= 0 || shot_owner < 0 || shot_owner >= MAX_PLAYERS) return;
        if (shot_class < 0 || shot_class >= WEAPON_CLASSES) return;
        const int32_t owner = MOX::combat_data[target].owner;
        if (owner < 0 || owner >= MAX_PLAYERS || owner == shot_owner) return;
        battle[shot_owner][owner].dealt[shot_class] += static_cast<uint32_t>(std::min(damage, std::max(0, durability_before)) * 10);
    }

    void End_Battle() {
        if (!active) return;
        active = false;
        for (int32_t a = 0; a < MAX_PLAYERS; ++a) {
            for (int32_t b = 0; b < MAX_PLAYERS; ++b) {
                const s_record& r = battle[a][b];
                if (r.rounds == 0) continue;
                Add(a, b, r);
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                    "lesson: stardate %d, shooter %d, target %d, ships %u, rounds %u, ship-rounds %u, shield %u, "
                    "beam %u/%u, missile %u/%u, torpedo %u/%u, fighter %u/%u, special %u",
                    (int)MOX::stardate, (int)a, (int)b, r.ships, r.rounds, r.ship_rounds, r.shield_rounds, r.dealt[BEAM],
                    r.possible[BEAM], r.dealt[MISSILE], r.possible[MISSILE], r.dealt[TORPEDO], r.possible[TORPEDO],
                    r.dealt[FIGHTER], r.possible[FIGHTER], r.dealt[SPECIAL]);
            }
        }
    }

    Shot::Shot(int32_t owner, int32_t weapon_class)
        : previous_owner_(shot_owner), previous_class_(shot_class) {
        shot_owner = owner;
        shot_class = weapon_class;
    }

    Shot::~Shot() {
        shot_owner = previous_owner_;
        shot_class = previous_class_;
    }

} // namespace lessons
