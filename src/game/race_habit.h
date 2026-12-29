#pragma once

#include <cstdint>

// The habit of a race: one thing it always does and its neighbours see (docs/LocalLLM/mentat.md 12.17; measured on 900 games: every war of every
// race ended after 12 to 14 turns, four of five peaces were bought, and a race was known by what happens to it rather than by what it does).
// `advisor rules_race_habits`. Nothing is drawn, a human is treated as any other empire, and nothing in the player's own seat goes by
// it but the old foe (race_taste.h), which the mentat names beside the sums.
namespace race_habit {
    // The rule is on for this empire: the rivals only.
    bool Enabled(int16_t player);

    // The two races are enemies of old in the game's own table (diplomac::starting_relations): Alkari with Darlok and with Mrrshan, Elerian with
    // Gnolam. `player` attacks such an empire first when the war pays; it makes peace with it as with any other (refusing it cost both sides 15 % of their economy by turn 150).
    bool Old_Foes(int16_t player, int16_t other);

    // What keeps `player` in its war with `enemy` whatever it is offered. A loser (its fleet of today below two thirds of theirs) keeps none up, nor is a war kept up in which
    // nobody has attacked for DEAD_WAR turns, or one with an enemy down to LEFT_ALONE settled colonies; Klackon alone finish such an enemy off. A peace takes about five turns to come, and in the 900 games of the first
    // exam another colony fell to the same enemy within five turns of the last in 31 % of the cases, two more in 9 %: with two left it mostly lives to see the peace.
    constexpr int32_t DEAD_WAR = 30;
    constexpr int32_t LEFT_ALONE = 2;
    enum e_stand : uint8_t {
        STAND_NONE,
        STAND_PAYS,      // Meklar: while the war is worth it (war_odds::War_Worth above 0)
        STAND_PRIZE,     // Bulrathi: until it has taken a colony of theirs in this war
        STAND_STUBBORN,  // Silicoid: while it is not losing
        STAND_FINISH,    // Klackon: while the war is worth it, down to the last colony (the author's decision of 29.12.2026)
        STAND_COUNT
    };
    e_stand Fights_On(int16_t player, int16_t enemy);
    constexpr int16_t REFUSAL = 500;    // on the bar of a peace (diplomac::Peace_Bar): no chance is left
    const char* Name(e_stand stand);  // the key of its words (mentat.stand.*)
    bool Spares_Beaten(e_stand stand);  // an enemy down to LEFT_ALONE settled colonies gets its peace
    // It asks for peace itself, after diplomac::PEACE_QUIET_TURNS turns without an attack on it: Bulrathi with its prize, Meklar once the odds turn.
    bool Has_Enough(int16_t player, int16_t enemy);
    void Log_Peace(int16_t player, int16_t enemy);  // what let `player` go, for the benches

    bool Always_Frames(int16_t player);  // Darlok: another empire is blamed for each of its thefts and sabotages that succeed
    bool Never_Fooled(int16_t player);   // telepaths, the player too: no deed is pinned on another before them and no forged letter believed
    bool Names_Odds(int16_t player);     // Meklar: its declaration of war names the chances
    bool Mediates(int16_t player);       // Trilarian: it brings peace to the wars of others every MEDIATE_EVERY turns (overtures.h)
    constexpr int32_t MEDIATE_EVERY = 10;
    bool Hires(int16_t player);          // Gnolam: it pays others for a war without being in one (intrigue.h), with HIRE_LEFT BC left
    constexpr int32_t HIRE_LEFT = 50;
    // How gladly it pays for a war on `other`: an old foe before all, then the empire with the most people on the history graph.
    int32_t Envy(int16_t player, int16_t other);

    // What the news puts the coming peace or declaration of war down to; set by the module that brings it about, for that call only.
    extern int16_t broker;  // the empire that mediated; -1: none
    extern bool paid;       // the declarer was paid
    struct s_cause {
        s_cause(int16_t mediator, bool hired);
        ~s_cause();
    };
    // The news tells of every peace too, and of its broker (the rule is on in this game).
    bool Tells_Peace();
    // What the news of a declaration of war carries: race_taste::e_foe, and for the surest gain ODDS_UNIT times the chance to gain colonies.
    constexpr int16_t ODDS_UNIT = 16;
    int16_t War_Motive(int16_t declarer, int16_t target);
} // namespace race_habit
