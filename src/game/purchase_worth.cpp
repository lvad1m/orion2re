#include "pch.h"

#include "game/purchase_worth.h"

#include "game/advisor.h"
#include "game/ai_prudence.h"
#include "game/building_worth.h"
#include "game/colbldg.h"
#include "game/colcalc.h"
#include "game/colony_worth.h"
#include "game/fleet_worth.h"
#include "game/leader_rules.h"
#include "game/struct.h"
#include "game/tax_worth.h"

#include <algorithm>
#include <cmath>

namespace purchase_worth {

    namespace {
        constexpr double LEAST_INDUSTRY = 0.1;  // of a colony that makes nothing
        constexpr double DEAREST = 100;         // no BC is worth more units than that
        constexpr double ROUNDING = 1e-9;
        constexpr double LATEST = 1000;         // a turn so far off is never

        bool For_Sale_(int16_t item) {
            return item != COLONY_PRODUCTION_NONE && item != COLONY_PRODUCTION_TRADE_GOODS && item != COLONY_PRODUCTION_AI_TRADE_GOODS &&
                item != COLONY_PRODUCTION_HOUSING && item != COLONY_PRODUCTION_AI_UNASSIGNED;
        }

        double Cost_(const s_step& step, double spent) {
            return COLCALC::Production_Cost_To_Buy(step.cost, static_cast<int32_t>(spent));
        }

        // The BC of one unit at this point of the work.
        double Unit_(const s_step& step, double spent) {
            const int32_t made = static_cast<int32_t>(spent);
            return COLCALC::Production_Cost_To_Buy(step.cost, made) - COLCALC::Production_Cost_To_Buy(step.cost, made + 1);
        }

        double Whole_(const s_step& step, double spent) {
            const double units = step.cost - spent, cost = Cost_(step, spent);
            if (units <= 0 || cost <= 0) return 0;
            return (units + step.ahead * (1 - building_worth::Discount(units / step.industry))) / cost;
        }

        double Now_(const s_step& step, double spent) {
            return (1 + step.ahead / (step.industry * std::max(1, advisor::building_horizon))) / std::max(1.0, Unit_(step, spent));
        }

        // What a work that is no building of the economy yields beyond its cost: a settler by the site it takes, a warship by the fleet's formula;
        // the rest is worth its cost.
        double Beyond_(int16_t player, int16_t index, int32_t cost) {
            const int16_t item = MOX::colony[index].producing[0];
            const s_ship_data* ship = prudence::Queued_Ship(item);
            if (item == BUILDING_COLONY_BASE || item == COLONY_PRODUCTION_OUTPOST_SHIP || item == COLONY_PRODUCTION_COLONY_SHIP ||
                (ship != nullptr && (ship->d.ship_type == SHIP_TYPE_COLONY || ship->d.ship_type == SHIP_TYPE_OUTPOST))) {
                return std::max(0.0, colony_worth::In_Yard(index) - cost);
            }
            if (ship == nullptr) return 0;
            if (ship->d.ship_type != SHIP_TYPE_COMBAT || !fleet_worth::Enabled(player) || ship->d.size < 0 || ship->d.size >= SHIP_SIZE_COUNT) return 0;
            const int32_t over = fleet_worth::Command_Used(player) - MOX::player[player].command_points;  // it is counted there already
            const int32_t overdrawn = std::max(0, over) - std::max(0, over - COLCALC::ship_command_points_usage[ship->d.size]);
            const double worth = fleet_worth::Of(fleet_worth::Share(MOX::stardate - 35000), fleet_worth::Economy(player), cost, 0, overdrawn, tax_worth::Price(player));
            return cost * std::max(0.0, worth - 1);
        }
    } // namespace

    bool Enabled(int16_t player) { return building_worth::Seated(player, advisor::rules_purchase_worth, advisor::purchase_worth_scope); }

    void Reckon(s_queue* queue) {
        // The turn each work stands on by the colony's own hands.
        std::vector<double> stands;
        double turn = 0, made = queue->spent;
        for (const s_step& step : queue->steps) {
            while (made < step.cost && turn < LATEST) {
                made += queue->Makes(turn);
                ++turn;
            }
            made -= step.cost;
            stands.push_back(turn);
        }
        double ahead = 0, slowly = 0;  // `slowly`: divided by what the colony makes on that day
        for (size_t i = queue->steps.size(); i-- > 0;) {
            if (i + 1 < queue->steps.size()) {
                const double fades = building_worth::Discount(stands[i + 1] - stands[i]);
                ahead *= fades;
                slowly *= fades;
            }
            const double makes = queue->Makes(i == 0 ? 0 : stands[i]);
            ahead += queue->steps[i].beyond;
            slowly += queue->steps[i].beyond / makes;
            queue->steps[i].ahead = ahead;
            queue->steps[i].industry = slowly > 0 ? ahead / slowly : makes;
        }
    }

    // What the colony makes in the turns ahead: a colonist more brings what one of the empire's makes on the average now.
    std::vector<double> Makes(const s_colony& colony) {
        double industry = 0, people = 0;
        for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
            const s_colony& other = MOX::colony[i];
            if (other.owner != colony.owner || other.outpost_flag != 0) continue;
            industry += std::max(0, other.production[ECON_INDUSTRY] - static_cast<uint8_t>(other.maintenance[ECON_INDUSTRY]));
            people += other.n_pops;
        }
        const double each = people > 0 ? industry / people : 0;
        const int32_t most = COLCALC::Planet_Max_Population_For_Player(&MOX::planet[colony.planet], colony.owner);
        int32_t grows = 0;
        for (const int16_t part : colony.pop_growth) grows += part;
        const double bare = building_worth::Growth(colony.n_pops, most, 1, 0) * 1000;
        const double times = bare > 0 && grows > 0 ? std::clamp(grows / bare, 0.25, 4.0) : 1.0;
        std::vector<double> makes;
        const double now = colony.production[ECON_INDUSTRY] - static_cast<uint8_t>(colony.maintenance[ECON_INDUSTRY]);
        double n = colony.n_pops;
        for (int32_t turn = 0; turn <= advisor::building_horizon; ++turn) {
            makes.push_back(std::max(LEAST_INDUSTRY, now + each * (n - colony.n_pops)));
            n += building_worth::Growth(n, most, times, 0);
        }
        return makes;
    }

    s_queue Queue(int16_t index) {
        s_colony& colony = MOX::colony[index];
        const int16_t player = colony.owner;
        s_queue queue;
        queue.colony = index;
        queue.makes = Makes(colony);
        queue.spent = std::max<int32_t>(0, colony.production_spent);
        std::vector<building_worth::s_work> works = building_worth::Works(&colony, building_worth::Rates(player));
        std::erase_if(works, [](const building_worth::s_work& w) { return w.yields <= w.cost; });
        std::sort(works.begin(), works.end(), [](const auto& a, const auto& b) { return a.yields * b.cost > b.yields * a.cost; });

        s_step first{.cost = COLCALC::Colony_Producing_Product_Cost(&colony)};
        const auto in_yard = std::find_if(works.begin(), works.end(), [&colony](const auto& w) { return w.building == colony.producing[0]; });
        if (in_yard != works.end()) {
            first.beyond = in_yard->yields - in_yard->cost;
            works.erase(in_yard);
        } else {
            first.beyond = Beyond_(player, index, first.cost);
        }
        queue.steps.push_back(first);
        for (const auto& w : works) queue.steps.push_back({.cost = static_cast<int32_t>(w.cost), .beyond = w.yields - w.cost});
        Reckon(&queue);
        return queue;
    }

    double Whole(const s_queue& queue, size_t at, double spent) { return Whole_(queue.steps[at], spent); }

    double Now(const s_queue& queue, size_t at, double spent) { return Now_(queue.steps[at], spent); }

    double Price(const std::vector<s_queue>& queues, double money, double income, double least, double fades) {
        struct s_at {
            size_t step;
            double spent;
        };
        std::vector<s_at> at;
        // Behind its queue a colony builds on: works like those in the yards today, worth what they cost.
        s_step later;
        for (const s_queue& queue : queues) later.cost += queue.steps.front().cost;
        later.cost = std::max(1, later.cost / static_cast<int32_t>(std::max<size_t>(1, queues.size())));
        later.industry = 1;
        const auto suffices = [&](double price) {
            at.assign(queues.size(), {});
            for (size_t i = 0; i < queues.size(); ++i) at[i] = {0, queues[i].spent};
            double left = money, worth = 1;
            for (int32_t turn = 0; turn < advisor::building_horizon; ++turn, left += income, worth *= fades) {
                for (size_t i = 0; i < queues.size(); ++i) {
                    const s_queue& queue = queues[i];
                    auto& [n, spent] = at[i];
                    const s_step& step = n < queue.steps.size() ? queue.steps[n] : later;
                    if (step.cost - spent > queue.Makes(turn) && worth * Now_(step, spent) >= price - ROUNDING && worth * Whole_(step, spent) >= price - ROUNDING) {
                        // Only what it could pay if it bought nothing else: a dearer work waits for its turn.
                        if (const double cost = Cost_(step, spent); cost <= money + income * turn) {
                            left -= cost;
                            spent = step.cost;
                        }
                    }
                    spent += queue.Makes(turn);
                    if (spent >= step.cost) {
                        spent -= step.cost;
                        ++n;
                    }
                }
                if (left < -ROUNDING) return false;
            }
            return true;
        };
        if (suffices(least)) return least;
        double low = least, high = DEAREST;
        for (int32_t i = 0; i < 16; ++i) {
            const double middle = std::sqrt(low * high);
            (suffices(middle) ? high : low) = middle;
        }
        return high;
    }

    int32_t Keeps(int16_t player) {
        const s_player& me = MOX::player[player];
        const double enough = tax_worth::Enough(me.total_maintenance, prudence::True_Income(player));
        return std::max(prudence::Reserve(player), static_cast<int32_t>(std::ceil(enough))) + leader_rules::Saves_For(player);
    }

    s_plan Plan(int16_t player, const std::vector<int16_t>& left_out) {
        s_plan plan;
        plan.keeps = Keeps(player);
        const int32_t money = MOX::player[player].bc - plan.keeps;
        std::vector<int16_t> colonies;
        int32_t cheapest = INT32_MAX;
        for (int16_t i = 0; i < MOX::NUM_COLONIES; ++i) {
            s_colony& colony = MOX::colony[i];
            if (colony.owner != player || colony.outpost_flag != 0 || colony.bought_outright != 0 || !For_Sale_(colony.producing[0]) ||
                std::find(left_out.begin(), left_out.end(), i) != left_out.end() || COLCALC::Colony_Is_Blockaded(&colony)) {
                continue;
            }
            const int32_t cost = COLCALC::Colony_Cost_To_Buy_Producing_Product(&colony);
            if (cost <= 0) continue;
            cheapest = std::min(cheapest, cost);
            colonies.push_back(i);
        }
        if (cheapest > money) return plan;

        const int32_t income = prudence::True_Income(player);
        std::vector<s_queue> queues;
        for (const int16_t i : colonies) queues.push_back(Queue(i));
        const double fades = building_worth::Discount(1) * (1 - STOLEN * std::clamp(MOX::stardate - 35000, 0, STOLEN_TURNS));
        // A BC not spent by the end of the horizon is still worth MONEY_RATE then; in a deficit that empties the treasury before, it saves a tax.
        const bool need = income < 0 && money + income * advisor::building_horizon < 0;
        const double least = need ? tax_worth::KEPT_IN_NEED : building_worth::MONEY_RATE * std::pow(fades, advisor::building_horizon);
        plan.price = Price(queues, money, need ? 0 : income, least, fades);
        std::vector<s_offer> offers;
        for (const s_queue& queue : queues) {
            const s_step& step = queue.steps.front();
            if (step.cost - queue.spent <= queue.Makes(0)) continue;  // done this turn anyway
            const s_offer offer{queue.colony, static_cast<int32_t>(Cost_(step, queue.spent)), static_cast<int32_t>(step.cost - queue.spent), Whole(queue, 0, queue.spent),
                static_cast<int32_t>(Unit_(step, queue.spent)), static_cast<int32_t>(queue.steps.size()) - 1};
            if (offer.gives >= plan.price - ROUNDING && Now(queue, 0, queue.spent) >= plan.price - ROUNDING) offers.push_back(offer);
            else if (offer.gives > plan.best.gives) plan.best = offer;
        }
        std::sort(offers.begin(), offers.end(), [](const s_offer& a, const s_offer& b) { return a.gives != b.gives ? a.gives > b.gives : a.colony < b.colony; });
        int32_t left = money;
        for (const s_offer& offer : offers) {
            if (offer.cost > left) continue;
            left -= offer.cost;
            plan.buys.push_back(offer);
        }
        return plan;
    }

    void Log(int16_t player, int16_t colony, bool by_plan, double price, int32_t keeps) {
        const s_queue queue = Queue(colony);
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "purchase: stardate %d, player %d, colony %d, item %d: %d BC for %.0f of %d units, %.0f a turn made here, "
            "gives %.2f a BC, now %.2f; %s, a BC at %.2f, treasury %d, keeps %d", (int)MOX::stardate, (int)player, (int)colony, (int)MOX::colony[colony].producing[0],
            (int)Cost_(queue.steps[0], queue.spent), queue.steps[0].cost - queue.spent, (int)queue.steps[0].cost, queue.Makes(0), Whole(queue, 0, queue.spent),
            Now(queue, 0, queue.spent), by_plan ? "by the plan" : "by the dice", price, (int)MOX::player[player].bc, (int)keeps);
    }
} // namespace purchase_worth
