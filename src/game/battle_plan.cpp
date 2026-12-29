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

        // What the loaded arms of a ship do from a range to bring down a target that cannot move: a round's worth, the ship turned to it.
        int32_t Breaks_(int16_t source, int16_t target, int16_t range) {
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
                const int32_t damage = std::max<int32_t>(0, CMBTAI::Expected_Weapon_Damage(source, w, target, TARGET_TYPE_SHIP, bomb ? 0 : range));
                slot = before;
                sum += torpedo ? damage / 2 : damage;
            }
            ship.facing_dir = facing;
            return sum;
        }

        bool Cannot_Move_(int16_t i) {
            return i == 0 || COMBAT1::Calc_Current_Speed(i) <= 0;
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
        const int16_t here = Range_(ship, target);
        const int16_t range[3] = {1, std::min<int16_t>(here, 5), here};  // the classes stop at 3 and 15 squares, three to a unit of range
        int32_t damage[3];
        for (int32_t c = 0; c < 3; ++c) damage[c] = Breaks_(ship, target, range[c]);
        return tacbattle::Siege_Class(damage, now);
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
            if (!Enemy_(i, side)) continue;
            const s_weakest now{i, Side_Breaks(side, i) - Shield_Returns(i) - Repairs(i), i == 0 ? CMBTAI::Get_Total_Hits(0) : std::max(1, tacbattle::Current_Durability(i))};
            if (now.net > 0 && (best.target < 0 || static_cast<int64_t>(now.net) * best.hits > static_cast<int64_t>(best.net) * now.hits)) best = now;
        }
        return best;
    }

    int32_t Breaks(int16_t ship, int16_t target) {
        return Breaks_(ship, target, 1);
    }

    int32_t Side_Breaks(int16_t side, int16_t target) {
        int32_t damage = 0;
        for (int16_t i = 1; i < MOX::combat_total_ship_count; ++i) {
            if (MOX::combat_data[i].owner == side && Fights_(i)) damage += Breaks_(i, target, 1);
        }
        return damage;
    }

    bool Siege_Is_Hopeless(int16_t side) {
        if (!Besieges(side)) return false;
        for (int16_t m = 0; m < MAX_COMBAT_FLYERS; ++m) {
            if (MOX::missile[m].type > 0 && CMBTMIS::Missile_Owner(m) == side) return false;
        }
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

    bool Counts_Loaded_Only(int16_t owner) {
        return counts_loaded_only && tacbattle::Improved(owner);
    }

    int32_t Win_Chance(const s_balance& balance) {
        if (balance.enemy_hits <= 0) return 100;
        if (balance.own_hits <= 0) return 0;
        const double round = std::max(0, balance.round);
        const double ours = std::log((balance.own_damage + 0.5) * balance.own_hits / ((balance.enemy_damage + 0.5) * balance.enemy_hits));
        const double attacker = ODDS_EVEN - ODDS_CLOCK * round + ODDS_BALANCE * (balance.attacks ? ours : -ours) / (1.0 + round / ODDS_FADE);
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
        plan.rounds_left = std::max(1, COMBAT1::max_combat_turns + 1 - MOX::combat_turn);
        const bool may_leave = me.ftl_type != 0 && MOX::ai_retreat_flag == 1 && COMBAT1::Enemy_Dissipator_Exists(side) == 0;
        if (may_leave && CMBTAI::Side_Would_Leave(side)) {
            plan.order = Siege_Is_Hopeless(side) ? e_order::LEAVE_SIEGE : e_order::LEAVE;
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
        plan.place = static_cast<e_place>(Siege_Place(ship, plan.target, plan.place));
        const int16_t range = Range_(ship, plan.target);
        const int16_t stop = plan.place == HERE ? range : std::min(range, STOP[plan.place]);
        const bool siege = Besieges(side);
        const auto fire = [&](int16_t at) {
            return s_fire{siege ? Breaks_(ship, plan.target, at) : Volley_(ship, plan.target, at), Fights_(plan.target) ? Volley_(plan.target, ship, at) : 0};
        };
        plan.here = fire(range);
        plan.there = fire(stop);
        plan.close = fire(1);
        plan.nearer = stop < range && me.movement_left > 0;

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
