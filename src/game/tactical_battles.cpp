#include "pch.h"

#include "game/tactical_battles.h"

#include "game/battle_log.h"
#include "game/game_journal.h"

#include <algorithm>
#include <vector>

namespace tacbattle {

    int16_t last_rounds = 0;
    int16_t last_retreated[2] = {0, 0};
    int32_t finish_changes = 0;
    int32_t focus_changes = 0;
    int32_t keep_range_moves = 0;
    int32_t close_range_moves = 0;
    int32_t withdrawn = 0;
    int32_t stayed = 0;
    int32_t held = 0;
    int32_t value_targets = 0;

    s_fleet Count_Warships(const int16_t* ship_idx, int16_t count) {
        s_fleet fleet;
        for (int16_t i = 0; i < count; ++i) {
            const int16_t idx = ship_idx[i];
            if (idx < 0 || idx >= MOX::NUM_SHIPS) continue;
            const s_ship_data& ship = MOX::ship[idx];
            if (ship.d.ship_type != SHIP_TYPE_COMBAT) continue;
            ++fleet.ships;
            fleet.cost += ship.d.cost;
        }
        return fleet;
    }

    s_fleet Count_Survivors(const int16_t* ship_idx, int16_t count, int16_t owner) {
        s_fleet fleet;
        for (int16_t i = 0; i < count; ++i) {
            const int16_t idx = ship_idx[i];
            if (idx < 0 || idx >= MOX::NUM_SHIPS) continue;
            const s_ship_data& ship = MOX::ship[idx];
            if (ship.d.ship_type != SHIP_TYPE_COMBAT) continue;
            if (ship.owner != owner || ship.status == 5 || ship.location == -1) continue;
            ++fleet.ships;
            fleet.cost += ship.d.cost;
        }
        return fleet;
    }

    namespace {
        constexpr int16_t FOCUS_SLOTS = 16;
        int16_t focus_target[FOCUS_SLOTS] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
        int32_t start_durability[MAX_COMBAT_SHIPS] = {};
        bool value_stay[FOCUS_SLOTS] = {};
        int16_t site_star = -1;
        int16_t site_colony = -1;
    } // namespace

    bool Scope_Allows(int32_t scope, int16_t owner, int16_t max_players) {
        if (owner < 0 || owner >= max_players) return false;
        if (scope == 1) return owner % 2 == 0;
        if (scope == 2) return owner % 2 == 1;
        return true;
    }

    bool Improved(int16_t owner) {
        return Scope_Allows(ai_tactics_scope, owner, MAX_PLAYERS);
    }

    int8_t Siege_Class(const int32_t (&damage)[3], int8_t now) {
        int8_t best = now;
        for (int8_t c = 2; c >= 0; --c) {
            if (static_cast<int64_t>(damage[c]) * 10 > static_cast<int64_t>(damage[best]) * 11) best = c;
        }
        return best;
    }

    bool Can_Finish(int32_t expected_damage, int32_t remaining_hits) {
        return expected_damage > 0 && remaining_hits > 0 && expected_damage >= remaining_hits;
    }

    int32_t Focus_Score(int32_t damage_against_side, int32_t remaining_hits, int32_t own_damage) {
        if (damage_against_side <= 0 || own_damage <= 0) return 0;
        if (remaining_hits < 1) remaining_hits = 1;
        const int64_t destroyable = own_damage < remaining_hits ? own_damage : remaining_hits;
        return (int32_t)((int64_t)damage_against_side * destroyable * 100 / remaining_hits);
    }

    int32_t Overkill_Scale(int32_t value, int32_t expected_damage, int32_t remaining_hits) {
        if (value <= 0 || remaining_hits <= 0 || expected_damage <= remaining_hits) return value;
        const int64_t scaled = (int64_t)value * remaining_hits / expected_damage;
        return scaled < 1 ? 1 : (int32_t)scaled;
    }

    int32_t Boost_Score(int32_t value, int32_t percent) {
        if (value <= 0) return value;
        const int64_t boosted = (int64_t)value * percent / 100;
        return boosted > SCORE_CAP ? (value > SCORE_CAP ? value : SCORE_CAP) : (int32_t)boosted;
    }

    int16_t Get_Focus(int16_t owner) {
        return owner >= 0 && owner < FOCUS_SLOTS ? focus_target[owner] : (int16_t)-1;
    }

    void Set_Focus(int16_t owner, int16_t target) {
        if (owner >= 0 && owner < FOCUS_SLOTS) focus_target[owner] = target;
    }

    void Reset_Focus() {
        for (int16_t i = 0; i < FOCUS_SLOTS; ++i) {
            focus_target[i] = -1;
            value_stay[i] = false;
        }
    }

    int32_t Preferred_Range(const int32_t* damage) {
        int32_t best = 0;
        for (int32_t i = 0; i < PROBE_COUNT; ++i) {
            if (damage[i] > best) best = damage[i];
        }
        if (best <= 0) return 0;
        int32_t preferred = 0;
        for (int32_t i = 0; i < PROBE_COUNT; ++i) {
            if ((int64_t)damage[i] * 100 >= (int64_t)best * KEEP_RANGE_PERCENT) preferred = PROBE_RANGES[i];
        }
        return preferred;
    }

    bool Wants_Step_Back(int32_t own_speed, int32_t enemy_speed, int32_t distance, int32_t preferred, int32_t enemy_now, int32_t enemy_at_preferred) {
        return own_speed > enemy_speed && preferred > 0 && distance < preferred && enemy_now > enemy_at_preferred;
    }

    bool Wants_Close_Range(int32_t movement_class, int32_t own_now, int32_t distance, int32_t preferred) {
        return movement_class == 2 && preferred > 0 && own_now <= 0 && distance > preferred;
    }

    void Reset_Counters() {
        finish_changes = 0;
        focus_changes = 0;
        keep_range_moves = 0;
        close_range_moves = 0;
        withdrawn = 0;
        stayed = 0;
        held = 0;
        value_targets = 0;
    }

    bool Improvement_Counters_On() {
        return ai_focus_fire || ai_keep_range || ai_withdraw_damaged || ai_value_retreat;
    }

    int Format_Battle_Line(char* buffer, size_t size, const s_battle_line& line) {
        int base = snprintf(buffer, size,
            "battle: stardate %d, star %d, attacker %d (%d ships, cost %d) vs defender %d (%d ships, cost %d), "
            "colony %d, mode %s, result %d, attacker left %d ships (cost %d), defender left %d ships (cost %d), "
            "attacker retreated %d, defender retreated %d, rounds %d",
            (int)line.stardate, (int)line.star,
            (int)line.attacker, (int)line.attacker_before.ships, (int)line.attacker_before.cost,
            (int)line.defender, (int)line.defender_before.ships, (int)line.defender_before.cost,
            (int)line.colony, line.tactical ? "tactical" : "strategic", (int)line.result,
            (int)line.attacker_left.ships, (int)line.attacker_left.cost,
            (int)line.defender_left.ships, (int)line.defender_left.cost,
            (int)line.attacker_retreated, (int)line.defender_retreated, (int)line.rounds);
        if (base >= 0 && (size_t)base < size && (line.attacker_strength > 0 || line.defender_strength > 0)) {
            const int more = snprintf(buffer + base, size - (size_t)base, ", strength %lld vs %lld",
                (long long)line.attacker_strength, (long long)line.defender_strength);
            if (more > 0) base += more;
        }
        if (!line.improved || base < 0 || (size_t)base >= size) return base;
        const int extra = snprintf(buffer + base, size - (size_t)base,
            ", improved: finish %d, focus %d, keep-range %d, close-range %d, withdrawn %d, stayed %d, held %d, value-target %d",
            (int)line.finish_changes, (int)line.focus_changes, (int)line.keep_range_moves, (int)line.close_range_moves,
            (int)line.withdrawn, (int)line.stayed, (int)line.held, (int)line.value_targets);
        return extra < 0 ? base : base + extra;
    }

    bool Ratio_Role_Allows(int32_t role_setting, bool side_is_attacker) {
        return role_setting == 0 || (role_setting == 1 && !side_is_attacker) || (role_setting == 2 && side_is_attacker);
    }

    bool Needs_Design_Combat_Speed(bool headless_battle, int16_t owner, int16_t max_players, int32_t design_speed,
        bool has_drive) {
        return headless_battle && owner >= 0 && owner < max_players && design_speed == 0 && has_drive;
    }

    bool Should_Withdraw(int32_t start_durability, int32_t current_durability, bool others_staying) {
        return start_durability > 0 && others_staying &&
               (int64_t)current_durability * 100 < (int64_t)start_durability * WITHDRAW_PERCENT;
    }

    int32_t Current_Durability(int16_t combat_idx) {
        const s_combat_data& ship = MOX::combat_data[combat_idx];
        return (int32_t)ship.armor_remaining + ship.structure_max - ship.structure_damage;
    }

    int32_t Start_Durability(int16_t combat_idx) {
        return combat_idx >= 0 && combat_idx < MAX_COMBAT_SHIPS ? start_durability[combat_idx] : 0;
    }

    void Record_Start_Durability() {
        for (int16_t i = 0; i < MAX_COMBAT_SHIPS; ++i) start_durability[i] = 0;
        for (int16_t i = 1; i < MOX::combat_total_ship_count && i < MAX_COMBAT_SHIPS; ++i) {
            if (MOX::combat_data[i].ship_idx == -1) continue;
            const int32_t durability = Current_Durability(i);
            start_durability[i] = durability > 0 ? durability : 0;
        }
    }

    bool Wants_Withdraw(int16_t combat_idx) {
        const int32_t start = Start_Durability(combat_idx);
        if (start <= 0) return false;
        const s_combat_data& self = MOX::combat_data[combat_idx];
        if (self.unit_status != 0 || self.is_captured != 0 || self.is_retreating != 0) return false;
        bool others_staying = false;
        for (int16_t i = 1; i < MOX::combat_total_ship_count && !others_staying; ++i) {
            if (i == combat_idx) continue;
            const s_combat_data& other = MOX::combat_data[i];
            if (other.ship_idx == -1 || other.owner != self.owner) continue;
            if (other.unit_status != 0 || other.is_captured != 0 || other.is_retreating != 0) continue;
            if (Current_Durability(i) <= 0) continue;
            others_staying = true;
        }
        return Should_Withdraw(start, Current_Durability(combat_idx), others_staying);
    }

    int32_t Ship_Value(int32_t cost, int32_t crew_quality) {
        if (cost <= 0) return 0;
        const int32_t quality = crew_quality < 0 ? 0 : (crew_quality > 4 ? 4 : crew_quality);
        return (int32_t)((int64_t)cost * (100 + (int64_t)VETERAN_PERCENT * quality) / 100);
    }

    int32_t Combat_Ship_Value(int16_t combat_idx) {
        if (combat_idx <= 0 || combat_idx >= MOX::combat_total_ship_count) return 0;
        const s_combat_data& slot = MOX::combat_data[combat_idx];
        if (slot.ship_idx < 0 || slot.ship_idx >= MOX::NUM_SHIPS) return 0;
        return Ship_Value(MOX::ship[slot.ship_idx].d.cost, slot.crew_quality);
    }

    int32_t Value_Density(int32_t value, int32_t durability) {
        if (value <= 0) return 0;
        const int64_t density = (int64_t)value * 1000 / (durability < 1 ? 1 : durability);
        return density > INT32_MAX ? INT32_MAX : (int32_t)density;
    }

    s_sim_result Simulate_Battle(const s_sim_ship* ships, int32_t count, const int32_t* damage, int32_t rounds) {
        s_sim_result result;
        if (count <= 0) return result;
        std::vector<int32_t> remaining(count);
        std::vector<int32_t> pending(count);
        std::vector<int32_t> charged(count, 0);   // value already counted as damage
        std::vector<char> alive(count);
        for (int32_t i = 0; i < count; ++i) {
            remaining[i] = ships[i].durability;
            alive[i] = ships[i].durability > 0;
            if (ships[i].side == 1 && !ships[i].planet && ships[i].durability > 0) {
                result.enemy_hits_start += ships[i].durability;
            }
        }
        for (int32_t round = 0; round < rounds; ++round) {
            std::fill(pending.begin(), pending.end(), 0);
            bool any = false;
            for (int32_t i = 0; i < count; ++i) {
                if (!alive[i]) continue;
                int32_t best = -1;
                int64_t best_score = -1;
                int32_t best_damage = 0;
                for (int32_t j = 0; j < count; ++j) {
                    if (!alive[j] || ships[j].side == ships[i].side) continue;
                    const int32_t raw = damage[(size_t)i * count + j];
                    const int32_t capped = raw < remaining[j] ? raw : remaining[j];
                    if (capped <= 0) continue;
                    const int64_t score = ships[i].side == 0
                        ? (int64_t)capped * ships[j].value / (remaining[j] < 1 ? 1 : remaining[j])
                        : capped;
                    if (best < 0 || score > best_score || (score == best_score && capped > best_damage)) {
                        best = j;
                        best_score = score;
                        best_damage = capped;
                    }
                }
                if (best >= 0) {
                    pending[best] += best_damage;
                    any = true;
                }
            }
            if (!any) break;
            for (int32_t j = 0; j < count; ++j) {
                if (!alive[j] || pending[j] <= 0) continue;
                const int32_t taken = pending[j] < remaining[j] ? pending[j] : remaining[j];
                remaining[j] -= pending[j];
                if (ships[j].side == 1 && !ships[j].planet) result.enemy_hits_taken += taken;
                // Damage is value lost in proportion to the hits lost; a destroyed fighter's whole value.
                int32_t share = remaining[j] <= 0 ? ships[j].value - charged[j]
                    : (int32_t)((int64_t)ships[j].value * (ships[j].durability - remaining[j]) / ships[j].durability) - charged[j];
                if (share < 0) share = 0;
                charged[j] += share;
                if (ships[j].side == 0) result.own_damaged += share;
                else result.enemy_damaged += share;
                if (remaining[j] <= 0) {
                    alive[j] = 0;
                    if (ships[j].side == 0) result.own_lost += ships[j].value;
                    else result.enemy_lost += ships[j].value;
                }
            }
        }
        for (int32_t i = 0; i < count; ++i) {
            if (!alive[i] || ships[i].planet) continue;
            if (ships[i].side == 0) ++result.own_alive;
            else ++result.enemy_alive;
        }
        return result;
    }

    int32_t Colony_Saved(const s_sim_result& result, int32_t colony_value, bool enemy_transports) {
        if (colony_value <= 0) return 0;
        const int64_t exposed = (int64_t)colony_value * (enemy_transports ? 100 : COLONY_EXPOSED_PERCENT) / 100;
        if (result.own_alive > 0) return (int32_t)exposed;
        if (result.enemy_hits_start <= 0) return 0;
        return (int32_t)(exposed * result.enemy_hits_taken / result.enemy_hits_start);
    }

    int32_t Value_Decision(const s_sim_result& result, int32_t colony_value, bool enemy_transports,
        bool warships_elsewhere) {
        const int64_t colony = Colony_Saved(result, colony_value, enemy_transports);
        const int64_t gain = (int64_t)result.enemy_damaged + colony;
        if (gain <= 0 || gain * 100 < (int64_t)result.own_damaged * EXCHANGE_PERCENT) return STAY_NO;
        if (colony_value <= 0 && !warships_elsewhere) return STAY_NO;   // the last fleet leaves as before
        return (int64_t)result.enemy_damaged * 100 >= (int64_t)result.own_damaged * EXCHANGE_PERCENT && result.enemy_damaged > 0
            ? STAY_TRADE : STAY_HOLD;
    }

    void Record_Battle_Site(int16_t star_idx, int16_t colony_idx) {
        site_star = star_idx;
        site_colony = colony_idx;
    }

    bool Defends_Populated_Colony(int16_t owner) {
        if (site_colony < 0 || site_colony >= MOX::NUM_COLONIES) return false;
        const s_colony& colony = MOX::colony[site_colony];
        return colony.owner == owner && colony.n_pops > 0;
    }

    int32_t Colony_Value(int16_t owner) {
        if (!Defends_Populated_Colony(owner)) return 0;
        return (int32_t)MOX::colony[site_colony].n_pops * ai_value_colony_pop;
    }

    bool Enemy_Transports_Here(int16_t owner) {
        if (site_star < 0) return false;
        for (int16_t i = 0; i < MOX::NUM_SHIPS; ++i) {
            const s_ship_data& ship = MOX::ship[i];
            if (ship.owner != owner && ship.d.ship_type == SHIP_TYPE_TRANSPORT && ship.status == 0 &&
                ship.location == site_star) {
                return true;
            }
        }
        return false;
    }

    bool Warships_Elsewhere(int16_t owner) {
        for (int16_t i = 0; i < MOX::NUM_SHIPS; ++i) {
            const s_ship_data& ship = MOX::ship[i];
            if (ship.owner != owner || ship.d.ship_type != SHIP_TYPE_COMBAT || (ship.status != 0 && ship.status != 1)) {
                continue;
            }
            bool in_battle = false;
            for (int16_t c = 1; c < MOX::combat_total_ship_count && !in_battle; ++c) {
                in_battle = MOX::combat_data[c].ship_idx == i;
            }
            if (!in_battle) return true;
        }
        return false;
    }

    bool Get_Value_Stay(int16_t owner) {
        return owner >= 0 && owner < FOCUS_SLOTS && value_stay[owner];
    }

    void Set_Value_Stay(int16_t owner, bool stay) {
        if (owner >= 0 && owner < FOCUS_SLOTS) value_stay[owner] = stay;
    }

    void Log_Battle(const s_battle_line& line) {
        char text[512];
        Format_Battle_Line(text, sizeof(text), line);
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "%s", text);
        battle_log::Battle_Over(line.rounds > COMBAT1::max_combat_turns);
        if (game_journal::mode != game_journal::OFF) {
            game_journal::s_battle battle;
            battle.stardate = line.stardate;
            battle.star = line.star;
            battle.colony = line.colony;
            battle.side[0] = line.attacker;
            battle.side[1] = line.defender;
            battle.ships[0] = line.attacker_before.ships;
            battle.ships[1] = line.defender_before.ships;
            battle.left[0] = line.attacker_left.ships;
            battle.left[1] = line.defender_left.ships;
            battle.retreated[0] = line.attacker_retreated;
            battle.retreated[1] = line.defender_retreated;
            battle.cost[0] = line.attacker_before.cost;
            battle.cost[1] = line.defender_before.cost;
            battle.tactical = line.tactical;
            battle.rounds = line.rounds;
            battle.won = line.result > 0;
            game_journal::Battle(battle);
        }
    }

} // namespace tacbattle
