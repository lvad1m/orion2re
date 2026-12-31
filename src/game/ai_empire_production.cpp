#include "pch.h"

#include "game/decision_log.h"

#include "legacy_world.h"
#include "game/advisor_apply.h"
#include "game/ai_prudence.h"
#include "game/building_worth.h"
#include "game/colony_worth.h"
#include "game/defence_worth.h"
#include "game/fleet_worth.h"
#include "game/refit_rules.h"
#include "game/tax_worth.h"
#include "game/troops_worth.h"

namespace aidudes {

    int __cdecl colony_less_industry_cmp(void* context, const void* p1, const void* p2) {
        auto* colonies = static_cast<s_colony*>(context);
        int16_t worth1 = AIBUILD::Industry_Worth(&colonies[legacy_world::Slot(legacy_world::Read_Colony_Id(p1))]);
        int16_t worth2 = AIBUILD::Industry_Worth(&colonies[legacy_world::Slot(legacy_world::Read_Colony_Id(p2))]);

        return (int)worth1 - (int)worth2;
    }

    namespace {
        // The old ship in orbit whose refit gives the most fighting power for the production (refit_rules::Value): its place in
        // `refits` and that value; -1 when the colony can rebuild none in the time the original allows a refit.
        struct s_best_refit {
            int32_t entry = -1;
            int32_t value = 0;
        };
        s_best_refit Best_Refit_(const std::vector<AIDATA::s_refit_candidate>& refits, const game::s_view* world, int16_t player,
            s_colony* colony, int war_level) {
            s_best_refit best;
            const s_player* p = &world->players[player];
            const int16_t star = world->planets[colony->planet].star_index;
            for (int32_t i = 0; i < static_cast<int32_t>(refits.size()); ++i) {
                const s_ship_data* ship = &world->ships[legacy_world::Slot(refits[i].ship_id)];
                if (ship->d.size < 0 || ship->d.size >= SHIP_SIZE_DOOM_STAR || legacy_world::Orbit_Star(ship) != legacy_world::Star_Id(star)) continue;
                if (ship->d.size >= SHIP_SIZE_LARGE && !COLCALC::Colony_Can_Build_Large_Ships(colony)) continue;
                const s_ship_design& design = p->ship_designs[ship->d.size];
                const int32_t cost = AIBUILD::Refit_Cost(p, &ship->d, &design);
                if (cost > design.cost || cost > AIBUILD::Industry_Worth(colony) * (war_level + 10)) continue;
                const int32_t value = refit_rules::Value(player, ship->d, design, cost);
                if (value > best.value) best = {i, value};
            }
            return best;
        }
    } // namespace

    void Assign_Empire_Building(AIDATA::s_state* ai, const game::s_view* world, game::id_player player_id) {
        const uint32_t player_idx = legacy_world::Slot(player_id);
        const auto legacy_player = legacy_world::Index(player_id);
        if (!legacy_player) return;
        s_player* p = &world->players[player_idx];
        auto& refits = ai->players[player_idx].refits;
        auto& needs = ai->players[player_idx].build;
        const auto& player_info = ai->players[player_idx].empire;

        int war_level = AIBUILD::Player_War_Level(world, player_id);
        int32_t colony_queue_count = 0;

        bool is_militarist = (p->objectives == PLAYER_OBJECTIVE_MILITARIST);
        bool low_money = (p->bc + p->surplus_bc < p->total_maintenance);
        // Stage 2v advisor hook; false (original behavior) unless the advisor is enabled.
        const bool colonization_push = advisor::Colonization_Push(static_cast<uint8_t>(player_idx));
        // Nothing is begun that cannot be finished or paid (ai_prudence.h).
        const bool careful = prudence::Enabled(*legacy_player);
        const bool fleet_affordable = !careful || prudence::Fleet_Affordable(*legacy_player, 0, false);

        int isqrt_val = 0;
        if (low_money || p->bc < 1500) {
            isqrt_val = 0;
        } else {
            isqrt_val = special::isqrt((p->surplus_bc + ((p->surplus_bc >> 31) & 0x3f)) >> 6);
        }

        if (isqrt_val > 10) {
            isqrt_val = 10;
        }

        if (p->war_buildup_duration != 0 && war_level == 0) {
            war_level = is_militarist + 1;
        }

        // By need (troops_worth.h): troops ordered for a war are finished on an empty treasury too, the money is in their price; when the war is
        // over they are not.
        const bool troops_by_need = troops_worth::Enabled(*legacy_player);
        const bool troops_have_war = troops_by_need && troops_worth::At_War(*legacy_player);

        bool recalculate_colony = false;
        std::vector<game::id_colony> colony_queue_storage(world->Colony_Count());
        game::id_colony* colony_queue = colony_queue_storage.data();

        if (world->Colony_Count() > 0) {
            for (int16_t current_colony_idx = 0; current_colony_idx < world->Colony_Count(); ++current_colony_idx) {
                s_colony* temp_colony = &world->colonies[current_colony_idx];

                if (temp_colony->owner == (char)player_idx &&
                    temp_colony->outpost_flag == 0 &&
                    temp_colony->n_pops != 0) {
                    if (EVENTS::Event_Check_Space_Anomaly(current_colony_idx) == 0) {
                        const bool endangered = COLCALC::Colony_Is_Blockaded(temp_colony) ||
                            ai->colonies[legacy_world::Colony_Id(current_colony_idx)].other_player_arrivals;
                        const bool troops = troops_by_need && COLBLDG::Colony_Production_Is_Queued_Ship(temp_colony->producing[0]) &&
                            world->ships[COLBLDG::Colony_Production_Ship_Index(temp_colony->producing[0])].d.ship_type == SHIP_TYPE_TRANSPORT;
                        if (endangered || low_money || (troops && !troops_have_war && needs.transports.additional_wanted <= 0)) {
                            bool delete_from_queue = false;
                            int16_t prod = temp_colony->producing[0];
                            if (COLBLDG::Colony_Production_Is_Queued_Ship(prod)) {
                                const int8_t queued_type = world->ships[COLBLDG::Colony_Production_Ship_Index(prod)].d.ship_type;
                                if (queued_type != SHIP_TYPE_COMBAT && !(troops && troops_have_war && !endangered) && !(colonization_push && queued_type == SHIP_TYPE_COLONY)) {
                                    delete_from_queue = true;
                                }
                            } else if (prod > COLONY_PRODUCTION_REFIT) {
                                if (prod > COLONY_PRODUCTION_FARMER) {
                                    if (prod == COLONY_PRODUCTION_TRADE_GOODS) {
                                        recalculate_colony = true;
                                        delete_from_queue = true;
                                    }
                                } else {
                                    delete_from_queue = true;
                                }
                            }

                            if (delete_from_queue) {
                                COLBLDG::Delete_From_Colony_Queue(current_colony_idx, 0);
                            }
                        }

                        int16_t prod = temp_colony->producing[0];
                        if (prod == COLONY_PRODUCTION_HOUSING) {
                            // pass
                        } else if (prod == COLONY_PRODUCTION_TRADE_GOODS) {
                            recalculate_colony = true;
                        } else if (prod == COLONY_PRODUCTION_NONE) {
                            // pass
                        } else {
                            continue;
                        }

                        temp_colony->producing[0] = COLONY_PRODUCTION_AI_UNASSIGNED;
                        colony_queue[colony_queue_count] = legacy_world::Colony_Id(current_colony_idx);
                        colony_queue_count++;
                    }
                }
            }
        }

        if (recalculate_colony) {
            COLCALC::Do_Player_Colony_Calculations(*legacy_player);
        }

        // `product` goes before the rest of a colony's queue, or in the place of an idle one's placeholder; the colony then needs no other work.
        const auto put_first = [&](int16_t colony_idx, int16_t product) {
            s_colony& colony = world->colonies[colony_idx];
            if (colony.producing[0] != COLONY_PRODUCTION_AI_UNASSIGNED) {
                for (int k = 6; k > 0; --k) colony.producing[k] = colony.producing[k - 1];
            }
            colony.producing[0] = product;
            for (int32_t j = 0; j < colony_queue_count; ++j) {
                if (legacy_world::Slot(colony_queue[j]) != (uint32_t)colony_idx) continue;
                for (int32_t m = j; m + 1 < colony_queue_count; ++m) colony_queue[m] = colony_queue[m + 1];
                --colony_queue_count;
                break;
            }
        };
        const auto put_ship_first = [&](int16_t colony_idx, s_ship_design* design) {
            const auto legacy_colony = legacy_world::Index(legacy_world::Colony_Id(colony_idx));
            const int16_t ship = legacy_colony ? COLBLDG::Create_Ship_From_Design(*legacy_player, design, *legacy_colony) : (int16_t)-1;
            if (ship == -1) return;
            world->ships[ship].status = 6;
            put_first(colony_idx, COLBLDG::Colony_Production_From_Ship_Index(ship));
        };
        // Where a colony ship of `colony_idx` would take too long, what takes a planet sooner is ordered instead, if anything does. True when
        // the ship is not to be built.
        const auto settle_sooner = [&](int16_t colony_idx) {
            if (!careful) return false;
            const prudence::s_settling instead = prudence::Instead_Of_Colony_Ship(*legacy_player, colony_idx);
            if (!instead.slow) return false;
            if (instead.colony < 0) return true;
            const s_colony& yard = world->colonies[instead.colony];
            if (yard.producing[6] != COLONY_PRODUCTION_NONE || COLBLDG::Colony_Production_Is_Queued_Ship(yard.producing[0])) return true;
            if (instead.product == BUILDING_COLONY_BASE) {
                put_first(static_cast<int16_t>(instead.colony), BUILDING_COLONY_BASE);
            } else {
                s_ship_design outpost_ship = {};
                INITSHIP::Load_Outpost_Ship_Design(*legacy_player, &outpost_ship);
                put_ship_first(static_cast<int16_t>(instead.colony), &outpost_ship);
            }
            needs.settling.push_back(instead);
            return true;
        };

        // By worth (colony_worth.h): every idle colony weighs the settlers against its own buildings. The push, the outposts and the dice
        // below are the ways without that rule.
        const bool by_worth = colony_worth::Enabled(*legacy_player);
        needs.settling.clear();
        if (by_worth && !low_money) {
            std::vector<int32_t> yards;
            for (int32_t j = 0; j < colony_queue_count; ++j) {
                const int32_t yard = static_cast<int32_t>(legacy_world::Slot(colony_queue[j]));
                if (!COLCALC::Colony_Is_Blockaded(&world->colonies[yard]) && !ai->colonies[colony_queue[j]].other_player_arrivals) yards.push_back(yard);
            }
            for (const colony_worth::s_order& order : colony_worth::Orders(*legacy_player, yards, p->ship_range != 0 && p->ship_speed != 0, war_level > 0)) {
                if (order.product == BUILDING_COLONY_BASE) {
                    put_first(static_cast<int16_t>(order.colony), BUILDING_COLONY_BASE);
                } else {
                    s_ship_design settler = {};
                    if (order.product == COLONY_PRODUCTION_COLONY_SHIP) INITSHIP::Load_Colony_Ship_Design(*legacy_player, &settler);
                    else INITSHIP::Load_Outpost_Ship_Design(*legacy_player, &settler);
                    put_ship_first(static_cast<int16_t>(order.colony), &settler);
                }
                needs.settling.push_back({.colony = order.colony, .product = order.product, .planet = order.planet, .opens = order.opens, .repaid = order.repaid});
            }
        }

        // Troops for a siege or the next target (troops_worth.h), before the dice. A siege under way may put a building off.
        needs.troops.clear();
        if (troops_worth::Enabled(*legacy_player)) {
            std::vector<int32_t> idle, busy;
            for (int16_t ci = 0; ci < world->Colony_Count(); ++ci) {
                const s_colony& yard = world->colonies[ci];
                if (yard.owner != (char)player_idx || yard.outpost_flag != 0 || yard.n_pops == 0 || COLCALC::Colony_Is_Blockaded(&world->colonies[ci]) ||
                    ai->colonies[legacy_world::Colony_Id(ci)].other_player_arrivals || EVENTS::Event_Check_Space_Anomaly(ci) != 0) continue;
                if (yard.producing[0] == COLONY_PRODUCTION_AI_UNASSIGNED) idle.push_back(ci);
                else if (yard.producing[6] == COLONY_PRODUCTION_NONE && !COLBLDG::Colony_Production_Is_Queued_Ship(yard.producing[0])) busy.push_back(ci);
            }
            for (const troops_worth::s_order& order : troops_worth::Orders(*legacy_player, idle, busy, low_money)) {
                if (order.product == BUILDING_MARINE_BARRACKS) {
                    put_first(static_cast<int16_t>(order.colony), BUILDING_MARINE_BARRACKS);
                } else {
                    s_ship_design transport = {};
                    INITSHIP::Load_Transport_Ship_Design(*legacy_player, &transport);
                    put_ship_first(static_cast<int16_t>(order.colony), &transport);
                }
                needs.troops.push_back(order);
            }
        }

        // Stage 2v: with the advisor's colonization push, an empire without a colony ship starts one
        // at its most productive colony as soon as it knows a target, instead of waiting for an
        // idle colony with industry worth of colony_ship_minimum_industry.
        if (colonization_push && !by_worth && (!careful || prudence::Settlers_Wanted(*legacy_player)) &&
            needs.colony_ships.current < advisor::Colonization_Push_Ships(static_cast<uint8_t>(player_idx)) &&
            p->tech_applications[TECH_APP_COLONY_SHIP] == TECH_RESEARCH_STATUS_RESEARCHED) {
            int16_t push_colony = -1;
            int16_t push_worth = -1;
            for (int16_t ci = 0; ci < world->Colony_Count(); ++ci) {
                s_colony* candidate = &world->colonies[ci];
                if (candidate->owner != (char)player_idx || candidate->outpost_flag != 0 || candidate->n_pops == 0 ||
                    COLCALC::Colony_Is_Blockaded(candidate)) {
                    continue;
                }
                const int16_t worth = AIBUILD::Industry_Worth(candidate);
                if (worth > push_worth) {
                    push_worth = worth;
                    push_colony = ci;
                }
            }
            if (push_colony >= 0 && push_worth >= advisor::COLONIZATION_PUSH_MIN_INDUSTRY_WORTH &&
                world->colonies[push_colony].producing[6] == COLONY_PRODUCTION_NONE &&
                !COLBLDG::Colony_Production_Is_Queued_Ship(world->colonies[push_colony].producing[0]) &&
                // In a player's place the colony ship does not push out what feeds or settles as well: every push would be taken back.
                !(AIBUILD::best_play && (world->colonies[push_colony].producing[0] == COLONY_PRODUCTION_FREIGHTERS ||
                                            world->colonies[push_colony].producing[0] == BUILDING_COLONY_BASE)) &&
                AIMOVE::Best_Uncolonized_Undestined_Planet(ai, world, player_id) && !settle_sooner(push_colony)) {
                s_ship_design push_design = {};
                INITSHIP::Load_Colony_Ship_Design(*legacy_player, &push_design);
                put_ship_first(push_colony, &push_design);
            }
        }

        // Advisor outposts: one outpost ship at a time while a free asteroid or gas giant is in reach.
        if (!by_worth && advisor::Outpost_Push(static_cast<uint8_t>(player_idx))) {
            bool outpost_ship_exists = false;
            for (int16_t si = 0; si < world->Ship_Count() && !outpost_ship_exists; ++si) {
                const s_ship_data& ship = world->ships[si];
                outpost_ship_exists = ship.owner == (int8_t)player_idx && ship.d.ship_type == SHIP_TYPE_OUTPOST &&
                    (ship.status <= 2 || ship.status == 6);
            }
            bool site = false;
            for (int16_t pi = 0; pi < world->Planet_Count() && !site; ++pi) {
                const s_planet_data& planet = world->planets[pi];
                site = planet.colony_index == -1 && planet.planet_type != PLANET_TYPE_PLANET &&
                    ((world->stars[planet.star_index].visited >> (player_idx & 0x1F)) & 1) != 0 &&
                    ((ai->stars[legacy_world::Star_Id(planet.star_index)].in_extended_range >> (player_idx & 0x1F)) & 1) != 0;
            }
            int16_t outpost_colony = -1;
            int16_t outpost_worth = -1;
            for (int16_t ci = 0; ci < world->Colony_Count() && site && !outpost_ship_exists; ++ci) {
                s_colony* candidate = &world->colonies[ci];
                if (candidate->owner != (char)player_idx || candidate->outpost_flag != 0 || candidate->n_pops == 0 ||
                    COLCALC::Colony_Is_Blockaded(candidate) || COLBLDG::Colony_Production_Is_Queued_Ship(candidate->producing[0])) {
                    continue;
                }
                const int16_t worth = AIBUILD::Industry_Worth(candidate);
                if (worth > outpost_worth) {
                    outpost_worth = worth;
                    outpost_colony = ci;
                }
            }
            if (outpost_colony >= 0 && outpost_worth >= advisor::OUTPOST_PUSH_MIN_INDUSTRY_WORTH &&
                world->colonies[outpost_colony].producing[6] == COLONY_PRODUCTION_NONE) {
                s_ship_design outpost_design = {};
                INITSHIP::Load_Outpost_Ship_Design(*legacy_player, &outpost_design);
                put_ship_first(outpost_colony, &outpost_design);
            }
        }

        if (colony_queue_count <= 0) {
            return;
        }

        bool no_range_or_speed;
        if (p->ship_range == 0 || p->ship_speed == 0) {
            no_range_or_speed = true;
        } else {
            no_range_or_speed = false;
        }

        int freighter_groups_assigned = 0;
        auto best_planet = AIMOVE::Best_Uncolonized_Undestined_Planet(ai, world, player_id);
        bool is_expansionist = (p->objectives == PLAYER_OBJECTIVE_EXPANSIONIST);

        s_ship_design ship_design;
        ship_design.cost = 0;

        for (int i = 0; i < colony_queue_count;) {
            s_colony* temp_colony = &world->colonies[legacy_world::Slot(colony_queue[i])];
            bool changed = false;

            if (AIBUILD::rules.strategic.emergency_defense.enabled &&
                ((war_level != 0 && ai->stars[legacy_world::Star_Id(world->planets[temp_colony->planet].star_index)].enroute_human_ships[AIDATA::LAST_FORECAST_TURN] != 0) ||
                    AIBUILD::Colony_Is_Conquered(world, temp_colony))) {
                for (int32_t order_idx = 0; order_idx < AIBUILD::EMERGENCY_DEFENSE_PRODUCT_COUNT; ++order_idx) {
                    int16_t product = AIBUILD::rules.strategic.emergency_defense.order[order_idx];
                    if (product > BUILDING_NO_BUILDING && product < BUILDING_COUNT &&
                        COLCALC::Colony_Can_Build_Product(temp_colony, product)) {
                        AIBUILD::Force_Produce(world, colony_queue, i, &colony_queue_count, product);
                        changed = true;
                        break;
                    }
                }
            }

            if (!changed) {
                ++i;
            }
        }

        bool want_colony_base = false;
        if (best_planet) {
            if (player_info.contact_count == 0 ||
                (war_level == 0 && needs.combat_strength.total > 0) ||
                needs.combat_strength.additional_wanted < 10 ||
                isqrt_val > 1) {
                if (AIBUILD::rules.colony_bases_prewarp ||
                    (p->tech_applications[TECH_APP_COLONY_SHIP] == TECH_RESEARCH_STATUS_RESEARCHED &&
                        !no_range_or_speed)) {
                    int val = ai->planets[*best_planet].contextual_values[player_idx];
                    if (war_level > 0) {
                        val /= 4;
                    }

                    int deficit = player_info.colony_deficit;
                    int bonus = deficit * 10;
                    if (val / 2 < bonus) {
                        bonus = val / 2;
                    }
                    val += bonus;

                    int rand_val = game_random::Random(700);
                    int adjusted_rand = rand_val + 100 + (is_expansionist ? 0 : 100);

                    if (!by_worth && adjusted_rand < (isqrt_val + 64) * val) {
                        want_colony_base = true;
                    }
                }
            }
        }

        qsort(colony_queue, (uint32_t)colony_queue_count, sizeof(game::id_colony), aidudes::colony_less_industry_cmp, world->colonies);

        const bool expand = AIBUILD::rules.strategic.expansion.enabled && (!careful || prudence::Settlers_Wanted(*legacy_player));
        if (expand &&
            p->tech_applications[TECH_APP_COLONY_BASE] == TECH_RESEARCH_STATUS_RESEARCHED) {
            int i = colony_queue_count;
            while (want_colony_base && i > 0) {
                i--;
                s_colony* temp_colony = &world->colonies[legacy_world::Slot(colony_queue[i])];
                if (!COLCALC::Colony_Is_Blockaded(temp_colony) &&
                    AIBUILD::Industry_Worth(temp_colony) >=
                        AIBUILD::rules.strategic.expansion.colony_base_minimum_industry) {
                    if (world->planets[temp_colony->planet].star_index == world->planets[legacy_world::Slot(*best_planet)].star_index) {
                        if (temp_colony->buildings[BUILDING_COLONY_BASE] != 1) {
                            AIBUILD::Force_Produce(world, colony_queue, i, &colony_queue_count, BUILDING_COLONY_BASE);
                        }
                        want_colony_base = false;
                    }
                }
            }
        }

        if (expand && want_colony_base &&
            p->tech_applications[TECH_APP_COLONY_SHIP] == TECH_RESEARCH_STATUS_RESEARCHED) {
            int r = 0;
            if (is_expansionist) {
                if (game_random::Random(5) == 1) {
                    r = 1;
                }
            }

            if (needs.colony_ships.current <= r) {
                int i = colony_queue_count;
                while (want_colony_base && i > 0) {
                    i--;
                    s_colony* temp_colony = &world->colonies[legacy_world::Slot(colony_queue[i])];
                    if (!COLCALC::Colony_Is_Blockaded(temp_colony) &&
                        AIBUILD::Industry_Worth(temp_colony) >=
                            AIBUILD::rules.strategic.expansion.colony_ship_minimum_industry) {
                        if (player_info.colony_deficit + 50 < (int32_t)game_random::Random(100)) {
                            if (settle_sooner(static_cast<int16_t>(legacy_world::Slot(colony_queue[i])))) break;
                            s_ship_design colony_ship_design = {};
                            INITSHIP::Load_Colony_Ship_Design(*legacy_player, &colony_ship_design);
                            const auto legacy_colony = legacy_world::Index(colony_queue[i]);
                            if (!legacy_colony) return;
                            int16_t ship_idx = COLBLDG::Create_Ship_From_Design(
                                *legacy_player, &colony_ship_design, *legacy_colony);
                            if (ship_idx == -1) {
                                no_range_or_speed = true;
                            } else {
                                world->ships[ship_idx].status = 6;
                                AIBUILD::Force_Produce(world, colony_queue, i, &colony_queue_count, COLBLDG::Colony_Production_From_Ship_Index(ship_idx));
                            }
                            want_colony_base = false;
                        }
                    }
                }
            }
        }

        const bool fleet_by_worth = fleet_worth::Enabled(*legacy_player) && !low_money && p->ship_range != 0 && p->ship_speed != 0;
        while (colony_queue_count > 0) {
            int prev_count = colony_queue_count;
            int i = colony_queue_count - 1;
            s_colony* temp_colony = &world->colonies[legacy_world::Slot(colony_queue[i])];

            // Trade goods cost two units of industry a BC, the tax one: with that rule only what the tax does not cover (tax_worth.h).
            if (AIBUILD::rules.strategic.economic_emergency.enabled && !tax_worth::Covers(*legacy_player) && colony_queue_count > 0 &&
                p->bc + p->surplus_bc < p->total_maintenance &&
                p->surplus_bc < 0 &&
                temp_colony->maintenance[1] < temp_colony->production[1]) {
                const game::id_colony current_colony_idx = colony_queue[i];
                AIBUILD::Force_Produce(world, colony_queue, i, &colony_queue_count, AIBUILD::rules.strategic.economic_emergency.product);
                const auto legacy_colony = legacy_world::Index(current_colony_idx);
                if (!legacy_colony) return;
                COLCALC::Colony_Calculation(*legacy_colony);
                continue;
            }

            int vs_ships_2 = needs.combat_strength.additional_wanted;
            const game::id_colony current_colony_idx = colony_queue[i];
            const auto legacy_colony = legacy_world::Index(current_colony_idx);
            if (!legacy_colony) return;

            int ship_build_weight = 0;
            if (vs_ships_2 > 0 && fleet_affordable && p->ship_range != 0 && p->ship_speed != 0 && !no_range_or_speed) {
                int strength_0 = needs.combat_strength.total;
                ship_build_weight = (vs_ships_2 * 1000) / (strength_0 + vs_ships_2);
                if (war_level > 0) {
                    ship_build_weight *= 2;
                }
            }

            // The original never pays for a refit (weight 0) and has its ships upgraded for nothing now and then (aidudes_ship_upgrades.cpp).
            // Under the advisor's rule the wish for a stronger fleet is spent on whichever gives more power for the production, a new ship or
            // a refit; and with no command points left for a new one the refit still counts, as it takes none. A ship stays out of the yard
            // while another empire's ships are on their way here.
            s_best_refit refit;
            int refit_weight = 0;
            const int32_t shortfall = needs.combat_strength.shortfall;
            if (shortfall > 0 && !ai->colonies[current_colony_idx].other_player_arrivals && refit_rules::Weighed(*legacy_player)) {
                refit = Best_Refit_(refits, world, *legacy_player, temp_colony, war_level);
                refit_weight = (shortfall * 1000) / (needs.combat_strength.total + shortfall) * (war_level > 0 ? 2 : 1) * std::min(refit.value, 100) / 100;
                if (refit.value >= 100) {
                    ship_build_weight = 0;
                } else if (ship_build_weight > 0) {
                    refit_weight = 0;
                }
            }

            int freighter_weight = 0;
            int spy_weight = 0;
            int transport_weight = 0;
            int defer_weight = 0;

            bool threatened = ai->colonies[current_colony_idx].other_player_arrivals;
            if (threatened == 0) {
                if (needs.freighter_groups_wanted != 0 &&
                    freighter_groups_assigned <= 1 &&
                    p->tech_applications[TECH_APP_FREIGHTERS] == TECH_RESEARCH_STATUS_RESEARCHED) {
                    freighter_weight = (needs.freighter_groups_wanted - freighter_groups_assigned * 2) * 100 + 500;
                    if (war_level > 0) {
                        freighter_weight /= (war_level * war_level);
                    }
                }

                if (needs.spies.additional_wanted != 0) {
                    spy_weight = (needs.spies.additional_wanted * 4 + 40) * 25;
                    if (war_level > 0) {
                        spy_weight /= (war_level * war_level);
                    }
                }

                if (needs.transports.additional_wanted != 0 &&
                    p->tech_applications[TECH_APP_TRANSPORT] == TECH_RESEARCH_STATUS_RESEARCHED &&
                    !no_range_or_speed) {
                    transport_weight = (needs.transports.additional_wanted * 4 + 20) * 25;
                    if (war_level > 0) {
                        transport_weight = (transport_weight * 3) / 2;
                    }
                }
            }

            if (war_level == 0) {
                defer_weight = 333;
            } else {
                defer_weight = 350 - war_level * 100;
            }

            uint32_t choice_weights[AIBUILD::STRATEGIC_ALLOCATION_CANDIDATE_COUNT] = {};
            int32_t allocation_weights[AIBUILD::STRATEGIC_ALLOCATION_CANDIDATE_COUNT] = {
                ship_build_weight,
                freighter_weight,
                refit_weight,
                spy_weight,
                transport_weight,
                defer_weight,
            };
            production_rules::s_context production_context;
            AIBUILD::Build_Production_Context(ai, world, current_colony_idx, temp_colony, war_level, &production_context);
            production_context.metrics[production_rules::METRIC_FREIGHTER_NEED] =
                needs.freighter_groups_wanted - freighter_groups_assigned * 2;
            production_context.metrics[production_rules::METRIC_REFIT_NEED] = (int32_t)refits.size();
            const production_rules::s_candidate* allocation_candidates =
                AIBUILD::rules.strategic.allocation.candidates;
            for (int32_t weight_idx = 0; weight_idx < AIBUILD::STRATEGIC_ALLOCATION_CANDIDATE_COUNT; ++weight_idx) {
                if (!allocation_candidates[weight_idx].enabled ||
                    !production_rules::Evaluate_Eligibility(
                        &production_context, &allocation_candidates[weight_idx].eligibility)) {
                    allocation_weights[weight_idx] = 0;
                } else {
                    allocation_weights[weight_idx] = production_rules::Evaluate_Weight(
                        &production_context, &allocation_candidates[weight_idx].weight, allocation_weights[weight_idx]);
                }
            }
            production_rules::Apply_Cutoff(&AIBUILD::rules.strategic.allocation.cutoff, 0, allocation_candidates, allocation_weights, AIBUILD::STRATEGIC_ALLOCATION_CANDIDATE_COUNT);
            for (int32_t weight_idx = 0; weight_idx < AIBUILD::STRATEGIC_ALLOCATION_CANDIDATE_COUNT; ++weight_idx) {
                choice_weights[weight_idx] = (uint32_t)allocation_weights[weight_idx];
            }

            if (decision_log::Listens()) {
                constexpr const char* NEEDS[] = {"warships", "freighters", "a refit", "spies", "transports", "buildings"};
                std::string wanted;
                for (int32_t need = 0; need < 6; ++need) {
                    if (choice_weights[need] != 0) wanted += (wanted.empty() ? "" : ", ") + std::string(NEEDS[need]) + " " + std::to_string(choice_weights[need]);
                }
                decision_log::Why(*legacy_player, decision_log::QUEUE, *legacy_colony, decision_log::Print("the empire's needs draw by weight: %s (war level %d, fleet %d, %d short)",
                    wanted.empty() ? "none" : wanted.c_str(), (int)war_level, (int)needs.combat_strength.total, (int)needs.combat_strength.shortfall));
            }

            bool warship_for_worth = false;
            race_taste::s_favourite favourite;
            while (true) {
                auto random_choice = RUSS::Choose_Weighted_Index_U32(choice_weights, AIBUILD::STRATEGIC_ALLOCATION_CANDIDATE_COUNT);

                // By worth (fleet_worth.h): where the dice leave the colony to its buildings, a warship that is worth more than the best of
                // them comes first.
                if ((!random_choice || *random_choice == AIBUILD::ALLOCATION_DEFER) && !warship_for_worth && fleet_by_worth && !no_range_or_speed &&
                    fleet_worth::Before_Buildings(*legacy_player, temp_colony, needs.ship_sizes.target_ship_size, war_level, &favourite)) {
                    warship_for_worth = true;
                    random_choice = AIBUILD::ALLOCATION_COMBAT_SHIPS;
                }

                if (!random_choice || *random_choice == AIBUILD::ALLOCATION_DEFER) {
                    colony_queue_count--;
                    break;
                }

                switch (*random_choice) {
                    case AIBUILD::ALLOCATION_COMBAT_SHIPS: {
                        bool battlestation_candidate = false;
                        bool star_fortress_candidate = false;
                        bool star_base_candidate = false;

                        int ind_worth = AIBUILD::Industry_Worth(temp_colony);
                        const auto& pressure = ai->stars[legacy_world::Star_Id(world->planets[temp_colony->planet].star_index)].neighborhood.per_player[player_idx];
                        if (p->surplus_bc > 5 && p->bc > 50) {
                            ind_worth += special::isqrt(special::isqrt(p->bc)) + special::isqrt(p->surplus_bc);
                        }

                        uint16_t ship_weights[HULL_CLASS_COUNT] = {};

                        if (p->ship_designs[SHIP_SIZE_SMALL].cost <= (war_level + 15) * ind_worth * 2) {
                            ship_weights[SHIP_SIZE_SMALL] = 2;
                            int cost_threshold_1 = (war_level * 2 + 33) * ind_worth;
                            if (p->ship_designs[SHIP_SIZE_MEDIUM].cost <= cost_threshold_1) {
                                ship_weights[SHIP_SIZE_MEDIUM] = 16;
                                ship_weights[SHIP_SIZE_SMALL] = 1;

                                if (!warship_for_worth && temp_colony->buildings[BUILDING_STAR_FORTRESS] == 0) {
                                    if (p->tech_applications[TECH_APP_STAR_FORTRESS] == TECH_RESEARCH_STATUS_RESEARCHED &&
                                        COLCALC::Colony_Product_Cost(world->colonies, BUILDING_STAR_FORTRESS) <= (war_level * 2 + 31) * ind_worth) {
                                        star_fortress_candidate = true;
                                        ship_weights[8] = (uint16_t)((pressure.neutral_players_in_range + 2 +
                                                                         (ai->colonies[legacy_world::Colony_Id(i)].other_player_arrivals + pressure.hostile_players_in_range) * 2) *
                                                                  2 +
                                                              pressure.treaty_partners_in_range) *
                                            2;
                                        if (p->command_points < p->command_points_used) {
                                            ship_weights[8] += (p->command_points_used - p->command_points) * 2;
                                        }
                                    }
                                }

                                // ORION95 0047ca47 skips all station candidates when a Fortress exists.
                                if (!warship_for_worth && temp_colony->buildings[BUILDING_STAR_FORTRESS] == 0 &&
                                    temp_colony->buildings[BUILDING_BATTLESTATION] == 0) {
                                    if (p->tech_applications[TECH_APP_BATTLESTATION] == TECH_RESEARCH_STATUS_RESEARCHED &&
                                        COLCALC::Colony_Product_Cost(world->colonies, BUILDING_BATTLESTATION) <= cost_threshold_1) {
                                        battlestation_candidate = true;
                                        ship_weights[7] = (uint16_t)((ai->colonies[legacy_world::Colony_Id(i)].other_player_arrivals + pressure.hostile_players_in_range) * 2 +
                                                              pressure.neutral_players_in_range + 2) *
                                                5 +
                                            pressure.treaty_partners_in_range * 3;
                                        if (p->command_points < p->command_points_used) {
                                            ship_weights[7] += (p->command_points_used - p->command_points) * 2;
                                        }
                                    }

                                    if (temp_colony->buildings[BUILDING_STAR_BASE] == 0) {
                                        if (p->tech_applications[TECH_APP_STAR_BASE] == TECH_RESEARCH_STATUS_RESEARCHED &&
                                            COLCALC::Colony_Product_Cost(world->colonies, BUILDING_STAR_BASE) <= (war_level * 2 + 35) * ind_worth) {
                                            star_base_candidate = true;
                                            ship_weights[6] = (uint16_t)(ai->colonies[legacy_world::Colony_Id(i)].other_player_arrivals + pressure.hostile_players_in_range) * 10 +
                                                pressure.treaty_partners_in_range * 4 + 12 +
                                                pressure.neutral_players_in_range * 6;
                                            if (p->command_points < p->command_points_used) {
                                                ship_weights[6] += (p->command_points_used - p->command_points) * 2;
                                            }
                                        }
                                    }
                                }
                            }
                        }

                        if (COLCALC::Colony_Can_Build_Large_Ships(temp_colony)) {
                            int size_9 = needs.ship_sizes.target_ship_size;
                            if (size_9 >= SHIP_SIZE_LARGE && p->ship_designs[SHIP_SIZE_LARGE].cost <= (war_level * 2 + 45) * ind_worth) {
                                ship_weights[SHIP_SIZE_LARGE] = 32;
                                ship_weights[SHIP_SIZE_MEDIUM] /= 5;
                                if (size_9 >= SHIP_SIZE_HUGE && p->ship_designs[SHIP_SIZE_HUGE].cost <= (war_level * 2 + 55) * ind_worth) {
                                    ship_weights[SHIP_SIZE_HUGE] = 64;
                                    ship_weights[SHIP_SIZE_LARGE] = 5;
                                    if (p->tech_applications[TECH_APP_TITAN_CONSTRUCTION] == TECH_RESEARCH_STATUS_RESEARCHED && size_9 >= SHIP_SIZE_TITAN && p->ship_designs[SHIP_SIZE_TITAN].cost <= (war_level * 2 + 48) * ind_worth) {
                                        ship_weights[SHIP_SIZE_TITAN] = 100;
                                    }
                                    if (p->tech_applications[TECH_APP_DOOM_STAR_CONSTRUCTION] == TECH_RESEARCH_STATUS_RESEARCHED && size_9 >= SHIP_SIZE_DOOM_STAR) {
                                        if (ship_design.cost == 0) {
                                            INITSHIP::Load_Doom_Star_Ship_Design(
                                                player_idx, &ship_design, world->settings->strategic_combat_flag != 0);
                                        }
                                        if (ship_design.cost <= (war_level * 2 + 48) * ind_worth) {
                                            ship_weights[SHIP_SIZE_DOOM_STAR] = 150;
                                        }
                                    }
                                }
                            }
                        } else {
                            if (star_base_candidate) {
                                ship_weights[6] += ai->colonies[current_colony_idx].other_player_arrivals * 7 + 2;
                            }
                            if (battlestation_candidate) {
                                ship_weights[7] += ai->colonies[current_colony_idx].other_player_arrivals * 6 + 2;
                            }
                            if (star_fortress_candidate) {
                                ship_weights[8] += ai->colonies[current_colony_idx].other_player_arrivals * 5 + 2;
                            }
                        }

                        if (needs.combat_strength.total > 0 && game_random::Random(5) == 1) {
                            ship_weights[SHIP_SIZE_SMALL] = 0;
                        }

                        auto ship_choice = RUSS::Choose_Weighted_Index_U16(ship_weights, HULL_CLASS_COUNT);
                        if (!ship_choice) {
                            choice_weights[AIBUILD::ALLOCATION_COMBAT_SHIPS] = 0;
                            break;
                        }
                        const int16_t station = *ship_choice == HULL_STAR_BASE ? BUILDING_STAR_BASE
                            : *ship_choice == HULL_BATTLESTATION              ? BUILDING_BATTLESTATION
                            : *ship_choice == HULL_STAR_FORTRESS              ? BUILDING_STAR_FORTRESS
                                                                              : BUILDING_NO_BUILDING;
                        race_taste::s_favourite defence;
                        const int16_t sooner = station == BUILDING_NO_BUILDING ? station
                            : defence_worth::Sooner(temp_colony, station, nullptr, ai->colonies[legacy_world::Colony_Id(*legacy_colony)].other_player_arrivals, &defence);
                        if (defence.instead_of > 0) needs.by_taste.push_back({*legacy_colony, station, defence.instead_of, defence.percent});
                        if (sooner != BUILDING_NO_BUILDING) {
                            needs.defences_waiting.push_back({*legacy_colony, station, sooner});
                            AIBUILD::Force_Produce(world, colony_queue, i, &colony_queue_count, sooner);
                            choice_weights[AIBUILD::ALLOCATION_COMBAT_SHIPS] = 0;
                            break;
                        }
                        switch (*ship_choice) {
                            case SHIP_SIZE_SMALL:
                            case SHIP_SIZE_MEDIUM:
                            case SHIP_SIZE_LARGE:
                            case SHIP_SIZE_HUGE:
                            case SHIP_SIZE_TITAN: {
                                int16_t created_idx = COLBLDG::Create_Ship(*legacy_player, (int16_t)*ship_choice, *legacy_colony);
                                if (created_idx == -1) {
                                    no_range_or_speed = true;
                                } else {
                                    world->ships[created_idx].status = 6;
                                    if (warship_for_worth && favourite.instead_of > 0) {
                                        needs.by_taste.push_back({*legacy_colony, -1, favourite.instead_of, favourite.percent});
                                    } else if (warship_for_worth) {
                                        needs.warships_by_worth.push_back(*legacy_colony);
                                    }
                                    AIBUILD::Force_Produce(world, colony_queue, i, &colony_queue_count, COLBLDG::Colony_Production_From_Ship_Index(created_idx));
                                    const auto opponents = AIBUILD::Opponents(world);
                                    needs.combat_strength.additional_wanted -= AIBUILD::Mean_Ship_Strength(&opponents, &ai->ships[legacy_world::Ship_Id(created_idx)], &player_info, &world->ships[created_idx]);
                                }
                                break;
                            }
                            case SHIP_SIZE_DOOM_STAR: {
                                int16_t ds_idx = COLBLDG::Create_Ship_From_Design(
                                    *legacy_player, &ship_design, *legacy_colony);
                                if (ds_idx == -1) {
                                    no_range_or_speed = true;
                                } else {
                                    world->ships[ds_idx].status = 6;
                                    if (warship_for_worth && favourite.instead_of > 0) {
                                        needs.by_taste.push_back({*legacy_colony, -1, favourite.instead_of, favourite.percent});
                                    } else if (warship_for_worth) {
                                        needs.warships_by_worth.push_back(*legacy_colony);
                                    }
                                    AIBUILD::Force_Produce(world, colony_queue, i, &colony_queue_count, COLBLDG::Colony_Production_From_Ship_Index(ds_idx));
                                    const auto opponents = AIBUILD::Opponents(world);
                                    needs.combat_strength.additional_wanted -= AIBUILD::Mean_Ship_Strength(&opponents, &ai->ships[legacy_world::Ship_Id(ds_idx)], &player_info, &world->ships[ds_idx]);
                                }
                                break;
                            }
                            case HULL_STAR_BASE:
                                AIBUILD::Force_Produce(world, colony_queue, i, &colony_queue_count, BUILDING_STAR_BASE);
                                needs.combat_strength.additional_wanted -= (pressure.hostile_players_in_range * 2 + pressure.neutral_players_in_range + pressure.treaty_partners_in_range);
                                break;
                            case HULL_BATTLESTATION:
                                AIBUILD::Force_Produce(world, colony_queue, i, &colony_queue_count, BUILDING_BATTLESTATION);
                                needs.combat_strength.additional_wanted -= (pressure.hostile_players_in_range * 3 + pressure.neutral_players_in_range * 2 + pressure.treaty_partners_in_range);
                                break;
                            case HULL_STAR_FORTRESS:
                                AIBUILD::Force_Produce(world, colony_queue, i, &colony_queue_count, BUILDING_STAR_FORTRESS);
                                needs.combat_strength.additional_wanted -= (pressure.hostile_players_in_range * 6 + pressure.neutral_players_in_range * 4 + pressure.treaty_partners_in_range);
                                break;
                        }
                        choice_weights[AIBUILD::ALLOCATION_COMBAT_SHIPS] = 0;
                        break;
                    }
                    case AIBUILD::ALLOCATION_FREIGHTERS:
                        if (!COLCALC::Colony_Is_Blockaded(temp_colony) && AIBUILD::Industry_Worth(temp_colony) >= 12) {
                            AIBUILD::Force_Produce(world, colony_queue, i, &colony_queue_count, COLONY_PRODUCTION_FREIGHTERS);
                            freighter_groups_assigned++;
                            needs.freighter_groups_wanted--;
                        }
                        choice_weights[AIBUILD::ALLOCATION_FREIGHTERS] = 0;
                        break;
                    case AIBUILD::ALLOCATION_REFITS: {
                        int16_t refit_planet_idx = world->planets[temp_colony->planet].star_index;
                        int n_entries = refit.entry >= 0 ? refit.entry : (int)refits.size() - 1;
                        bool refitted = false;
                        for (int j = n_entries; j >= 0; j--) {
                            const uint32_t ship_idx = legacy_world::Slot(refits[j].ship_id);
                            s_ship_data* s = &world->ships[ship_idx];
                            if (legacy_world::Orbit_Star(s) == legacy_world::Star_Id(refit_planet_idx) &&
                                (s->d.size < SHIP_SIZE_LARGE || COLCALC::Colony_Can_Build_Large_Ships(temp_colony))) {
                                s_ship_design* refit_design;
                                if (s->d.size == SHIP_SIZE_DOOM_STAR) {
                                    if (ship_design.cost == 0) {
                                        INITSHIP::Load_Doom_Star_Ship_Design(
                                            player_idx, &ship_design, world->settings->strategic_combat_flag != 0);
                                    }
                                    refit_design = &ship_design;
                                } else {
                                    refit_design = &p->ship_designs[s->d.size];
                                }

                                int16_t cost = AIBUILD::Refit_Cost(p, &s->d, refit_design);
                                if (cost <= refit_design->cost &&
                                    cost <= AIBUILD::Industry_Worth(temp_colony) * (war_level + 10)) {
                                    if (s->officer_index != -1) {
                                        OFFICER::Move_Officer_To_Pool(s->officer_index);
                                        s->officer_index = -1;
                                    }

                                    memcpy(&s->d, refit_design, sizeof(s_ship_design));
                                    s->d.cost = cost;
                                    s->status = 4;
                                    AIBUILD::Force_Produce(world, colony_queue, i, &colony_queue_count, COLBLDG::Colony_Production_From_Ship_Index(ship_idx));

                                    refits.erase(refits.begin() + j);
                                    refitted = true;
                                    break;
                                }
                            }
                        }
                        if (!refitted) {
                        choice_weights[AIBUILD::ALLOCATION_REFITS] = 0;
                        }
                        break;
                    }
                    case AIBUILD::ALLOCATION_SPIES:
                        if (!COLCALC::Colony_Is_Blockaded(temp_colony) && AIBUILD::Industry_Worth(temp_colony) >= 15) {
                            AIBUILD::Force_Produce(world, colony_queue, i, &colony_queue_count, COLONY_PRODUCTION_SPY);
                            needs.spies.additional_wanted--;
                        }
                        choice_weights[AIBUILD::ALLOCATION_SPIES] = 0;
                        break;
                    case AIBUILD::ALLOCATION_TRANSPORTS:
                        if (!COLCALC::Colony_Is_Blockaded(temp_colony) && AIBUILD::Industry_Worth(temp_colony) >= 14) {
                            if (temp_colony->buildings[BUILDING_MARINE_BARRACKS] == 0) {
                                AIBUILD::Force_Produce(world, colony_queue, i, &colony_queue_count, BUILDING_MARINE_BARRACKS);
                                needs.transports.additional_wanted--;
                            } else {
                                s_ship_design transport_design = {};
                                INITSHIP::Load_Transport_Ship_Design(*legacy_player, &transport_design);
                                int16_t tr_idx = COLBLDG::Create_Ship_From_Design(
                                    *legacy_player, &transport_design, *legacy_colony);
                                if (tr_idx == -1) {
                                    no_range_or_speed = true;
                                } else {
                                    world->ships[tr_idx].status = 6;
                                    AIBUILD::Force_Produce(world, colony_queue, i, &colony_queue_count, COLBLDG::Colony_Production_From_Ship_Index(tr_idx));
                                    needs.transports.additional_wanted--;
                                }
                            }
                        }
                        choice_weights[AIBUILD::ALLOCATION_TRANSPORTS] = 0;
                        break;
                }

                if (colony_queue_count != prev_count) {
                    break;
                }
            }
        }
    }
} // namespace aidudes
