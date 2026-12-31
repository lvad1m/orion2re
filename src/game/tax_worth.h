#pragma once

#include <array>
#include <cstdint>
#include <vector>

// The tax (docs/LocalLLM/mentat.md 12.24, approved by the author on 31.12.2026: "derive it"): the smallest one that keeps the empire from having to
// scrap its ships and buildings. The original's computers never raise a tax: 28 times a game each of them was out of money (20 recorded games) and
// lost 3.5 % of its industry to the scrapyard. What they do instead, trade goods in the colonies with an empty queue, costs two units of industry a BC;
// the tax costs one.
namespace tax_worth {
    // `advisor rules_tax_worth` is on for this empire.
    bool Enabled(int16_t player);

    constexpr int32_t STEP = 10;  // percent; the game offers 0..50
    constexpr int32_t STEPS = 6;

    // What an empty treasury takes: things of so many units of industry, and so many more for every BC that is short (2808 recorded cases).
    constexpr double SCRAPPED = 60;
    constexpr double SCRAPPED_PER_BC = 3;
    // The next turn's money may be less than the engine reckons: theft, a blockade, a strike. In shares of the upkeep (24,000 recorded turns; with the
    // income reckoned anew when the tax is set: the one the computer has at hand is out of date in one turn of five).
    struct s_surprise {
        double chance;
        double share;
    };
    constexpr std::array<s_surprise, 4> SURPRISES{{{0.90, 0}, {0.05, 0.05}, {0.03, 0.12}, {0.02, 0.40}}};
    constexpr double LEAST_UPKEEP = 20;  // a small empire's surprises are no smaller than this one's
    // A BC kept for the next turn, in units of industry: it saves the next turn's tax while the income without a tax is below zero, else it only buys.
    constexpr double KEPT_IN_NEED = 0.9;
    constexpr double KEPT = 0.5;
    constexpr double AHEAD = 5;     // turns of a deficit it is worth to be ahead of
    constexpr double HOLD = 0.04;   // of the industry: a rate this near to the best stays, so it does not change every turn

    // The treasury above which more is worth nothing: every surprise covered, and AHEAD turns of a deficit (`income` without a tax).
    double Enough(double upkeep, double income);
    // The rule is on, and the tax does without trade goods. Not at the highest rate, nor when the rate that its people bear leaves the treasury empty
    // (with none yet, it is still to be set this turn).
    bool Covers(int16_t player);

    // What a BC costs the empire now, in units of industry: half a unit out of a treasury that suffices, one while it takes a tax, and when that does
    // not suffice what trade goods ask for it; more for one that pays a tribute, for it is taken from every BC made. For running costs that can be left alone: the command points over the limit.
    double Price(int16_t player);

    // The BC a turn that the tax brings with the rule on. They fill a hole: no reason to take on new running costs.
    int32_t Raised(int16_t player);

    // What it is worth to begin the next turn with `money`.
    double Cushion(double money, double upkeep, double income);

    struct s_choice {
        bool made = false;
        uint8_t rate = 0;
        int32_t left = 0;     // the treasury after the next turn's income with this tax
        int32_t without = 0;  // ... and with none
        int32_t income = 0;   // the income with none
        int32_t cost = 0;     // the industry the tax takes from the colonies that put it to use
        int32_t mood = 0;     // percent less that the colonies make for their people's temper (stability.h) than with no tax
        int32_t anger = 0;    // ... and that they make less with the rate as it was than with this one
        // What the best rate leaves short comes from trade goods for one turn, two units of industry a BC: the colonies put on them in the place of their
        // work (what was made for it stays with the colony), and the BC they bring. Bankruptcy takes three units a BC and sixty more.
        std::vector<int16_t> traders;
        int32_t traded = 0;
    };
    // Sets the player's tax by the game's own reckoning of every rate, and the traders' queues. After the colonists and the queues are settled.
    s_choice Set(int16_t player);
} // namespace tax_worth
