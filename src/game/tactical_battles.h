#pragma once

#include <cstddef>
#include <cstdint>

// Battles between computers fought in tactical combat, and the battle line of the log
// (docs/LocalLLM/tactical.md section 2, piece tac1). Since the original, a battle between two
// computers is always settled by the strategic formula (combfind.cpp Russ_Combat) and the
// tactical AI (cmbtai.cpp) plays only against a human, so no bench has ever measured it. With
// ai_tactical_battles on, in a game with no human at all (benches), such a battle is fought in
// tactical combat by the computers' own tactical AI in the original's super-fast auto mode (no
// animations, the mode of a human's super-fast Auto), with nothing shown, waited for or polled
// (timer::headless): a 400-turn bench game with 129 tactical battles takes about 30 s. The
// super-fast mode skips the effects code, which draws from game_random too, so the draws are
// those of a super-fast battle, not of a watched one; the same seed still gives the same
// battles. Off by default; nothing here draws from game_random or changes state. The battle
// line is written for every battle.
namespace tacbattle {

    extern bool ai_tactical_battles;   // combat ai_tactical_battles
    extern bool ai_focus_fire;         // combat ai_focus_fire
    extern bool ai_keep_range;         // combat ai_keep_range
    extern bool ai_withdraw_damaged;   // combat ai_withdraw_damaged
    extern bool ai_value_retreat;      // combat ai_value_retreat
    extern bool ai_siege;              // combat ai_siege
    extern bool ai_wear_down;          // combat ai_wear_down
    extern int32_t ai_value_colony_pop;  // combat ai_value_colony_pop: value of one population unit (1000)
    extern int32_t ai_tactics_scope;   // combat ai_tactics_scope: 0 = all, 1 = even players, 2 = odd players
    extern int32_t ai_retreat_ratio;   // combat ai_retreat_ratio: the original 1 to 5 by default
    extern int32_t ai_retreat_ratio_role;  // combat ai_retreat_ratio_role: 0 both, 1 defender, 2 attacker

    // Whether the retreat ratio setting applies to a side in this role (pure).
    bool Ratio_Role_Allows(int32_t role_setting, bool side_is_attacker);

    // The warships of one side: how many, and the sum of their design costs.
    struct s_fleet {
        int32_t ships = 0;
        int32_t cost = 0;
    };

    // Filled by the tactical combat at its end (combinit.cpp Tactical_Combat), read by the battle
    // line of Russ_Combat; Russ_Combat clears them before every battle. Index 0 is the attacker's
    // side, 1 the defender's.
    extern int16_t last_rounds;
    extern int16_t last_retreated[2];

    // The warships (design type combat, not freighters, outposts or colony ships) among the ships
    // `ship_idx[0..count)` of the ship table, with the sum of s_ship_design::cost.
    s_fleet Count_Warships(const int16_t* ship_idx, int16_t count);
    // The same, only the ships still in the ship table and still owned by `owner` (not retired,
    // not captured); a retreating ship is still counted.
    s_fleet Count_Survivors(const int16_t* ship_idx, int16_t count, int16_t owner);

    struct s_battle_line {
        int32_t stardate = 0;
        int32_t star = 0;
        int32_t attacker = 0;
        s_fleet attacker_before;
        int32_t defender = 0;
        s_fleet defender_before;
        int64_t attacker_strength = 0;  // as the computer weighs them against the other side (AIPOWER); 0: not taken, not written
        int64_t defender_strength = 0;
        int32_t colony = -1;
        bool tactical = false;
        int32_t result = 0;
        s_fleet attacker_left;
        s_fleet defender_left;
        int32_t attacker_retreated = 0;
        int32_t defender_retreated = 0;
        int32_t rounds = 0;
        // Written only when an improvement setting is on (Improvement_Counters_On): how often the
        // finish bonus / the focus bonus changed a ship's chosen target, and the step-back and
        // close-to-range moves made.
        bool improved = false;
        int32_t finish_changes = 0;
        int32_t focus_changes = 0;
        int32_t keep_range_moves = 0;
        int32_t close_range_moves = 0;
        int32_t withdrawn = 0;
        int32_t stayed = 0;
        int32_t held = 0;
        int32_t value_targets = 0;
    };

    // The text of the log line (without a trailing newline); returns what snprintf returns.
    int Format_Battle_Line(char* buffer, size_t size, const s_battle_line& line);
    // Writes the line to the log.
    void Log_Battle(const s_battle_line& line);

    // ---- Tactical AI improvements (piece tac2) ----

    // Whether the tactical AI improvements apply to the ships of `owner`: never to monsters and the
    // Antarans (owner outside the players), otherwise by the scope setting and the owner's parity.
    bool Improved(int16_t owner);
    // The same decision for a given scope and player count (pure, for tests).
    bool Scope_Allows(int32_t scope, int16_t owner, int16_t max_players);

    // Focus fire, the firing choice only. Multipliers of the target score (programmer's choice, tuned later).
    // Percent bonuses (focus fire v2, 30.11.2026; v1 had x4 and x3 and gained nothing on bench tacf).
    constexpr int32_t FINISH_PERCENT = 150;  // a ship this shot can finish (after Overkill_Scale)
    constexpr int32_t FOCUS_PERCENT = 200;   // the side's focus target
    constexpr int32_t SCORE_CAP = 60000;   // the cap the AI already uses for its boosted targets

    // The shot finishes the target: expected damage at the current range reaches its remaining hits.
    bool Can_Finish(int32_t expected_damage, int32_t remaining_hits);

    // A ship before a planet, by its movement class (CMBTAI::Combat_Ship_Class: 0 close, 1 middle, 2 as it stands): the class in which its
    // loaded weapons do the most, `now` unless another does more than a tenth more. damage[class]. A planet never comes nearer, so there
    // is nothing to wait for (docs/LocalLLM/tactical.md 5b, formula 5).
    int8_t Siege_Class(const int32_t (&damage)[3], int8_t now);
    // The side focus score: the target's threat (its expected damage against the side) times the share of its
    // remaining hits the shooter can destroy (own_damage capped at the hits), in percent of that threat.
    int32_t Focus_Score(int32_t damage_against_side, int32_t remaining_hits, int32_t own_damage);
    // No credit for overkill: a positive score of a target the shot more than destroys is scaled by
    // remaining_hits / expected_damage (at least 1).
    int32_t Overkill_Scale(int32_t value, int32_t expected_damage, int32_t remaining_hits);
    // Multiplies a positive target score by `percent` / 100, capped; zero and negative scores are untouched.
    int32_t Boost_Score(int32_t value, int32_t percent);

    // The focus target (combat ship index) of each side, by owner; -1 = none. Reset at the start of
    // every combat turn, where CMBTAI::fleet_target is reset.
    int16_t Get_Focus(int16_t owner);
    void Set_Focus(int16_t owner, int16_t target);
    void Reset_Focus();

    // ---- Keep range (piece tac3) ----

    // The ranges at which a ship's expected damage against its target is probed, in weapon range units
    // (CMBTAI::Range_To_Ship = (squares + 2) / 3, the unit of Expected_Weapon_Damage and Weapon_In_Range).
    // Movement distances (special::Range on the combat grid) are squares, three to a range unit. Every
    // distance and range below is in range units.
    constexpr int32_t PROBE_COUNT = 5;
    constexpr int32_t PROBE_RANGES[PROBE_COUNT] = {1, 3, 5, 8, 12};
    // A range is "good enough" when the ship's damage there is at least this share of its best over the probes.
    constexpr int32_t KEEP_RANGE_PERCENT = 75;

    // The largest probe range whose damage (damage[i] at PROBE_RANGES[i]) is at least KEEP_RANGE_PERCENT of
    // the best; 0 when there is no damage at all (no preference).
    int32_t Preferred_Range(const int32_t* damage);
    // Step back: the target is closer than the preferred range and does more damage to this ship there
    // than at the preferred range (it gains from closeness). Only from an enemy the ship outruns: one that is no slower
    // is there again in its own turn, so running costs the ship its fire and saves it nothing (tactical.md 5b, formula 8).
    bool Wants_Step_Back(int32_t own_speed, int32_t enemy_speed, int32_t distance, int32_t preferred, int32_t enemy_now, int32_t enemy_at_preferred);
    // Close to range: a long-range ship (movement class 2) that cannot hit the target from where it is
    // and is farther than the preferred range.
    bool Wants_Close_Range(int32_t movement_class, int32_t own_now, int32_t distance, int32_t preferred);

    // Per-battle counters of the improvements, reset with the other battle counters in Russ_Combat.
    extern int32_t finish_changes;
    extern int32_t focus_changes;
    extern int32_t keep_range_moves;
    extern int32_t close_range_moves;
    extern int32_t withdrawn;
    extern int32_t stayed;         // combat turns a side stayed on the trade rule (piece tac5)
    extern int32_t held;           // combat turns a side stayed to hold the orbit
    extern int32_t value_targets;  // target changes by the value rule
    void Reset_Counters();
    // Whether an improvement setting is on, so the battle line carries the counters.
    bool Improvement_Counters_On();

    // ---- Withdraw a damaged ship (piece tac4) ----

    // A ship leaves the battle alone when what is left of its durability (armor + structure before it
    // dies) is below this share of what it had at the start of the battle (programmer's choice, tuned later).
    constexpr int32_t WITHDRAW_PERCENT = 30;

    // The rule on numbers: the start durability was recorded (> 0), the ship is below the share, and its side
    // keeps another ship in the fight (the last ship of a side does not leave on this rule).
    bool Should_Withdraw(int32_t start_durability, int32_t current_durability, bool others_staying);

    // ---- Combat speed of strategic designs (fix of tac1) ----

    // A strategic-combat game designs its ships without a combat speed (INITSHIP::Auto_Strategic_Design_Ship
    // never sets it), and the original never fights a tactical battle there. In a battle between computers
    // nobody watches (timer::headless, only with combat ai_tactical_battles) a player's ship with a drive and
    // design speed 0 gets the speed its design would have in a tactical game (combat_lifecycle.cpp).
    bool Needs_Design_Combat_Speed(bool headless_battle, int16_t owner, int16_t max_players, int32_t design_speed,
        bool has_drive);

    // Records the durability (armor_remaining + structure_max - structure_damage) of every combat ship of the
    // tactical battle (MOX::combat_data), once combinit has set the ships up; clears the record of the rest.
    void Record_Start_Durability();
    // The durability of a combat slot now; the recorded start of a slot (0 = not recorded).
    int32_t Current_Durability(int16_t combat_idx);
    int32_t Start_Durability(int16_t combat_idx);
    // Whether the ship in the combat slot should leave now: the rule above on the game state (the engine's
    // own guards - a working drive, no enemy Dissipator, a player's ship - are the caller's).
    bool Wants_Withdraw(int16_t combat_idx);

    // ---- Fight or leave by value (piece tac5) ----

    // Programmer's choices, tuned later on the big bench.
    constexpr int32_t VETERAN_PERCENT = 25;        // value of a ship grows by this per crew quality step (0..4)
    constexpr int32_t SIM_ROUNDS = 10;             // rounds of the forward estimate
    constexpr int32_t EXCHANGE_PERCENT = 100;      // stay when enemy value lost >= own value lost x this / 100
    constexpr int32_t VALUE_TARGET_PERCENT = 150;  // bonus of the target with the most value per durability
    constexpr int32_t COLONY_EXPOSED_PERCENT = 50; // share of it a retreat exposes when no enemy transports wait

    // Design cost x (100 + VETERAN_PERCENT x crew_quality) / 100; the quality is clamped to 0..4.
    int32_t Ship_Value(int32_t cost, int32_t crew_quality);
    // The value of a combat slot (0 for the planet and for a slot with no ship of the ship table).
    int32_t Combat_Ship_Value(int16_t combat_idx);
    // Value per durability, scaled by 1000 (the order of targets "expensive for their hits").
    int32_t Value_Density(int32_t value, int32_t durability);

    // One fighter of the forward estimate: side 0 is the side deciding, side 1 the enemy.
    struct s_sim_ship {
        int32_t side = 0;
        bool planet = false;   // the colony's defenses: value 0, not counted among the ships alive
        int32_t value = 0;
        int32_t durability = 0;
    };
    struct s_sim_result {
        int32_t own_lost = 0;      // value of side 0 destroyed
        int32_t enemy_lost = 0;    // value of side 1 destroyed
        int32_t own_alive = 0;     // ships (not planets) of side 0 alive at the end
        int32_t enemy_alive = 0;
        int32_t own_damaged = 0;   // value of side 0 lost to damage: value x hits lost / starting hits, all if destroyed
        int32_t enemy_damaged = 0;
        int32_t enemy_hits_start = 0;  // hits of side 1's ships (not planets) at the start
        int32_t enemy_hits_taken = 0;  // of them, taken in the estimate
    };
    // Forward estimate on plain arrays (no game state). damage[i * count + j] is the expected damage of
    // fighter i to fighter j in one round. Every round each live fighter fires at one live enemy: side 1
    // takes the target it hurts most (damage capped at what is left), side 0 the one with the largest
    // capped damage x value / durability (ties by the capped damage, then the lower index); the damage of a
    // round is applied at once, a fighter at 0 or less is destroyed. Stops early when nobody can hurt anybody.
    s_sim_result Simulate_Battle(const s_sim_ship* ships, int32_t count, const int32_t* damage, int32_t rounds);

    enum e_value_stay : int32_t { STAY_NO = 0, STAY_TRADE = 1, STAY_HOLD = 2 };
    // The colony value staying saves: colony_value x the share a retreat exposes (100 with enemy transports at
    // the star, else COLONY_EXPOSED_PERCENT) x the share staying saves (all of it when the side's ships live
    // through the estimate, else the share of the enemy ships' hits taken). 0 without a colony to defend.
    int32_t Colony_Saved(const s_sim_result& result, int32_t colony_value, bool enemy_transports);
    // The decision after the original said retreat, on the numbers: stay when enemy value damaged + the
    // colony saved is > 0 and x 100 >= own value damaged x EXCHANGE_PERCENT - STAY_HOLD when the colony was
    // needed for it, STAY_TRADE when the damage alone pays; the last fleet (no warships elsewhere and no
    // colony to defend) leaves as before; otherwise leave.
    int32_t Value_Decision(const s_sim_result& result, int32_t colony_value, bool enemy_transports,
        bool warships_elsewhere);

    // The battle's star and colony, recorded at the battle's start (combinit.cpp Tactical_Combat).
    void Record_Battle_Site(int16_t star_idx, int16_t colony_idx);
    // The battle's colony exists, belongs to `owner` and has population.
    bool Defends_Populated_Colony(int16_t owner);
    // Its population x ai_value_colony_pop when `owner` defends it; else 0.
    int32_t Colony_Value(int16_t owner);
    // A transport of another player waits at the battle's star (status 0).
    bool Enemy_Transports_Here(int16_t owner);
    // `owner` has a warship (status 0 or moving) that is not among this battle's ships.
    bool Warships_Elsewhere(int16_t owner);

    // A side that stayed on the value rule this combat turn (set by Retreat_Check, cleared with the focus
    // state at the start of every combat turn); its fire goes for value per durability.
    bool Get_Value_Stay(int16_t owner);
    void Set_Value_Stay(int16_t owner, bool stay);

} // namespace tacbattle
