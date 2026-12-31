#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

// What to buy and how much money to keep (docs/LocalLLM/mentat.md 12.25, approved by the author on 31.12.2026: "derive it"). The original keeps
// three quarters of whatever the treasury holds, so the more there is the more lies idle.
//
// A purchase turns BC into industry of one colony: the units that are missing stand at once, and the colony's own output goes on to its next work.
// The last half of a work costs 2 BC a unit, before that 5, the first tenth 10. A unit more in a colony that makes P a turn brings the whole queue
// 1 / P turns forward, and with it what each work yields beyond its cost:
//
//   a purchase of L units gives  L + F * (1 - exp(-L / (P * H)))      F: the queue's yields beyond their cost, as of the day this work stands
//   now and not a turn later, for a BC:  (1 + F / (P * H)) / (2, 5 or 10)
//
// Everything is in the units of building_worth.h.
struct s_colony;

namespace purchase_worth {
    // `advisor rules_purchase_worth` is on for this empire.
    bool Enabled(int16_t player);

    // Pirates and their king take a share of the treasury: so much of it a turn for every turn the game has lasted (60 recorded games: 0.2 % by
    // turn 60, 0.9 % by 120, 1.8 % by 200, 3.4 % later).
    constexpr double STOLEN = 0.0001;
    constexpr int32_t STOLEN_TURNS = 300;

    // A colony's works, the one in the yard first and then its buildings, the best for their cost first.
    struct s_step {
        int32_t cost = 0;
        double beyond = 0;  // what it yields beyond its cost, as of the day it stands
        double ahead = 0;   // F: the same of this one and all behind it, as of the day this one stands
        double industry = 0;  // P: what the colony makes a turn on the days they stand, the mean by their weight in F
    };
    struct s_queue {
        int16_t colony = -1;
        double spent = 0;            // on the first
        std::vector<double> makes;   // industry for the works, this turn and in every turn ahead: it grows with the people
        std::vector<s_step> steps;
        double Makes(double turn) const { return makes[std::min(makes.size() - 1, static_cast<size_t>(std::max(0.0, turn)))]; }
    };
    // Fills `ahead` and `industry`.
    void Reckon(s_queue* queue);
    std::vector<double> Makes(const s_colony& colony);
    s_queue Queue(int16_t colony);

    // Of the step `at` with `spent` made: what the whole purchase gives for a BC, and what the last BC gives against waiting a turn.
    double Whole(const s_queue& queue, size_t at, double spent);
    double Now(const s_queue& queue, size_t at, double spent);

    // What a BC is worth: the least for which the purchases that bring so much, now and in the turns ahead, never cost more than there is by then.
    // `least`: with money to spare; `fades`: of the worth of a BC spent a turn later.
    double Price(const std::vector<s_queue>& queues, double money, double income, double least, double fades);

    // The BC not to be spent on purchases.
    int32_t Keeps(int16_t player);

    struct s_offer {
        int16_t colony = -1;
        int32_t cost = 0;      // BC
        int32_t units = 0;     // of industry
        double gives = 0;      // Whole
        int32_t unit = 0;      // BC for the last of its units: 2, 5 or 10
        int32_t behind = 0;    // buildings waiting behind it that are worth more than their cost
    };
    struct s_plan {
        int32_t keeps = 0;
        double price = 0;
        std::vector<s_offer> buys;  // the best first
        s_offer best;               // the best that is not bought, -1: none
    };
    // `left_out`: colonies whose work is bought by another rule. Nothing is changed.
    s_plan Plan(int16_t player, const std::vector<int16_t>& left_out);
    // A line for the benches: what the colony's work in the yard costs and gives, whoever buys it.
    void Log(int16_t player, int16_t colony, bool by_plan, double price, int32_t keeps);
} // namespace purchase_worth
