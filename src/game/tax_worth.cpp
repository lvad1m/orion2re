#include "pch.h"

#include "game/tax_worth.h"

#include "game/advisor.h"
#include "game/building_worth.h"
#include "game/colbldg.h"
#include "game/colcalc.h"
#include "game/decision_log.h"
#include "game/stability.h"

#include <algorithm>

namespace tax_worth {

    namespace {
        constexpr double MORALE_POINT = 0.05;  // of a colony's output

        struct s_use {
            double industry = 0;  // of all colonies, after the tax
            double busy = 0;      // ... that is put to use
            double output = 0;    // industry and research
            double mood = 0;      // of the output, what the people's temper takes from the next turn on (below 0)
            double revolt = 0;    // what colonies near secession are likely to take with them
        };

        s_use Use_(int16_t player) {
            s_use use;
            for (int16_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                const s_colony& colony = MOX::colony[i];
                if (colony.owner != player || colony.outpost_flag != 0) continue;
                const int32_t industry = std::max(0, colony.production[ECON_INDUSTRY] - static_cast<uint8_t>(colony.maintenance[ECON_INDUSTRY]));
                const int16_t item = colony.producing[0];
                use.industry += industry;
                if (item != COLONY_PRODUCTION_NONE && item != COLONY_PRODUCTION_TRADE_GOODS && item != COLONY_PRODUCTION_AI_TRADE_GOODS) use.busy += industry;
                if (!stability::enabled) continue;
                const double output = industry + colony.n_industry_taxed + building_worth::RESEARCH_RATE * std::max<int32_t>(0, colony.production[ECON_RESEARCH]);
                const int32_t temper = stability::Compute(i);
                use.output += output;
                use.mood += MORALE_POINT * stability::Morale_Of(temper) * output;
                use.revolt += stability::Secession_Chance(i, temper) * output * advisor::building_horizon;
            }
            return use;
        }

        int32_t Trade_Percent_(const s_player& me) {
            return std::max<int32_t>(1, me.traits[TRAIT_FANTASTIC_TRADERS] == 0 ? COLCALC::trade_goods_ratio.normal : COLCALC::trade_goods_ratio.fantastic_traders);
        }

        // Of a BC made, what stays: the tribute goes by the whole income (COLCALC::Tribute_Received_From, twentieths).
        double Kept_(const s_player& me) {
            int32_t paid = 0;
            for (int32_t i = 0; i < MOX::NUM_PLAYERS && i < MAX_PLAYERS; ++i) paid += me.tribute_treaty[i];
            return std::max(0.05, 1 - paid / 20.0);
        }

        struct s_trader {
            int16_t colony;
            int32_t industry;  // after the tax
            double money;      // on trade goods, as the game counts it, less the tribute on it
        };

        // The colonies that can leave their work for a turn: nothing bought, and no freighters, which are ordered only while people starve or
        // settlers wait. What stands behind the work in the queue waits with it.
        std::vector<s_trader> Traders_(int16_t player) {
            std::vector<s_trader> list;
            const int32_t percent = Trade_Percent_(MOX::player[player]);
            const double kept = Kept_(MOX::player[player]);
            for (int16_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                s_colony& colony = MOX::colony[i];
                if (colony.owner != player || colony.outpost_flag != 0 || colony.bought_outright != 0) continue;
                const int16_t item = colony.producing[0];
                if (item == COLONY_PRODUCTION_NONE || item == COLONY_PRODUCTION_TRADE_GOODS || item == COLONY_PRODUCTION_AI_TRADE_GOODS || item == COLONY_PRODUCTION_REFIT ||
                    item == COLONY_PRODUCTION_FREIGHTERS || std::end(colony.producing)[-1] != COLONY_PRODUCTION_NONE || COLCALC::Colony_Can_Build_Product(&colony, COLONY_PRODUCTION_TRADE_GOODS) != 1) continue;
                const int32_t industry = colony.production[ECON_INDUSTRY] - static_cast<uint8_t>(colony.maintenance[ECON_INDUSTRY]);
                if (industry > 0) list.push_back({i, industry, (industry * percent + 99) / 100 * kept});
            }
            std::sort(list.begin(), list.end(), [](const s_trader& a, const s_trader& b) { return a.industry != b.industry ? a.industry < b.industry : a.colony < b.colony; });
            return list;
        }

        // Of `list` (the smallest first) those that bring `short_of` BC: the smallest that does it alone, else the largest and so on.
        std::vector<s_trader> Pick_(std::vector<s_trader> list, double short_of) {
            std::vector<s_trader> picked;
            while (short_of > 0 && !list.empty()) {
                auto one = std::find_if(list.begin(), list.end(), [short_of](const s_trader& t) { return t.money >= short_of; });
                if (one == list.end()) --one;
                short_of -= one->money;
                picked.push_back(*one);
                list.erase(one);
            }
            return picked;
        }
    } // namespace

    bool Enabled(int16_t player) {
        return advisor::enabled && building_worth::Seated(player, advisor::rules_tax_worth, advisor::tax_worth_scope);
    }

    bool Covers(int16_t player) {
        const s_player& me = MOX::player[player];
        if (!Enabled(player)) return false;
        return me.tax_rate <= 0 || (me.tax_rate < STEP * (STEPS - 1) && static_cast<int32_t>(me.bc) + me.surplus_bc >= 0);
    }

    double Price(int16_t player) {
        const s_player& me = MOX::player[player];
        if (!Enabled(player) || me.tax_rate <= 0) return building_worth::MONEY_RATE;
        return (Covers(player) ? 1 : 100.0 / Trade_Percent_(me)) / Kept_(me);
    }

    int32_t Raised(int16_t player) {
        if (!Enabled(player)) return 0;
        int32_t sum = 0;
        for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
            const s_colony& colony = MOX::colony[i];
            if (colony.owner != player || colony.outpost_flag != 0) continue;
            sum += colony.n_industry_taxed;
        }
        return sum;
    }

    double Enough(double upkeep, double income) {
        return SURPRISES.back().share * std::max(LEAST_UPKEEP, upkeep) + AHEAD * std::max(0.0, -income);
    }

    double Cushion(double money, double upkeep, double income) {
        double worth = (income < 0 ? KEPT_IN_NEED : KEPT) * std::min(money, Enough(upkeep, income));
        upkeep = std::max(LEAST_UPKEEP, upkeep);
        for (const s_surprise& bad : SURPRISES) {
            const double hole = bad.share * upkeep - money;
            if (hole > 0) worth -= bad.chance * (SCRAPPED + SCRAPPED_PER_BC * hole);
        }
        return worth;
    }

    s_choice Set(int16_t player) {
        s_player& me = MOX::player[player];
        const auto reckon = [&me, player](int32_t rate) {
            me.tax_rate = static_cast<decltype(me.tax_rate)>(rate);
            COLCALC::Do_Player_Colony_Calculations(player);
            return static_cast<int32_t>(me.bc) + me.surplus_bc;
        };
        const int32_t now = me.tax_rate / STEP;
        s_choice choice;
        choice.made = true;
        choice.without = choice.left = reckon(0);
        choice.income = me.surplus_bc;
        const double upkeep = me.total_maintenance, income = me.surplus_bc;
        if (choice.without >= Enough(upkeep, income)) {
            if (now > 0 && decision_log::Listens()) {
                decision_log::Why(player, decision_log::STRATEGY, 1, decision_log::Print("without a tax %d BC stay after the turn (%+d a turn): %.0f are enough",
                    (int)choice.without, (int)choice.income, Enough(upkeep, income)));
            }
            return choice;
        }

        std::array<double, STEPS> use{}, worth{}, mood{};
        std::array<int32_t, STEPS> left{};
        std::array<std::vector<s_trader>, STEPS> traders;
        double industry = 0;
        for (int32_t i = 0; i < STEPS; ++i) {
            left[i] = i == 0 ? choice.without : reckon(i * STEP);
            const s_use made = Use_(player);
            if (i == 0) industry = made.industry;
            mood[i] = made.output > 0 ? -100 * made.mood / made.output : 0;
            use[i] = made.busy + made.mood - made.revolt;
            worth[i] = use[i] + Cushion(left[i], upkeep, income);
            if (left[i] < 0) {
                std::vector<s_trader> some = Pick_(Traders_(player), -left[i]);
                double given = 0, got = 0;
                for (const s_trader& t : some) {
                    given += t.industry;
                    got += t.money;
                }
                const double traded = use[i] - given + Cushion(left[i] + got, upkeep, income);
                if (traded > worth[i]) {
                    worth[i] = traded;
                    traders[i] = std::move(some);
                }
            }
        }
        int32_t best = static_cast<int32_t>(std::max_element(worth.begin(), worth.end()) - worth.begin());
        if (now >= 0 && now < STEPS && worth[now] >= worth[best] - HOLD * industry) best = now;
        choice.rate = static_cast<uint8_t>(best * STEP);
        choice.left = left[best];
        choice.mood = static_cast<int32_t>(mood[best] - mood[0] + 0.5);
        if (now >= 0 && now < STEPS) choice.anger = static_cast<int32_t>(mood[now] - mood[best] + 0.5);
        choice.cost = static_cast<int32_t>(use[0] - use[best] + 0.5);
        choice.left = reckon(choice.rate);
        const auto trade = [&](const s_trader& trader) {
            s_colony& colony = MOX::colony[trader.colony];
            // Trade goods never end. Alone in the queue the work makes room, and next turn the engine gives the colony work again; of several
            // items none is lost: they wait behind the trade goods, which are taken out next turn.
            if (colony.producing[1] == COLONY_PRODUCTION_NONE) {
                COLBLDG::Delete_From_Colony_Queue(trader.colony, 0);
            } else {
                std::copy_backward(std::begin(colony.producing), std::end(colony.producing) - 1, std::end(colony.producing));
            }
            colony.producing[0] = COLONY_PRODUCTION_TRADE_GOODS;
            choice.traders.push_back(trader.colony);
            if (decision_log::Listens()) {
                decision_log::Why(player, decision_log::QUEUE, trader.colony, decision_log::Print("trade goods for a turn: %d BC short at a tax of %d %%, %.0f BC for %d industry",
                    -left[best], (int)choice.rate, trader.money, (int)trader.industry));
            }
        };
        for (const s_trader& trader : traders[best]) trade(trader);
        if (!choice.traders.empty()) {
            choice.left = reckon(choice.rate);
            // The roundings can leave a BC or two short: one more, the smallest.
            if (choice.left < 0) {
                if (const std::vector<s_trader> more = Pick_(Traders_(player), -choice.left); !more.empty()) {
                    trade(more.front());
                    choice.left = reckon(choice.rate);
                }
            }
        }
        choice.traded = choice.left - left[best];
        if (decision_log::Listens()) {
            std::string sums;
            for (int32_t i = 0; i < STEPS; ++i) sums += decision_log::Print("%s%d %%: %d BC, use %.0f, worth %.0f", i == 0 ? "" : "; ", i * STEP, (int)left[i], use[i], worth[i]);
            if (const double kept = Kept_(me); kept < 1) sums += decision_log::Print("; %.0f %% of every BC goes as a tribute", 100 * (1 - kept));
            decision_log::Why(player, decision_log::STRATEGY, 1, sums);
            // What a rate that stays, or none, is told by: decision_log.cpp Empire_.
            if (choice.left < 0) decision_log::Why(player, decision_log::STRATEGY, 2, decision_log::Print("%d BC short all the same", (int)-choice.left));
            else if (choice.rate > 0) decision_log::Why(player, decision_log::STRATEGY, 2, "");
        }
        return choice;
    }

} // namespace tax_worth
