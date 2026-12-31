#pragma once

// What a building of the economy is worth to a colony, reckoned instead of scored (docs/LocalLLM/mentat.md 12.8, the author's decision
// of 26.12.2026).
//
//   worth = (gain a turn * horizon * discount for the turns it takes to build + what more colonists yield) / cost
//
// The gain is the game's own calculation of the colony with the building and without it, upkeep and all. An economy grows by 1.3 % a turn,
// so a unit a turn for good is worth 77 units today (`building_horizon`), and what comes t turns later exp(-t / 77) of that. For one queue
// the best order is the greatest gain a turn per unit of cost first (Smith's rule), and a building worth 1 or less never repays its cost.
// Everything is counted in units of industry.
//
// Behind `advisor rules_building_worth`. What defence is worth no rule of the game says: the dice of the computer go on choosing between
// the economy and the rest, with the same draw as before, and only the building of the economy is chosen here.
#include <vector>

#include "game/race_taste.h"

namespace building_worth {
    // Units of industry for one unit of research: from the recorded games, what adds as much to the economy 50 and 100 turns later.
    constexpr double RESEARCH_RATE = 0.65;
    // For one BC: the cheapest production money buys costs 2 BC (COLCALC::Production_Cost_To_Buy).
    constexpr double MONEY_RATE = 0.5;
    constexpr int16_t SOME_WORK = COLONY_PRODUCTION_AI_UNASSIGNED;  // in a queue: neither trade goods nor housing
    constexpr double FOOD_MOST = 4.0;  // food that no farmer of the empire could grow

    struct s_worth {
        double gain = 0;        // units of industry a turn, once it stands
        int32_t industry = 0, research = 0, food = 0, money = 0;  // of which, net of upkeep
        double colonists = 0;   // colonist-turns more, as of today
        double yields = 0;      // gain * horizon + the colonists, from the turn it stands on and as of then
        double worth = 0;       // see above
        int32_t turns = 0;      // to build it from what the colony makes now
        int32_t payback = 0;    // turns to repay the cost once it stands, 0: never
    };

    // What a unit of research and of food is worth to the empire now.
    struct s_rates {
        double research = 0;
        double food = 0;
    };
    s_rates Rates(int16_t player);
    // What a unit `turns` later is worth today.
    double Discount(double turns);
    // Colonists a turn by the game's growth formula (COLCALC::Colony_Pop_Grows), times what race, leaders and technology make of it.
    double Growth(double people, int32_t most, double times, double more);

    // A rule of the formulas is on for this empire: `rule` its switch, `scope` the seats of a bench (0 all, 1 even, 2 odd).
    bool Seated(int16_t player, bool rule, int32_t scope);
    // As Seated, for a rule under trial: `advisor trial_scope` 0 gives it to every such empire, otherwise its byte `which` has a bit for each.
    enum e_trial { TRIAL_DEFENCE, TRIAL_WAR_AGE, TRIAL_TASTE };
    bool On_Trial(int16_t player, bool rule, e_trial which);
    // `advisor rules_building_worth` is on for this empire.
    bool Enabled(int16_t player);
    // A building whose use is food, industry, research, money, morale or people.
    bool Of_Economy(int16_t building);
    // What the finished building does to the colony and its planet (ericnet.cpp Add_Building), of what the colony's figures go by.
    void Finish(s_colony* colony, int16_t building);
    // `building` in the colony of the real table; the colony and its planet are left as they were.
    s_worth Reckon(s_colony* colony, int16_t building);
    // Every building of the economy the colony can build, and the one in its yard: the cost, and `yields` of s_worth.
    struct s_work {
        int16_t building = 0;
        double cost = 0;
        double yields = 0;
    };
    std::vector<s_work> Works(s_colony* colony, const s_rates& rates);
    // The present worth of knowing a technology: what `building` (BUILDING_NO_BUILDING: none) brings beyond its cost in every colony that
    // can build it, or what the technology itself changes in the colonies' figures and room. Colonies and player are left as they were.
    double Of_Technology(int16_t player, int16_t application, int16_t building, int32_t government = -1);
    // What the colony makes a turn, whoever owns it, in units of industry at the rates of `player`.
    double Makes(int16_t player, const s_colony& colony);
    // The building of the economy worth most to the colony, of those marked in `can_build` (nullptr: of all it can build), weighed by the
    // empire's leaning; BUILDING_NO_BUILDING when none repays its cost.
    struct s_best {
        int16_t building = 0;
        double worth = 0;
        s_worth of;
    };
    s_best Best(s_colony* colony, const uint16_t* can_build);
    // The computer's dice named `drawn`: when it is a building of the economy, the one of those marked in `can_build` that is worth most
    // instead, trade goods when none repays its cost; anything else stays.
    // `arrivals`: foreign ships are on their way here (defence_worth.h, by which a defence waits for a better building).
    int16_t Instead_Of(int16_t drawn, s_colony* colony, const uint16_t* can_build, bool arrivals, race_taste::s_favourite* favourite = nullptr);
    // How much more the one gives for the same price.
    int32_t Percent_More(double better, double worth);
} // namespace building_worth
