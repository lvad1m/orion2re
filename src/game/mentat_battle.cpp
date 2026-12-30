#include "pch.h"

#include "game/mentat_battle.h"

namespace mentat {

    namespace {
        constexpr int32_t LATE = 20;  // rounds left

        // What a side takes off the other in a round, percent of what the other has left.
        std::string Share_(int32_t damage, int32_t hits) {
            return std::to_string(hits <= 0 ? 100 : std::min(100, static_cast<int32_t>((static_cast<int64_t>(damage) * 100 + hits / 2) / hits)));
        }

        std::string Name_(const battle_plan::s_plan& plan) {
            if (plan.target != 0) return plan.target_name;
            return plan.colony >= 0 && plan.colony < MOX::NUM_COLONIES ? Planet_Name(MOX::colony[plan.colony].planet) : std::string();
        }

        s_text Place_(const battle_plan::s_plan& plan) {
            const bool close = plan.place == battle_plan::CLOSE;
            if (plan.nearer) {
                if (plan.there.own > plan.here.own) {
                    return {close ? plan.safe_near ? "mentat.battle.near_close_safe" : "mentat.battle.near_close" : "mentat.battle.near_middle",
                        {{"there", std::to_string(plan.there.own)}, {"here", std::to_string(plan.here.own)}}};
                }
                return {close ? "mentat.battle.near_close_plain" : "mentat.battle.near_middle_plain", {}};
            }
            // It stands where it should, though it could go nearer: why not?
            if (plan.place != battle_plan::HERE) return {};
            if (plan.close.theirs > plan.here.theirs) {
                return {"mentat.battle.stay", {{"near", std::to_string(plan.close.own)}, {"here", std::to_string(plan.here.own)},
                    {"near_theirs", std::to_string(plan.close.theirs)}, {"here_theirs", std::to_string(plan.here.theirs)}}};
            }
            // A planet never comes nearer: it is the reach that counts, and without it there is no reason to name.
            if (plan.target == 0) return plan.here.own > 0 && plan.here.own >= plan.close.own ? s_text{"mentat.battle.stay_planet", {}} : s_text{};
            return {"mentat.battle.stay_plain", {}};
        }
    } // namespace

    std::vector<s_text> Battle_Lines(const battle_plan::s_plan& plan) {
        using battle_plan::e_order;
        std::vector<s_text> lines;
        if (plan.order == e_order::NONE) return lines;
        const battle_plan::s_balance& sides = plan.balance;
        const std::string own = Share_(sides.own_damage, sides.enemy_hits);
        const std::string theirs = Share_(sides.enemy_damage, sides.own_hits);
        const std::string chance = std::to_string(std::clamp(battle_plan::Win_Chance(sides), 1, 99));
        if (plan.order == e_order::LEAVE_SIEGE || plan.order == e_order::LEAVE_VAIN) {
            lines.push_back({plan.order == e_order::LEAVE_SIEGE ? "mentat.battle.leave_siege" : "mentat.battle.leave_vain", {{"left", std::to_string(plan.rounds_left)}}});
            return lines;
        }
        lines.push_back({plan.order == e_order::LEAVE ? "mentat.battle.leave" : "mentat.battle.chance", {{"chance", chance}, {"own", own}, {"theirs", theirs}}});
        if (plan.order == e_order::LEAVE) return lines;
        if (plan.vain_seen) lines.push_back({sides.attacks ? "mentat.battle.vain" : "mentat.battle.vain_defence", {}});
        // Late in a battle the time weighs more than the ships: that is what the chance above then says.
        if (plan.rounds_left > 0 && plan.rounds_left <= LATE) {
            lines.push_back({sides.attacks ? "mentat.battle.clock" : "mentat.battle.clock_defence", {{"left", std::to_string(plan.rounds_left)}}});
        }
        if (plan.order == e_order::LEAVE_EMPTY || plan.order == e_order::LEAVE_DAMAGED) {
            lines.push_back({plan.order == e_order::LEAVE_EMPTY ? "mentat.battle.leave_empty" : "mentat.battle.leave_damaged", {{"ship", plan.ship}}});
            return lines;
        }
        if (plan.can_shoot || plan.nearer) {
            const std::string target = Name_(plan);
            const int32_t does = std::max(plan.here.own, plan.there.own);
            if (plan.target != 0 && does >= plan.hits) {
                lines.push_back({"mentat.battle.target_finish", {{"target", target}, {"squares", std::to_string(plan.squares)},
                    {"does", std::to_string(does)}, {"hits", std::to_string(plan.hits)}}});
            } else if (plan.wears > 0) {
                lines.push_back({"mentat.battle.target_wear", {{"target", target}, {"squares", std::to_string(plan.squares)},
                    {"net", std::to_string(plan.wears)}, {"hits", std::to_string(plan.hits)}}});
            } else {
                lines.push_back({plan.target == 0 ? "mentat.battle.target_planet" : "mentat.battle.target", {{"target", target},
                    {"squares", std::to_string(plan.squares)}, {"theirs", std::to_string(plan.there.theirs)}, {"hits", std::to_string(plan.hits)}}});
            }
            const s_text place = Place_(plan);
            if (!place.key.empty()) lines.push_back(place);
        } else {
            lines.push_back({"mentat.battle.done", {}});
        }
        return lines;
    }

} // namespace mentat
