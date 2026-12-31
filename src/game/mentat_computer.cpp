#include "pch.h"

#include "game/mentat_computer.h"

#include "game/advisor.h"
#include "game/advisor_apply.h"
#include "game/ai_prudence.h"
#include "game/aibuild.h"
#include "game/aidata.h"
#include "game/aidudes.h"
#include "game/aimove.h"
#include "game/aipower.h"
#include "game/aitech.h"
#include "game/battle_lessons.h"
#include "game/colbldg.h"
#include "game/colcalc.h"
#include "game/colonize.h"
#include "game/diplomac.h"
#include "game/diplomacy_memory.h"
#include "game/embargo.h"
#include "game/frame_trail.h"
#include "game/espionage.h"
#include "game/events.h"
#include "game/initship.h"
#include "game/ken.h"
#include "game/leader_rules.h"
#include "game/legacy_world.h"
#include "game/mentat.h"
#include "game/mentat_economy.h"
#include "game/mentat_turn.h"
#include "game/refit_rules.h"
#include "game/raid_worth.h"
#include "game/research_worth.h"
#include "game/mox.h"
#include "game/newtech.h"
#include "game/npcdiplo.h"
#include "game/officer.h"
#include "game/opinion.h"
#include "game/pacts.h"
#include "game/pop.h"
#include "game/random.h"
#include "game/race_habit.h"
#include "game/race_taste.h"
#include "game/rivalry.h"
#include "game/shipmove.h"
#include "game/shipstak.h"
#include "game/spy.h"
#include "game/spy_ops.h"
#include "game/building_worth.h"
#include "game/defence_worth.h"
#include "game/fleet_worth.h"
#include "game/war_odds.h"

#include <array>
#include <limits>
#include <memory>

namespace mentat {
    namespace {
        constexpr int32_t RESEARCH_OFFERED = 2;  // s_player::tech_fields: on the science screen now
        constexpr int32_t RESEARCH_DONE = 3;
        constexpr int32_t SHIP_IN_ORBIT = 0;  // s_ship_data::status
        using refit_rules::SHIP_IN_REFIT;
        constexpr int32_t SHIP_ON_ITS_WAY = 2;  // 1: sent off, still at the star
        constexpr int32_t SHIP_GONE = 5;
        constexpr int8_t MISSION_BUSY = 4;    // s_ship_data::mission: Compute_AI_Data leaves such ships out of the free ones
        constexpr int32_t PEACE_RECOVERY = 10;   // a turn: what a refusal or the declaration took from the score of a peace comes back
        constexpr int32_t PEACE_WAIT_MOST = 30;  // turns
        constexpr size_t RESEARCH_MEASURED = 3;  // the fields whose building is measured: each costs two counts of the empire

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
            s_kept_value<int16_t> seated{&prudence::seated};
            s_kept_value<uint32_t> seat_offers{&prudence::seat_offers};
            s_kept_value<bool> met_only{&newtech::met_rivals_only};
            s_kept_value<bool> own_output{&newtech::research_uses_own_output};
        };

        bool Settled_(const s_colony& colony, int16_t player) {
            return colony.owner == player && colony.outpost_flag == 0 && colony.n_pops > 0 && colony.planet >= 0;
        }

        // The treasury below one turn of upkeep: the computer begins nothing for elsewhere (ai_empire_production.cpp, low_money).
        bool Poor_(const s_player& me) {
            return me.bc + me.surplus_bc < me.total_maintenance;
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
            const s_colony was = colony;
            const s_planet_data planet_was = MOX::planet[colony.planet];
            // Trade goods, and an empty queue as well, would turn the industry gained into money, and the line would count it twice.
            colony.producing[0] = building_worth::SOME_WORK;
            COLCALC::Do_Player_Colony_Calculations(player);
            const auto without = figures();
            building_worth::Finish(&colony, plan->product);
            COLCALC::Do_Player_Colony_Calculations(player);
            const auto with = figures();
            colony = was;
            MOX::planet[was.planet] = planet_was;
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
    game::s_view Sit_Down_(int16_t player, const advisor::s_directive* directive) {
        s_player& me = MOX::player[player];
        Throw_Dice_(player);
        AIPOWER::read_only_strength = true;
        AIBUILD::best_play = true;
        prudence::seated = player;
        prudence::seat_offers = 0;
        newtech::met_rivals_only = true;
        newtech::research_uses_own_output = true;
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
            advisor::Set_Directive(static_cast<uint8_t>(player), &now);
            if (advisor::rules_objectives && now.objective <= PLAYER_OBJECTIVE_ECOLOGIST) me.objectives = now.objective;
        }
        game::current = legacy_world::World();
        return game::current;
    }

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

    // The leaders are hired first, as in the computer's turn (NEXTTURN::Next_Turn_Calc): what they cost is not left for purchases.
    s_computer_turn Play_(int16_t player, const advisor::s_directive* directive) {
        s_computer_turn turn;
        if (player < 0 || player >= MAX_PLAYERS || player >= MOX::NUM_PLAYERS || MOX::player == nullptr || MOX::NUM_COLONIES <= 0) return turn;
        const bool threat = Warships_Near_Colonies(player);
        const s_kept_game kept(player);
        s_player& me = MOX::player[player];
        const game::s_view world = Sit_Down_(player, directive);
        const leader_rules::s_purse purse = leader_rules::Purse(player);
        const int16_t offered = me.officer_for_hire;
        const int16_t hired = offered < 0 || offered >= MAX_LEADERS ? leader_rules::Pool(player, purse).Hire()
            : leader_rules::Answer(player, offered, purse) == leader_rules::ANSWER_HIRE ? offered : int16_t{-1};
        if (hired >= 0) me.bc -= OFFICER::Officer_Cost(player, hired);
        const auto hulls = Designs_By_Hull_(player);
        const auto ai = std::make_unique<AIDATA::s_state>();
        if (!AIDATA::Compute_AI_Data(ai.get(), &world)) return turn;
        Hide_Unseen_(ai.get(), player, threat);
        std::erase_if(ai->players[player].refits, [&hulls](const AIDATA::s_refit_candidate& candidate) {  // no design of the hull to refit to
            const int32_t hull = MOX::ship[legacy_world::Slot(candidate.ship_id)].d.size;
            return hull < 0 || hull >= SHIP_SIZE_DOOM_STAR || hulls[hull] < 0;
        });
        AIBUILD::Compute_Empire_Building_Needs(ai.get(), &world);
        const AIDATA::s_build_needs& needs = ai->players[player].build;
        turn.fleet = needs.combat_strength.total;
        turn.fleet_wanted = needs.combat_strength.additional_wanted;
        turn.freighters_wanted = needs.freighter_groups_wanted;
        turn.spies_wanted = needs.spies.additional_wanted;
        turn.transports_wanted = needs.transports.additional_wanted;

        auto& work = ai->players[player].colony_work;
        aidudes::s_ai_colony_context context{legacy_world::Player_Id(player), &me, &work, &world, false};
        aidudes::Collect_AI_Colonies(&context);
        if (work.colonies.empty()) return turn;
        const bool new_tech = me.got_new_app != 0;  // then it throws queues anew (aidudes::Clear_Build_Queues_If_New_Tech)
        const bool poor = Poor_(me);
        const auto own_tax = me.tax_rate;
        aidudes::Colony_AI_Steps(ai.get(), &context);
        // The tax is a line of its own: the others count with the player's.
        turn.tax = needs.tax;
        if (me.tax_rate != own_tax) {
            me.tax_rate = own_tax;
            COLCALC::Do_Player_Colony_Calculations(player);
        }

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
                for (const purchase_worth::s_offer& offer : needs.bought) {
                    if (offer.colony != i) continue;
                    turn.purchases.back().unit = offer.unit;
                    turn.purchases.back().behind = offer.behind;
                }
            }
            if (is.producing[0] != was.producing[0] && !(Goods_(is.producing[0]) && Goods_(was.producing[0]))) {
                s_queue_plan plan;
                plan.colony = i;
                plan.before = was.producing[0];
                plan.product = Product_(is.producing[0]);
                if (plan.product != COLONY_PRODUCTION_NONE && plan.product != Product_(was.producing[0])) {
                    const bool gone = std::find(std::begin(is.producing), std::end(is.producing), was.producing[0]) == std::end(is.producing);
                    if (!new_tech && gone && was.producing[0] != COLONY_PRODUCTION_NONE && !Goods_(was.producing[0])) {
                        const bool siege = COLCALC::Colony_Is_Blockaded(&is) || ai->colonies[legacy_world::Colony_Id(static_cast<int16_t>(i))].other_player_arrivals;
                        const bool trades = std::find(needs.tax.traders.begin(), needs.tax.traders.end(), static_cast<int16_t>(i)) != needs.tax.traders.end();
                        plan.dropped = siege ? DROP_SIEGE : trades || poor || Poor_(me) ? DROP_MONEY : DROP_NONE;
                    }
                    plan.cost = COLCALC::Colony_Product_Cost(&is, is.producing[0]);
                    // With the colonists where the player has them, as the build window counts: the computer has moved them already, and
                    // its moves are lines of their own.
                    s_colony own = was;
                    plan.turns = Queue_Turns(own, plan.cost, true);
                    if (plan.product == COLONY_PRODUCTION_REFIT) {
                        plan.ship = COLBLDG::Colony_Production_Ship_Index(is.producing[0]);
                        plan.design = hulls[MOX::ship[plan.ship].d.size];
                    } else if (COLBLDG::Colony_Production_Is_Ship_Design(plan.product)) {
                        plan.design = hulls[MOX::ship[COLBLDG::Colony_Production_Ship_Index(is.producing[0])].d.size];
                    }
                    const bool warship = plan.product != COLONY_PRODUCTION_REFIT && plan.design >= 0;
                    for (const AIDATA::s_build_needs::s_by_taste& t : needs.by_taste) {
                        if (t.colony != i || (warship ? t.defence >= 0 : t.defence != plan.product)) continue;
                        plan.instead = t.building;
                        plan.more = t.percent;
                    }
                    if (warship && (plan.instead >= 0 || std::find(needs.warships_by_worth.begin(), needs.warships_by_worth.end(), i) != needs.warships_by_worth.end())) {
                        plan.adds = std::max(1, static_cast<int32_t>(std::lround(100 * fleet_worth::Share(MOX::stardate - 35000))));
                    }
                    for (const AIDATA::s_build_needs::s_waiting& w : needs.defences_waiting) {
                        if (w.colony != i || w.building != plan.product) continue;
                        plan.defence = w.defence;
                        plan.defence_cut = defence_worth::Cut_Percent(was, w.defence);
                    }
                    for (const troops_worth::s_order& t : needs.troops) {
                        if (t.colony != i || t.product != plan.product) continue;
                        plan.target = t.target;
                        plan.troops = t.ships;
                        plan.troops_chance = t.percent;
                        plan.siege = t.siege;
                    }
                    const auto settling = std::find_if(needs.settling.begin(), needs.settling.end(),
                        [&plan](const prudence::s_settling& s) { return s.colony == plan.colony && s.product == plan.product; });
                    if (settling != needs.settling.end()) {
                        plan.planet = settling->planet;
                        plan.ship_turns = std::max(0, settling->ship_turns);
                        plan.opens = settling->opens;
                        plan.repaid = settling->repaid;
                    } else if (plan.product == BUILDING_COLONY_BASE) {
                        plan.planet = COLONIZE::Colony_Planet(player, MOX::planet[is.planet].star_index);
                    }
                    if (plan.instead >= 0) {
                        s_queue_plan sums;
                        sums.colony = i;
                        sums.before = plan.before;
                        sums.product = plan.instead;
                        sums.dropped = plan.dropped;
                        sums.cost = COLCALC::Colony_Product_Cost(&is, plan.instead);
                        sums.turns = Queue_Turns(own, sums.cost, true);
                        sums.more = plan.more;
                        plan.more = 0;
                        turn.sums.push_back(sums);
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
                jobs.yard[k] = Product_(both[k]->producing[0]);
            }
            turn.jobs.push_back(jobs);
        }
        const aidudes::s_hands_balance balance = aidudes::Hands_Balance(me);
        if (balance.industry_mult > 0) turn.industry_for_10_research = (10 * balance.research_mult + balance.industry_mult / 2) / balance.industry_mult;

        for (std::vector<s_queue_plan>* plans : {&turn.queues, &turn.sums}) {
            for (s_queue_plan& plan : *plans) {
                if (!COLBLDG::Colony_Production_Is_Building(plan.product) || plan.product == BUILDING_COLONY_BASE) continue;
                Measure_(player, &plan);
                if (advisor::enabled && advisor::rules_building_worth && building_worth::Of_Economy(plan.product)) {
                    plan.payback = building_worth::Reckon(&MOX::colony[plan.colony], plan.product).payback;
                }
                if (advisor::enabled && advisor::rules_building_worth && advisor::rules_defence_worth && defence_worth::Measured(MOX::colony[plan.colony], plan.product)) {
                    plan.guard = defence_worth::Cut_Percent(MOX::colony[plan.colony], plan.product);
                    plan.last = building_worth::Best(&MOX::colony[plan.colony], nullptr).building == BUILDING_NO_BUILDING;
                }
            }
        }
        turn.valid = true;
        return turn;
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
    std::vector<s_research_plan> Research_(int16_t player, const advisor::s_directive* directive, bool now) {
        std::vector<s_research_plan> plans;
        const s_kept_game kept(player);
        s_player& me = MOX::player[player];
        Sit_Down_(player, directive);
        const int32_t current = static_cast<uint8_t>(me.current_research_field);
        if (!now && current >= TECH_FIELD_BIOLOGY && current < TECH_FIELD_COUNT) {
            // The last field of a branch stays open, a level higher (COLCALC::Give_Player_Field): no field follows it, and to look for one never ends.
            ++me.hyper_advanced_tech[current - TECH_FIELD_BIOLOGY];
            me.research_accumulated = 0;
        } else if (!now && current > 0 && current < TECH_FIELD_BIOLOGY && me.tech_fields[current] != RESEARCH_DONE) {
            for (const int16_t app : TECHDATA::technology_fields[current].tech) {
                if (app <= 0 || app >= TECH_APP_COUNT || me.tech_applications[app] != TECH_RESEARCH_STATUS_AVAILABLE) continue;
                const bool learned = me.traits[TRAIT_CREATIVE] == 1 || app == static_cast<uint8_t>(me.current_research_application);
                me.tech_applications[app] = learned ? TECH_RESEARCH_STATUS_RESEARCHED : 0;
            }
            COLCALC::Advance_Player_Field(&me, current, false);
            me.research_accumulated = 0;
        }
        for (const prudence::s_choice& choice : prudence::Research_Order(player)) {
            const e_research_rule rule = choice.need == prudence::NEED_FOOD ? RESEARCH_FOOD : choice.need == prudence::NEED_RANGE ? RESEARCH_BOXED : RESEARCH_WEIGHT;
            plans.push_back({.field = choice.field, .application = choice.application, .rule = rule});
        }
        if (plans.empty()) {
            const int16_t app = static_cast<int16_t>(newtech::Choose_Hyper_Advanced_Tech());
            if (app > 0 && app < TECH_APP_COUNT && me.tech_fields[TECHDATA::technology_applications[app].tech_field_id] == RESEARCH_OFFERED) {
                plans.push_back({.field = TECHDATA::technology_applications[app].tech_field_id, .application = app, .rule = RESEARCH_HYPER});
            }
        }
        const std::vector<research_worth::s_field> fields = research_worth::Enabled(player) ? research_worth::Fields(player) : std::vector<research_worth::s_field>();
        const research_worth::s_sums sums = fields.empty() ? research_worth::s_sums() : research_worth::By_Sums(player);
        for (s_research_plan& plan : plans) {
            plan.turns = prudence::Research_Turns(player, plan.field);
            plan.most = !fields.empty() && fields[0].field == plan.field;
            const auto worth = std::find_if(fields.begin(), fields.end(), [&plan](const research_worth::s_field& f) { return f.field == plan.field && f.application == plan.application; });
            if (worth == fields.end()) continue;
            plan.leads = worth->leads;
            plan.leads_turns = worth->leads_turns;
            plan.stronger = 2 * worth->arms > worth->gives ? worth->stronger : 0;
            if (!plan.most) continue;
            plan.sums_field = sums.field;
            plan.sums_percent = sums.percent;
        }
        for (size_t i = 0; i < plans.size() && i < RESEARCH_MEASURED; ++i) Measure_Building_(player, &plans[i]);
        return plans;
    }

    // The hostile ships the player sees at a star or on their way there: their strength against the player, and whose it is most.
    struct s_hostile {
        int32_t strength = 0;
        int32_t owner = -1;
        uint16_t mask = 0;
        tacbattle::s_fleet fleet;
        int32_t unpriced = 0;  // the strength of the monsters among them: the game gives those no cost
    };
    s_hostile Hostile_At_(const game::s_view* world, int16_t player, int32_t star, bool at_peace = false) {
        s_hostile found;
        int32_t most = 0;
        for (int16_t i = 0; i < MOX::NUM_SHIPS; ++i) {
            const s_ship_data& ship = MOX::ship[i];
            if (ship.owner < 0 || ship.owner == player || ship.status > 2 || ship.d.ship_type != SHIP_TYPE_COMBAT) continue;
            if (ship.owner < MAX_PLAYERS && !at_peace && !At_War_With(player, ship.owner)) continue;
            const auto location = legacy_world::Read_Ship_Location(&ship);
            if (!location || legacy_world::Slot(location->star_id) != static_cast<uint32_t>(star)) continue;
            const int32_t strength = std::max<int32_t>(1, AIPOWER::Ship_Strength_Vs_Ships(world, legacy_world::Ship_Id(i), legacy_world::Player_Id(player)));
            found.strength += strength;
            found.mask |= static_cast<uint16_t>(1u << ship.owner);
            ++found.fleet.ships;
            found.fleet.cost += ship.d.cost;
            if (ship.d.cost == 0) found.unpriced += strength;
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

    // What the computer in the player's seat wants of the neighbours, by the fleets the player sees.
    s_diplomacy_plan Diplomacy_(int16_t player, const advisor::s_directive* directive) {
        s_diplomacy_plan plan;
        const s_kept_game kept(player);
        Hide_Ships_(player);
        const game::s_view world = Sit_Down_(player, directive);
        const auto ai = std::make_unique<AIDATA::s_state>();
        if (!AIDATA::Compute_AI_Data(ai.get(), &world)) return plan;  // it reckons the fleets against each other
        const s_player& me = MOX::player[player];
        for (int16_t other = 0; other < MOX::NUM_PLAYERS && other < MAX_PLAYERS; ++other) {
            if (other == player || MOX::player[other].eliminated != 0 || me.contact[other] == 0) continue;
            for (int8_t& threat : MOX::player[other].threats) threat = 0;  // its quarrels are its own affair
            s_neighbour_plan& with = plan.with[other];
            if (At_War_With(player, other)) {
                with.quiet = static_cast<uint8_t>(me.time_since_last_attack[other]);
                with.peace = npcdiplo::Peace_Lull(player, other) < with.quiet || prudence::Losing(player, other);
                with.peace_in = std::max(0, diplomac::PEACE_QUIET_TURNS - static_cast<uint8_t>(MOX::player[other].time_since_last_attack[player]));
                // Their opinion of the player falls out of the score of a peace, and how weary of the war they are is not known.
                const bool memory = diplomac::alternate_diplomacy != 0;
                const int32_t score = diplomac::Proposal_Score(other, player, diplomac::Peace_Bar(other, player), memory ? 3 : 0) -
                    (memory ? diplomemory::War_Weariness(other, player) : 0);
                const int32_t heard = score + 101 - diplomac::PROPOSAL_NO;
                with.peace_yes = std::clamp(score + 101, 0, 100);
                with.peace_price = std::clamp(heard, 0, 100) - with.peace_yes;
                with.stand = race_habit::Fights_On(other, player);
                with.fleet_unseen = MOX::player[other].total_ship_strength[player] == 0;
                with.unarmed = me.total_ship_strength[other] == 0;
                with.attacking = AIMOVE::Number_Of_Attacks_Underway(&world, legacy_world::Player_Id(other), legacy_world::Player_Id(player)) > 0;
                // With the turns only the grudge of the declaration and of the refusals passes, and a turn without a battle counts 1.
                const s_player& they = MOX::player[other];
                const int32_t grudge = std::max<int32_t>(0, -(memory ? they.peace_modifier[player] : they.treaty_modifier[player]));
                while (with.peace_wait >= 0 && heard + std::min(grudge, PEACE_RECOVERY * with.peace_wait) + with.peace_wait < prudence::ASK_CHANCE) {
                    with.peace_wait = with.peace_wait < PEACE_WAIT_MOST ? with.peace_wait + 1 : -1;
                }
            } else if (Treaties_Possible(player, other)) {
                const npcdiplo::s_treaties_wanted wanted = npcdiplo::Treaties_Wanted(player, other);
                const int32_t relations = me.relations[other];
                // Their secret opinion of the player and their strategy are not known.
                const int32_t secret = opinion::Relations(other, player) - relations +
                    advisor::Attitude_Bias(static_cast<uint8_t>(other), static_cast<uint8_t>(player));
                int32_t next = 0;
                const auto chance = [&](int16_t bar, int16_t kind) {
                    const int32_t score = diplomac::Proposal_Score(other, player, bar, kind) - secret;
                    if (next == 0) next = std::max(relations + prudence::ASK_CHANCE - (score + 101), 1);
                    return std::clamp(score + 101, 0, 100);
                };
                const int16_t kind = diplomac::alternate_diplomacy != 0 ? 1 : 0;
                // Trade and research need no pact, on the diplomacy screen (diplomac::Valid_Treaty_Proposal) as between two computers.
                if (me.treaty[other] == 0 && wanted.pact) with.pact = chance(diplomac::PACT_BAR, 0);
                if (wanted.trade) with.trade = chance(diplomac::TRADE_BAR, kind);
                if (wanted.research) with.research = chance(diplomac::RESEARCH_BAR, kind);
                if (wanted.alliance) {
                    with.alliance = chance(static_cast<int16_t>(MOX::player[other].broken_treaties_modifier[player] + diplomac::ALLIANCE_BAR), 0);
                    if (relations < diplomac::ALLIANCE_RELATIONS) with.alliance = 0;
                    if (with.trade == 0 && with.research == 0) next = std::max<int32_t>(next, diplomac::ALLIANCE_RELATIONS);
                }
                with.next = next;
                // In the order of the computers' own treaties (npcdiplo::NPC_To_NPC_Treaty_Negotiations), one proposal a turn.
                for (const auto& [treaty_kind, yes] : {std::pair{OFFER_ALLIANCE, with.alliance}, std::pair{OFFER_PACT, with.pact},
                         std::pair{OFFER_RESEARCH, with.research}, std::pair{OFFER_TRADE, with.trade}}) {
                    if (yes < prudence::ASK_CHANCE || Audience_Turns(player, other) > 0) continue;
                    with.offer = treaty_kind;
                    break;
                }
            }
            if (with.peace || with.offer != OFFER_NONE) plan.offers |= 1u << other;
        }
        prudence::seat_offers = plan.offers;
        plan.rival = rivalry::Choice(player);
        plan.rival_drop = rivalry::Would_Drop(player);
        if (const advisor::s_directive* directive = advisor::Get_Directive(static_cast<uint8_t>(player));
            directive != nullptr && directive->posture == advisor::POSTURE_START_NEW_WAR && directive->main_rival < MAX_PLAYERS) {
            plan.foe = race_taste::Foe(player, directive->main_rival, 0);
            if (plan.foe != directive->main_rival) plan.foe_taste = race_taste::Reason(player, plan.foe);
            plan.foe_waits = war_odds::Holds_Back(player, plan.foe);
            const race_taste::s_sums sums = race_taste::War_By_Sums(player, plan.foe);
            plan.sums_foe = sums.foe;
            plan.sums_wait = sums.waits;
        }
        // The rivalry goes first: nothing of a rival's is done to the empire any more this turn.
        if (plan.rival_drop) prudence::seat_offers |= 1u << rivalry::Rival_Of(player);
        plan.offers = prudence::seat_offers;
        plan.embargo = embargo::Would_Declare(player);
        for (int16_t other = 0; other < MOX::NUM_PLAYERS && other < MAX_PLAYERS; ++other) {
            if (other == player || MOX::player[other].eliminated != 0 || me.contact[other] == 0) continue;
            s_neighbour_plan& with = plan.with[other];
            if (espionage::network) {
                const spy_ops::e_op op = spy_ops::Choose_Operation(player, other, &with.scapegoat);
                if (op != spy_ops::OP_COUNT) with.operation = op;
            }
            if (frame_trail::Shows(player, other)) {
                const frame_trail::s_frame& frame = frame_trail::State()->frame[frame_trail::Proof(player, other)];
                with.culprit = frame.culprit;
                with.proof = frame_trail::Answer(player, other);
                with.proof_back = frame_trail::Given_Back(frame);
            }
            with.embargo_join = embargo::Active(other) && !embargo::Participates(player, other) && embargo::Would_Join(player, other);
            pacts::Would_Sign(player, other, &with.defence);
            pacts::Would_Guarantee(player, other, &with.guarantee);
        }
        return plan;
    }

    // The game asks for the planet of a finished base in the turn's own windows; the computer lands it at once (COLONIZE::AI_Colonize).
    std::vector<s_base_plan> Bases_(int16_t player, const advisor::s_directive* directive) {
        std::vector<int16_t> built;
        for (int16_t i = 0; i < MOX::NUM_COLONIES; ++i) {
            const s_colony& colony = MOX::colony[i];
            if (colony.owner == player && colony.planet >= 0 && colony.buildings[BUILDING_COLONY_BASE] != 0) built.push_back(i);
        }
        std::vector<s_base_plan> plans;
        if (built.empty()) return plans;
        const s_kept_game kept(player);
        Sit_Down_(player, directive);
        std::vector<int16_t> taken;
        for (const int16_t i : built) {
            const int16_t planet = COLONIZE::Colony_Planet(player, MOX::planet[MOX::colony[i].planet].star_index, taken);
            if (planet < 0) continue;
            taken.push_back(planet);
            plans.push_back({i, planet});
        }
        return plans;
    }

    // The warships in orbit without an order, sent as the computer sends its own. Ships the player does not see leave the copy first; a
    // target at a star the player never visited is not spoken of. Ships that besiege an enemy's colony stay there.
    // So are the settling ships in orbit: they land where they are, as COLONIZE::AI_Colonize has them do, or fly where Move_AI sends them.
    // The transports go last: they follow the warships, those of the player's that besiege an enemy or are on their way to one as well.
    std::vector<s_fleet_plan> Fleets_(int16_t player, const advisor::s_directive* directive, s_computer_turn* turn) {
        std::vector<s_fleet_plan> plans;
        if (MOX::player[player].ship_speed == 0) return plans;
        if (EVENTS::Event_Check_Hyperspace_Flux() != 0 && MOX::player[player].traits[TRAIT_TRANS_DIMENSIONAL] == 0) return plans;
        std::vector<bool> besieged(MAX_STARS);
        for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
            const s_colony& colony = MOX::colony[i];
            if (colony.owner >= 0 && colony.planet >= 0 && At_War_With(player, colony.owner)) besieged[MOX::planet[colony.planet].star_index] = true;
        }
        std::vector<int16_t> free, busy, settling, troops;
        std::vector<game::id_ship> attackers;  // the player's that besiege an enemy's colony or fly to one
        for (int16_t i = 0; i < MOX::NUM_SHIPS; ++i) {
            s_ship_data& ship = MOX::ship[i];
            if (ship.owner != player || ship.status < SHIP_IN_ORBIT || ship.status > SHIP_ON_ITS_WAY) continue;
            const int32_t star = ship.status == SHIP_IN_ORBIT ? ship.location : SHIPMOVE::Ship_Destination_Star(&ship);
            if (star < 0 || star >= MOX::NUM_STARS) continue;
            if (ship.d.ship_type == SHIP_TYPE_COMBAT && besieged[star]) attackers.push_back(legacy_world::Ship_Id(i));
            if (ship.status != SHIP_IN_ORBIT) continue;
            if (ship.d.ship_type == SHIP_TYPE_COLONY || ship.d.ship_type == SHIP_TYPE_OUTPOST) settling.push_back(i);
            if (ship.d.ship_type == SHIP_TYPE_COMBAT) (besieged[ship.location] ? busy : free).push_back(i);
            if (ship.d.ship_type == SHIP_TYPE_TRANSPORT) troops.push_back(i);
        }
        if (free.empty() && busy.empty() && settling.empty() && troops.empty()) return plans;

        const s_kept_game kept(player);
        Hide_Ships_(player);
        const game::s_view world = Sit_Down_(player, directive);
        // Ships over an enemy's colony stay there, unless the computer asks them each turn whether that still pays. Asked once it sits in the
        // seat: of a human player themselves no rule of the engine holds.
        if (raid_worth::Enabled(player)) {
            free.insert(free.end(), busy.begin(), busy.end());
            std::sort(free.begin(), free.end());
            busy.clear();
        }
        for (const int16_t i : free) MOX::ship[i].mission = 0;
        for (const int16_t i : settling) MOX::ship[i].mission = 0;
        for (const int16_t i : busy) MOX::ship[i].mission = MISSION_BUSY;
        MOX::player[player].sneak_attack_planet = -1;
        const auto ai = std::make_unique<AIDATA::s_state>();
        if (!AIDATA::Compute_AI_Data(ai.get(), &world)) return plans;
        // An empire the player has not met reaches no star the player would know of.
        uint8_t met_players = static_cast<uint8_t>(1u << player);
        for (int32_t i = 0; i < MOX::NUM_PLAYERS && i < MAX_PLAYERS; ++i) met_players |= MOX::player[player].contact[i] != 0 ? 1u << i : 0u;
        for (int16_t i = 0; i < MOX::NUM_STARS; ++i) ai->stars[legacy_world::Star_Id(i)].in_extended_range &= met_players;
        for (const int16_t i : troops) MOX::ship[i].status = SHIP_GONE;  // their turn comes after the warships'
        COLONIZE::Find_Colonize_Players();  // the player may have moved ships since the turn began
        AIMOVE::Move_AI(ai.get(), &world, legacy_world::Player_Id(player));
        for (const int16_t i : troops) MOX::ship[i].status = SHIP_IN_ORBIT;
        if (!troops.empty()) AIMOVE::Move_Transports_After(ai.get(), &world, legacy_world::Player_Id(player), attackers);

        COLONIZE::Find_Colonize_Players();
        std::vector<int16_t> landed;  // the bases first, as the computer does
        for (const s_base_plan& base : turn->bases) landed.push_back(static_cast<int16_t>(base.planet));
        for (const int16_t i : settling) {
            s_ship_data& ship = MOX::ship[i];
            s_settler_plan plan{.ship = i, .outpost = ship.d.ship_type == SHIP_TYPE_OUTPOST, .from = kept.ships.copy[i].location};
            const bool stays = ship.status == SHIP_IN_ORBIT;
            const int32_t to = stays ? ship.location : SHIPMOVE::Ship_Destination_Star(&ship);
            if (to < 0 || to >= MOX::NUM_STARS) continue;
            const int32_t waited = turn->settler_waits;
            if (stays && !plan.outpost) turn->settler_waits = to;
            if (stays && MOX::star[to].colonize_player != player) continue;
            if (stays && !plan.outpost && prudence::Colony_Ship_Waits(player, to)) {
                turn->settler_scouts = true;
                continue;
            }
            plan.star = to;
            plan.turns = stays ? 0 : ship.turns_left;
            // One ship lands on a planet; the next takes another.
            const auto star = static_cast<int16_t>(to);
            plan.planet = plan.outpost ? COLONIZE::Outpost_Planet(player, star, landed) : COLONIZE::Colony_Planet(player, star, landed);
            if (plan.planet < 0) continue;
            turn->settler_waits = waited;
            landed.push_back(static_cast<int16_t>(plan.planet));
            for (int32_t skip = 0; plan.outpost && MOX::planet[plan.planet].planet_type == PLANET_TYPE_PLANET && skip < MOX::NUM_STARS; ++skip) {
                int32_t opens = 0;
                const int32_t planet = prudence::Outpost_Planet_Target(player, ship.x, ship.y, false, skip, &opens);
                if (planet < 0) break;
                if (planet != plan.planet) continue;
                plan.opens = opens;
                break;
            }
            turn->settlers.push_back(plan);
        }
        turn->settler_goal = ai->players[player].movement.escort_star;
        turn->settler_threat = ai->players[player].movement.escort_threat;
        // People before outposts, a landing before a flight.
        std::stable_sort(turn->settlers.begin(), turn->settlers.end(), [](const s_settler_plan& a, const s_settler_plan& b) {
            return a.outpost != b.outpost ? b.outpost : a.turns < b.turns;
        });

        for (const int16_t i : free) {
            s_ship_data& ship = MOX::ship[i];
            const int32_t from = kept.ships.copy[i].location;
            const int32_t to = ship.status == SHIP_IN_ORBIT ? ship.location : SHIPMOVE::Ship_Destination_Star(&ship);
            if (to < 0 || to >= MOX::NUM_STARS || to == from) continue;
            const auto mission = static_cast<e_fleet_mission>(ship.mission);
            auto plan = std::find_if(plans.begin(), plans.end(),
                [&](const s_fleet_plan& p) { return p.from == from && p.to == to && p.mission == mission; });
            if (plan == plans.end()) {
                plan = plans.insert(plan, {.mission = mission, .from = from, .to = to});
                for (int32_t c = 0; besieged[from] && c < MOX::NUM_COLONIES; ++c) {
                    const s_colony& colony = MOX::colony[c];
                    if (colony.owner < 0 || colony.planet < 0 || MOX::planet[colony.planet].star_index != from || !At_War_With(player, colony.owner)) continue;
                    if (plan->left < 0 || MOX::colony[MOX::planet[plan->left].colony_index].n_pops < colony.n_pops) plan->left = colony.planet;
                }
            }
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
        const bool tactical = MOX::settings.strategic_combat_flag == 0;
        // The chance of the player's ships against those met at `star`, who came for the player's colony there, if there is one.
        const auto hold = [&](const s_fleet_plan& plan, const s_hostile& met, int32_t star) {
            bool home = false;
            for (int32_t c = 0; c < MOX::NUM_COLONIES && !home; ++c) {
                const s_colony& colony = MOX::colony[c];
                home = colony.owner == player && colony.planet >= 0 && MOX::planet[colony.planet].star_index == star;
            }
            const tacbattle::s_fleet own = tacbattle::Count_Warships(plan.ships.data(), static_cast<int16_t>(plan.ships.size()));
            return 100 - war_odds::Battle_Percent(war_odds::Priced(met.fleet, met.unpriced, own, ours(plan, met.mask, star)), own, tactical, home);
        };
        const std::vector<AIDATA::s_sortie>& sorties = ai->players[player].movement.sorties;
        std::erase_if(plans, [&](s_fleet_plan& plan) {
            switch (plan.mission) {
                case FLEET_INTERCEPT: {
                    s_hostile met = Hostile_At_(&world, player, plan.to);
                    if (met.strength == 0) {  // the computer meets a neighbour at peace as well
                        met = Hostile_At_(&world, player, plan.to, true);
                        plan.mission = FLEET_WATCH;
                        plan.rival = met.owner;
                        return met.strength == 0;
                    }
                    plan.rival = met.owner;
                    plan.percent = met.strength * 100 / ours(plan, met.mask, plan.to);
                    plan.chance = hold(plan, met, plan.to);
                    return false;
                }
                case FLEET_STAGE: {
                    const s_hostile met = Hostile_At_(&world, player, plan.from);
                    if (met.strength > 0) {
                        plan.percent = met.strength * 100 / ours(plan, met.mask, plan.from);
                        if (plan.percent <= 100) return false;
                        plan.rival = met.owner;
                        plan.chance = hold(plan, met, plan.from);
                        plan.mission = FLEET_RETREAT;
                        return false;
                    }
                    return false;
                }
                case FLEET_ATTACK:
                case FLEET_RAID:
                case FLEET_BLOCKADE: {
                    if (((MOX::star[plan.to].visited >> player) & 1) == 0) return true;
                    const auto sortie = std::find_if(sorties.begin(), sorties.end(), [&plan](const AIDATA::s_sortie& s) {
                        return legacy_world::Slot(s.from) == static_cast<uint32_t>(plan.from) && s.mission == static_cast<int8_t>(plan.mission);
                    });
                    if (sortie == sorties.end()) return true;
                    plan.planet = MOX::colony[sortie->colony].planet;
                    plan.rival = MOX::colony[sortie->colony].owner;
                    plan.percent = sortie->defence_percent;
                    if (const s_hostile met = Hostile_At_(&world, player, plan.to); met.fleet.ships > 0) {
                        const tacbattle::s_fleet own = tacbattle::Count_Warships(plan.ships.data(), static_cast<int16_t>(plan.ships.size()));
                        plan.chance = war_odds::Battle_Percent(own, war_odds::Priced(met.fleet, met.unpriced, own, ours(plan, met.mask, plan.to)), tactical, plan.mission != FLEET_BLOCKADE);
                    }
                    return false;
                }
                case FLEET_ESCORT:
                case FLEET_EXPLORE: return false;
                default: return true;
            }
        });
        for (const int16_t i : troops) {
            s_ship_data& ship = MOX::ship[i];
            const int32_t from = kept.ships.copy[i].location;
            const bool landed = ship.status >= SHIP_GONE;
            const int32_t to = landed || ship.status == SHIP_IN_ORBIT ? from : SHIPMOVE::Ship_Destination_Star(&ship);
            if (to < 0 || to >= MOX::NUM_STARS || (to == from && !landed)) continue;
            auto plan = std::find_if(plans.begin(), plans.end(), [&](const s_fleet_plan& p) { return p.from == from && p.to == to && p.mission >= FLEET_LAND && p.mission <= FLEET_GARRISON; });
            if (plan == plans.end()) {
                plan = plans.insert(plan, {.mission = landed ? FLEET_GARRISON : FLEET_LAND_STAGE, .from = from, .to = to});
                for (int32_t c = 0; c < MOX::NUM_COLONIES && landed; ++c) {
                    if (MOX::colony[c].owner == player && MOX::colony[c].military[0] > kept.colonies.copy[c].military[0] && MOX::planet[MOX::colony[c].planet].star_index == to) {
                        plan->planet = MOX::colony[c].planet;
                    }
                }
                for (int32_t c = 0; c < MOX::NUM_COLONIES && !landed; ++c) {
                    const s_colony& colony = MOX::colony[c];
                    if (colony.owner < 0 || colony.planet < 0 || MOX::planet[colony.planet].star_index != to || !At_War_With(player, colony.owner)) continue;
                    if (((MOX::star[to].visited >> player) & 1) == 0) continue;
                    if (plan->planet >= 0 && colony.n_pops <= MOX::colony[MOX::planet[plan->planet].colony_index].n_pops) continue;
                    plan->mission = FLEET_LAND;
                    plan->planet = colony.planet;
                    plan->rival = colony.owner;
                }
            }
            plan->ships.push_back(i);
            if (!landed) plan->turns = std::max<int32_t>(plan->turns, ship.turns_left);
        }
        const auto rank = [](const s_fleet_plan& plan) {
            constexpr e_fleet_mission ORDER[] = {FLEET_INTERCEPT, FLEET_RETREAT, FLEET_RAID, FLEET_ATTACK, FLEET_LAND, FLEET_GARRISON, FLEET_BLOCKADE, FLEET_WATCH, FLEET_ESCORT, FLEET_STAGE, FLEET_LAND_STAGE};
            return std::find(std::begin(ORDER), std::end(ORDER), plan.mission) - std::begin(ORDER);
        };
        std::stable_sort(plans.begin(), plans.end(), [&rank](const s_fleet_plan& a, const s_fleet_plan& b) {
            return rank(a) != rank(b) ? rank(a) < rank(b) : a.ships.size() > b.ships.size();
        });
        return plans;
    }

    void Spies_(int16_t player, const advisor::s_directive* directive, s_computer_turn* turn) {
        const s_kept_game kept(player);
        const s_kept_array<int16_t> bonuses(spy::spy_bonuses, static_cast<int32_t>(std::size(spy::spy_bonuses)));
        s_player& me = MOX::player[player];
        // A computer without spies is given one now and then; and the others' spies, at home and here, are not known.
        if (std::all_of(std::begin(me.spies), std::end(me.spies), [](int8_t spies) { return (spies & 0x3F) == 0; })) return;
        Sit_Down_(player, directive);
        for (int16_t i = 0; i < MAX_PLAYERS; ++i) {
            if (i != player) std::fill(std::begin(MOX::player[i].spies), std::end(MOX::player[i].spies), int8_t{0});
        }
        int16_t contacts = 0;
        for (int16_t i = 0; i < MOX::NUM_PLAYERS && i < MAX_PLAYERS; ++i) {
            if (MOX::player[i].eliminated != 0) continue;
            contacts += i != player && me.contact[i] != 0;
            spy::Compute_Spy_Bonuses(&MOX::player[i], &spy::spy_bonuses[i * 2], &spy::spy_bonuses[i * 2 + 1]);
            spy::spy_bonuses[i * 2 + 1] += static_cast<int16_t>(espionage::Defense_Bonus(i));
        }
        if (contacts > 0) spy::Allocate_AI_Spies(&me, contacts);
        const s_player& was = kept.players.copy[player];
        turn->spies_home = me.spies[player] & 0x3F;
        for (int16_t k = 1; k <= MOX::NUM_PLAYERS && k <= MAX_PLAYERS; ++k) {
            const auto i = static_cast<int16_t>((player + k) % MOX::NUM_PLAYERS);
            const s_spy_plan plan{i, was.spies[i] & 0x3F, me.spies[i] & 0x3F, static_cast<uint8_t>(was.spies[i]) >> 6, static_cast<uint8_t>(me.spies[i]) >> 6};
            const bool mission = i != player && plan.wanted > 0 && plan.mission != plan.mission_now;
            if (plan.now != plan.wanted || mission) turn->spies.push_back(plan);
        }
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
            if (!armed || worth(plan, 1) <= worth(plan, 0)) continue;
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

    s_computer_turn Computer_Turn(int16_t player, const advisor::s_directive* directive) {
        s_computer_turn turn = Play_(player, directive);
        if (!turn.valid) return turn;
        turn.research_turns = prudence::Research_Turns(player, static_cast<uint8_t>(MOX::player[player].current_research_field));
        turn.research = Research_(player, directive, false);
        turn.designs = Designs_(player);
        turn.bases = Bases_(player, directive);
        turn.fleets = Fleets_(player, directive, &turn);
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
        Spies_(player, directive, &turn);
        if (turn.research_turns == 0) {
            turn.research_now = turn.research;
        } else if (turn.research_turns > prudence::LONG_TURNS) {
            turn.research_now = Research_(player, directive, true);
            const prudence::s_seat seat(player, 0);
            turn.research_change = prudence::Enabled(player) && !turn.research_now.empty() && prudence::Worth_Changing(player, turn.research_now[0].field);
        }
        return turn;
    }
} // namespace mentat
