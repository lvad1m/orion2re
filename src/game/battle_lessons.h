#pragma once

#include <cstdint>
#include <string>

struct s_ship_design;

namespace SERIAL {
    class Reader_;
    class Writer_;
} // namespace SERIAL

// Lessons of past tactical battles (docs/LocalLLM/tactical.md 5a): for every pair of empires and every
// class of weapon, the damage the weapons could have done and the damage they did. The ratio - the
// yield - holds what the tables of damage do not: misses, range, jammers, missiles shot down. The
// computer's designer weighs its designs with it (aidesign.cpp), and the mentat words the result.
// Behind `advisor rules_battle_lessons`; with it off nothing is counted and nothing changes. The
// counting only reads the battle; nothing here draws from game_random.
namespace lessons {

    // The classes a design is weighed by: TECHDATA::weapons[].type of the first five.
    enum e_weapon : int32_t {
        BEAM = 0,
        MISSILE = 1,
        TORPEDO = 2,
        BOMB = 3,
        FIGHTER = 4,
        SPECIAL = 5,
        WEAPON_CLASSES = 6,
    };

    // What the weapons of one empire did to the ships of another. Damage is in tenths of a point.
    struct s_record {
        uint32_t possible[WEAPON_CLASSES] = {};
        uint32_t dealt[WEAPON_CLASSES] = {};
        uint32_t ship_rounds = 0;   // rounds the shooter's ships were in the fight, summed over the ships
        uint32_t ships = 0;         // the shooter's ships, once per battle
        uint32_t shield_rounds = 0; // the shield class of the target's ships, one average a round
        uint32_t rounds = 0;        // rounds fought
        uint32_t battles = 0;
    };

    // One weapon mount of a ship or of a design.
    struct s_mount {
        int16_t weapon = 0;
        int32_t count = 0;
        uint16_t specials = 0;
    };

    // The weapons an empire's fighters carry (MOX::fighter_beam_type, fighter_bomb_type).
    struct s_fighter_arms {
        int16_t beam = 0;
        int16_t bomb = 0;
    };

    // Damage of one volley of the mount past a shield of `shield` points if every shot hit, in tenths; 0 for
    // point defence and for weapons that do nothing to ships (bombs, anti-missile rockets, boarding).
    int32_t Volley_Damage(const s_mount& mount, int32_t shield, const s_fighter_arms& arms);

    // Volleys a mount of the class gets in `rounds` rounds, in quarters: a beam fires every round, a missile
    // rack until it is empty, a torpedo every other round, fighters return every fourth.
    int32_t Volley_Quarters(int32_t weapon_class, int32_t rounds, int32_t ammo);

    // --- Weighing a design ---

    // What a design could do to ships behind a shield in one volley, by class, in tenths.
    struct s_power {
        int32_t volley[WEAPON_CLASSES] = {};
        int32_t ammo = 0;     // volleys in the missile racks
        int32_t screen = 0;   // point defence and anti-missile mounts
    };
    s_power Power(const s_ship_design& design, int32_t shield, const s_fighter_arms& arms);

    // The yield measured over thousands of battles on the proving ground, per mille: what a class of weapon does
    // of what it could, before an empire has battles of its own to go by.
    constexpr int32_t USUAL_YIELD[WEAPON_CLASSES] = {210, 380, 380, 0, 790, 0};
    // The usual yield counts as this many battles beside the empire's own.
    constexpr int32_t USUAL_BATTLES = 6;
    // The rounds a design is weighed over: the time an average ship lasts in a battle fought to the end.
    constexpr int32_t WEIGHED_ROUNDS = 5;

    // The yield to expect of `shooter`'s weapons against `target`, per mille: the usual one, moved by the battles
    // the shooter fought against all its rivals, then by those against this one.
    int32_t Yield(int32_t weapon_class, int32_t shooter, int32_t target);
    // The shield class seen on the target's ships in those battles; -1 with no battle.
    int32_t Seen_Shield(int32_t shooter, int32_t target);
    // The rival `shooter` fought the most battles with, -1 with none; and all the battles it fought.
    int32_t Rival(int32_t shooter);
    int32_t Battles(int32_t shooter);
    // The class of weapon that brings the most of a design's Battle_Damage; -1 for an unarmed one.
    int32_t Main_Class(const s_power& power, int32_t shooter, int32_t target);
    // The damage to expect of the design over a battle, in tenths.
    int32_t Battle_Damage(const s_power& power, int32_t shooter, int32_t target);
    // The same as a measure of winning, to choose between designs: on the proving ground (658 pairs of empires at turns 60, 100 and 150)
    // missile ships won less than their damage promises. With two thirds of it counted the choice wins more on both halves of the games.
    constexpr int32_t WIN_WORTH[WEAPON_CLASSES] = {1000, 660, 660, 0, 1000, 0};
    int32_t Battle_Worth(const s_power& power, int32_t shooter, int32_t target);

    // --- The battle (hooks; nothing is done while the rule is off) ---

    bool Counting();
    void Begin_Battle();
    void Count_Round();                     // at the start of every combat round
    void End_Battle();                      // adds the battle to the memory and writes the log lines
    void Hit(int16_t target, int32_t damage, int32_t durability_before);  // Apply_Ship_Damage

    // Whose weapon is being resolved: hits inside the scope are credited to it. Scopes nest (a missile that
    // arrives while a ship fires); an owner outside the players credits nobody.
    class Shot {
    public:
        Shot(int32_t owner, int32_t weapon_class);
        ~Shot();
        Shot(const Shot&) = delete;
        Shot& operator=(const Shot&) = delete;

    private:
        int32_t previous_owner_;
        int32_t previous_class_;
    };

    // --- The memory ---

    constexpr uint32_t LIMIT = 100000000;   // counters halve together before they would pass this
    constexpr int32_t FADE_PERIOD = 10;     // every so many turns a quarter is forgotten

    const s_record& Record(int32_t shooter, int32_t target);
    void Add(int32_t shooter, int32_t target, const s_record& battle);
    void Fade(int32_t stardate);
    bool Empty();
    void Clear();

    uint32_t Save_Size();
    void Write_Save(SERIAL::Writer_* writer);
    bool Parse_Save(SERIAL::Reader_* reader, std::string* error);
    void Commit_Save();
    void Discard_Save();

} // namespace lessons
