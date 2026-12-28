#pragma once

#include <cstdint>
#include <string>

// The taste of a race (docs/LocalLLM/race-character.md; the author, 28.12.2026: the formulas are exact, the race decides which of the good
// answers it takes). The sums are the same for every race. What does not pay is never done; among the answers no worse than two thirds of
// the best the race takes the one it likes, always the same way: nothing is drawn. `advisor rules_race_taste`.
namespace race_taste {
    enum e_foe : uint8_t {
        FOE_ANY,        // whom the dice of the diplomacy name: Gnolam (it pays others), a race outside the stock ones
        FOE_SUREST,     // the best by the odds
        FOE_NEAREST,
        FOE_STRONGEST,  // by fleet, technology and people on the history graph
        FOE_WEAKEST,
        FOE_LEARNED,
        FOE_PEOPLED,
        FOE_SETTLED,    // the most colonies at the stars it has seen
        FOE_FAITHLESS,  // broke its word to them
        FOE_EMBROILED,  // is at war with others
        FOE_OF_ALLY,    // is at war with their ally
        FOE_FEUD,       // an enemy of old (race_habit::Old_Foes), whatever the race likes besides
        FOE_PAID,       // somebody paid for the war (race_habit::War_Motive)
        FOE_COUNT
    };
    // The rule is on for this empire.
    bool Enabled(int16_t player);
    e_foe Taste(int16_t player);
    // Why it takes `foe` before others: an old feud, or its taste.
    e_foe Reason(int16_t player, int16_t foe);
    // Whom `player` goes to war with when its reasons name `chosen`: the one it likes of those that would be nearly as good. `spared`: the
    // empires it may not attack now, a bit each. A coalition against a council winner is not a matter of taste.
    int16_t Foe(int16_t player, int16_t chosen, uint32_t spared);
    // `target` is the very one the race of `declarer` likes to fight of all it has met: what its declaration of war says. FOE_ANY: it is not.
    e_foe Motive(int16_t declarer, int16_t target);
    const char* Name(e_foe foe);  // the key of its words (mentat.foe.*)
    // For the benches: how many of the other empires it has met `player` likes less to fight than `target`, in per cent; -1: no taste, no other.
    int32_t Liked_Percent(int16_t player, int16_t target);
    // For the benches: a letter for each empire, '.' one to pick from; no contact, out of Range, at War, Peace treaty, Spared, Treaty, below the Bar,
    // worth Less than 2/3 of the best, eliminated (x), Human.
    std::string Field(int16_t player, int16_t chosen, uint32_t spared);

    // What the odds alone say where the race goes to war with `foe`: the best of those open to an attack, or that the war should wait. It is
    // the second advice of the mentat (mentat.md 12.16); foe -1: they agree.
    struct s_sums {
        int16_t foe = -1;
        bool waits = false;
    };
    s_sums War_By_Sums(int16_t player, int16_t foe);

    // A favourite of the race (below) stands where the sums put a building first: which one, and how much more it gives for the same price.
    struct s_favourite {
        int16_t instead_of = -1;  // -1: the sums agree
        int32_t percent = 0;
    };

    // The character of the leader, dealt anew every game: points off the bar of a war (war_odds::War_Points). Nothing in the player's seat: there
    // the leader is the player.
    constexpr int32_t TEMPER = 3;
    int32_t Temper(int16_t player);
    // The favourite of a race stands from this share of the best on (1: it has none): warships before buildings for Alkari, Bulrathi and
    // Mrrshan, a colony's defence before the buildings of the economy for Silicoid.
    constexpr double FAVOURITE = 0.5;
    double Warship_Share(int16_t player);
    double Defence_Share(int16_t player);
} // namespace race_taste
