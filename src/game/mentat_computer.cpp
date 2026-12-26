#include "pch.h"

#include "game/mentat_computer.h"

#include "game/advisor.h"
#include "game/advisor_apply.h"
#include "game/aibuild.h"
#include "game/aidata.h"
#include "game/aidudes.h"
#include "game/aimove.h"
#include "game/aipower.h"
#include "game/aitech.h"
#include "game/battle_lessons.h"
#include "game/colbldg.h"
#include "game/colcalc.h"
#include "game/diplomac.h"
#include "game/diplomacy_memory.h"
#include "game/embargo.h"
#include "game/events.h"
#include "game/initship.h"
#include "game/ken.h"
#include "game/legacy_world.h"
#include "game/mentat.h"
#include "game/mentat_economy.h"
#include "game/mentat_turn.h"
#include "game/refit_rules.h"
#include "game/mox.h"
#include "game/newtech.h"
#include "game/npcdiplo.h"
#include "game/opinion.h"
#include "game/pacts.h"
#include "game/pop.h"
#include "game/random.h"
#include "game/rivalry.h"
#include "game/shipmove.h"
#include "game/shipstak.h"

#include <array>
#include <limits>
#include <memory>

namespace mentat {
    namespace {
        constexpr int32_t RESEARCH_OFFERED = 2;  // s_player::tech_fields: on the science screen now
        constexpr int32_t RESEARCH_DONE = 3;
        constexpr int32_t SHIP_IN_ORBIT = 0;  // s_ship_data::status
        using refit_rules::SHIP_IN_REFIT;
        constexpr int32_t SHIP_GONE = 5;
        constexpr int8_t MISSION_BUSY = 4;    // s_ship_data::mission: Compute_AI_Data leaves such ships out of the free ones
        constexpr int32_t JOBS_PERCENT = 10;  // of the empire's colonists: a smaller change of work is not worth the clicks,
        constexpr int32_t RANGE_TURNS = 80;      // range research that takes longer than this does not go before the rest
        constexpr int32_t PEACE_RECOVERY = 10;   // a turn: what a refusal or the declaration took from the score of a peace comes back
        constexpr int32_t PEACE_WAIT_MOST = 30;  // turns
        constexpr size_t RESEARCH_MEASURED = 3;  // the fields whose building is measured: each costs two counts of the empire
        constexpr int32_t JOBS_COLONY = 3;    // unless it moves this many in one colony, or the empire is short of food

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
            s_kept_value<bool> best_play{&AIBUILD::best_play};
            s_kept_value<uint32_t> steady_dice{&AIBUILD::steady_dice};
            s_kept_value<bool> no_warships{&AIBUILD::no_warships};
            s_kept_value<bool> met_only{&newtech::met_rivals_only};
            s_kept_value<bool> own_output{&newtech::research_uses_own_output};
            s_kept_value<bool> expansion{&AIBUILD::rules.strategic.expansion.enabled};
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

        // Trade goods and housing never end: a colony at one of them is idle, and the other in its place is no step worth a word.
        bool Goods_(int16_t head) {
            return head == COLONY_PRODUCTION_TRADE_GOODS || head == COLONY_PRODUCTION_AI_TRADE_GOODS || head == COLONY_PRODUCTION_HOUSING;
        }

        // The colony ship of `plan` takes too long: a Colony Base where a colony can build one, else an outpost ship in its place
        // (the author's decision of 17.12.2026). False when neither comes out within SHIP_TURNS.
        bool Settle_Sooner_(int16_t player, int32_t free_sites, s_queue_plan* plan) {
            plan->ship_turns = std::max(0, plan->turns);
            const s_base_site base = Colony_Base_Site(player);
            if (base.colony >= 0 && base.turns <= SHIP_TURNS && MOX::colony[base.colony].producing[0] != BUILDING_COLONY_BASE) {
                plan->colony = base.colony;
                plan->before = MOX::colony[base.colony].producing[0];
                plan->product = BUILDING_COLONY_BASE;
                plan->planet = base.planet;
                plan->cost = COLCALC::Colony_Product_Cost(&MOX::colony[base.colony], BUILDING_COLONY_BASE);
                plan->turns = base.turns;
                return true;
            }
            s_colony& colony = MOX::colony[plan->colony];
            const s_star_data& at = MOX::star[MOX::planet[colony.planet].star_index];
            const int32_t ships = Settler_Ships(player, COLONY_PRODUCTION_OUTPOST_SHIP, SHIP_TYPE_OUTPOST);
            plan->planet = Outpost_Planet_Target(player, at.x, at.y, true, std::max(0, ships - free_sites), &plan->opens);
            if (plan->planet < 0 || COLCALC::Colony_Can_Build_Product(&colony, COLONY_PRODUCTION_OUTPOST_SHIP) != 1) return false;
            plan->product = COLONY_PRODUCTION_OUTPOST_SHIP;
            plan->cost = COLCALC::Colony_Product_Cost(&colony, COLONY_PRODUCTION_OUTPOST_SHIP);
            plan->turns = Queue_Turns(colony, plan->cost, true);
            return plan->turns > 0 && plan->turns <= SHIP_TURNS;
        }

        // What the building of `plan` changes: the empire worked out without it and with it, the colonists where the computer puts them.
        void Measure_(int16_t player, s_queue_plan* plan) {
            s_colony& colony = MOX::colony[plan->colony];
            const s_player& me = MOX::player[player];
            const auto figures = [&colony, &me]() {
                int32_t growth = 0;
                for (const int16_t part : colony.pop_growth) growth += part;
                return std::array<int32_t, 8>{me.surplus_food, colony.production[ECON_INDUSTRY] - colony.maintenance[ECON_INDUSTRY],
                    me.research_produced, me.surplus_bc, colony.morale, Colony_Max_Population(colony), growth,
                    me.command_points};
            };
            COLCALC::Do_Player_Colony_Calculations(player);
            const auto without = figures();
            colony.buildings[plan->product] = 1;
            COLCALC::Do_Player_Colony_Calculations(player);
            const auto with = figures();
            colony.buildings[plan->product] = 0;
            plan->measured = true;
            plan->food = with[0] - without[0];
            plan->industry = with[1] - without[1];
            plan->research = with[2] - without[2];
            plan->bc = with[3] - without[3];
            plan->morale = with[4] - without[4];
            plan->population = with[5] - without[5];
            plan->growth = with[6] - without[6];
            plan->command = with[7] - without[7];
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

    namespace {
    // The dice of the rules, thrown as the computer throws them: a weight is a share of the industry over many turns, and the heaviest
    // alone would build nothing but spies. The seed holds for ten turns, so that a queue the player has not touched does not hear of
    // another building every turn (a settlement of one colonist: farms, a factory, biospheres and barracks in five turns); it says
    // nothing of what the game will draw.
    constexpr uint32_t DICE_TURNS = 10;
    void Throw_Dice_(int16_t player) {
        const uint32_t span = static_cast<uint32_t>(MOX::stardate) / DICE_TURNS;
        const uint32_t seed = (span * 8u + static_cast<uint32_t>(player) + 1u) * 2654435761u;
        game_random::Set_Random_Seed(seed);
        AIBUILD::steady_dice = seed | 1u;
    }

    // The computer sits down in the player's place, on a game that is kept: its dice, the leaning of the race, the strategy.
    game::s_view Sit_Down_(int16_t player, const advisor::s_directive* directive, bool settlers) {
        s_player& me = MOX::player[player];
        Throw_Dice_(player);
        AIPOWER::read_only_strength = true;
        AIBUILD::best_play = true;
        newtech::met_rivals_only = true;
        newtech::research_uses_own_output = true;
        if (!settlers) AIBUILD::rules.strategic.expansion.enabled = false;
        if (me.objectives == PLAYER_OBJECTIVE_HUMAN) {
            COLCALC::no_bonus_player = player;
            me.objectives = static_cast<decltype(me.objectives)>(KEN::Race_Objective(me));
            // Only a computer's own turn takes this mark off (aitech::AI_Tech_Select): on a player it stays from the first technology on,
            // and the computer in their seat would throw every queue anew each turn (aidudes::Clear_Build_Queues_If_New_Tech).
            me.got_new_app = 0;
        }
        if (directive != nullptr) {
            advisor::enabled = true;
            advisor::s_directive now = *directive;
            now.issued_stardate = MOX::stardate;
            now.expires_stardate = MOX::stardate + 1;
            if (!settlers) now.weights[advisor::WEIGHT_COLONIZATION] = advisor::LEVEL_LOW;
            advisor::Set_Directive(static_cast<uint8_t>(player), &now);
            if (advisor::rules_objectives && now.objective <= PLAYER_OBJECTIVE_ECOLOGIST) me.objectives = now.objective;
        }
        game::current = legacy_world::World();
        return game::current;
    }

    constexpr int32_t DESIGN_GAIN = 125;  // per cent: a new design is worth the player's trouble from here on

    // The computer keeps its designs by hull, a player in any order: in its seat the slot of every hull holds the player's best design of
    // it. Returns the slots they stand in, -1 for a hull with none.
    std::array<int32_t, SHIP_SIZE_DOOM_STAR> Designs_By_Hull_(int16_t player) {
        s_player& me = MOX::player[player];
        const std::vector<s_ship_design> own(std::begin(me.ship_designs), std::end(me.ship_designs));
        std::array<int32_t, SHIP_SIZE_DOOM_STAR> slots;
        slots.fill(-1);
        for (int32_t i = 0; i < static_cast<int32_t>(own.size()); ++i) {
            const s_ship_design& d = own[i];
            if (d.name[0] == 0 || d.cost <= 0 || d.ship_type != SHIP_TYPE_COMBAT || d.size < 0 || d.size >= SHIP_SIZE_DOOM_STAR) continue;
            int32_t& slot = slots[d.size];
            if (slot < 0 || refit_rules::Fighting_Power(player, d) > refit_rules::Fighting_Power(player, own[slot])) slot = i;
        }
        for (size_t hull = 0; hull < slots.size(); ++hull) {
            if (slots[hull] >= 0) me.ship_designs[hull] = own[slots[hull]];
        }
        return slots;
    }

    // `settlers`: a free planet waits for a colony ship or a base.
    s_computer_turn Play_(int16_t player, const advisor::s_directive* directive, bool settlers) {
        s_computer_turn turn;
        if (player < 0 || player >= MAX_PLAYERS || player >= MOX::NUM_PLAYERS || MOX::player == nullptr || MOX::NUM_COLONIES <= 0) return turn;
        const bool threat = Warships_Near_Colonies(player);
        const bool costly = !Fleet_Affordable(player, 0, false);
        const s_kept_game kept(player);
        s_player& me = MOX::player[player];
        const game::s_view world = Sit_Down_(player, directive, settlers);
        AIBUILD::no_warships = costly;
        const auto hulls = Designs_By_Hull_(player);
        const auto ai = std::make_unique<AIDATA::s_state>();
        if (!AIDATA::Compute_AI_Data(ai.get(), &world)) return turn;
        Hide_Unseen_(ai.get(), player, threat);
        std::erase_if(ai->players[player].refits, [&hulls](const AIDATA::s_refit_candidate& candidate) {  // no design of the hull to refit to
            const int32_t hull = MOX::ship[legacy_world::Slot(candidate.ship_id)].d.size;
            return hull < 0 || hull >= SHIP_SIZE_DOOM_STAR || hulls[hull] < 0;
        });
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
            // What the computer puts in the queue and buys in one turn is a line of the queue first, and a purchase once it stands there.
            if (is.bought_outright != 0 && was.bought_outright == 0 && is.producing[0] == was.producing[0]) {
                s_colony copy = was;
                turn.purchases.push_back({.colony = i, .price = COLCALC::Colony_Cost_To_Buy_Producing_Product(&copy),
                    .turns = COLCALC::Colony_N_Turns_To_Produce(&copy)});
            }
            if (is.producing[0] != was.producing[0] && !(Goods_(is.producing[0]) && Goods_(was.producing[0]))) {
                s_queue_plan plan;
                plan.colony = i;
                plan.before = was.producing[0];
                plan.product = Product_(is.producing[0]);
                if (plan.product != COLONY_PRODUCTION_NONE && plan.product != Product_(was.producing[0])) {
                    plan.cost = COLCALC::Colony_Product_Cost(&is, is.producing[0]);
                    // With the colonists where the player has them, as the build window counts: the computer has moved them already, and
                    // its moves are advised apart, the small ones not at all (Keep_Worth_While_).
                    s_colony own = was;
                    plan.turns = Queue_Turns(own, plan.cost, true);
                    if (plan.product == COLONY_PRODUCTION_REFIT) {
                        plan.ship = COLBLDG::Colony_Production_Ship_Index(is.producing[0]);
                        plan.design = hulls[MOX::ship[plan.ship].d.size];
                    }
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

        for (s_queue_plan& plan : turn.queues) {
            if (COLBLDG::Colony_Production_Is_Building(plan.product) && plan.product != BUILDING_COLONY_BASE) Measure_(player, &plan);
        }
        turn.valid = true;
        return turn;
    }

    // The computer sets every colonist anew each turn, and the balance of science and industry sways by one: half of its moves were taken
    // back within three turns (bench author4, 24.12.2026). It costs the computer nothing and a player their clicks. Left are the
    // farmers while food is short, and changes of a size.
    void Keep_Worth_While_(int16_t player, std::vector<s_job_plan>* jobs) {
        bool hungry = MOX::player[player].surplus_food < 0;
        int32_t colonists = 0, moved = 0;
        for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
            const s_colony& colony = MOX::colony[i];
            if (!Settled_(colony, player)) continue;
            colonists += colony.n_pops;
            hungry = hungry || colony.maintenance[ECON_FOOD] - colony.production[ECON_FOOD] - colony.imports[ECON_FOOD] > 0;
        }
        const auto moves = [](const s_job_plan& plan) {
            int32_t count = 0;
            for (size_t i = 0; i < std::size(plan.hands); ++i) count += std::max(0, plan.wanted[i] - plan.hands[i]);
            return count;
        };
        for (const s_job_plan& plan : *jobs) moved += moves(plan);
        if (moved * 100 >= colonists * JOBS_PERCENT && moved > 1) return;
        std::erase_if(*jobs, [&](const s_job_plan& plan) {
            return moves(plan) < JOBS_COLONY && !(hungry && plan.wanted[POP::PROF_FARMER] > plan.hands[POP::PROF_FARMER]);
        });
    }

    // What holds for a player on top of the computer's rules, on the game's own state again.
    void Settle_Turn_(int16_t player, s_computer_turn* turn) {
        // The purchases together leave the treasury its reserve (the author's decision of 17.12.2026), and what is finished this turn
        // anyway is not bought.
        int32_t left = MOX::player[player].bc - Treasury_Reserve(player);
        std::erase_if(turn->purchases, [&left](const s_purchase_plan& plan) {
            if (plan.price > left || plan.turns == 1) return true;
            left -= plan.price;
            return false;
        });
        // The planet of a Colony Base the computer chose itself.
        for (s_queue_plan& plan : turn->queues) {
            if (plan.product != BUILDING_COLONY_BASE || plan.planet >= 0) continue;
            for (const int16_t planet : MOX::star[MOX::planet[MOX::colony[plan.colony].planet].star_index].planet_index) {
                if (planet < 0 || planet >= MAX_PLANETS || MOX::planet[planet].planet_type != PLANET_TYPE_PLANET || MOX::planet[planet].colony_index >= 0) continue;
                plan.planet = planet;
                break;
            }
        }
        Keep_Worth_While_(player, &turn->jobs);
    }

    // The turns to the end of the field in work, as the science screen counts them.
    int32_t Research_Turns_(s_player& me) {
        const int32_t field = static_cast<uint8_t>(me.current_research_field);
        if (field <= 0 || field >= TECH_FIELD_COUNT || me.tech_fields[field] == RESEARCH_DONE) return 0;
        if (me.research_produced <= 0 || me.research_produced == 0x7FFF) return -1;
        if (COLCALC::Player_Research_Cost(&me, static_cast<int16_t>(field)) <= 0) return -1;
        return COLCALC::Player_N_Turns_Until_Research_Complete(&me);
    }

    // The building of `plan`, measured in the colony with the most people that lacks it.
    void Measure_Building_(int16_t player, s_research_plan* plan) {
        for (int16_t building = 1; building < BUILDING_COUNT; ++building) {
            if (TECHDATA::buildings[building].tech_app != static_cast<uint16_t>(plan->application)) continue;
            for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                const s_colony& colony = MOX::colony[i];
                if (!Settled_(colony, player) || colony.buildings[building] != 0) continue;
                if (plan->building.colony >= 0 && colony.n_pops <= MOX::colony[plan->building.colony].n_pops) continue;
                plan->building.colony = i;
            }
            if (plan->building.colony < 0) return;
            plan->building.product = building;
            plan->building.cost = COLCALC::Colony_Product_Cost(&MOX::colony[plan->building.colony], building);
            Measure_(player, &plan->building);
            return;
        }
    }

    // The fields the computer would take: once the one in work is done, or (`now`) were none in work.
    std::vector<s_research_plan> Research_(int16_t player, const advisor::s_directive* directive, bool now, bool explore) {
        std::vector<s_research_plan> plans;
        const bool boxed = explore && Boxed_In(player);
        const bool hungry = MOX::player[player].surplus_food < 0 && !Food_Building_Known(player);
        const bool peace = In_Peace(player);
        const s_kept_game kept(player);
        s_player& me = MOX::player[player];
        Sit_Down_(player, directive, true);
        const int32_t current = static_cast<uint8_t>(me.current_research_field);
        if (!now && current > 0 && current < TECH_FIELD_COUNT && me.tech_fields[current] != RESEARCH_DONE) {
            for (const int16_t app : TECHDATA::technology_fields[current].tech) {
                if (app <= 0 || app >= TECH_APP_COUNT || me.tech_applications[app] != TECH_RESEARCH_STATUS_AVAILABLE) continue;
                const bool learned = me.traits[TRAIT_CREATIVE] == 1 || app == static_cast<uint8_t>(me.current_research_application);
                me.tech_applications[app] = learned ? TECH_RESEARCH_STATUS_RESEARCHED : 0;
            }
            COLCALC::Advance_Player_Field(&me, current, false);
            me.research_accumulated = 0;
        }
        std::vector<newtech::s_tech_choice> choices = newtech::Tech_Choices(player);
        if (peace) Peaceful_First(&choices);
        for (const newtech::s_tech_choice& choice : choices) {
            if (std::any_of(plans.begin(), plans.end(), [&choice](const s_research_plan& plan) { return plan.field == choice.field; })) continue;
            plans.push_back({.field = choice.field, .application = choice.application});
        }
        // The author's two decisions look past the weights, which leave out a field that takes too long: the cheapest field offered now
        // with an application that `fits`.
        const auto first = [&plans, &me](e_research_rule rule, int32_t most, const auto& fits) {
            s_research_plan best{.rule = rule};
            int32_t cost = 0;
            for (int16_t app = 1; app < TECH_APP_COUNT; ++app) {
                const s_tech_app_data& data = TECHDATA::technology_applications[app];
                const int16_t field = data.tech_field_id;
                if (me.tech_applications[app] != TECH_RESEARCH_STATUS_AVAILABLE || field <= 0 || field >= TECH_FIELD_COUNT) continue;
                if (me.tech_fields[field] != RESEARCH_OFFERED || !fits(app)) continue;
                if (MOX::settings.strategic_combat_flag != 0 && data.in_strategic == 0) continue;
                const int32_t price = static_cast<int32_t>(TECHDATA::technology_fields[field].cost);
                if (price > most || (best.field != 0 && price >= cost)) continue;
                best.field = field;
                best.application = app;
                cost = price;
            }
            if (best.field == 0) return;
            std::erase_if(plans, [&best](const s_research_plan& plan) { return plan.field == best.field; });
            plans.insert(plans.begin(), best);
        };
        if (boxed) first(RESEARCH_BOXED, RANGE_TURNS * std::max<int32_t>(me.research_produced, 1), advisor::Is_Range_Application);
        if (hungry) first(RESEARCH_FOOD, std::numeric_limits<int32_t>::max(), Food_Application);
        if (plans.empty()) {
            const int16_t app = static_cast<int16_t>(newtech::Choose_Hyper_Advanced_Tech());
            if (app > 0 && app < TECH_APP_COUNT && me.tech_fields[TECHDATA::technology_applications[app].tech_field_id] == RESEARCH_OFFERED) {
                plans.push_back({.field = TECHDATA::technology_applications[app].tech_field_id, .application = app, .rule = RESEARCH_HYPER});
            }
        }
        for (s_research_plan& plan : plans) {
            me.current_research_field = static_cast<decltype(me.current_research_field)>(plan.field);
            plan.turns = Research_Turns_(me);
        }
        for (size_t i = 0; i < plans.size() && i < RESEARCH_MEASURED; ++i) Measure_Building_(player, &plans[i]);
        return plans;
    }

    s_computer_turn Economy_Turn_(int16_t player, const advisor::s_directive* directive, int32_t free_planets, int32_t free_sites) {
        s_computer_turn turn = Play_(player, directive, Planets_Covered(player, free_sites) < free_planets);
        const auto slow = std::find_if(turn.queues.begin(), turn.queues.end(),
            [](const s_queue_plan& plan) { return plan.product == COLONY_PRODUCTION_COLONY_SHIP && (plan.turns <= 0 || plan.turns > SHIP_TURNS); });
        if (slow == turn.queues.end()) {
            Settle_Turn_(player, &turn);
            return turn;
        }
        // The turn once more with no colony ship to build, and the base or the outpost ship in its place.
        s_queue_plan sooner = *slow;
        const bool found = Settle_Sooner_(player, free_sites, &sooner);
        turn = Play_(player, directive, false);
        if (found) {
            std::erase_if(turn.queues, [&sooner](const s_queue_plan& other) { return other.colony == sooner.colony; });
            turn.queues.insert(turn.queues.begin(), sooner);
        }
        Settle_Turn_(player, &turn);
        return turn;
    }

    // The hostile ships the player sees at a star or on their way there: their strength against the player, and whose it is most.
    struct s_hostile {
        int32_t strength = 0;
        int32_t owner = -1;
        uint16_t mask = 0;
    };
    s_hostile Hostile_At_(const game::s_view* world, int16_t player, int32_t star) {
        s_hostile found;
        int32_t most = 0;
        for (int16_t i = 0; i < MOX::NUM_SHIPS; ++i) {
            const s_ship_data& ship = MOX::ship[i];
            if (ship.owner < 0 || ship.owner == player || ship.status > 2 || ship.d.ship_type != SHIP_TYPE_COMBAT) continue;
            if (ship.owner < MAX_PLAYERS && !At_War_With(player, ship.owner)) continue;
            const auto location = legacy_world::Read_Ship_Location(&ship);
            if (!location || legacy_world::Slot(location->star_id) != static_cast<uint32_t>(star)) continue;
            const int32_t strength = std::max<int32_t>(1, AIPOWER::Ship_Strength_Vs_Ships(world, legacy_world::Ship_Id(i), legacy_world::Player_Id(player)));
            found.strength += strength;
            found.mask |= static_cast<uint16_t>(1u << ship.owner);
            if (strength > most) {
                most = strength;
                found.owner = ship.owner;
            }
        }
        return found;
    }

    // The foreign ships the player does not see leave the copy.
    void Hide_Ships_(int16_t player) {
        std::vector<int16_t> unseen;
        for (int16_t i = 0; i < MOX::NUM_SHIPS; ++i) {
            const s_ship_data& ship = MOX::ship[i];
            if (ship.owner < 0 || ship.owner == player || ship.status >= SHIP_GONE) continue;
            if (!SHIPSTAK::Is_Ship_Detected_By(i, static_cast<uint8_t>(player))) unseen.push_back(i);
        }
        for (const int16_t i : unseen) MOX::ship[i].status = SHIP_GONE;
    }

    // The strategy holds this neighbour for a rival or worse: no treaties with it.
    bool Wary_Of_(const advisor::s_directive* directive, int32_t other) {
        return directive != nullptr && directive->attitude[other] >= advisor::ATTITUDE_WARY && directive->attitude[other] <= advisor::ATTITUDE_WAR;
    }

    // What the computer in the player's seat wants of the neighbours, by the fleets the player sees.
    s_diplomacy_plan Diplomacy_(int16_t player, const advisor::s_directive* directive) {
        s_diplomacy_plan plan;
        const s_kept_game kept(player);
        Hide_Ships_(player);
        const game::s_view world = Sit_Down_(player, directive, true);
        const auto ai = std::make_unique<AIDATA::s_state>();
        if (!AIDATA::Compute_AI_Data(ai.get(), &world)) return plan;  // it reckons the fleets against each other
        const s_player& me = MOX::player[player];
        plan.rival = rivalry::Choice(player);
        plan.rival_drop = rivalry::Would_Drop(player);
        plan.embargo = embargo::Would_Declare(player);
        for (int16_t other = 0; other < MOX::NUM_PLAYERS && other < MAX_PLAYERS; ++other) {
            if (other == player || MOX::player[other].eliminated != 0 || me.contact[other] == 0) continue;
            for (int8_t& threat : MOX::player[other].threats) threat = 0;  // its quarrels are its own affair
            s_neighbour_plan& with = plan.with[other];
            if (At_War_With(player, other)) {
                with.quiet = static_cast<uint8_t>(me.time_since_last_attack[other]);
                with.peace = npcdiplo::Peace_Lull(player, other) < with.quiet;
                with.peace_in = std::max(0, diplomac::PEACE_QUIET_TURNS - static_cast<uint8_t>(MOX::player[other].time_since_last_attack[player]));
                // Their opinion of the player falls out of the score of a peace, and how weary of the war they are is not known.
                const bool memory = diplomac::alternate_diplomacy != 0;
                const int32_t score = diplomac::Proposal_Score(other, player, diplomac::Peace_Bar(other, player), memory ? 3 : 0) -
                    (memory ? diplomemory::War_Weariness(other, player) : 0);
                const int32_t heard = score + 101 - diplomac::PROPOSAL_NO;
                with.peace_yes = std::clamp(score + 101, 0, 100);
                with.peace_price = std::clamp(heard, 0, 100) - with.peace_yes;
                with.fleet_unseen = MOX::player[other].total_ship_strength[player] == 0;
                with.unarmed = me.total_ship_strength[other] == 0;
                // With the turns only the grudge of the declaration and of the refusals passes, and a turn without a battle counts 1.
                const s_player& they = MOX::player[other];
                const int32_t grudge = std::max<int32_t>(0, -(memory ? they.peace_modifier[player] : they.treaty_modifier[player]));
                while (with.peace_wait >= 0 && heard + std::min(grudge, PEACE_RECOVERY * with.peace_wait) + with.peace_wait < LIKELY) {
                    with.peace_wait = with.peace_wait < PEACE_WAIT_MOST ? with.peace_wait + 1 : -1;
                }
            } else if (Treaties_Possible(player, other) && !Wary_Of_(directive, other)) {
                const int32_t relations = me.relations[other];
                // Their secret opinion of the player and their strategy are not known.
                const int32_t secret = opinion::Relations(other, player) - relations +
                    advisor::Attitude_Bias(static_cast<uint8_t>(other), static_cast<uint8_t>(player));
                int32_t next = 0;
                const auto chance = [&](int16_t bar, int16_t kind) {
                    const int32_t score = diplomac::Proposal_Score(other, player, bar, kind) - secret;
                    if (next == 0) next = std::max(relations + LIKELY - (score + 101), 1);
                    return std::clamp(score + 101, 0, 100);
                };
                const int16_t kind = diplomac::alternate_diplomacy != 0 ? 1 : 0;
                const bool open = !embargo::Blocks_Treaty(player, other);
                const int8_t treaty = me.treaty[other];
                if (treaty == 0) with.pact = chance(diplomac::PACT_BAR, 0);
                if (treaty != 0 && open && me.trade_treaty[other] == 0) with.trade = chance(diplomac::TRADE_BAR, kind);
                if (treaty != 0 && open && me.research_treaty[other] == 0) with.research = chance(diplomac::RESEARCH_BAR, kind);
                if (treaty == 1 || treaty == 3) {
                    with.alliance = chance(static_cast<int16_t>(MOX::player[other].broken_treaties_modifier[player] + diplomac::ALLIANCE_BAR), 0);
                    if (relations < diplomac::ALLIANCE_RELATIONS) with.alliance = 0;
                    if (with.trade == 0 && with.research == 0) next = std::max<int32_t>(next, diplomac::ALLIANCE_RELATIONS);
                }
                with.next = next;
            }
            with.embargo_join = embargo::Active(other) && !embargo::Participates(player, other) && embargo::Would_Join(player, other);
            pacts::Would_Sign(player, other, &with.defence);
            pacts::Would_Guarantee(player, other, &with.guarantee);
        }
        return plan;
    }

    // The warships in orbit without an order, sent as the computer sends its own. Ships the player does not see leave the copy first; a
    // target at a star the player never visited is not spoken of. Ships that besiege an enemy's colony stay there.
    std::vector<s_fleet_plan> Fleets_(int16_t player, const advisor::s_directive* directive) {
        std::vector<s_fleet_plan> plans;
        if (MOX::player[player].ship_speed == 0) return plans;
        if (EVENTS::Event_Check_Hyperspace_Flux() != 0 && MOX::player[player].traits[TRAIT_TRANS_DIMENSIONAL] == 0) return plans;
        std::vector<bool> besieged(MAX_STARS);
        for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
            const s_colony& colony = MOX::colony[i];
            if (colony.owner >= 0 && colony.planet >= 0 && At_War_With(player, colony.owner)) besieged[MOX::planet[colony.planet].star_index] = true;
        }
        std::vector<int16_t> free, busy;
        for (int16_t i = 0; i < MOX::NUM_SHIPS; ++i) {
            const s_ship_data& ship = MOX::ship[i];
            if (ship.owner != player || ship.d.ship_type != SHIP_TYPE_COMBAT || ship.status != SHIP_IN_ORBIT) continue;
            if (ship.location >= 0 && ship.location < MOX::NUM_STARS) (besieged[ship.location] ? busy : free).push_back(i);
        }
        if (free.empty()) return plans;

        const s_kept_game kept(player);
        Hide_Ships_(player);
        for (const int16_t i : free) MOX::ship[i].mission = 0;
        for (const int16_t i : busy) MOX::ship[i].mission = MISSION_BUSY;
        MOX::player[player].sneak_attack_planet = -1;
        const game::s_view world = Sit_Down_(player, directive, true);
        const auto ai = std::make_unique<AIDATA::s_state>();
        if (!AIDATA::Compute_AI_Data(ai.get(), &world)) return plans;
        AIMOVE::Move_AI(ai.get(), &world, legacy_world::Player_Id(player));

        for (const int16_t i : free) {
            s_ship_data& ship = MOX::ship[i];
            const int32_t from = kept.ships.copy[i].location;
            const int32_t to = ship.status == SHIP_IN_ORBIT ? ship.location : SHIPMOVE::Ship_Destination_Star(&ship);
            if (to < 0 || to >= MOX::NUM_STARS || to == from) continue;
            const auto mission = static_cast<e_fleet_mission>(ship.mission);
            auto plan = std::find_if(plans.begin(), plans.end(),
                [&](const s_fleet_plan& p) { return p.from == from && p.to == to && p.mission == mission; });
            if (plan == plans.end()) plan = plans.insert(plan, {.mission = mission, .from = from, .to = to});
            plan->ships.push_back(i);
            plan->turns = std::max<int32_t>(plan->turns, ship.turns_left);
        }

        const auto ours = [&](const s_fleet_plan& plan, uint16_t mask, int32_t star) {
            int32_t sum = 0;
            for (const int16_t i : plan.ships) {
                sum += AIMOVE::Ship_Min_Strength_Versus_Players_At_Star(ai.get(), &world, legacy_world::Ship_Id(i), mask, legacy_world::Star_Id(star));
            }
            return std::max(1, sum);
        };
        std::erase_if(plans, [&](s_fleet_plan& plan) {
            switch (plan.mission) {
                case FLEET_INTERCEPT: {
                    const s_hostile met = Hostile_At_(&world, player, plan.to);
                    if (met.strength == 0) return true;  // a neighbour at peace passing by
                    plan.rival = met.owner;
                    plan.percent = met.strength * 100 / ours(plan, met.mask, plan.to);
                    return false;
                }
                case FLEET_STAGE: {
                    const s_hostile met = Hostile_At_(&world, player, plan.from);
                    if (met.strength > 0) {
                        plan.percent = met.strength * 100 / ours(plan, met.mask, plan.from);
                        if (plan.percent <= 100) return true;
                        plan.rival = met.owner;
                        plan.mission = FLEET_RETREAT;
                        return false;
                    }
                    // From one gathering star to another: the computer moves its ships to and fro at no cost, a player clicks.
                    return !At_War(player) || ((MOX::star[plan.from].is_stagepoint >> player) & 1) != 0;
                }
                case FLEET_ATTACK:
                case FLEET_RAID:
                case FLEET_BLOCKADE: {
                    if (((MOX::star[plan.to].visited >> player) & 1) == 0) return true;
                    // A star may hold several colonies of the enemy's: the computer weighs each (AIMOVE::Compute_Attack_Worthiness) and
                    // goes for one its ships can beat. The largest of those is named; a blockade meets the ships there only.
                    const auto star = legacy_world::Star_Id(plan.to);
                    const bool nebula = MOX::star[plan.to].in_nebula != 0;
                    const int32_t eta = std::clamp(plan.turns, 0, static_cast<int32_t>(AIDATA::FORECAST_TURN_COUNT) - 1);
                    int32_t best_pops = -1;
                    for (int32_t c = 0; c < MOX::NUM_COLONIES; ++c) {
                        const s_colony& colony = MOX::colony[c];
                        if (colony.owner < 0 || colony.planet < 0 || MOX::planet[colony.planet].star_index != plan.to || !At_War_With(player, colony.owner)) continue;
                        int64_t strength = 0;
                        for (const int16_t i : plan.ships) {
                            const auto& ship = ai->ships[legacy_world::Ship_Id(i)];
                            strength += nebula ? ship.strengths_in_nebula[colony.owner] : ship.strengths[colony.owner];
                        }
                        int64_t against = ai->stars[star].possible_strengths[colony.owner][player][eta];
                        if (plan.mission != FLEET_BLOCKADE) {
                            against += AIPOWER::Colony_Space_Strength_Vs_Player(&world, legacy_world::Colony_Id(static_cast<int16_t>(c)), legacy_world::Player_Id(player));
                        }
                        const int64_t percent = against * 100 / std::max<int64_t>(1, strength);
                        if (percent >= (plan.mission == FLEET_RAID ? 34 : 100) || colony.n_pops <= best_pops) continue;
                        best_pops = colony.n_pops;
                        plan.rival = colony.owner;
                        plan.planet = colony.planet;
                        plan.percent = static_cast<int32_t>(percent);
                    }
                    if (best_pops < 0) return true;  // nothing there these ships can beat, by the player's own figures
                    return false;
                }
                case FLEET_EXPLORE: return false;
                default: return true;
            }
        });
        const auto rank = [](const s_fleet_plan& plan) {
            constexpr e_fleet_mission ORDER[] = {FLEET_INTERCEPT, FLEET_RETREAT, FLEET_RAID, FLEET_ATTACK, FLEET_BLOCKADE, FLEET_STAGE};
            return std::find(std::begin(ORDER), std::end(ORDER), plan.mission) - std::begin(ORDER);
        };
        std::stable_sort(plans.begin(), plans.end(), [&rank](const s_fleet_plan& a, const s_fleet_plan& b) {
            return rank(a) != rank(b) ? rank(a) < rank(b) : a.ships.size() > b.ships.size();
        });
        return plans;
    }

    std::vector<s_design_plan> Designs_(int16_t player) {
        std::vector<s_design_plan> plans;
        const s_player& me = MOX::player[player];
        if (MOX::settings.strategic_combat_flag != 0 || me.objectives != PLAYER_OBJECTIVE_HUMAN) return plans;
        if (!advisor::enabled || !advisor::rules_battle_lessons) return plans;
        const int32_t rival = lessons::Rival(player);
        const int32_t seen = lessons::Seen_Shield(player, rival);
        const int32_t shield = seen >= 0 ? seen : TECHDATA::shields[INITSHIP::Best_Ship_Shield(player)].shield_class;
        const lessons::s_fighter_arms arms = {INITSHIP::Best_Point_Defense_Weapon(player), INITSHIP::Best_Bomb_Weapon(player)};
        const s_kept_game kept(player);
        const s_kept_value<int16_t> scout_mark(&MOX::cur_combat_x);
        Throw_Dice_(player);
        game::current = legacy_world::World();
        INITSHIP::Rebuild_Automatic_Designs(player);
        // Ships of equal price fight as well as their damage times the time they stand.
        const auto worth = [](const s_design_plan& plan, int32_t k) { return static_cast<int64_t>(plan.damage[k]) * plan.hits[k]; };
        // The first design is the command's scout.
        for (int32_t slot = 1; slot < static_cast<int32_t>(std::size(me.ship_designs)); ++slot) {
            const s_ship_design* const both[] = {&kept.players.copy[player].ship_designs[slot], &me.ship_designs[slot]};
            s_design_plan plan;
            plan.slot = slot;
            plan.design = *both[1];
            bool armed = true;
            for (int32_t k = 0; k < 2; ++k) {
                const s_ship_design& d = *both[k];
                if (d.name[0] == 0 || d.cost <= 0 || d.ship_type != SHIP_TYPE_COMBAT) { armed = false; break; }
                const lessons::s_power power = lessons::Power(d, shield, arms);
                plan.weapon_class[k] = lessons::Main_Class(power, player, rival);
                if (plan.weapon_class[k] < 0) { armed = false; break; }  // an unarmed design is not meant to fight
                plan.damage[k] = lessons::Battle_Damage(power, player, rival) * 10 / d.cost;
                plan.hits[k] = Design_Power(player, d).hits * 100 / d.cost;
                plan.yield[k] = std::min((lessons::Yield(plan.weapon_class[k], player, rival) + 5) / 10, 100);
            }
            if (!armed || worth(plan, 1) * 100 < worth(plan, 0) * DESIGN_GAIN || worth(plan, 1) <= worth(plan, 0)) continue;
            const aidesign::s_fit fit = aidesign::Usual_Fit(player);
            for (int16_t i = 0; i < fit.first_count; ++i) {
                const auto aboard = [&fit, i](const s_ship_design& d) { return struct_::Read_Bit_Field(d.special_device_flags, fit.first[i].id) != 0; };
                if (aboard(*both[1]) && !aboard(*both[0])) plan.devices.push_back(fit.first[i].id);
            }
            plan.battles = lessons::Battles(player);
            plans.push_back(plan);
        }
        std::stable_sort(plans.begin(), plans.end(), [&worth](const s_design_plan& a, const s_design_plan& b) {
            return worth(a, 1) * std::max<int64_t>(worth(b, 0), 1) > worth(b, 1) * std::max<int64_t>(worth(a, 0), 1);
        });
        return plans;
    }
    } // namespace

    void Peaceful_First(std::vector<newtech::s_tech_choice>* choices) {
        const auto rank = [](int16_t application) {
            for (int16_t building = 1; building < BUILDING_COUNT; ++building) {
                if (TECHDATA::buildings[building].tech_app != static_cast<uint16_t>(application)) continue;
                const int32_t kind = advisor::Building_Kind(building);
                return kind == advisor::WEIGHT_DEFENSE ? 2 : kind < 0 ? 1 : 0;
            }
            return 1;
        };
        std::stable_sort(choices->begin(), choices->end(), [&rank](const newtech::s_tech_choice& a, const newtech::s_tech_choice& b) {
            return a.weight != b.weight ? a.weight > b.weight : rank(a.application) < rank(b.application);
        });
    }

    s_computer_turn Computer_Turn(int16_t player, const advisor::s_directive* directive, int32_t free_planets, int32_t free_sites, bool explore) {
        s_computer_turn turn = Economy_Turn_(player, directive, free_planets, free_sites);
        if (!turn.valid) return turn;
        turn.research_turns = Research_Turns_(MOX::player[player]);
        turn.research = Research_(player, directive, false, explore);
        turn.designs = Designs_(player);
        turn.fleets = Fleets_(player, directive);
        const auto scouts = std::stable_partition(turn.fleets.begin(), turn.fleets.end(), [](const s_fleet_plan& p) { return p.mission != FLEET_EXPLORE; });
        turn.scouts.assign(std::make_move_iterator(scouts), std::make_move_iterator(turn.fleets.end()));
        turn.fleets.erase(scouts, turn.fleets.end());
        const auto way = [](const s_fleet_plan& p) {
            const int64_t dx = static_cast<int64_t>(MOX::star[p.to].x) - MOX::star[p.from].x;
            const int64_t dy = static_cast<int64_t>(MOX::star[p.to].y) - MOX::star[p.from].y;
            return std::pair(p.turns, dx * dx + dy * dy);
        };
        std::stable_sort(turn.scouts.begin(), turn.scouts.end(), [&way](const s_fleet_plan& a, const s_fleet_plan& b) { return way(a) < way(b); });
        turn.diplomacy = Diplomacy_(player, directive);
        if (turn.research_turns == 0) {
            turn.research_now = turn.research;
        } else if (turn.research_turns > SHIP_TURNS) {
            turn.research_now = Research_(player, directive, true, explore);
        }
        return turn;
    }
} // namespace mentat
