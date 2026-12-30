#include "pch.h"

#include "game/battle_plan.h"

#include "game/cmbtmov1_geometry.h"
#include "game/tactical_battles.h"
#include "game/techdata.h"
#include "game/timer.h"

#include <SDL3/SDL_log.h>

namespace battle_plan {

    namespace {
        constexpr int16_t STOP[] = {1, 5};  // CMBTAI::Evaluate_Possible_Move: 3 and 15 squares, three to a unit of weapon range
        // The odds of the attacker, fitted to 1,914 recorded battles weighed at every round. Two things work against him: the time, since
        // he has to be done in 50 rounds, and the balance itself loses its say, since a battle that is still open after some rounds is
        // one that the balance did not decide.
        constexpr double ODDS_EVEN = -0.3;     // equal sides at the start
        constexpr double ODDS_CLOCK = 0.05;    // off with every round
        constexpr double ODDS_BALANCE = 1.9;   // times the logarithm of the balance
        constexpr double ODDS_FADE = 5.5;      // after so many rounds the balance says half as much
        constexpr double ODDS_IN_VAIN = 1.9;   // off while the attacker's fire wears down nobody

        // The expected damage of all weapons of a ship on another at a range, with full shots and the ship turned to it: what it
        // does when its turn comes.
        int32_t Volley_(int16_t source, int16_t target, int16_t range) {
            s_combat_data& ship = MOX::combat_data[source];
            const s_combat_data& other = MOX::combat_data[target];
            const auto facing = ship.facing_dir;
            if (source != 0 && target != 0) {
                ship.facing_dir = static_cast<decltype(ship.facing_dir)>(
                    CMBTMOV1::Get_Facing(static_cast<int16_t>(ship.x), static_cast<int16_t>(ship.y), static_cast<int16_t>(other.x), static_cast<int16_t>(other.y)));
            }
            int32_t sum = 0;
            for (int16_t w = 0; w < 8; ++w) {
                s_combat_weapon_slot& slot = ship.weapons[w];
                if (slot.weapon_id <= WEAPON_NO_WEAPONS) continue;
                const auto shots = slot.shots_left;
                slot.shots_left = slot.count;
                sum += std::max<int32_t>(0, CMBTAI::Expected_Weapon_Damage(source, w, target, TARGET_TYPE_SHIP, range));
                slot.shots_left = shots;
            }
            ship.facing_dir = facing;
            return sum;
        }

        int16_t Range_(int16_t from, int16_t to) {
            return std::max<int16_t>(1, CMBTAI::Range_To_Ship(from, to));
        }

        bool Fights_(int16_t i) {
            if (i == 0 && CMBTFIRE::Does_Combat_Planet_Have_Defenses() == 0) return false;
            return MOX::combat_data[i].unit_status == 0 && MOX::combat_data[i].is_captured == 0 && !CMBTMOV1::Ship_Is_In_Stasis(i);
        }

        // What the loaded arms of a ship do from a range to bring down a target: a round's worth in hundredths, the ship turned to it. rounded:
        // each arm counts at least one point, as the engine weighs it.
        int32_t Breaks_Percent_(int16_t source, int16_t target, int16_t range, bool rounded = false) {
            s_combat_data& ship = MOX::combat_data[source];
            const s_combat_data& other = MOX::combat_data[target];
            const auto facing = ship.facing_dir;
            ship.facing_dir = static_cast<decltype(ship.facing_dir)>(
                CMBTMOV1::Get_Facing(static_cast<int16_t>(ship.x), static_cast<int16_t>(ship.y), static_cast<int16_t>(other.x), static_cast<int16_t>(other.y)));
            const bool no_engines = target == 0 || other.ftl_type == 0;
            int32_t sum = 0;
            for (int16_t w = 0; w < 8; ++w) {
                s_combat_weapon_slot& slot = ship.weapons[w];
                if (slot.weapon_id <= WEAPON_NO_WEAPONS || slot.weapon_id == WEAPON_STASIS_FIELD || slot.weapon_id == WEAPON_TRACTOR_BEAM) continue;
                const s_tech_weapon_data& weapon = TECHDATA::weapons[slot.weapon_id];
                const bool torpedo = weapon.type == WEAPON_TYPE_TORPEDO;  // its count is the wait until the next shot, every other round
                const bool bomb = weapon.type == WEAPON_TYPE_BOMB;
                if (bomb && (target != 0 || range > 1)) continue;
                if (!torpedo && slot.ammo == 0) continue;
                if (no_engines && (weapon.natural_mods & WEAPON_NATURAL_FLAG_IGNORES_ARMOR_STRUCTURE) != 0) continue;
                const s_combat_weapon_slot before = slot;
                slot.shots_left = slot.count;
                if (torpedo) slot.ammo = 0;
                const int16_t from = bomb ? int16_t{0} : range;
                const int32_t damage = std::max<int32_t>(0, rounded ? CMBTAI::Expected_Weapon_Damage(source, w, target, TARGET_TYPE_SHIP, from) * 100 :
                                                                      CMBTAI::Expected_Weapon_Damage_Percent(source, w, target, TARGET_TYPE_SHIP, from));
                slot = before;
                sum += torpedo ? rounded ? damage / 200 * 100 : damage / 2 : damage;
            }
            ship.facing_dir = facing;
            return sum;
        }

        int32_t Breaks_(int16_t source, int16_t target, int16_t range) {
            return Breaks_Percent_(source, target, range, true) / 100;
        }

        // The movement class from which the ship's loaded arms do most to the target.
        int8_t Best_Class_(int16_t ship, int16_t target, int8_t now, bool rounded) {
            const int16_t here = Range_(ship, target);
            const int16_t range[3] = {1, std::min<int16_t>(here, 5), here};  // the classes stop at 3 and 15 squares, three to a unit of range
            int32_t damage[3];
            for (int32_t c = 0; c < 3; ++c) damage[c] = Breaks_Percent_(ship, target, range[c], rounded) / (rounded ? 100 : 1);
            return tacbattle::Siege_Class(damage, now);
        }

        bool Cannot_Move_(int16_t i) {
            return i == 0 || COMBAT1::Calc_Current_Speed(i) <= 0;
        }

        // Of this battle only (Battle_Starts).
        std::array<int16_t, MAX_COMBAT_SHIPS> g_fired;  // whom each ship fired at last; -1: not known
        std::array<int16_t, MAX_PLAYERS> g_together;    // whom the ships of a side bring down together; -1: nobody

        constexpr int16_t NO_ROUND = -2;  // the battle begins with round 0
        struct s_places {
            int16_t round = NO_ROUND;
            std::array<std::pair<int32_t, int32_t>, MAX_COMBAT_SHIPS> at;
        };
        std::array<s_places, 2> g_places;  // of the last two rounds

        // As near as a ship can come to an enemy, as a weapon range: who keeps moving and is no slower is not caught.
        int16_t Reach_(int16_t ship, int16_t target) {
            const s_places& before = g_places[static_cast<size_t>((MOX::combat_turn + 1) % 2)];
            const s_combat_data& other = MOX::combat_data[target];
            if (target <= 0 || before.round != MOX::combat_turn - 1) return 1;
            const auto& [x, y] = before.at[static_cast<size_t>(target)];
            if (x == static_cast<int32_t>(other.x) && y == static_cast<int32_t>(other.y)) return 1;
            return COMBAT1::Calc_Current_Speed(ship) > COMBAT1::Calc_Current_Speed(target) ? int16_t{1} : Range_(ship, target);
        }

        // Where a ship would stop on its way to a target without the rules here, as a weapon range: CMBTAI::Evaluate_Possible_Move, and a side
        // that has the better long-range arms holds its place (CMBTAI::Get_Player_Mode).
        int16_t Stop_(int16_t ship, int16_t target) {
            const int16_t range = Range_(ship, target);
            const int8_t mode = MOX::player_mode[MOX::combat_data[ship].owner];
            if (mode == -1 || mode == 2 || mode == 3) return range;
            const int8_t place = CMBTAI::Combat_Ship_Class(ship, target);
            return place == HERE ? range : std::min(range, STOP[place]);
        }

        // Whether a round's gain on an enemy is enough for the rounds left: the shield that faces the side stands before the hits.
        bool In_Time_(int16_t side, const s_weakest& enemy) {
            if (enemy.target <= 0 || enemy.net <= 0) return false;
            int32_t shield = 0;
            for (int16_t i = 1; i < MOX::combat_total_ship_count; ++i) {
                if (MOX::combat_data[i].owner != side || !Fights_(i)) continue;
                const int16_t arc = CMBTFIRE::Facing_Shield(CMBTDRW1::Relative_Bearing(enemy.target, i));
                if (arc >= 0 && arc < 4) shield = std::max(shield, static_cast<int32_t>(MOX::combat_data[enemy.target].shield_arc_current[arc]));
            }
            const int64_t left = std::max(1, COMBAT1::max_combat_turns + 1 - MOX::combat_turn);
            return enemy.net * left >= (static_cast<int64_t>(enemy.hits) + shield) * 100;
        }

        // What a round of the whole side takes from an enemy beyond what comes back.
        s_weakest Against_(int16_t side, int16_t i) {
            int32_t damage = 0;
            for (int16_t own = 1; own < MOX::combat_total_ship_count; ++own) {
                if (MOX::combat_data[own].owner == side && Fights_(own)) damage += Breaks_Percent_(own, i, Reach_(own, i));
            }
            return {i, damage - (Shield_Returns(i) + Repairs(i)) * 100, i == 0 ? CMBTAI::Get_Total_Hits(0) : std::max(1, tacbattle::Current_Durability(i))};
        }

        // Whether the fire the side has on an enemy, this ship's with it, brings it down in the rounds left from where its ships are going.
        bool Brought_Down_(int16_t side, int16_t ship, int16_t target) {
            int32_t damage = 0;
            for (int16_t i = 1; i < MOX::combat_total_ship_count; ++i) {
                if (MOX::combat_data[i].owner != side || !Fights_(i)) continue;
                const int16_t aim = i == ship ? target : g_fired[static_cast<size_t>(i)];
                if (aim < 0 || aim == target || !Fights_(aim)) damage += Breaks_Percent_(i, target, std::max(Stop_(i, target), Reach_(i, target)));
            }
            return In_Time_(side, {target, damage - (Shield_Returns(target) + Repairs(target)) * 100, std::max(1, tacbattle::Current_Durability(target))});
        }

        bool Own_Shots_Fly_(int16_t side) {
            for (int16_t m = 0; m < MAX_COMBAT_FLYERS; ++m) {
                if (MOX::missile[m].type > 0 && CMBTMIS::Missile_Owner(m) == side) return true;
            }
            return false;
        }

        // What the enemies of a side lost to it so far, since one of them last fell or left: noted once a round (Note_).
        struct s_course {
            int32_t enemies = -1;  // -1: nothing noted yet
            int32_t start = 0;     // the hits of them all then, and at the last note
            int32_t last = 0;
            int32_t rounds = 0;    // in which the side had an enemy in range
            int32_t losses = 0;    // of these, the rounds that cost the enemies hits
            int64_t lost = 0;      // so many together
        };
        std::array<s_course, MAX_PLAYERS> g_course;
        std::array<bool, MAX_PLAYERS> g_shot;  // whether the side fired since the last note

        bool Human_(int16_t player) {
            return player >= 0 && player < MAX_PLAYERS && MOX::player[player].objectives == PLAYER_OBJECTIVE_HUMAN;
        }

        int32_t Hits_(int16_t i) {
            return i != 0 ? std::max(1, tacbattle::Current_Durability(i)) : std::max<int32_t>(1, CMBTAI::Get_Total_Hits(0));
        }

        // Every unit of the other side that is still in the battle, also one that cannot be fired at now.
        bool Stands_(int16_t i, int16_t side) {
            if (i == 0) return side == MOX::combat_attacker_player && CMBTFIRE::Does_Combat_Planet_Have_Defenses() != 0;
            const s_combat_data& unit = MOX::combat_data[i];
            return unit.owner != side && unit.unit_status == 0 && unit.is_captured == 0;
        }

        void Note_(int16_t side) {
            s_course& course = g_course[static_cast<size_t>(side)];
            int32_t enemies = 0;
            int32_t hits = 0;
            bool in_range = false;
            for (int16_t i = 0; i < MOX::combat_total_ship_count; ++i) {
                if (!Stands_(i, side)) continue;
                ++enemies;
                hits += Hits_(i);
                for (int16_t own = 1; own < MOX::combat_total_ship_count && !in_range; ++own) {
                    in_range = MOX::combat_data[own].owner == side && Fights_(own) && Breaks_Percent_(own, i, Range_(own, i)) > 0;
                }
            }
            if (enemies != course.enemies) course = {enemies, hits, hits, 0, 0, 0};
            if (hits < course.last) {
                ++course.losses;
                course.lost += course.last - hits;
            }
            course.last = hits;
            // A computer with an enemy in range fires; a human may hold the fire, and that says nothing of what it would do.
            if (in_range && (g_shot[static_cast<size_t>(side)] || !Human_(side))) ++course.rounds;
            g_shot[static_cast<size_t>(side)] = false;
        }

        // At most so many cases are to be expected where so many were seen: the upper limit of a Poisson count, 95 % (Wilson and Hilferty).
        double Upper_(int32_t seen) {
            const double n = seen + 1.0;
            return n * std::pow(1.0 - 1.0 / (9.0 * n) + 1.645 / (3.0 * std::sqrt(n)), 3.0);
        }

        // The most one shot of the side's loaded arms leaves of itself behind a ship's shield.
        int32_t Shot_(int16_t side) {
            int32_t most = 1;
            for (int16_t i = 1; i < MOX::combat_total_ship_count; ++i) {
                if (MOX::combat_data[i].owner != side || !Fights_(i)) continue;
                for (const s_combat_weapon_slot& slot : MOX::combat_data[i].weapons) {
                    if (slot.weapon_id > WEAPON_NO_WEAPONS && slot.count > 0) most = std::max(most, static_cast<int32_t>(TECHDATA::weapons[slot.weapon_id].max_damage));
                }
            }
            return most;
        }

        bool Wears_(int16_t side) {
            return tacbattle::ai_wear_down && side >= 0 && side < MAX_PLAYERS && tacbattle::Improved(side) && !Besieges(side);
        }

        // An enemy of the side that stands and fights.
        bool Enemy_(int16_t i, int16_t side) {
            return MOX::combat_data[i].owner != side && Fights_(i);
        }
    } // namespace

    bool Besieges(int16_t side) {
        if (!tacbattle::ai_siege || side < 0 || side != MOX::combat_attacker_player || !tacbattle::Improved(side)) return false;
        bool any = false;
        for (int16_t i = 0; i < MOX::combat_total_ship_count; ++i) {
            if (!Enemy_(i, side)) continue;
            if (!Cannot_Move_(i)) return false;
            any = true;
        }
        return any;
    }

    int16_t Siege_Target(int16_t ship, int16_t now) {
        const int16_t side = MOX::combat_data[ship].owner;
        if (now < 0 || !Besieges(side)) return now;
        int16_t best = now;
        int64_t most = Enemy_(now, side) ? Breaks_(ship, now, 1) : 0;
        for (int16_t i = 0; i < MOX::combat_total_ship_count; ++i) {
            if (i == now || !Enemy_(i, side)) continue;
            const int64_t damage = Breaks_(ship, i, 1);
            if (damage * 10 > most * 11) {
                best = i;
                most = damage;
            }
        }
        return best;
    }

    int8_t Siege_Place(int16_t ship, int16_t target, int8_t now) {
        const int16_t side = MOX::combat_data[ship].owner;
        if (now < 0 || now > 2 || target < 0 || !Besieges(side) || !Enemy_(target, side)) return now;
        return Best_Class_(ship, target, now, true);
    }

    int32_t Shield_Returns(int16_t target) {
        const s_combat_data& other = MOX::combat_data[target];
        if (target <= 0 || other.shield_type <= 0 || other.shield_current_hits <= 0) return 0;
        const int32_t rate = COMBINIT::Does_Combat_Ship_Have_Special(target, SPECIAL_SHIELD_CAPACITOR) != 0 ? COMBINIT::shield_recharge_rate.capacitor
                                                                                                          : COMBINIT::shield_recharge_rate.standard;
        return static_cast<int32_t>(other.shield_arc_max) * rate / 10;
    }

    int32_t Repairs(int16_t target) {
        const s_combat_data& other = MOX::combat_data[target];
        if (target <= 0) return 0;
        int32_t percent = CMBTFIR2::Get_Fleet_Engineer_Bonus(other.owner);
        if (other.owner >= 0 && other.owner < MAX_PLAYERS && MOX::player[other.owner].traits[TRAIT_CYBERNETIC] != 0) percent += COMBINIT::repair_rate.cyber;
        if (COMBINIT::Does_Combat_Ship_Have_Special(target, SPECIAL_AUTOMATED_REPAIR_UNIT) != 0) percent += COMBINIT::repair_rate.aru;
        if (COMBINIT::amoeba_regeneration != 0 && COMBINIT::Does_Combat_Ship_Have_Special(target, SPECIAL_REGENERATION) != 0) percent += COMBINIT::repair_rate.regen;
        if (percent <= 0) return 0;
        const int32_t armor = other.ship_idx >= 0 ? INITSHIP::Get_Ship_Armor_Hits(other.ship_idx) : other.armor_remaining;
        return std::max(1, percent * (other.structure_max + armor) / 100);
    }

    s_weakest Weakest(int16_t side) {
        s_weakest best;
        for (int16_t i = 0; i < MOX::combat_total_ship_count; ++i) {
            if (!Enemy_(i, side) || MOX::combat_data[i].special_status_flag == 4) continue;  // cloaked: CMBTAI::Select_Ship_To_Target passes it over too
            if (i != 0 && CMBTFIR2::Being_Captured(i) != 0 && !Besieges(side)) continue;     // marines are taking it
            const s_weakest now = Against_(side, i);
            if (now.net > 0 && (best.target < 0 || static_cast<int64_t>(now.net) * best.hits > static_cast<int64_t>(best.net) * now.hits)) best = now;
        }
        return best;
    }

    s_wear Wear(int16_t ship, int16_t now) {
        const int16_t side = MOX::combat_data[ship].owner;
        if (now <= 0 || !Wears_(side) || !Enemy_(now, side)) return {now, false};
        const auto can = [&](const s_weakest& enemy) { return In_Time_(side, enemy) && Breaks_Percent_(ship, enemy.target, 1) > 0; };
        const int16_t kept = g_together[static_cast<size_t>(side)];
        if (kept > 0 && Enemy_(kept, side) && can(Against_(side, kept))) return {kept, true};
        const int16_t last = g_fired[static_cast<size_t>(ship)];
        if (Brought_Down_(side, ship, last > 0 && Enemy_(last, side) ? last : now)) return {now, false};
        const s_weakest weakest = Weakest(side);
        return can(weakest) ? s_wear{weakest.target, true} : s_wear{now, false};
    }

    bool Attacker_Is_Harmless() {
        const int16_t attacker = MOX::combat_attacker_player;
        for (int16_t i = 0; i < MOX::combat_total_ship_count; ++i) {
            if (MOX::combat_data[i].owner == attacker || !Fights_(i)) continue;
            int32_t damage = 0;
            for (int16_t own = 1; own < MOX::combat_total_ship_count; ++own) {
                if (MOX::combat_data[own].owner == attacker && Fights_(own)) damage += Breaks_Percent_(own, i, 1);
            }
            if (damage > (Shield_Returns(i) + Repairs(i)) * 100) return false;
        }
        return true;
    }

    bool Nothing_To_Fear(int16_t ship) {
        const int16_t side = MOX::combat_data[ship].owner;
        return side != MOX::combat_attacker_player && Wears_(side) && Attacker_Is_Harmless();
    }

    std::pair<int32_t, int32_t> Breaks_Here_And_Near(int16_t ship, int16_t target) {
        return {Breaks_Percent_(ship, target, Range_(ship, target)), Breaks_Percent_(ship, target, 1)};
    }

    int8_t Wear_Place(int16_t ship, int16_t target, int8_t now) {
        const int16_t side = MOX::combat_data[ship].owner;
        if (now <= 0 || now > 2 || target <= 0) return now;
        const bool may = side == MOX::combat_attacker_player ? Fires_At(ship) == target : Nothing_To_Fear(ship);
        return may ? Best_Class_(ship, target, now, false) : now;
    }

    void Aimed(int16_t ship, const s_wear& wear) {
        const int16_t side = MOX::combat_data[ship].owner;
        if (wear.together && side >= 0 && side < MAX_PLAYERS) g_together[static_cast<size_t>(side)] = wear.target;
        s_places& places = g_places[static_cast<size_t>(MOX::combat_turn % 2)];
        if (places.round == MOX::combat_turn) return;
        places.round = MOX::combat_turn;
        if (MOX::combat_attacker_player >= 0 && MOX::combat_attacker_player < MAX_PLAYERS) Note_(MOX::combat_attacker_player);
        for (int16_t i = 0; i < MOX::combat_total_ship_count && i < MAX_COMBAT_SHIPS; ++i) {
            places.at[static_cast<size_t>(i)] = {static_cast<int32_t>(MOX::combat_data[i].x), static_cast<int32_t>(MOX::combat_data[i].y)};
        }
    }

    int16_t Fires_At(int16_t ship) {
        const int16_t side = MOX::combat_data[ship].owner;
        if (!Wears_(side)) return -1;
        const int16_t target = g_together[static_cast<size_t>(side)];
        return target > 0 && Enemy_(target, side) ? target : int16_t{-1};
    }

    void Fired(int16_t ship, int16_t target) {
        if (ship > 0 && ship < MAX_COMBAT_SHIPS) g_fired[static_cast<size_t>(ship)] = target;
    }

    void Shoots(int16_t ship) {
        const int16_t side = MOX::combat_data[ship].owner;
        if (side >= 0 && side < MAX_PLAYERS) g_shot[static_cast<size_t>(side)] = true;
    }

    void Battle_Starts() {
        g_course.fill({});
        g_shot.fill(false);
        g_fired.fill(-1);
        g_together.fill(-1);
        for (s_places& places : g_places) places.round = NO_ROUND;
    }

    bool In_Time(int16_t side, const s_weakest& enemy) {
        return In_Time_(side, enemy);
    }

    int32_t Breaks(int16_t ship, int16_t target) {
        return Breaks_Percent_(ship, target, 1);
    }

    int32_t Side_Breaks(int16_t side, int16_t target) {
        int32_t damage = 0;
        for (int16_t i = 1; i < MOX::combat_total_ship_count; ++i) {
            if (MOX::combat_data[i].owner == side && Fights_(i)) damage += Breaks_(i, target, 1);
        }
        return damage;
    }

    bool Siege_Is_Hopeless(int16_t side) {
        if (!Besieges(side) || Own_Shots_Fly_(side)) return false;
        const int64_t left = std::max(1, COMBAT1::max_combat_turns + 1 - MOX::combat_turn);
        for (int16_t target = 0; target < MOX::combat_total_ship_count; ++target) {
            if (!Enemy_(target, side)) continue;
            // The shield comes back every round; a planet's defences fall one by one.
            const int64_t damage = static_cast<int64_t>(Side_Breaks(side, target)) - Shield_Returns(target);
            int64_t hits = target != 0 ? tacbattle::Current_Durability(target) : CMBTAI::Get_Total_Hits(0);
            if (target == 0) hits /= std::max(1, std::popcount(static_cast<uint16_t>(CMBTFIRE::Does_Combat_Planet_Have_Defenses())));
            if (damage > 0 && damage * left >= hits) return false;
        }
        return true;
    }

    bool In_Vain(int16_t side) {
        if (side != MOX::combat_attacker_player || side < 0 || side >= MAX_PLAYERS || Own_Shots_Fly_(side)) return false;
        const s_course& course = g_course[static_cast<size_t>(side)];
        if (course.enemies <= 0 || course.rounds <= 0) return false;
        int32_t enemies = 0;
        int32_t weakest = 0;
        for (int16_t i = 0; i < MOX::combat_total_ship_count; ++i) {
            if (!Stands_(i, side)) continue;
            ++enemies;
            if (i != 0 && CMBTFIR2::Being_Captured(i) != 0) return false;  // marines are on board
            int32_t hits = Hits_(i);
            if (i == 0) hits /= std::max(1, std::popcount(static_cast<uint16_t>(CMBTFIRE::Does_Combat_Planet_Have_Defenses())));
            weakest = enemies == 1 ? hits : std::min(weakest, hits);
        }
        if (enemies != course.enemies) return false;  // somebody has just fallen
        const double once = course.losses > 0 ? static_cast<double>(course.lost) / course.losses : Shot_(side);
        const double most = std::max(0, course.start - course.last) + once * (Upper_(course.losses) - course.losses);
        const int32_t left = std::max(1, COMBAT1::max_combat_turns + 1 - MOX::combat_turn);
        return most * left / course.rounds < weakest;
    }

    bool Leaves_In_Vain(int16_t side) {
        return (Human_(MOX::combat_attacker_player) || Human_(MOX::combat_defender_player)) && Wears_(side) && In_Vain(side);
    }

    bool Counts_Loaded_Only(int16_t owner) {
        return counts_loaded_only && tacbattle::Improved(owner);
    }

    int32_t Win_Chance(const s_balance& balance) {
        if (balance.enemy_hits <= 0) return 100;
        if (balance.own_hits <= 0) return 0;
        const double round = std::max(0, balance.round);
        const double ours = std::log((balance.own_damage + 0.5) * balance.own_hits / ((balance.enemy_damage + 0.5) * balance.enemy_hits));
        const double attacker = ODDS_EVEN - ODDS_CLOCK * round + ODDS_BALANCE * (balance.attacks ? ours : -ours) / (1.0 + round / ODDS_FADE) -
            (balance.in_vain ? ODDS_IN_VAIN : 0.0);
        return static_cast<int32_t>(std::lround(100.0 / (1.0 + std::exp(balance.attacks ? -attacker : attacker))));
    }

    s_plan Plan(int16_t ship) {
        s_plan plan;
        if (MOX::combat_data == nullptr || ship <= 0 || ship >= MOX::combat_total_ship_count || !Fights_(ship)) return plan;
        const s_combat_data& me = MOX::combat_data[ship];
        const int16_t side = me.owner;
        if (side < 0 || side >= MAX_PLAYERS) return plan;
        plan.ship = me.name;
        plan.balance = CMBTAI::Weigh_Sides(side);
        if (const int16_t attacker = MOX::combat_attacker_player; attacker >= 0) {
            plan.balance.in_vain = Weakest(attacker).net <= 0;
            plan.vain_seen = plan.balance.in_vain;
            for (int16_t i = 0; i < MOX::combat_total_ship_count; ++i) {
                if (Enemy_(i, attacker) && MOX::combat_data[i].special_status_flag == 4) plan.vain_seen = false;  // cloaked: Weakest passes it over
            }
        }
        plan.rounds_left = std::max(1, COMBAT1::max_combat_turns + 1 - MOX::combat_turn);
        const bool may_leave = me.ftl_type != 0 && CMBTAI::May_Leave(side);
        if (may_leave && CMBTAI::Side_Would_Leave(side)) {
            plan.order = Siege_Is_Hopeless(side) ? e_order::LEAVE_SIEGE : Leaves_In_Vain(side) ? e_order::LEAVE_VAIN : e_order::LEAVE;
            return plan;
        }
        if (may_leave && CMBTAI::Is_Ship_Out_Of_Ammo(ship) != 0 && CMBTAI::ships_without_ammo_stay == 0) {
            plan.order = e_order::LEAVE_EMPTY;
            return plan;
        }
        if (may_leave && tacbattle::ai_withdraw_damaged && tacbattle::Improved(side) && tacbattle::Wants_Withdraw(ship)) {
            plan.order = e_order::LEAVE_DAMAGED;
            return plan;
        }
        plan.target = CMBTAI::Select_Ship_To_Target(ship);
        if (plan.target < 0 && side == MOX::combat_attacker_player && MOX::combat_data[0].unit_status == 0 &&
            CMBTFIRE::Does_Combat_Planet_Have_Defenses() != 0) {
            plan.target = 0;
        }
        plan.target = Siege_Target(ship, plan.target);
        const s_wear wear = Wear(ship, plan.target);
        if (wear.together) plan.wears = std::max(1, (Against_(side, wear.target).net + 50) / 100);
        plan.target = wear.target;
        if (plan.target < 0) return plan;
        plan.order = e_order::FIGHT;

        const s_combat_data& target = MOX::combat_data[plan.target];
        if (plan.target == 0) plan.colony = MOX::cmbt_colony_id;
        else plan.target_name = target.name;
        plan.squares = CMBTAI::Range_To_Ship_Squares(ship, plan.target);
        plan.hits = plan.target == 0 ? CMBTAI::Get_Total_Hits(0) : std::max(0, tacbattle::Current_Durability(plan.target));

        const int8_t mode = MOX::player_mode[side];
        const bool held = (mode == 2 || mode == 3) && (MOX::combat_turn != 1 || TECHDATA::weapons[me.weapons[0].weapon_id].type != WEAPON_TYPE_MISSILE);
        plan.place = held ? HERE : static_cast<e_place>(CMBTAI::Combat_Ship_Class(ship, plan.target));
        plan.place = static_cast<e_place>(Wear_Place(ship, plan.target, Siege_Place(ship, plan.target, plan.place)));
        const int16_t range = Range_(ship, plan.target);
        const int16_t stop = plan.place == HERE ? range : std::min(range, STOP[plan.place]);
        const bool siege = Besieges(side) || Wears_(side);
        const auto fire = [&](int16_t at) {
            return s_fire{siege ? Breaks_(ship, plan.target, at) : Volley_(ship, plan.target, at), Fights_(plan.target) ? Volley_(plan.target, ship, at) : 0};
        };
        plan.here = fire(range);
        plan.there = fire(stop);
        plan.close = fire(1);
        plan.nearer = stop < range && me.movement_left > 0;
        plan.safe_near = Nothing_To_Fear(ship);
        for (int16_t i = 1; i < MOX::combat_total_ship_count; ++i) {
            if (Enemy_(i, side) && MOX::combat_data[i].special_status_flag == 4) plan.safe_near = false;  // cloaked: its arms are not to be told
        }

        for (const s_combat_weapon_slot& slot : me.weapons) {
            if (slot.weapon_id <= WEAPON_NO_WEAPONS || slot.shots_left <= 0) continue;
            const bool torpedo = TECHDATA::weapons[slot.weapon_id].type == WEAPON_TYPE_TORPEDO;  // its count is the wait until the next shot
            if (torpedo ? slot.ammo == 0 : slot.ammo != 0) plan.can_shoot = true;
        }

        int16_t center_x = 0;
        int16_t center_y = 0;
        COMBINIT::Ship_Center_Offsets(plan.target, &center_x, &center_y);
        plan.x = (target.x - MOX::cur_combat_x) * 20 + center_x;
        plan.y = (target.y - MOX::cur_combat_y) * 20 + center_y;
        plan.size = std::max<int32_t>(10, center_x);
        return plan;
    }

    bool listening = false;

    namespace {
        s_plan g_told;
        uint64_t g_asked = 0;  // of what the plan was worked out from

        uint64_t Battle_Hash_(int16_t ship) {
            uint64_t hash = 1469598103934665603ull;
            const auto add = [&hash](const void* data, size_t size) {
                for (size_t i = 0; i < size; ++i) hash = (hash ^ static_cast<const uint8_t*>(data)[i]) * 1099511628211ull;
            };
            add(&ship, sizeof(ship));
            add(&MOX::cur_combat_x, sizeof(MOX::cur_combat_x));
            add(&MOX::cur_combat_y, sizeof(MOX::cur_combat_y));
            add(MOX::combat_data, sizeof(s_combat_data) * static_cast<size_t>(MOX::combat_total_ship_count));
            return hash;
        }
    } // namespace

    void Ask(int16_t ship) {
        if (!listening || timer::headless || MOX::combat_data == nullptr || ship <= 0 || ship >= MOX::combat_total_ship_count ||
            MOX::combat_data[ship].owner != MOX::PLAYER_NUM) {
            Nobody_Waits();
            return;
        }
        const uint64_t now = Battle_Hash_(ship);
        if (now == g_asked && g_told.order != e_order::NONE) return;
        g_asked = now;
        g_told = Plan(ship);
    }

    void Nobody_Waits() {
        g_told = {};
        g_asked = 0;
    }

    const s_plan& Told() {
        return g_told;
    }

    s_real_volley::s_real_volley(bool on) : before_(real_volley) {
        real_volley = on;
    }

    s_real_volley::~s_real_volley() {
        real_volley = before_;
    }

    void Weighed(int16_t player, const s_balance& balance) {
        if (!(counts_loaded_only || tacbattle::ai_siege) || !timer::headless) return;
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "balance: stardate %d, round %d, side %d, attacks %d, damage %d hits %d, enemy damage %d hits %d",
            (int)MOX::stardate, (int)balance.round, (int)player, balance.attacks ? 1 : 0, (int)balance.own_damage,
            (int)balance.own_hits, (int)balance.enemy_damage, (int)balance.enemy_hits);
    }

} // namespace battle_plan
