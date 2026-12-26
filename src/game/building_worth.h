#pragma once

// What a building of the economy is worth to a colony, reckoned instead of scored (docs/LocalLLM/mentat.md 12.8, the author's decision
// of 26.12.2026).
//
//   worth = (gain a turn * turns left + what more colonists yield) / cost
//
// The gain is the game's own calculation of the colony with the building and without it, upkeep and all; the turns left are the horizon
// less the turns it takes to build. For one queue the best order is the greatest gain a turn per unit of cost first (Smith's rule), and
// a building worth 1 or less never repays its cost. Everything is counted in units of industry.
//
// Behind `advisor rules_building_worth`. What defence is worth no rule of the game says: the dice of the computer go on choosing between
// the economy and the rest, with the same draw as before, and only the building of the economy is chosen here.
namespace building_worth {
    // Units of industry for one unit of research: from the recorded games, what goes with a larger economy at turn 200 (0.4-0.6).
    constexpr double RESEARCH_RATE = 0.5;
    // For one BC: the cheapest production money buys costs 2 BC (COLCALC::Production_Cost_To_Buy).
    constexpr double MONEY_RATE = 0.5;
    constexpr double FOOD_MOST = 4.0;  // food that no farmer of the empire could grow

    struct s_worth {
        double gain = 0;        // units of industry a turn, once it stands
        int32_t industry = 0, research = 0, food = 0, money = 0;  // of which, net of upkeep
        double colonists = 0;   // colonist-turns more within the horizon
        double worth = 0;       // see above
        int32_t turns = 0;      // to build it from what the colony makes now
        int32_t payback = 0;    // turns to repay the cost once it stands, 0: never
    };

    // The rule is on for this empire.
    bool Enabled(int16_t player);
    // A building whose use is food, industry, research, money, morale or people.
    bool Of_Economy(int16_t building);
    // `building` in the colony of the real table; the colony and its planet are left as they were.
    s_worth Reckon(s_colony* colony, int16_t building);
    // The computer's dice named `drawn`: when it is a building of the economy, the one of those marked in `can_build` that is worth most
    // instead, trade goods when none repays its cost; anything else stays.
    int16_t Instead_Of(int16_t drawn, s_colony* colony, const uint16_t* can_build);
} // namespace building_worth
