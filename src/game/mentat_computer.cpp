#include "pch.h"

#include "game/mentat_computer.h"

#include "game/advisor.h"
#include "game/aibuild.h"
#include "game/aidata.h"
#include "game/aidudes.h"
#include "game/aipower.h"
#include "game/aitech.h"
#include "game/colbldg.h"
#include "game/colcalc.h"
#include "game/ken.h"
#include "game/legacy_world.h"
#include "game/mentat.h"
#include "game/mox.h"
#include "game/pop.h"
#include "game/random.h"

#include <memory>

namespace mentat {
    namespace {
        constexpr int32_t RESEARCH_DONE = 3;  // s_player::tech_fields
        constexpr int32_t SHIP_IN_REFIT = 4;  // s_ship_data::status, ai_empire_production.cpp

        template <typename T>
        struct s_kept_array {
            s_kept_array(T* data, int32_t count) : live(data), copy(data, data + count) {}
            ~s_kept_array() { std::copy(copy.begin(), copy.end(), live); }
            s_kept_array(const s_kept_array&) = delete;
            s_kept_array& operator=(const s_kept_array&) = delete;
            T* live;
            std::vector<T> copy;
        };

        template <typename T>
        struct s_kept_value {
            explicit s_kept_value(T* value) : live(value), copy(*value) {}
            ~s_kept_value() { *live = copy; }
            s_kept_value(const s_kept_value&) = delete;
            s_kept_value& operator=(const s_kept_value&) = delete;
            T* live;
            T copy;
        };

        // The game's state, put back at the end of the scope. Everything the computer's economy writes is in these arrays.
        struct s_kept_game {
            explicit s_kept_game(int16_t index) : player(index), seed(game_random::Get_Random_Seed()) {
                if (const advisor::s_directive* now = advisor::Get_Directive(static_cast<uint8_t>(player))) {
                    directive = *now;
                    has_directive = true;
                }
            }
            ~s_kept_game() {
                game_random::Set_Random_Seed(seed);
                advisor::s_directive none;
                advisor::Set_Directive(static_cast<uint8_t>(player), has_directive ? &directive : &none);
            }
            s_kept_game(const s_kept_game&) = delete;
            s_kept_game& operator=(const s_kept_game&) = delete;
            const int16_t player;
            const uint32_t seed;
            advisor::s_directive directive;
            bool has_directive = false;
            s_kept_array<s_player> players{MOX::player, MAX_PLAYERS};
            s_kept_array<s_colony> colonies{MOX::colony, MAX_COLONIES};
            s_kept_array<s_planet_data> planets{MOX::planet, MAX_PLANETS};
            s_kept_array<s_star_data> stars{MOX::star, MAX_STARS};
            s_kept_array<s_ship_data> ships{MOX::ship, MAX_SHIPS};
            s_kept_array<s_leader_data> leaders{MOX::leaders, MAX_LEADERS};
            s_kept_value<int16_t> colony_count{&MOX::NUM_COLONIES};
            s_kept_value<int16_t> ship_count{&MOX::NUM_SHIPS};
            s_kept_value<game::s_view> view{&game::current};
            s_kept_value<int16_t> no_bonus{&COLCALC::no_bonus_player};
            s_kept_value<bool> advised{&advisor::enabled};
            s_kept_value<bool> read_only{&AIPOWER::read_only_strength};
        };

        bool Settled_(const s_colony& colony, int16_t player) {
            return colony.owner == player && colony.outpost_flag == 0 && colony.n_pops > 0 && colony.planet >= 0;
        }

        // Empires not met and ships on their way that the player does not see are not known to the player's side.
        void Hide_Unseen_(AIDATA::s_state* ai, int16_t player, bool threat) {
            const s_player& me = MOX::player[player];
            AIDATA::s_empire_assessment& empire = ai->players[player].empire;
            bool met = false;
            for (int32_t other = 0; other < MOX::NUM_PLAYERS && other < MAX_PLAYERS; ++other) {
                if (other == player) continue;
                if (me.contact[other] != 0) {
                    met = true;
                } else if (empire.reachable_players[other]) {
                    empire.reachable_players[other] = false;
                    --empire.reachable_player_count;
                }
            }
            for (int16_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                if (!Settled_(MOX::colony[i], player)) continue;
                if (!threat) ai->colonies[legacy_world::Colony_Id(i)].other_player_arrivals = false;
                if (met) continue;
                AIDATA::s_star_player_assessment& around =
                    ai->stars[legacy_world::Star_Id(MOX::planet[MOX::colony[i].planet].star_index)].neighborhood.per_player[player];
                around.treaty_partners_in_range = around.neutral_players_in_range = 0;
                around.hostile_players_in_range = around.players_only_in_extended_range = 0;
            }
        }

        void Count_(const s_colony& colony, int32_t (&hands)[3]) {
            for (int32_t i = 0; i < colony.n_pops; ++i) {
                const uint32_t work = POP::Get_Prof(POP::Load(&colony.pop[i]));
                if (work < std::size(hands)) ++hands[work];
            }
        }

        // The build list's entry for the head of a queue: a ship made for the queue goes by its kind.
        int16_t Product_(int16_t head) {
            if (head == COLONY_PRODUCTION_AI_UNASSIGNED) return COLONY_PRODUCTION_NONE;
            if (head == COLONY_PRODUCTION_AI_TRADE_GOODS) return COLONY_PRODUCTION_TRADE_GOODS;
            if (!COLBLDG::Colony_Production_Is_Queued_Ship(head)) return head;
            if (MOX::ship[COLBLDG::Colony_Production_Ship_Index(head)].status == SHIP_IN_REFIT) return COLONY_PRODUCTION_REFIT;
            const s_ship_design& ship = MOX::ship[COLBLDG::Colony_Production_Ship_Index(head)].d;
            if (ship.ship_type == SHIP_TYPE_COLONY) return COLONY_PRODUCTION_COLONY_SHIP;
            if (ship.ship_type == SHIP_TYPE_OUTPOST) return COLONY_PRODUCTION_OUTPOST_SHIP;
            if (ship.ship_type == SHIP_TYPE_TRANSPORT) return COLONY_PRODUCTION_TRANSPORT_SHIP;
            if (ship.size >= SHIP_SIZE_DOOM_STAR) return COLONY_PRODUCTION_DOOM_STAR;
            return COLBLDG::Colony_Production_From_Ship_Design_Index(static_cast<int16_t>(ship.size));
        }
    } // namespace

    s_computer_turn Computer_Turn(int16_t player, const advisor::s_directive* directive) {
        s_computer_turn turn;
        if (player < 0 || player >= MAX_PLAYERS || player >= MOX::NUM_PLAYERS || MOX::player == nullptr || MOX::NUM_COLONIES <= 0) return turn;
        const bool threat = Warships_Near_Colonies(player);
        const s_kept_game kept(player);
        s_player& me = MOX::player[player];
        // The dice of the rules, thrown as the computer throws them: a weight is a share of the industry over many turns, and the
        // heaviest alone would build nothing but spies. The seed is the turn's own: the advice stays the same through the turn, and says
        // nothing of what the game will draw.
        game_random::Set_Random_Seed((static_cast<uint32_t>(MOX::stardate) * 8u + static_cast<uint32_t>(player) + 1u) * 2654435761u);
        AIPOWER::read_only_strength = true;
        if (me.objectives == PLAYER_OBJECTIVE_HUMAN) {
            COLCALC::no_bonus_player = player;
            me.objectives = static_cast<decltype(me.objectives)>(KEN::Race_Objective(me));
        }
        if (directive != nullptr) {
            advisor::enabled = true;
            advisor::s_directive now = *directive;
            now.issued_stardate = MOX::stardate;
            now.expires_stardate = MOX::stardate + 1;
            advisor::Set_Directive(static_cast<uint8_t>(player), &now);
            if (advisor::rules_objectives && now.objective <= PLAYER_OBJECTIVE_ECOLOGIST) me.objectives = now.objective;
        }
        const game::s_view world = legacy_world::World();
        game::current = world;
        const auto ai = std::make_unique<AIDATA::s_state>();
        if (!AIDATA::Compute_AI_Data(ai.get(), &world)) return turn;
        Hide_Unseen_(ai.get(), player, threat);
        AIBUILD::Compute_Empire_Building_Needs(ai.get(), &world);
        const AIDATA::s_build_needs needs = ai->players[player].build;
        turn.fleet = needs.combat_strength.total;
        turn.fleet_wanted = needs.combat_strength.additional_wanted;
        turn.freighters_wanted = needs.freighter_groups_wanted;
        turn.spies_wanted = needs.spies.additional_wanted;
        turn.transports_wanted = needs.transports.additional_wanted;

        auto& work = ai->players[player].colony_work;
        aidudes::s_ai_colony_context context{legacy_world::Player_Id(player), &me, &work, &world, false};
        aidudes::Collect_AI_Colonies(&context);
        if (work.colonies.empty()) return turn;
        aidudes::Colony_AI_Steps(ai.get(), &context);

        const std::vector<s_colony>& before = kept.colonies.copy;
        for (int32_t i = 0; i < kept.colony_count.copy; ++i) {
            const s_colony& was = before[i];
            s_colony& is = MOX::colony[i];
            if (!Settled_(was, player) || !Settled_(is, player)) continue;
            const int32_t net = is.production[ECON_INDUSTRY] - is.maintenance[ECON_INDUSTRY];
            if (is.bought_outright != 0 && was.bought_outright == 0) {
                s_colony copy = was;
                turn.purchases.push_back({.colony = i, .price = COLCALC::Colony_Cost_To_Buy_Producing_Product(&copy),
                    .turns = COLCALC::Colony_N_Turns_To_Produce(&copy)});
            }
            if (is.producing[0] != was.producing[0]) {
                s_queue_plan plan;
                plan.colony = i;
                plan.before = was.producing[0];
                plan.product = Product_(is.producing[0]);
                if (plan.product != COLONY_PRODUCTION_NONE) {
                    plan.cost = COLCALC::Colony_Product_Cost(&is, is.producing[0]);
                    plan.turns = net > 0 && plan.cost > 0 ? (plan.cost + net - 1) / net : 0;
                    turn.queues.push_back(plan);
                }
            }
            s_job_plan jobs;
            jobs.colony = i;
            Count_(was, jobs.hands);
            Count_(is, jobs.wanted);
            if (std::equal(std::begin(jobs.hands), std::end(jobs.hands), std::begin(jobs.wanted))) continue;
            const s_colony* const both[] = {&was, &is};
            for (int32_t k = 0; k < 2; ++k) {
                jobs.food[k] = both[k]->production[ECON_FOOD];
                jobs.industry[k] = both[k]->production[ECON_INDUSTRY] - both[k]->maintenance[ECON_INDUSTRY];
                jobs.research[k] = both[k]->production[ECON_RESEARCH];
            }
            turn.jobs.push_back(jobs);
        }

        const int32_t field = static_cast<uint8_t>(me.current_research_field);
        if (field <= 0 || field >= TECH_FIELD_COUNT || me.tech_fields[field] == RESEARCH_DONE) {
            aitech::Compute_AI_Tech_Info(ai.get(), &world);
            aitech::AI_Tech_Select(&world, &me);
            turn.field = static_cast<uint8_t>(me.current_research_field);
            turn.application = static_cast<uint8_t>(me.current_research_application);
        }
        turn.valid = true;
        return turn;
    }
} // namespace mentat
