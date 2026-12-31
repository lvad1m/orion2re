#include "pch.h"

#include "legacy_world.h"
#include "game/advisor.h"
#include "game/ai_prudence.h"
#include "game/building_worth.h"
#include "game/steady_hands.h"

#include <algorithm>
#include <numeric>

namespace steady_hands {
    namespace {
        constexpr int32_t JOBS = 3;  // POP::e_prof

        // Of the people the computer may move, how many are at each work.
        struct s_hands {
            int32_t at[JOBS] = {};
        };

        s_hands Count_(const s_colony& colony) {
            s_hands hands;
            for (int32_t i = 0; i < colony.n_pops; ++i) {
                const uint32_t pop = POP::Load(&colony.pop[i]);
                if (!POP::Is_Android_Or_Native(pop)) ++hands.at[POP::Get_Prof(pop)];
            }
            return hands;
        }

        struct s_place {
            int16_t index;
            s_colony* colony;
            s_hands anew;       // as the original arranged them
            bool researching;   // by an event: nobody has to work
            bool idle;          // nothing to build: whoever is not needed goes to science

            s_hands Now() const { return Count_(*colony); }
            int32_t Farmers_Over() const { return Now().at[POP::PROF_FARMER] - anew.at[POP::PROF_FARMER]; }
            // Scientists who would be workers anew; negative: the other way round.
            int32_t Workers_Short() const {
                const s_hands now = Now();
                const int32_t workers = anew.at[POP::PROF_WORKER] - now.at[POP::PROF_WORKER];
                const int32_t scientists = now.at[POP::PROF_SCIENTIST] - anew.at[POP::PROF_SCIENTIST];
                if (workers > 0 && scientists > 0) return std::min(workers, scientists);
                if (workers < 0 && scientists < 0) return std::max(workers, scientists);
                return 0;
            }
            // Where a farmer goes, and where one comes from.
            POP::e_prof Instead_Of_Farming() const { return !idle && Now().at[POP::PROF_WORKER] < anew.at[POP::PROF_WORKER] ? POP::PROF_WORKER : POP::PROF_SCIENTIST; }
        };

        int32_t Workers_(const s_colony& colony) {
            int32_t workers = 0;
            for (int32_t i = 0; i < colony.n_pops; ++i) workers += POP::Is_Worker(POP::Load(&colony.pop[i]));
            return workers;
        }

        // The workers a colony must have (aidudes::Do_Unblockaded_Colony): one in five, and enough for what its people use up.
        bool Enough_Workers_(const s_place& place) {
            const s_colony& colony = *place.colony;
            const int32_t used = colony.industry2_needed_for_conquered + colony.industry2_needed_for_our_empire + colony.industry2_needed_for_androids +
                colony.industry2_needed_for_assimilated;
            return used <= colony.production[ECON_INDUSTRY] * 2 && (place.researching || Workers_(colony) >= (colony.n_pops + 4) / 5);
        }

        bool More_Farms_(const s_colony& colony) {
            int32_t farmers = 0;
            for (int32_t i = 0; i < colony.n_pops; ++i) farmers += POP::Is_Farmer(POP::Load(&colony.pop[i]));
            return colony.food2_per_farmer != 0 && farmers < colony.max_farms;
        }

        // What the hand makes at this work; over the limit of pollution half of the industry goes to clean it up.
        int32_t Makes_(const s_colony& colony, const uint32_t pop, POP::e_prof work) {
            const int32_t made = COLCALC::Colony_Pop_Prod_Produced(&colony, &pop, static_cast<int16_t>(work));
            return work == POP::PROF_WORKER && colony.pollution > 0 ? made / 2 : made;
        }

        struct s_move {
            s_place* place = nullptr;
            POP::e_prof from = POP::PROF_FARMER, to = POP::PROF_FARMER;
            int32_t hand = -1;
            int32_t gain = 0;  // in 1/16 of a unit a turn (COLCALC::Colony_Pop_Prod_Produced)
        };

        // The hand best moved from one work to the other; hand -1: there is none.
        s_move Best_Hand_(s_place& place, POP::e_prof from, POP::e_prof to) {
            s_move best{&place, from, to};
            if (to == POP::PROF_FARMER && !More_Farms_(*place.colony)) return best;
            for (int32_t i = 0; i < place.colony->n_pops; ++i) {
                const uint32_t pop = POP::Load(&place.colony->pop[i]);
                if (POP::Is_Android_Or_Native(pop) || POP::Get_Prof(pop) != from) continue;
                const int32_t gain = Makes_(*place.colony, pop, to) - Makes_(*place.colony, pop, from);
                if (best.hand < 0 || gain > best.gain) {
                    best.hand = i;
                    best.gain = gain;
                }
            }
            return best;
        }

        void Set_(const s_move& move, POP::e_prof work) {
            POP::Set_Prof(&move.place->colony->pop[move.hand], work);
            COLCALC::Pre_Import_Computing(move.place->colony);
        }

        // False, with nothing changed, where nobody can be moved or the colony cannot spare its workers.
        bool Do_(const s_move& move) {
            if (move.hand < 0) return false;
            Set_(move, move.to);
            if (move.from != POP::PROF_WORKER || Enough_Workers_(*move.place)) return true;
            Set_(move, move.from);
            return false;
        }

        // The greatest gain first; the first that can be done is done.
        const s_move* Do_Best_(std::vector<s_move>* moves) {
            std::stable_sort(moves->begin(), moves->end(), [](const s_move& a, const s_move& b) { return a.gain > b.gain; });
            for (const s_move& move : *moves) {
                if (Do_(move)) return &move;
            }
            return nullptr;
        }

        // Two moves in two colonies, done only where both make at least a unit a turn more by it. The output itself is compared, pollution and all: a
        // figure of the state cannot grow by an exchange and by its opposite the turn after.
        bool Exchange_(const s_move& a, const s_move& b, const building_worth::s_rates& rates) {
            const auto makes = [&]() {
                double made = 0;
                for (const s_colony* colony : {a.place->colony, b.place->colony}) {
                    made += colony->production[ECON_INDUSTRY] + rates.research * colony->production[ECON_RESEARCH] + rates.food * colony->production[ECON_FOOD];
                }
                return made;
            };
            const double before = makes();
            if (!Do_(a)) return false;
            if (Do_(b)) {
                if (makes() >= before + 1) return true;
                Set_(b, b.from);
            }
            Set_(a, a.from);
            return false;
        }

        bool Hungry_(const s_player& empire) { return empire.surplus_food < 0 || empire.surplus_freighters < 0; }

        bool Lacks_Food_(const s_colony& colony) {
            return colony.food2_needed_for_our_empire + colony.food2_needed_for_assimilated + colony.food2_needed_for_conquered + colony.food2_needed_for_natives >
                colony.production[ECON_FOOD] * 2;
        }

        // As aidudes::Assign_Additional_Unblockaded_Farmers, from the farmers there are.
        void Feed_(const s_player& empire, std::vector<s_place>* places) {
            while (Hungry_(empire)) {
                std::vector<s_move> moves;
                for (s_place& place : *places) {
                    if (empire.surplus_freighters < 1 && !Lacks_Food_(*place.colony)) continue;
                    for (const POP::e_prof from : {POP::PROF_SCIENTIST, POP::PROF_WORKER}) moves.push_back(Best_Hand_(place, from, POP::PROF_FARMER));
                }
                const s_move* done = Do_Best_(&moves);
                if (done == nullptr) return;
                COLCALC::Colony_Calculation(done->place->index);
            }
        }

        // Farmers of a poor field for those of a better one, as far as the computer would have them there.
        void Swap_Farmers_(const s_player& empire, const building_worth::s_rates& rates, std::vector<s_place>* places) {
            while (true) {
                s_move leaves, comes;
                for (s_place& place : *places) {
                    const int32_t over = place.Farmers_Over();
                    if (over > 0) {
                        const s_move move = Best_Hand_(place, POP::PROF_FARMER, place.Instead_Of_Farming());
                        if (move.hand >= 0 && (leaves.hand < 0 || move.gain > leaves.gain)) leaves = move;
                    } else if (over < 0) {
                        const bool worker = place.Now().at[POP::PROF_WORKER] > place.anew.at[POP::PROF_WORKER];
                        const s_move move = Best_Hand_(place, worker ? POP::PROF_WORKER : POP::PROF_SCIENTIST, POP::PROF_FARMER);
                        if (move.hand >= 0 && (comes.hand < 0 || move.gain > comes.gain)) comes = move;
                    }
                }
                if (leaves.hand < 0 || comes.hand < 0 || !Exchange_(comes, leaves, rates)) return;
                COLCALC::Colony_Calculation(comes.place->index);
                COLCALC::Colony_Calculation(leaves.place->index);
                if (!Hungry_(empire)) continue;
                Set_(leaves, leaves.from);
                Set_(comes, comes.from);
                COLCALC::Colony_Calculation(comes.place->index);
                COLCALC::Colony_Calculation(leaves.place->index);
                return;
            }
        }

        // The food of everybody born within BIRTHS_AHEAD turns.
        int32_t Food_For_Births_(const std::vector<s_place>& places) {
            int32_t births = 0;  // in thousandths, a turn
            for (const s_place& place : places) {
                for (const int16_t growth : place.colony->pop_growth) births += std::max<int32_t>(0, growth);
            }
            return (births * BIRTHS_AHEAD + 999) / 1000;
        }

        void Release_Farmers_(const s_player& empire, std::vector<s_place>* places) {
            const int32_t reserve = Food_For_Births_(*places);
            int32_t over = std::accumulate(places->begin(), places->end(), 0, [](int32_t sum, const s_place& place) { return sum + place.Farmers_Over(); });
            for (; over > 0; --over) {
                std::vector<s_move> moves;
                for (s_place& place : *places) {
                    if (place.Farmers_Over() > 0) moves.push_back(Best_Hand_(place, POP::PROF_FARMER, place.Instead_Of_Farming()));
                }
                const int32_t freighters = empire.surplus_freighters;
                const s_move* done = Do_Best_(&moves);
                if (done == nullptr) return;
                COLCALC::Colony_Calculation(done->place->index);
                // The food has to be there, and where it is shipped in from now on, the freighters for it too.
                const bool carried = empire.surplus_freighters >= (empire.surplus_freighters < freighters ? reserve : 0);
                if (empire.surplus_food >= reserve && carried) continue;
                Set_(*done, done->from);
                COLCALC::Colony_Calculation(done->place->index);
                return;
            }
        }

        // The present hands will soon have finished it. For the goods of an empty treasury nobody leaves science either: a tax costs half as much.
        bool Short_Work_(s_colony& colony) {
            const int16_t head = colony.producing[0];
            if (head == COLONY_PRODUCTION_AI_TRADE_GOODS) return true;
            const int32_t cost = COLCALC::Colony_Product_Cost(&colony, head);
            if (cost <= 0) return false;
            const int32_t left = cost - colony.production_spent - colony.bought_outright;
            if (left <= 0) return true;
            const int32_t makes = colony.production[ECON_INDUSTRY] - colony.maintenance[ECON_INDUSTRY];
            return makes > 0 && left <= makes * SHORT_WORK;
        }

        s_move Share_(s_place& place, bool to_work) {
            return to_work ? Best_Hand_(place, POP::PROF_SCIENTIST, POP::PROF_WORKER) : Best_Hand_(place, POP::PROF_WORKER, POP::PROF_SCIENTIST);
        }

        // Between industry and science: as many as the empire has too few of, but for one, and pairs of colonies that gain by the exchange.
        void Share_Out_(const building_worth::s_rates& rates, std::vector<s_place*> places) {
            int32_t lacks = std::accumulate(places.begin(), places.end(), 0, [](int32_t sum, const s_place* place) { return sum + place->Workers_Short(); });
            const bool to_work = lacks > 0;
            // Where the most are to move first: one order moves them all.
            std::stable_sort(places.begin(), places.end(),
                [](const s_place* a, const s_place* b) { return std::abs(a->Workers_Short()) > std::abs(b->Workers_Short()); });
            for (s_place* place : places) {
                while (std::abs(lacks) > 1 && place->Workers_Short() * lacks > 0 && Do_(Share_(*place, to_work))) lacks += to_work ? -1 : 1;
            }
            while (true) {
                s_move works, studies;
                for (s_place* place : places) {
                    const int32_t wanted = place->Workers_Short();
                    if (wanted == 0) continue;
                    s_move& best = wanted > 0 ? works : studies;
                    const s_move move = Share_(*place, wanted > 0);
                    if (move.hand >= 0 && (best.hand < 0 || move.gain > best.gain)) best = move;
                }
                if (works.hand < 0 || studies.hand < 0 || !Exchange_(studies, works, rates)) return;
            }
        }

        // What the empire makes a turn for its log: units of industry.
        double Output_(const std::vector<s_place>& places) {
            double output = 0;
            for (const s_place& place : places) {
                output += place.colony->production[ECON_INDUSTRY] + building_worth::RESEARCH_RATE * place.colony->production[ECON_RESEARCH];
            }
            return output;
        }
    } // namespace

    bool Enabled(int16_t player) {
        return building_worth::Enabled(player) && building_worth::Seated(player, advisor::rules_steady_hands, advisor::steady_hands_scope);
    }

    std::vector<s_people> Remember(const aidudes::s_ai_colony_context& ctx) {
        std::vector<s_people> people;
        for (const auto& info : ctx.work->colonies) {
            const s_colony& colony = ctx.world->colonies[legacy_world::Slot(info.colony_id)];
            people.push_back({info.colony_id, {}});
            for (int32_t i = 0; i < colony.n_pops; ++i) people.back().pops.push_back(POP::Load(&colony.pop[i]));
        }
        return people;
    }

    void Keep(aidudes::s_ai_colony_context* ctx, int16_t player, const std::vector<s_people>& before) {
        const s_player& empire = *ctx->p_ai;
        std::vector<s_place> places;
        std::vector<s_people> anew;
        for (const s_people& people : Remember(*ctx)) {
            const auto index = legacy_world::Index(people.colony);
            const auto was = std::find_if(before.begin(), before.end(), [&people](const s_people& p) { return p.colony == people.colony; });
            if (!index || was == before.end() || was->pops.size() != people.pops.size()) return;
            s_colony& colony = ctx->world->colonies[legacy_world::Slot(people.colony)];
            const auto& infos = ctx->work->colonies;
            const auto info = std::find_if(infos.begin(), infos.end(), [&people](const auto& i) { return i.colony_id == people.colony; });
            if (info - infos.begin() < static_cast<ptrdiff_t>(ctx->work->blockaded_count)) continue;
            const bool researching = EVENTS::Event_Check_Colony_Researching(*index) != 0;
            places.push_back({*index, &colony, Count_(colony), researching,
                researching || (colony.producing[0] == COLONY_PRODUCTION_TRADE_GOODS && empire.do_not_research == 0)});
            anew.push_back(people);
        }
        if (places.empty()) return;
        const int32_t food = std::min<int32_t>(0, empire.surplus_food), freighters = std::min<int32_t>(0, empire.surplus_freighters);
        const double output = Output_(places);

        for (const s_place& place : places) {
            const auto was = std::find_if(before.begin(), before.end(), [&](const s_people& p) { return legacy_world::Index(p.colony) == place.index; });
            for (size_t i = 0; i < was->pops.size(); ++i) {
                uint32_t pop = was->pops[i];
                if (!POP::Is_Android_Or_Native(pop)) {
                    POP::Set_Assigned(&pop, true);
                } else if (empire.do_not_research != 0 && POP::Is_Scientist(pop)) {
                    POP::Set_Assigned(&pop, false);  // as aidudes::Assign_Required_Colonists
                }
                POP::Store(&place.colony->pop[i], pop);
            }
        }
        COLCALC::Do_Player_Colony_Calculations(player);

        for (s_place& place : places) {
            while (!Enough_Workers_(place)) {
                if (!Do_(Best_Hand_(place, POP::PROF_SCIENTIST, POP::PROF_WORKER)) && !Do_(Best_Hand_(place, POP::PROF_FARMER, POP::PROF_WORKER))) break;
            }
            while (place.idle && Do_(Best_Hand_(place, POP::PROF_WORKER, POP::PROF_SCIENTIST))) {}
        }
        COLCALC::Do_Player_Colony_Post_Production(player);
        Feed_(empire, &places);
        const building_worth::s_rates rates = building_worth::Rates(player);
        Swap_Farmers_(empire, rates, &places);
        Release_Farmers_(empire, &places);
        std::vector<s_place*> open;
        for (s_place& place : places) {
            if (!place.idle && !Short_Work_(*place.colony)) open.push_back(&place);
        }
        Share_Out_(rates, std::move(open));
        COLCALC::Do_Player_Colony_Calculations(player);

        const bool whole = empire.surplus_food < food || empire.surplus_freighters < freighters;
        if (whole) {  // food made of industry (replicators): the original's arrangement
            for (size_t i = 0; i < places.size(); ++i) {
                for (size_t k = 0; k < anew[i].pops.size(); ++k) POP::Store(&places[i].colony->pop[k], anew[i].pops[k]);
            }
            COLCALC::Do_Player_Colony_Calculations(player);
        }
        if (!AIBUILD::best_play) {  // for the benches: what the steadiness costs, on one and the same state
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "steady: stardate %d, player %d, anew %.0f, kept %.0f, food %d, whole %d", (int)MOX::stardate, (int)player, output,
                Output_(places), (int)empire.surplus_food, (int)whole);
        }
    }
} // namespace steady_hands
