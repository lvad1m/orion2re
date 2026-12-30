#pragma once

#include <cstdint>
#include <string>
#include <utility>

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
        bool in_vain = false;  // whichever side weighs: the attacker's fire wears down nobody (Weakest), shields and repairs make it good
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
        LEAVE_SIEGE,    // it leaves because nothing of the enemy can be brought down in the time that is left
        LEAVE_VAIN,     // it leaves because the battle has shown that no enemy falls in the time that is left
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
        int32_t wears = 0;      // > 0: the side turns to it together (Wear); a round takes so much more than it gets back
        e_place place = HERE;   // where to stop
        bool nearer = false;    // it is not there yet and can move
        bool safe_near = false; // a defender to whom nothing can happen even at point blank (formula 9), and all of the attacker's ships can be seen
        bool vain_seen = false; // balance.in_vain, and all of the defender's ships can be seen: shields and repairs are the reason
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

    // A siege (combat ai_siege; docs/LocalLLM/tactical.md 5b, formula 5): the attacker faces only what cannot move - the planet, its base, a
    // ship without a working drive. Nobody will come nearer, so waiting brings nothing. False while the setting is off for the side.
    bool Besieges(int16_t side);
    // What a ship of such a side goes for: what its loaded arms do most to bring down, `now` unless another is more than a tenth better.
    // Bombs reach only the planet, and from above it; a weapon that wrecks what is inside kills nothing without engines.
    int16_t Siege_Target(int16_t ship, int16_t now);
    // The movement class (tacbattle::Siege_Class) from which it does that; `now` outside a siege.
    int8_t Siege_Place(int16_t ship, int16_t target, int8_t now);
    // The loaded arms of the whole side bring none of the targets down before the battle ends, and nothing is on its way.
    bool Siege_Is_Hopeless(int16_t side);
    // An attack in vain, by the course of the battle (tactical.md 5b, formula 7): what the enemies lost in the rounds of fire so far tells how much
    // they lose at most (95 %) until the time is up; were it all to hit the weakest of them, it would still stand.
    bool In_Vain(int16_t side);
    // The attacker then leaves (combat ai_wear_down), when a human is in the battle: with the time up it has to go to the same place anyway
    // (COMBFIND::Determine_Retreat_Ships). Among computers it stays: that costs nobody anything, and one such battle in twelve is won after all.
    bool Leaves_In_Vain(int16_t side);
    // The points of a ship's shield that come back every round while the generator stands.
    int32_t Shield_Returns(int16_t target);
    // The hits of hull and armor that a ship mends every round (an Automated Repair Unit, regeneration, a cybernetic crew, an engineer).
    int32_t Repairs(int16_t target);
    // The enemy that all ships of the side together wear down fastest: what is left of a round's fire after shield and repair, and the hits
    // to go. From point blank, but an enemy that is on the move and no slower than the ship cannot be caught: from where the ship is.
    // target -1: nobody loses anything.
    struct s_weakest {
        int16_t target = -1;
        int32_t net = 0;  // in hundredths of a point: many weak arms do less than a point a round
        int32_t hits = 0;
    };
    s_weakest Weakest(int16_t side);
    // Whether that is enough for the rounds left; the shield that faces the side stands before the hits.
    bool In_Time(int16_t side, const s_weakest& enemy);
    // combat ai_wear_down (tactical.md 5b, formula 6): fire that a ship's shield and repair make good every round is wasted. When what the side
    // fires at a ship's target does not bring it down in the rounds left, all its ships turn to the one they could bring down together, and
    // keep at it until it is gone. together: the rule spoke; target is `now` otherwise.
    struct s_wear {
        int16_t target = -1;
        bool together = false;
    };
    s_wear Wear(int16_t ship, int16_t now);
    // Whether all the arms of the attacker together wear down nobody of the other side even at point blank: a defender that goes near loses nothing.
    bool Attacker_Is_Harmless();
    // A ship of such a defender (formula 9; combat ai_wear_down): no distance protects it from anything.
    bool Nothing_To_Fear(int16_t ship);
    // How near the ship goes: to where its fire is greatest, when it is the attacker's, whom the time works against, and fires at such an enemy,
    // or the defender's and the attacker's arms wear down nobody even at point blank (formula 9); `now` otherwise.
    int8_t Wear_Place(int16_t ship, int16_t target, int8_t now);
    // The computer's choice for this ship's turn is made: the side keeps to it. The first of a round also notes where everybody is.
    void Aimed(int16_t ship, const s_wear& wear);
    // Each weapon of the computer picks its target itself (CMBTAI::Get_Current_Ship_Target): the side's common one while there is one, -1: free.
    int16_t Fires_At(int16_t ship);
    void Fired(int16_t ship, int16_t target);
    // A ship of either kind of player fires (CMBTFIRE::Fire_Ship): of a human's rounds only these count for the course of the battle.
    void Shoots(int16_t ship);
    void Battle_Starts();
    // What the loaded arms of one ship, or of all ships of a side together, do to a target in a round from where they shoot best.
    int32_t Breaks(int16_t ship, int16_t target);  // in hundredths
    std::pair<int32_t, int32_t> Breaks_Here_And_Near(int16_t ship, int16_t target);  // the same from where it is and from point blank
    int32_t Side_Breaks(int16_t side, int16_t target);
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
    // Whether the side has somewhere to go. MOX::ai_retreat_flag tells it of the computer's side only (COMBFIND::AI_Can_Retreat: another colony than
    // the one fought over, and no monster for an enemy); a human's RETREAT button does not ask it, so for the human the same is asked here.
    bool May_Leave(int16_t player_idx);
    // Whether the computer in the place of `player_idx` would leave the battle now. Marks nothing.
    bool Side_Would_Leave(int16_t player_idx);

} // namespace CMBTAI
