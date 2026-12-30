#include "pch.h"

#include "game/battle_log.h"

#include "game/tactical_battles.h"
#include "game/techdata.h"

#include <SDL3/SDL_log.h>

namespace battle_log {

    namespace {
        std::vector<std::string> g_lines;

        int32_t Hits_(int16_t i) {
            if (i == 0) return CMBTAI::Get_Total_Hits(0);
            return MOX::combat_data[i].unit_status == 0 ? std::max(0, tacbattle::Current_Durability(i)) + MOX::combat_data[i].shield_current_hits : 0;
        }

        std::string Unit_(int16_t i) {
            if (i < 0) return "nobody";
            if (i == 0) return "0 (planet)";
            const char* const name = MOX::combat_data[i].name;
            return std::to_string(i) + " (" + std::string(name, strnlen(name, sizeof(MOX::combat_data[i].name))) + ")";
        }

        std::string Points_(int32_t percent) {
            const std::string cents = std::to_string(std::abs(percent) % 100);
            return (percent < 0 ? "-" : "") + std::to_string(std::abs(percent) / 100) + (cents.size() < 2 ? ".0" : ".") + cents;
        }

        // Why a weapon did not fire at the target, in the order the engine asks (CMBTAI::Can_Fire_At_Now).
        const char* Silent_(int16_t ship, int16_t w, int16_t target) {
            const s_combat_weapon_slot& slot = MOX::combat_data[ship].weapons[w];
            const bool torpedo = TECHDATA::weapons[slot.weapon_id].type == WEAPON_TYPE_TORPEDO;
            if (!torpedo && slot.ammo == 0) return "empty";
            if (torpedo && slot.ammo != 0) return "loading";
            if (COMBAT1::Weapon_Is_On(ship, w) == 0) return "off";
            if (slot.shots_left == 0) return "no shot left";
            if (target < 0) return "no target";
            if ((CMBTDRW1::Get_Weapon_Arc(CMBTDRW1::Relative_Bearing(ship, target)) & slot.arc) == 0) return "not in its arc";
            if (CMBTFIRE::Weapon_In_Range(w, ship, target, 0, 0) == 0) return "out of range";
            if (CMBTAI::Expected_Weapon_Damage(ship, w, target, TARGET_TYPE_SHIP, std::max<int16_t>(1, CMBTAI::Range_To_Ship(ship, target))) <= 0) return "no damage";
            return "held";
        }
    } // namespace

    void Side(int16_t player, const battle_plan::s_balance& balance, bool leaves, bool hopeless) {
        if (level == NOTHING) return;
        const battle_plan::s_weakest weakest = battle_plan::Weakest(player);
        g_lines.push_back("decision: stardate " + std::to_string(MOX::stardate) + " round " + std::to_string(balance.round) + " side " + std::to_string(player) +
            (balance.attacks ? " attacks: " : " defends: ") + (leaves ? hopeless ? "leaves, nothing can be brought down" : "leaves, too strong" : "stays") +
            "; deals " + std::to_string(balance.own_damage) + " of " + std::to_string(balance.enemy_hits) + ", takes " + std::to_string(balance.enemy_damage) +
            " of " + std::to_string(balance.own_hits) + (battle_plan::Besieges(player) ? "; siege" : "") + (!balance.attacks && battle_plan::Attacker_Is_Harmless() ? "; safe even at point blank" : "") + "; wears down " + Unit_(weakest.target) + " by " +
            Points_(weakest.net) + " a round of " + std::to_string(weakest.hits) + (battle_plan::In_Time(player, weakest) ? ", in time" : "") + (battle_plan::In_Vain(player) ? ", in vain" : ""));
    }

    void Battle_Over(bool out_of_rounds) {
        if (level == ALL || (level == STUCK && out_of_rounds)) {
            for (const std::string& line : g_lines) SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "%s", line.c_str());
        }
        g_lines.clear();
    }

    const std::vector<std::string>& Kept() {
        return g_lines;
    }

    s_turn::s_turn(int16_t ship) : ship_(ship), on_(level != NOTHING) {
        if (!on_) return;
        const s_combat_data& me = MOX::combat_data[ship];
        x_ = static_cast<int32_t>(me.x);
        y_ = static_cast<int32_t>(me.y);
        for (size_t w = 0; w < slots_.size(); ++w) slots_[w] = {me.weapons[w].shots_left, me.weapons[w].ammo};
        for (int16_t i = 0; i < MOX::combat_total_ship_count; ++i) hits_.push_back(Hits_(i));
    }

    void s_turn::Aims(int16_t chosen, int16_t target) {
        chosen_ = chosen;
        target_ = target;
    }

    void s_turn::Fires(int16_t slot, int16_t target) {
        if (!on_ || slot < 0 || slot >= static_cast<int16_t>(at_.size())) return;
        std::string& at = at_[static_cast<size_t>(slot)];
        const std::string whom = target == A_MISSILE ? "a missile" : std::to_string(target);
        if (at.empty()) at = " at " + whom;
        else if (!at.ends_with(" " + whom)) at += ", " + whom;
    }

    s_turn::~s_turn() {
        if (!on_) return;
        const s_combat_data& me = MOX::combat_data[ship_];
        std::string line = "decision: stardate " + std::to_string(MOX::stardate) + " round " + std::to_string(MOX::combat_turn) + " side " + std::to_string(me.owner) +
            " ship " + Unit_(ship_) + " goes for ";
        line += Unit_(target_);
        if (chosen_ != target_) line += " instead of " + Unit_(chosen_);
        if (target_ > 0) {
            const s_combat_data& other = MOX::combat_data[target_];
            line += ", its shield " + std::to_string(other.shield_current_hits) + " (arcs of " + std::to_string(other.shield_arc_max) + ", " +
                std::to_string(battle_plan::Shield_Returns(target_)) + " back a round), mends " + std::to_string(battle_plan::Repairs(target_)) + ", a round of this ship does " + Points_(battle_plan::Breaks(ship_, target_)) + ", of the side " +
                std::to_string(battle_plan::Side_Breaks(me.owner, target_));
        }
        if (target_ >= 0) line += ", " + std::to_string(CMBTAI::Range_To_Ship_Squares(ship_, target_)) + " squares";
        if (target_ > 0 && battle_plan::Nothing_To_Fear(ship_)) {
            const auto [here, near] = battle_plan::Breaks_Here_And_Near(ship_, target_);
            line += " (nothing to fear: does " + Points_(here) + " from here, " + Points_(near) + " at point blank)";
        }
        const int8_t stance = me.owner >= 0 && me.owner < MAX_PLAYERS ? MOX::player_mode[me.owner] : int8_t{0};
        line += ", stance " + std::to_string(stance);
        const int32_t x = static_cast<int32_t>(me.x), y = static_cast<int32_t>(me.y);
        if (x == x_ && y == y_) line += ", stays at " + std::to_string(x) + "," + std::to_string(y);
        else line += ", moves " + std::to_string(x_) + "," + std::to_string(y_) + " to " + std::to_string(x) + "," + std::to_string(y);
        line += " (speed " + std::to_string(me.current_speed) + ", left " + std::to_string(me.movement_left) + ")";
        if (me.is_retreating != 0) line += ", retreats";
        for (int16_t w = 0; w < static_cast<int16_t>(slots_.size()); ++w) {
            const s_combat_weapon_slot& slot = me.weapons[w];
            if (slot.weapon_id <= WEAPON_NO_WEAPONS) continue;
            line += "; " + std::string(TECHDATA::weapons[slot.weapon_id].name) + " x" + std::to_string(slot.count) + ": ";
            const int32_t fired = slots_[w].shots - slot.shots_left;
            if (fired > 0) line += "fired " + std::to_string(fired) + at_[static_cast<size_t>(w)];
            if (fired <= 0 || slot.shots_left > 0) line += std::string(fired > 0 ? ", " : "") + Silent_(ship_, w, target_);
        }
        for (size_t i = 0; i < hits_.size() && i < static_cast<size_t>(MOX::combat_total_ship_count); ++i) {
            const int32_t now = Hits_(static_cast<int16_t>(i));
            if (now != hits_[i]) line += "; hits of " + Unit_(static_cast<int16_t>(i)) + " " + std::to_string(hits_[i]) + " to " + std::to_string(now);
        }
        if (target_ >= 0 && static_cast<size_t>(target_) < hits_.size() && Hits_(target_) == hits_[target_]) line += "; the target keeps its " + std::to_string(hits_[target_]);
        g_lines.push_back(std::move(line));
    }

} // namespace battle_log
