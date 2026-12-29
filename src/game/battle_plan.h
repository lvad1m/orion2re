#pragma once

#include <cstdint>
#include <string>

// What the engine would do with a ship that waits for a human's order (docs/LocalLLM/tactical.md 5b), worked out by the functions the
// computer's own ships go by; the mentat puts it into words (mentat_battle.cpp). Nothing here draws from game_random or changes the battle.
namespace battle_plan {

    // combat ai_real_volley, off by default: a launcher without missiles is no danger and no strength when a side weighs whether to leave
    // and a ship whom to fire at. The original counts it as full.
    extern bool counts_loaded_only;
    // Whether that is on for the ships of `owner` (the tactics scope counts, monsters never).
    bool Counts_Loaded_Only(int16_t owner);
    // While one of these lives with `on`, CMBTAI::Expected_Weapon_Damage at range 0 (the whole ship, wherever it stands) leaves
    // out the launchers without missiles.
    class s_real_volley {
    public:
        explicit s_real_volley(bool on);
        ~s_real_volley();
        s_real_volley(const s_real_volley&) = delete;
        s_real_volley& operator=(const s_real_volley&) = delete;

    private:
        bool before_;
    };
    inline bool real_volley = false;  // set by it

    // What a side's check on leaving has just weighed (CMBTAI::Retreat_Check): the damage of a round and the hits left of both
    // sides. By the law of squares the strength of a side against the other is own damage x own hits / (enemy damage x enemy hits).
    struct s_balance {
        int32_t round = -1;
        int32_t own_damage = 0;
        int32_t own_hits = 0;
        int32_t enemy_damage = 0;
        int32_t enemy_hits = 0;
        bool attacks = false;  // the side came to the star: it has to win before the time is up (COMBAT1::max_combat_turns)
    };
    // Into the log of a bench, for the odds.
    void Weighed(int16_t player, const s_balance& balance);

    // The chance of a side to win the battle it has weighed, percent (tactical.md 5b, formula 4): for the defender also by lasting.
    int32_t Win_Chance(const s_balance& balance);

    // The movement classes of CMBTAI::Combat_Ship_Class: how near the ship goes.
    enum e_place : int8_t { CLOSE = 0, MIDDLE = 1, HERE = 2 };
    enum class e_order : uint8_t {
        NONE,           // nobody waits
        LEAVE,          // the whole side leaves
        LEAVE_EMPTY,    // the ship alone: nothing left to shoot with
        LEAVE_DAMAGED,  // the ship alone: nearly shot to pieces, the others fight on
        FIGHT,
    };
    struct s_fire {
        int32_t own = 0;    // what the ship does to its target in a round
        int32_t theirs = 0; // what the target does to the ship
    };
    struct s_plan {
        e_order order = e_order::NONE;
        std::string ship;       // names in the game's bytes
        s_balance balance;
        int32_t rounds_left = 0;  // this one too; then the attacker has to go
        int16_t target = -1;    // an index of combat_data; 0: the planet
        int32_t colony = -1;    // the planet's colony
        std::string target_name;
        int32_t squares = 0;    // to the target
        int32_t hits = 0;       // what the target still holds
        e_place place = HERE;   // where to stop
        bool nearer = false;    // it is not there yet and can move
        s_fire here;            // from where it stands
        s_fire there;           // from where it is to stop
        s_fire close;           // from point blank
        bool can_shoot = false; // a loaded weapon is left this round
        // Where the target is on the game's screen, for a mark; not seen: x < 0.
        int32_t x = -1;
        int32_t y = -1;
        int32_t size = 0;
    };
    s_plan Plan(int16_t ship);
    // The game waits for an order to this ship: works the plan out when anything has changed since. Only while somebody listens.
    void Ask(int16_t ship);
    void Nobody_Waits();
    extern bool listening;      // the mentat's window
    const s_plan& Told();       // the plan of the ship that waits now

} // namespace battle_plan

namespace CMBTAI {

    // The weighing of CMBTAI::Retreat_Check, without its verdict: every ship fires at the enemy it hurts most, nobody shoots at what is
    // already dead. Reads the battle only.
    battle_plan::s_balance Weigh_Sides(int16_t player_idx);
    // The movement class of a ship whose target is the planet (tacbattle::Siege_Class); `now` when combat ai_siege is off for its owner.
    int8_t Siege_Place(int16_t ship_idx, int8_t now);
    // Whether the computer in the place of `player_idx` would leave the battle now. Marks nothing.
    bool Side_Would_Leave(int16_t player_idx);

} // namespace CMBTAI
