#include "pch.h"

#include "game/decision_log.h"
#include "game/advisor_apply.h"
#include "game/ai_prudence.h"
#include "game/colony_worth.h"
#include "game/mentat_pilot.h"
#include "game/war_odds.h"
#include "game/opinion.h"
#include "game/pacts.h"
#include "ai_compat.h"

#include "legacy_world.h"
#include "game/raid_worth.h"
#include "game/troops_worth.h"

#include <map>

namespace AIMOVE {
    std::optional<uint32_t> First_Threat_Turn(const std::array<int32_t, AIDATA::FORECAST_TURN_COUNT>* first, const std::array<int32_t, AIDATA::FORECAST_TURN_COUNT>* second, uint32_t from) {
        for (uint32_t turn = from; turn < AIDATA::FORECAST_TURN_COUNT; ++turn) {
            if ((*first)[turn] != 0 || (*second)[turn] != 0) return turn;
        }
        return std::nullopt;
    }
    using game::e_ship_location;
    using AIDATA::FORECAST_TURN_COUNT;
    using AIDATA::LAST_FORECAST_TURN;
    struct s_candidate_sort_context {
        const std::unordered_map<id_star, AIDATA::s_star_assessment>* stars;
        id_player player_id;
        int16_t player_count;
    };

    int __cdecl Sort_colonizable(const void* a, const void* b) {
        auto p1 = (const AIDATA::s_colonization_candidate*)a;
        auto p2 = (const AIDATA::s_colonization_candidate*)b;
        return p1->contextual_value - p2->contextual_value;
    }

    void __cdecl Move_All_AI(AIDATA::s_state* ai, const game::s_view* world) {
        for (int16_t i = 0; i < world->Player_Count(); ++i) {
            s_player& plr = world->players[i];

            if (plr.objectives != PLAYER_OBJECTIVE_HUMAN && plr.ship_speed != 0 && !mentat_pilot::Sails_By_Words(i)) {
                if (plr.traits[TRAIT_TRANS_DIMENSIONAL] != 0 || EVENTS::Event_Check_Hyperspace_Flux() == 0) {
                    Move_AI(ai, world, legacy_world::Player_Id(i));
                }
            }
        }

        Move_NPCs(world);
    }

    void __cdecl Launch_Sneak_Attack(AIDATA::s_state* ai, s_ai_movement_context* ctx) {
        const auto* world = ctx->world;
        const uint32_t i_ai = legacy_world::Slot(ctx->player_idx);
        s_player* p_ai = ctx->player;
        if (p_ai->sneak_attack_planet != -1) {
            if (AIBUILD::Player_War_Level(world, legacy_world::Player_Id(i_ai)) != 0) {
                p_ai->sneak_attack_planet = -1;
            }
        }

        if (p_ai->sneak_attack_planet != -1) {
            int16_t target_planet_idx = p_ai->sneak_attack_planet;
            int16_t colony_idx = world->planets[target_planet_idx].colony_index;
            uint8_t target_player = (uint8_t)p_ai->sneak_attack_player;

            if (colony_idx != -1 && world->colonies[colony_idx].owner == target_player) {
                int16_t stage_point = world->players[i_ai].offensive_stagepoint;

                if (ai->players[i_ai].Find_Combat_Ships(legacy_world::Star_Id(stage_point))) {
                    std::vector<id_ship> ship_list;
                    s_ship_move_info move_info;
                    int16_t star_idx = world->planets[target_planet_idx].star_index;

                    Gather_Player_Ships_At_Star(ai, ctx, legacy_world::Player_Id(i_ai), legacy_world::Star_Id(stage_point), &ship_list);
                    ai_compat::Evaluate_Fleet_Move(ship_list, legacy_world::Star_Id(star_idx), &move_info);

                    if (move_info.moving != 0) {
                        for (id_ship id : ship_list) {
                            world->ships[legacy_world::Slot(id)].mission = 6;
                        }
                        ai_compat::Order_Fleet_Move(ship_list, legacy_world::Star_Id(star_idx), &move_info);
                        ai->players[i_ai].combat_ship_groups.erase(legacy_world::Star_Id(stage_point));
                    }
                }
            }

            int16_t star_idx = world->planets[p_ai->sneak_attack_planet].star_index;
            if (ai->stars[legacy_world::Star_Id(star_idx)].enroute_strengths[i_ai][target_player][1] != 0) {
                const auto legacy_player = legacy_world::Index(ctx->player_idx);
                if (legacy_player) {
                    // Opinion modifiers (off by default): the victim remembers the sneak attack.
                    opinion::On_Sneak_Attack(static_cast<int16_t>(*legacy_player), target_player);
                    diplomac::Declare_War(*legacy_player, target_player);
                    pacts::On_Aggression(static_cast<int16_t>(*legacy_player), target_player);
                }
            }
        }
    }

    void Move_AI(AIDATA::s_state* ai, const game::s_view* world, id_player player_id) {
        const uint32_t player_idx = legacy_world::Slot(player_id);
        auto& work = ai->players[player_idx].movement;
        work = {};
        s_ai_movement_context context{player_id, &world->players[player_idx], &work, world};
        s_ai_movement_context* ctx = &context;
        const uint32_t i_ai = player_idx;
        const s_player* p_ai = ctx->player;

        Get_Colonizable_Planets(ai, ctx, &work.colonizable);
        qsort(work.colonizable.data(), work.colonizable.size(), sizeof(AIDATA::s_colonization_candidate), Sort_colonizable);

        Mark_Flee_Stars(world, &work, player_id);

        s_ship_data* ship = world->ships;
        if (ship < world->ships + world->Ship_Count()) {
            do {
                if (ship->owner >= MAX_PLAYERS && ship->status == 0) {
                    auto orbit = legacy_world::Orbit_Star(ship);
                    if (orbit) work.nonplayer_here[*orbit] = legacy_world::Player_Id(ship->owner);
                }
                ship++;
            } while (ship < world->ships + world->Ship_Count());
        }

        Delete_Already_Assigned_Planets(ctx, &work.colonizable);

        Launch_Sneak_Attack(ai, ctx);

        Stand_By_Sieges(ai, ctx);

        Launch_Attacks(ai, ctx, 6, 2);

        Intercept_Invaders(ai, ctx);

        Launch_Attacks(ai, ctx, 1, 2);

        Assign_New_Colony_Ship_Destinations(ai, ctx, &work.colonizable);

        Dispatch_Advisor_Outpost_Ships(ai, ctx);

        Launch_Attacks(ai, ctx, 2, 2);

        Launch_Attacks(ai, ctx, 6, 0);

        Launch_Attacks(ai, ctx, 1, 0);

        Launch_Attacks(ai, ctx, 2, 0);

        Move_Transports(ai, ctx);

        // With nobody met there is no front to gather at: an advised empire explores first, and so does the computer in the human's seat.
        const bool nobody_met = ai->players[i_ai].empire.contact_count == 0;
        const bool explores_first = nobody_met && (AIBUILD::best_play || advisor::Explore_Nearest_First(static_cast<uint8_t>(i_ai)));
        if (explores_first) Move_To_Unexplored_Stars(ai, ctx, true);

        Move_To_Stage_Points(ai, ctx);

        if (!explores_first && (nobody_met || world->settings->game_difficulty == GAME_DIFFICULTY_TUTOR)) {
            Move_To_Unexplored_Stars(ai, ctx, false);
        }

        work.complete = true;
    }

    std::optional<s_threat> Player_Threatens_Player(AIDATA::s_state* ai, const game::s_view* world, id_player player, id_player target) {
        const uint32_t plr1 = legacy_world::Slot(player);
        const uint32_t plr2 = legacy_world::Slot(target);

        // Check if player is Trans-Dimensional or if Hyperspace Flux is active
        if (world->players[plr1].traits[TRAIT_TRANS_DIMENSIONAL] == 0) {
            if (EVENTS::Event_Check_Hyperspace_Flux() != 0) {
                return std::nullopt;
            }
        }

        if (world->Star_Count() < 1) {
            return std::nullopt;
        }

        for (int16_t i = 0; i < world->Star_Count(); ++i) {
            uint32_t current_strength = (uint32_t)ai->players[plr1].empire.strength_vs_player[plr2];
            uint32_t possible_strength = (uint32_t)ai->stars[legacy_world::Star_Id(i)].possible_strengths[plr1][plr2][0];

            // AI logic: check if existing strength ratio allows for a threat/attack opportunity
            if ((current_strength >> 2) <= (possible_strength / 10)) {
                auto attack = Find_Opportunity_Attack_Aux(ai, world, player, target, 150, legacy_world::Star_Id(i));
                if (attack) return s_threat{legacy_world::Star_Id(i), *attack};
            }
        }
        return std::nullopt;
    }

    std::optional<id_planet> Best_Uncolonized_Undestined_Planet(AIDATA::s_state* ai, const game::s_view* world, id_player player_id) {
        const uint32_t player_idx = legacy_world::Slot(player_id);
        AIDATA::s_movement_workspace work;
        s_ai_movement_context context{player_id, &world->players[player_idx], &work, world};
        Get_Colonizable_Planets(ai, &context, &work.colonizable);
        qsort(work.colonizable.data(), work.colonizable.size(), sizeof(AIDATA::s_colonization_candidate), Sort_colonizable);
        Delete_Already_Assigned_Planets(&context, &work.colonizable);

        if (!work.colonizable.empty()) {
            return work.colonizable.back().planet_id;
        }

        return std::nullopt;
    }

    void __cdecl Move_To_Unexplored_Stars(AIDATA::s_state* ai, s_ai_movement_context* ctx, bool nearest_first) {
        const auto* world = ctx->world;
        const uint32_t i_ai = legacy_world::Slot(ctx->player_idx);
        std::vector<int8_t> star_flags_0(world->Star_Count(), 0);
        int32_t enemy_strength_1[ENEMY_STRENGTH_TURN_WINDOW];
        int32_t enemy_strength_2[ENEMY_STRENGTH_TURN_WINDOW];
        std::vector<id_ship> ship_indices(world->Ship_Count());
        s_ship_move_info move_info;
        std::array<id_ship, 1> single_ship_list;


        int32_t num_ships_selected = 0;
        if (world->Ship_Count() > 0) {
            for (int16_t i = 0; i < world->Ship_Count(); ++i) {
                if (world->ships[i].owner == i_ai) {
                    int8_t status = world->ships[i].status;
                    const auto location = legacy_world::Read_Ship_Location(&world->ships[i]);
                    if (!location || legacy_world::Slot(location->star_id) >= (uint32_t)world->Star_Count()) continue;
                    const uint32_t loc = legacy_world::Slot(location->star_id);

                    if (status == 0) {
                        if ((world->ships[i].mission == 0 || world->ships[i].mission == 3) &&
                            world->ships[i].d.ship_type == SHIP_TYPE_COMBAT && !(nearest_first && SHIPMOVE::Cannot_Leave(&world->ships[i]))) {
                            ship_indices[num_ships_selected] = legacy_world::Ship_Id(i);
                            num_ships_selected++;
                        }
                        star_flags_0[loc] = 1;
                    } else if (status == 1) {
                        star_flags_0[loc] = 1;
                    } else if (status == 2) {
                        star_flags_0[loc] = 1;
                    }
                }
            }
        }

        const auto wanted = [&](int16_t i) {
            return ((ai->stars[legacy_world::Star_Id(i)].in_extended_range >> (uint8_t)i_ai) & 1) != 0 &&
                ((world->stars[i].visited >> (uint8_t)i_ai) & 1) == 0 &&
                star_flags_0[i] == 0 &&
                (world->settings->game_difficulty != GAME_DIFFICULTY_TUTOR || world->stars[i].has_colony == 0);
        };
        // The ship that reaches the star soonest with no enemy there when it arrives; -1: none.
        const auto soonest = [&](int16_t i, int32_t* min_turns) {
            int32_t best_ship_idx = -1;
            Get_Enemy_Strength_On_Turn(ai, ctx, legacy_world::Star_Id(i), enemy_strength_1, enemy_strength_2);
            for (int32_t j = 0; j < num_ships_selected; ++j) {
                const uint32_t ship_idx = legacy_world::Slot(ship_indices[j]);
                bool has_device = struct_::Test_Bit_Field(world->ships[ship_idx].d.special_device_flags, 11);

                if (has_device || ((ai->stars[legacy_world::Star_Id(i)].in_range >> (uint8_t)i_ai) & 1) != 0) {
                    auto orbit = legacy_world::Orbit_Star(&world->ships[ship_idx]);
                    if (!orbit) continue;
                    auto turns = AIDATA::N_Turns_From_To(&ai->routes, *orbit, legacy_world::Star_Id(i), ctx->player_idx);

                    if (turns && *turns < *min_turns && *turns < ENEMY_STRENGTH_TURN_WINDOW && enemy_strength_2[*turns] == 0) {
                        *min_turns = *turns;
                        best_ship_idx = j;
                    }
                }
            }
            return best_ship_idx;
        };
        const auto send = [&](int32_t best_ship_idx, int16_t i) {
            single_ship_list[0] = ship_indices[best_ship_idx];
            num_ships_selected--;
            ship_indices[best_ship_idx] = ship_indices[num_ships_selected];

            ai_compat::Evaluate_Fleet_Move(single_ship_list, legacy_world::Star_Id(i), &move_info);
            world->ships[legacy_world::Slot(single_ship_list[0])].mission = 7;
            ai_compat::Order_Fleet_Move(single_ship_list, legacy_world::Star_Id(i), &move_info);
        };

        if (!nearest_first) {
            for (int16_t i = 0; i < world->Star_Count() && num_ships_selected > 0; ++i) {
                if (!wanted(i)) continue;
                int32_t min_turns = 255;
                const int32_t ship = soonest(i, &min_turns);
                if (ship != -1) send(ship, i);
            }
            return;
        }
        // The fewest turns first, among as many the star nearest to the ship: a player is told that one by its distance.
        while (num_ships_selected > 0) {
            int16_t best_star = -1;
            int32_t best_ship = -1;
            int32_t best_turns = 255;
            int64_t best_sq = 0;
            for (int16_t i = 0; i < world->Star_Count(); ++i) {
                if (!wanted(i)) continue;
                int32_t turns = 255;
                const int32_t ship = soonest(i, &turns);
                if (ship == -1 || turns > best_turns) continue;
                const s_ship_data& scout = world->ships[legacy_world::Slot(ship_indices[ship])];
                const int64_t dx = (int64_t)world->stars[i].x - scout.x;
                const int64_t dy = (int64_t)world->stars[i].y - scout.y;
                const int64_t sq = dx * dx + dy * dy;
                if (turns == best_turns && best_star != -1 && sq >= best_sq) continue;
                best_star = i;
                best_ship = ship;
                best_turns = turns;
                best_sq = sq;
            }
            if (best_star == -1) return;
            send(best_ship, best_star);
            star_flags_0[best_star] = 1;
        }
    }

    void __cdecl Launch_Attacks(AIDATA::s_state* ai, s_ai_movement_context* ctx, int mission_type, int min_pop) {
        const auto* world = ctx->world;
        const uint32_t i_ai = legacy_world::Slot(ctx->player_idx);
        if (world->Star_Count() > 0) {
            for (int16_t star_idx = 0; star_idx < world->Star_Count(); ++star_idx) {
                if (ai->players[i_ai].Find_Combat_Ships(legacy_world::Star_Id(star_idx))) {
                    AIMOVE::Find_Best_Attack_From_Star(ai, ctx, legacy_world::Star_Id(star_idx), nullptr, mission_type, min_pop);
                }
            }
        }
    }

    // Fleets over a colony whose troops are on their way stay there (troops_worth.h), before the raids and attacks call them off.
    void Stand_By_Sieges(AIDATA::s_state* ai, s_ai_movement_context* ctx) {
        const auto* world = ctx->world;
        const uint32_t i_ai = legacy_world::Slot(ctx->player_idx);
        const int16_t player = static_cast<int16_t>(i_ai);
        if (!troops_worth::Enabled(player)) return;
        std::vector<id_ship> ships;
        for (int16_t i = 0; i < world->Colony_Count(); ++i) {
            const s_colony& colony = world->colonies[i];
            if (colony.owner < 0 || colony.outpost_flag != 0 || !AI_May_Attack_Player(world, ctx->player_idx, legacy_world::Player_Id(colony.owner))) continue;
            const id_star star = legacy_world::Star_Id(world->planets[colony.planet].star_index);
            if (!ai->players[i_ai].Find_Combat_Ships(star) || !troops_worth::Stays(player, i)) continue;
            Gather_Player_Ships_At_Star(ai, ctx, ctx->player_idx, star, &ships);
            int8_t mission = 0;
            uint8_t flees = 0;
            ctx->work->troops_come = true;
            const uint16_t score = Compute_Attack_Worthiness(ai, ctx, legacy_world::Colony_Id(i), ships, 0, &mission, &flees, nullptr, 0);
            ctx->work->troops_come = false;
            if (score == 0 || (mission != 1 && mission != 6)) continue;  // too weak for what comes there
            ai->players[i_ai].combat_ship_groups.erase(star);
            for (const id_ship id : ships) world->ships[legacy_world::Slot(id)].mission = mission;
            ctx->work->sorties.push_back({star, static_cast<int32_t>(i), mission, ctx->work->defence_percent});
            if (decision_log::Listens()) {
                decision_log::Why(player, decision_log::FLEET, static_cast<int32_t>(legacy_world::Slot(star)),
                    decision_log::Print("stays over colony %d of player %d: its troops are coming", (int)i, (int)colony.owner));
            }
        }
    }

    void Mark_Flee_Stars(const game::s_view* world, AIDATA::s_movement_workspace* work, id_player player_id) {
        const uint32_t player_idx = legacy_world::Slot(player_id);
        // Iterate through all players to check for active blockading durations.
        for (int i = 0; i < world->Player_Count(); ++i) {
            // Check if player i is currently being asked to stop blockading by player_idx.
            if (world->players[player_idx].stop_blockading_duration[i] != 0) {
                // If so, iterate through stars to identify retreat/flee targets.
                for (int16_t star_idx = 0; star_idx < world->Star_Count(); ++star_idx) {
                    // Only mark the star if it hasn't been processed yet.
                    if (!AIDATA::Is_Fleeing(work, legacy_world::Star_Id(star_idx), 0)) {
                        // Check if player i has a colony at this star (has_colony is a bitmask).
                        if ((world->stars[star_idx].has_colony >> i) & 1) {
                            // Mark the entire forecast window for this star.
                            work->flee_stars[legacy_world::Star_Id(star_idx)].fill(1);
                        }
                    }
                }
            }
        }
    }


    void Get_Colonizable_Planets(AIDATA::s_state* ai, s_ai_movement_context* ctx, std::vector<AIDATA::s_colonization_candidate>* candidates) {
        const auto* world = ctx->world;
        const uint32_t i_ai = legacy_world::Slot(ctx->player_idx);
        candidates->clear();
        const bool by_worth = colony_worth::Enabled(static_cast<int16_t>(i_ai));
        s_planet_data* planet = world->planets;
        s_planet_data* end = planet + world->Planet_Count();
        uint32_t i = 0;

        while (planet < end) {
            // Only consider uncolonized planets.
            // PLANET_TYPE_PLANET is a standard colonizable planet (excluding gas giants, asteroids).
            const bool held = planet->colony_index != -1;  // by an outpost of this empire
            if (prudence::Can_Settle(static_cast<int16_t>(i_ai), static_cast<int32_t>(i))) {
                // Each byte in the array represents a star, with bits corresponding to players
                // who have that star within their extended travel range.
                int16_t star_idx = planet->star_index;
                uint8_t star_range_mask = ai->stars[legacy_world::Star_Id(star_idx)].in_extended_range;

                if (((1u << ((uint8_t)i_ai & 0x1F)) & (uint32_t)star_range_mask) != 0 && !prudence::Colony_Ship_Waits(static_cast<int16_t>(i_ai), star_idx)) {
                    const int32_t value = by_worth ? static_cast<int32_t>(std::min(65535.0, colony_worth::Of_Planet(static_cast<int16_t>(i_ai), static_cast<int32_t>(i))))
                        : held ? AIDATA::Uncolonized_Planet_Worth_To_Player(world, planet, ctx->player)
                               : ai->planets[legacy_world::Planet_Id(i)].contextual_values[i_ai];
                    candidates->push_back({legacy_world::Planet_Id(i), (int32_t)(uint16_t)value});
                }
            }

            ++planet;
            ++i;
        }
    }

    void Delete_Already_Assigned_Planets(s_ai_movement_context* ctx, std::vector<AIDATA::s_colonization_candidate>* candidates) {
        const auto* world = ctx->world;
        const uint32_t i_ai = legacy_world::Slot(ctx->player_idx);
        s_player* p_ai = ctx->player;
        if (p_ai->tech_applications[TECH_APP_HYPERSPACE_COMMUNICATIONS] != TECH_RESEARCH_STATUS_RESEARCHED) {
            for (int16_t i = 0; i < world->Ship_Count(); ++i) {
                s_ship_data* ship = &world->ships[i];

                if (ship->owner == i_ai &&
                    ship->d.ship_type == SHIP_TYPE_COLONY &&
                    ship->status == 1 &&
                    !SHIPMOVE::Can_Order_Ship(ship)) {
                    auto location = legacy_world::Read_Ship_Location(ship);
                    if (!location) continue;
                    const uint32_t star_idx = legacy_world::Slot(location->star_id);
                    for (uint32_t j = (uint32_t)candidates->size(); j-- > 0;) {
                        if (world->planets[legacy_world::Slot((*candidates)[j].planet_id)].star_index == star_idx) {
                            candidates->erase(candidates->begin() + j);
                            break;
                        }
                    }
                }
            }
        }

        if (world->players[i_ai].objectives != PLAYER_OBJECTIVE_HUMAN) {
            for (int16_t i = 0; i < world->Colony_Count(); ++i) {
                s_colony* colony = &world->colonies[i];

                if (colony->owner == i_ai && colony->producing[0] == BUILDING_COLONY_BASE) {
                    int16_t colony_star_idx = world->planets[colony->planet].star_index;
                    bool found = false;

                    for (uint32_t j = (uint32_t)candidates->size(); j-- > 0;) {
                        if (world->planets[legacy_world::Slot((*candidates)[j].planet_id)].star_index == colony_star_idx) {
                            candidates->erase(candidates->begin() + j);
                            found = true;
                            break;
                        }
                    }

                    // Planets that wait for the scouts are missing from the list for the colony ships alone: the base has its planet. Without
                    // this a half-built base gave way to trade goods every turn (the author's settings, a new Human game, turns 43-53).
                    if (!found && !prudence::Colony_Ship_Waits(static_cast<int16_t>(i_ai), colony_star_idx)) {
                        colony->producing[0] = COLONY_PRODUCTION_TRADE_GOODS;
                    }
                }
            }
        }
    }

    void __cdecl Get_Enemy_Strength_On_Turn(AIDATA::s_state* ai, s_ai_movement_context* ctx, id_star star_id, int* turn_strengths, int* cumulative_strengths) {
        const auto* world = ctx->world;
        const uint32_t i_ai = legacy_world::Slot(ctx->player_idx);
        const id_star star_idx = star_id;
        uint8_t in_nebula = world->stars[legacy_world::Slot(star_idx)].in_nebula;

        memset(turn_strengths, 0, sizeof(int[ENEMY_STRENGTH_TURN_WINDOW]));

        s_ship_data* ship = world->ships;
        s_ship_data* ship_end = world->ships + world->Ship_Count();

        while (ship < ship_end) {
            uint32_t ship_idx = (uint32_t)(ship - world->ships);

            if (ship->owner != i_ai && ship->status < 3) {
                auto location = legacy_world::Read_Ship_Location(ship);
                if (!location) { ship++; continue; }
                if (location->kind == e_ship_location::at_star && location->star_id == star_idx) {
                    const auto& assessment = ai->ships[legacy_world::Ship_Id(ship_idx)];
                    turn_strengths[0] += in_nebula ? assessment.strengths_in_nebula[i_ai] : assessment.strengths[i_ai];
                } else {
                    if (location->kind != e_ship_location::at_star && location->star_id == star_idx && ship->turns_left < ENEMY_STRENGTH_TURN_WINDOW) {
                        const auto& assessment = ai->ships[legacy_world::Ship_Id(ship_idx)];
                        turn_strengths[ship->turns_left] += in_nebula ? assessment.strengths_in_nebula[i_ai] : assessment.strengths[i_ai];
                    }
                }
            }

            ship++;
        }

        cumulative_strengths[0] = turn_strengths[0];
        for (int t = 1; t < ENEMY_STRENGTH_TURN_WINDOW; ++t) {
            cumulative_strengths[t] = turn_strengths[t] + cumulative_strengths[t - 1];
        }
    }

    uint32_t __cdecl Ship_Rough_Strength_At_Star(AIDATA::s_state* ai, s_ai_movement_context* ctx, id_ship ship_id, id_star star_id) {
        const uint32_t ship_idx = legacy_world::Slot(ship_id);
        const uint32_t star_idx = legacy_world::Slot(star_id);
        const auto* world = ctx->world;
        const uint32_t i_ai = legacy_world::Slot(ctx->player_idx);
        uint8_t in_nebula = world->stars[star_idx].in_nebula;
        uint32_t min_val1 = 0xffffffff;
        uint32_t min_val2 = 0xffffffff;
        uint32_t sum1 = 0;
        uint32_t sum2 = 0;
        int32_t count1 = 0;

        if (world->Player_Count() > 0) {
            for (int16_t i = 0; i < world->Player_Count(); i++) {
                if (i_ai != i) {
                    if ((ai->stars[legacy_world::Star_Id(star_idx)].in_extended_range >> i) & 1) {
                        if (((ai->stars[legacy_world::Star_Id(star_idx)].in_range >> i) & 1) ||
                            world->players[i].objectives == PLAYER_OBJECTIVE_HUMAN) {
                            uint16_t strength;
                            if (in_nebula) {
                                strength = (uint16_t)ai->ships[legacy_world::Ship_Id(ship_idx)].strengths_in_nebula[i];
                            } else {
                                strength = (uint16_t)ai->ships[legacy_world::Ship_Id(ship_idx)].strengths[i];
                            }

                            count1++;
                            sum1 += strength;
                            if (strength < min_val1) {
                                min_val1 = strength;
                            }
                        }
                    }

                    if (ai->players[i_ai].empire.reachable_players[i] != 0) {
                        uint16_t strength;
                        if (in_nebula) {
                            strength = (uint16_t)ai->ships[legacy_world::Ship_Id(ship_idx)].strengths_in_nebula[i];
                        } else {
                            strength = (uint16_t)ai->ships[legacy_world::Ship_Id(ship_idx)].strengths[i];
                        }

                        sum2 += strength;
                        if (strength < min_val2) {
                            min_val2 = strength;
                        }
                    }
                }
            }
        }

        const auto nonplayer = AIDATA::Nonplayer_At(ctx->work, star_id);
        if (nonplayer) {
            uint32_t strength;
            if (in_nebula) {
                strength = AIPOWER::Ship_Strength_Vs_Ships_In_Nebula(world, ship_id, legacy_world::Player_Id(*nonplayer));
            } else {
                strength = AIPOWER::Ship_Strength_Vs_Ships(world, ship_id, legacy_world::Player_Id(*nonplayer));
            }

            strength &= 0xffff;
            if (strength < min_val1) {
                min_val1 = strength;
            }
            return min_val1;
        }

        if (count1 > 0) {
            return (((min_val1 + 2) * (uint32_t)count1) + sum1 - 1) / ((uint32_t)count1 * 2);
        }

        int16_t n_reachable = ai->players[i_ai].empire.reachable_player_count;
        if (n_reachable > 0) {
            return (((min_val2 + 2) * (uint32_t)n_reachable) + sum2 - 1) / ((uint32_t)n_reachable * 2);
        }

        return (uint32_t)((int32_t)world->ships[ship_idx].d.size + 1);
    }

    std::optional<s_attack_choice> Find_Opportunity_Attack(AIDATA::s_state* ai, const game::s_view* world, id_player player_id, id_player target_id, int16_t threshold) {
        const uint32_t player_idx = legacy_world::Slot(player_id);
        const uint32_t target_idx = legacy_world::Slot(target_id);
        if (ai->initialized) {
            if (world->players[player_idx].traits[TRAIT_TRANS_DIMENSIONAL] == 0) {
                if (EVENTS::Event_Check_Hyperspace_Flux() != 0) {
                    return std::nullopt;
                }
            }
            auto source = legacy_world::Try_Star_Id(world->players[player_idx].offensive_stagepoint);
            if (!source) return std::nullopt;
            return Find_Opportunity_Attack_Aux(
                ai, world, player_id,
                target_id,
                threshold,
                *source);
        }
        return std::nullopt;
    }


    int Number_Of_Attacks_Underway(const game::s_view* world, id_player player_id, id_player target_player_id) {
        const uint32_t player_idx = legacy_world::Slot(player_id);
        const uint32_t target_player_idx = legacy_world::Slot(target_player_id);
        // attacked_stars tracks which stars have an active threat from the player.
        // The array is sized to the game's maximum number of stars.
        std::vector<uint8_t> attacked_stars(world->Star_Count(), 0);

        s_ship_data* ship = world->ships;
        s_ship_data* ship_end = world->ships + world->Ship_Count();

        while (ship < ship_end) {
            // Only consider ships owned by the player that are combat ships (type 0)
            if (ship->owner == player_idx && ship->d.ship_type == SHIP_TYPE_COMBAT) {
                const auto location = legacy_world::Read_Ship_Location(ship);
                if (ship->status >= 0 && ship->status <= 2 && location && legacy_world::Slot(location->star_id) < (uint32_t)world->Star_Count()) {
                    const uint32_t star_idx = legacy_world::Slot(location->star_id);
                    // Check if the target player has a colony at this star via bitmask.
                    uint8_t has_colony_mask = world->stars[star_idx].has_colony;
                    if ((has_colony_mask >> (target_player_idx & 0x1F)) & 1) {
                        attacked_stars[star_idx] = 1;
                    }
                }
            }

            ship++;
        }

        int total_attacks = 0;
        int32_t num_stars = world->Star_Count();
        for (int16_t i = 0; i < num_stars; ++i) {
            total_attacks += attacked_stars[i];
        }

        return total_attacks;
    }

    void __cdecl Move_To_Stage_Points(AIDATA::s_state* ai, s_ai_movement_context* ctx) {
        const auto* world = ctx->world;
        const uint32_t i_ai = legacy_world::Slot(ctx->player_idx);
        s_player* p_ai = ctx->player;
        uint8_t warp_beast_caution;
        if (EVENTS::Event_Check_Warp_Beast() != 0 && p_ai->traits[TRAIT_LUCKY] == 0) {
            warp_beast_caution = 1;
        } else {
            warp_beast_caution = 0;
        }

        int32_t total_stage_weight = 0;
        int16_t num_stage_points = 0;
        int16_t num_ships = 0;
        std::unordered_map<id_star, uint32_t> stage_point_map;
        std::vector<s_staging_point> stage_points(world->Star_Count());
        std::vector<id_ship> ship_indices(world->Ship_Count());

        for (int16_t star_idx = 0; star_idx < world->Star_Count(); ++star_idx) {
            if (!AIDATA::Is_Fleeing(ctx->work, legacy_world::Star_Id(star_idx), LAST_FORECAST_TURN)) {
                if ((world->stars[star_idx].is_stagepoint >> i_ai) & 1) {
                    stage_point_map[legacy_world::Star_Id(star_idx)] = num_stage_points;
                    stage_points[num_stage_points].star_id = legacy_world::Star_Id(star_idx);
                    stage_points[num_stage_points].strength = 0;
                    total_stage_weight += ai->stars[legacy_world::Star_Id(star_idx)].stage_weights[i_ai];
                    num_stage_points++;
                }
            }
        }

        int16_t offensive_stagepoint = p_ai->offensive_stagepoint;
        int16_t war_level = AIBUILD::Player_War_Level(world, ctx->player_idx);
        ai->stars[legacy_world::Star_Id(offensive_stagepoint)].stage_weights[i_ai] += (war_level + 1) * total_stage_weight;

        // In peace a prudent empire's ships at a gathering point stay there: only the shuffle below sends them round.
        const bool settled = prudence::Enabled((int16_t)i_ai) && !prudence::At_War((int16_t)i_ai);
        const auto gathered = [&](const s_ship_data* ship) {
            const auto star = settled && ship->status == 0 ? legacy_world::Orbit_Star(ship) : std::nullopt;
            return star && stage_point_map.contains(*star) ? stage_point_map.at(*star) : (uint32_t)stage_points.size();
        };

        for (int16_t ship_idx = 0; ship_idx < world->Ship_Count(); ++ship_idx) {
            s_ship_data* ship = &world->ships[ship_idx];
            if (ship->owner == i_ai &&
                ship->status <= 2 &&
                ship->d.ship_type == SHIP_TYPE_COMBAT) {
                if (ship->mission != 1 && ship->mission != 2 &&
                    ship->mission != 4 && ship->mission != 5 &&
                    ship->mission != 6 && ship->mission != 7) {
                    if (const uint32_t point = gathered(ship); point < stage_points.size()) {
                        stage_points[point].strength += (int16_t)Ship_Rough_Strength_At_Star(ai, ctx, legacy_world::Ship_Id(ship_idx), stage_points[point].star_id);
                    } else if (SHIPMOVE::Can_Order_Ship(ship)) {
                        ship_indices[num_ships] = legacy_world::Ship_Id(ship_idx);
                        num_ships++;
                    } else {
                        auto destination = legacy_world::Try_Star_Id(SHIPMOVE::Ship_Destination_Star(ship));
                        if (destination) {
                            auto point = stage_point_map.find(*destination);
                            if (point != stage_point_map.end()) {
                                stage_points[point->second].strength += (int16_t)Ship_Rough_Strength_At_Star(ai, ctx, legacy_world::Ship_Id(ship_idx), legacy_world::Star_Id(*destination));
                            }
                        }
                    }
                }
            }
        }

        if (num_stage_points == 0) {
            return;
        }

        if (num_stage_points == 1) {
            std::array<id_ship, 1> ship_list;
            const id_star target_star = stage_points[0].star_id;

            for (int16_t i = 0; i < num_ships; ++i) {
                const uint32_t ship_idx = legacy_world::Slot(ship_indices[i]);
                bool has_navigator = struct_::Test_Bit_Field((uint8_t*)world->ships[ship_idx].d.special_device_flags, 11);
                ship_list[0] = ship_indices[i];

                auto location = legacy_world::Read_Ship_Location(&world->ships[ship_idx]);
                if (!location) continue;
                std::optional<id_star> intermediate_star;

                if (location->kind == e_ship_location::at_star) {
                    auto route = AIDATA::Player_N_Turns_From_Star_To_Star_With_Intermediate(
                        ai, world, ctx->player_idx, location->star_id, legacy_world::Star_Id(target_star), has_navigator);
                    if (route) intermediate_star = route->next_star;
                } else {
                    auto route = Move_Ships_With_Possible_Intermediate(ctx, ship_list, legacy_world::Star_Id(target_star));
                    if (route) intermediate_star = route->next_star;
                }

                if (intermediate_star) {
                    world->ships[ship_idx].mission = 3;
                    s_ship_move_info move_info;
                    ai_compat::Evaluate_Fleet_Move(ship_list, legacy_world::Star_Id(*intermediate_star), &move_info);
                    uint8_t turns_left = move_info.turns_left;
                    if (turns_left <= 1 || warp_beast_caution == 0) {
                        ai_compat::Order_Fleet_Move(ship_list, legacy_world::Star_Id(*intermediate_star), &move_info);
                    }
                }
            }
            return;
        }

        ai_compat::Shuffle_Ships({ship_indices.data(), (size_t)num_ships});

        while (num_ships > 0 && num_stage_points > 0) {
            int32_t best_sp_idx = -1;
            uint32_t best_strength = 0xFFFFFFFF;
            uint32_t best_weight = 1;
            int32_t best_ship_i = -1;
            std::optional<id_star> best_ship_star;

            int32_t best_turns = (warp_beast_caution == 1) ? 2 : 255;

            for (int16_t i = 0; i < num_stage_points; ++i) {
                uint32_t strength = stage_points[i].strength;
                const id_star star_idx = stage_points[i].star_id;
                uint32_t weight = ai->stars[legacy_world::Star_Id(star_idx)].stage_weights[i_ai];

                bool better = false;
                if (best_sp_idx == -1) {
                    better = true;
                } else {
                    int32_t cmp = RUSS::Compare_Ratios(strength, weight, best_strength, best_weight);
                    if (cmp == -1) {
                        better = true;
                    } else if (cmp == 0 && best_weight < weight) {
                        better = true;
                    }
                }
                if (better) {
                    best_strength = strength;
                    best_sp_idx = i;
                    best_weight = weight;
                }
            }

            const id_star target_star = stage_points[best_sp_idx].star_id;
            int32_t best_ship_turns = best_turns;

            for (int16_t i = 0; i < num_ships; ++i) {
                const uint32_t ship_idx = legacy_world::Slot(ship_indices[i]);
                bool has_navigator = struct_::Test_Bit_Field((uint8_t*)world->ships[ship_idx].d.special_device_flags, 11);
                auto location = legacy_world::Read_Ship_Location(&world->ships[ship_idx]);
                if (!location) continue;

                if (location->kind == e_ship_location::at_star && location->star_id == target_star) {
                    best_ship_i = i;
                    best_ship_star = target_star;
                    best_ship_turns = 0;
                } else if (location->kind == e_ship_location::at_star) {
                    auto route = AIDATA::Player_N_Turns_From_Star_To_Star_With_Intermediate(
                        ai, world, ctx->player_idx, location->star_id, legacy_world::Star_Id(target_star), has_navigator);
                    if (route && best_ship_turns > route->turns) {
                        best_ship_i = i;
                        best_ship_star = route->next_star;
                        best_ship_turns = route->turns;
                    }
                } else {
                    const std::array<id_ship, 1> ship_list{legacy_world::Ship_Id(ship_idx)};
                    auto route = Move_Ships_With_Possible_Intermediate(ctx, ship_list, legacy_world::Star_Id(target_star));
                    if (route && best_ship_turns > route->turns) {
                        best_ship_i = i;
                        best_ship_star = route->next_star;
                        best_ship_turns = route->turns;
                    }
                }
            }

            if (best_ship_i == -1 || !best_ship_star) {
                num_stage_points--;
            } else {
                const uint32_t ship_idx = legacy_world::Slot(ship_indices[best_ship_i]);
                const std::array<id_ship, 1> ship_list{legacy_world::Ship_Id(ship_idx)};
                world->ships[ship_idx].mission = 3;
                s_ship_move_info temp_move_info;

                ai_compat::Evaluate_Fleet_Move(ship_list, legacy_world::Star_Id(*best_ship_star), &temp_move_info);
                ai_compat::Order_Fleet_Move(ship_list, legacy_world::Star_Id(*best_ship_star), &temp_move_info);

                int16_t rough_strength = (int16_t)Ship_Rough_Strength_At_Star(ai, ctx, legacy_world::Ship_Id(ship_idx), legacy_world::Star_Id(target_star));
                num_ships--;
                stage_points[best_sp_idx].strength += rough_strength;
                ship_indices[best_ship_i] = ship_indices[num_ships];
            }
        }
    }


    /**
     * @brief Finds the colony ship that can reach the destination in the minimum number of turns 
     * and moves it, potentially via intermediate stars.
     * 
     * @param ships Candidate ship IDs; the selected ship is removed in-place.
     * @param destination The target destination star index.
     */
    void Dispatch_Unescorted_Colony_Ship(s_ai_movement_context* ctx, std::vector<id_ship>* ships, id_star destination) {
        std::optional<uint32_t> best_ship_array_idx;
        std::optional<AIDATA::s_route> best_route;
        std::array<id_ship, 1> ship_list;
        s_ship_move_info move_info;

        for (uint32_t i = 0; i < ships->size(); ++i) {
            ship_list[0] = (*ships)[i];
            auto route = Move_Ships_With_Possible_Intermediate(ctx, ship_list, destination);
            if (route && (!best_route || route->turns < best_route->turns)) {
                best_route = route;
                best_ship_array_idx = i;
            }
        }

        if (best_ship_array_idx) {
            ship_list[0] = (*ships)[*best_ship_array_idx];
            ai_compat::Evaluate_Fleet_Move(ship_list, best_route->next_star, &move_info);
            ai_compat::Order_Fleet_Move(ship_list, best_route->next_star, &move_info);

            // Remove the ship from the array by replacing it with the last element
            (*ships)[*best_ship_array_idx] = ships->back();
            ships->pop_back();
        }
    }

    bool Star_Has_Monster(const game::s_view* world, id_star star_idx) {
        for (int16_t i = 0; i < world->Ship_Count(); ++i) {
            s_ship_data* ship = &world->ships[i];

            if (ship->owner >= MAX_PLAYERS && legacy_world::Orbit_Star(ship) == star_idx && ship->status == 0) {
                return true;
            }
        }

        return false;
    }

    std::optional<uint32_t> I_Soonest_Enemy_Colony_Ship(const game::s_view* world, std::span<const id_ship> ships, id_star target_location) {
        std::optional<uint32_t> best_idx;
        uint16_t min_turns = 0x7fff;

        for (uint32_t i = 0; i < ships.size(); ++i) {
            const uint32_t ship_idx = legacy_world::Slot(ships[i]);
            s_ship_data* ship = &world->ships[ship_idx];

            auto location = legacy_world::Read_Ship_Location(ship);
            if (!location) continue;
            if (location->kind == e_ship_location::at_star && location->star_id == target_location) {
                return i;
            }

            if (location->kind != e_ship_location::at_star && location->star_id == target_location) {
                uint16_t turns = (uint8_t)ship->turns_left;
                if (turns < min_turns) {
                    min_turns = turns;
                    best_idx = i;
                }
            }
        }

        return best_idx;
    }

    int32_t N_Enemy_Stars_Reachable(const game::s_view* world, id_player player_id, int16_t player_bit, id_star source_star) {
        const uint32_t player_idx = legacy_world::Slot(player_id);
        const uint32_t source_star_idx = legacy_world::Slot(source_star);
        const auto source = legacy_world::Index(source_star);
        if (!source) return 0;
        int32_t reachable_count = 0;

        for (int16_t i = 0; i < world->Star_Count(); ++i) {
            if ((world->stars[i].has_colony >> (player_bit & 0x1f)) & 1) {
                int16_t ship_range = world->players[player_idx].ship_range;
                int16_t distance = GEO::Parsecs_Between_Stars(i, *source);

                if (distance <= ship_range) {
                    if (!struct_::Test_Bit_Field(world->stars[i].black_hole_blocks, source_star_idx)) {
                        reachable_count++;
                    }
                }
            }
        }

        return reachable_count;
    }

    int32_t Enemy_Colony_Worth_To_Player(AIDATA::s_state* ai, const game::s_view* world, id_colony colony_id, id_player player_id) {
        const uint32_t colony_idx = legacy_world::Slot(colony_id);
        const uint32_t player_idx = legacy_world::Slot(player_id);
        int8_t owner = world->colonies[colony_idx].owner;
        int32_t weight_player;
        int32_t weight_owner;

        if (world->players[player_idx].treaty[owner] == 4) {
            weight_player = 2;
            weight_owner = 4;
        } else if (world->players[player_idx].treaty[owner] == 6) {
            weight_player = 0;
            weight_owner = 6;
        } else {
            weight_player = 1;
            weight_owner = 5;
        }

        if (world->players[player_idx].traits[TRAIT_TELEPATHIC] != 0 && world->players[owner].traits[TRAIT_TELEPATHIC] == 0) {
            weight_player++;
            weight_owner--;
        }

        int16_t planet_idx = world->colonies[colony_idx].planet;

        return (
                   ai->planets[legacy_world::Planet_Id(planet_idx)].base_values[player_idx] * weight_player +
                   ai->planets[legacy_world::Planet_Id(planet_idx)].base_values[owner] * weight_owner) /
            6;
    }

    void Move_Transports_After(AIDATA::s_state* ai, const game::s_view* world, id_player player_id, std::span<const id_ship> warships) {
        const uint32_t player_idx = legacy_world::Slot(player_id);
        s_ai_movement_context context{player_id, &world->players[player_idx], &ai->players[player_idx].movement, world};
        struct s_fleet {
            std::vector<id_ship> ships;
            uint8_t eta = 0;
        };
        std::map<uint32_t, s_fleet> fleets;  // by star
        for (const id_ship id : warships) {
            s_ship_data* ship = &world->ships[legacy_world::Slot(id)];
            const auto location = legacy_world::Read_Ship_Location(ship);
            if (!location || legacy_world::Slot(location->star_id) >= static_cast<uint32_t>(world->Star_Count())) continue;
            s_fleet& fleet = fleets[legacy_world::Slot(location->star_id)];
            fleet.ships.push_back(id);
            if (location->kind != e_ship_location::at_star) fleet.eta = std::max(fleet.eta, static_cast<uint8_t>(ship->turns_left));
        }
        for (const auto& [star, fleet] : fleets) {
            if (fleet.eta >= FORECAST_TURN_COUNT) continue;
            int8_t errand = 0;
            uint16_t most = 0;
            for (int16_t i = 0; i < world->Colony_Count(); ++i) {
                const s_colony& colony = world->colonies[i];
                if (colony.owner == -1 || world->planets[colony.planet].star_index != static_cast<int16_t>(star)) continue;
                if (!AI_May_Attack_Player(world, player_id, legacy_world::Player_Id(colony.owner))) continue;
                int8_t mission = 0;
                uint8_t flees = 0;
                context.work->troops_come = true;  // where the transports may go is asked
                const uint16_t score = Compute_Attack_Worthiness(ai, &context, legacy_world::Colony_Id(i), fleet.ships, fleet.eta, &mission, &flees, nullptr, 0);
                context.work->troops_come = false;
                if (score <= most) continue;
                most = score;
                errand = mission;
            }
            for (const id_ship id : fleet.ships) world->ships[legacy_world::Slot(id)].mission = errand;
        }
        Move_Transports(ai, &context);
    }

    void __cdecl Move_Transports(AIDATA::s_state* ai, s_ai_movement_context* ctx) {
        const auto* world = ctx->world;
        const uint32_t i_ai = legacy_world::Slot(ctx->player_idx);
        s_player* p_ai = ctx->player;
        const uint32_t ai_idx = i_ai;
        uint8_t ai_shift = (uint8_t)i_ai;
        struct s_transport_target {
            uint8_t colony_turn = 0;
            uint8_t outpost_turn = 0;
            bool held = false;  // by warships of ours, whatever their errand
            std::optional<id_star> destination;
        };
        std::unordered_map<id_star, s_transport_target> targets;
        for (uint32_t i = 0; i < (uint32_t)world->Star_Count(); ++i) targets.emplace(legacy_world::Star_Id(i), s_transport_target{});

        std::vector<id_ship> transport_ships(world->Ship_Count());
        int16_t num_transports = 0;

        for (int16_t i = 0; i < world->Ship_Count(); i++) {
            s_ship_data* ship = &world->ships[i];

            if (ship->owner == ai_idx && ship->status < 3) {
                auto location = legacy_world::Read_Ship_Location(ship);
                if (!location || legacy_world::Slot(location->star_id) >= (uint32_t)world->Star_Count()) continue;
                auto& target = targets.at(location->star_id);
                uint8_t ship_type = ship->d.ship_type;

                if (ship_type == SHIP_TYPE_COMBAT) {
                    target.held |= location->kind == e_ship_location::at_star;
                    if (ship->mission == 1) {
                        if (location->kind == e_ship_location::at_star) {
                            target.colony_turn = 1;
                            target.destination = location->star_id;
                        } else {
                            uint8_t turns = ship->turns_left;
                            if (target.colony_turn == 0) {
                                target.colony_turn = turns + 1;
                            } else if (turns + 1 < target.colony_turn) {
                                target.colony_turn = turns + 1;
                            }
                        }
                    } else if (ship->mission == 6) {
                        if (location->kind == e_ship_location::at_star) {
                            target.outpost_turn = 1;
                            target.destination = location->star_id;
                        } else {
                            uint8_t turns = ship->turns_left;
                            if (target.outpost_turn == 0) {
                                target.outpost_turn = turns + 1;
                            } else if (turns + 1 < target.outpost_turn) {
                                target.outpost_turn = turns + 1;
                            }
                        }
                    }
                } else if (ship_type == SHIP_TYPE_TRANSPORT) {
                    const uint32_t loc = legacy_world::Slot(location->star_id);
                    if (location->kind == e_ship_location::at_star) {
                        if (world->settings->game_difficulty > GAME_DIFFICULTY_TUTOR) {
                            if (((world->stars[loc].has_colony >> ai_shift) & 1) != 0) {
                                if (world->settings->game_difficulty >= GAME_DIFFICULTY_AVERAGE || p_ai->objectives == PLAYER_OBJECTIVE_MILITARIST) {
                                    int16_t ship_idx = i;
                                    for (int j = 4; j >= 0; j--) {
                                        int16_t planet_idx = world->stars[loc].planet_index[j];
                                        if (planet_idx != -1) {
                                            int16_t colony_idx = world->planets[planet_idx].colony_index;
                                            if (colony_idx != -1) {
                                                s_colony* colony = &world->colonies[colony_idx];
                                                if (colony->owner == ai_idx && colony->outpost_flag == 0) {
                                                    if (ai->colonies[legacy_world::Colony_Id(colony_idx)].other_player_arrivals ||
                                                        colony->military[0] < ai->colonies[legacy_world::Colony_Id(colony_idx)].conquered_population * 2) {
                                                        if (invasion::Unload_Transports(colony, &ship_idx, 1) == 1) {
                                                            if (decision_log::Listens()) {
                                                                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "landing: stardate %d, player %d leaves the troops of a transport in its colony %d: %s",
                                                                    (int)MOX::stardate, (int)ai_idx, (int)colony_idx,
                                                                    ai->colonies[legacy_world::Colony_Id(colony_idx)].other_player_arrivals ? "an enemy comes" : "it guards conquered people");
                                                            }
                                                            break;
                                                        }
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                    if (ship->status != 5) {
                        transport_ships[num_transports] = legacy_world::Ship_Id(i);
                        num_transports++;
                    }
                }
            }
        }

        // By need (troops_worth.h): each to the siege it serves; those that come after the battle are sent as well.
        const bool by_need = troops_worth::Enabled(static_cast<int16_t>(i_ai));
        std::unordered_map<uint32_t, int32_t> errands;
        if (by_need) {
            for (const troops_worth::s_errand& errand : troops_worth::Errands(static_cast<int16_t>(i_ai))) {
                errands[static_cast<uint32_t>(errand.ship)] = errand.star;
                // A fleet with nowhere to go has no errand and still holds the sky: it waited 32 turns for a transport that waited for its errand.
                auto& target = targets.at(legacy_world::Star_Id(errand.star));
                if (target.held && target.colony_turn == 0 && target.outpost_turn == 0) target.colony_turn = 1;
            }
        }

        while (num_transports > 0) {
            num_transports--;
            const uint32_t ship_idx = legacy_world::Slot(transport_ships[num_transports]);
            std::array<id_ship, 1> ship_arr;
            ship_arr[0] = transport_ships[num_transports];

            s_ship_data* ship = &world->ships[ship_idx];
            auto location = legacy_world::Read_Ship_Location(ship);
            if (!location) continue;
            const uint32_t loc = legacy_world::Slot(location->star_id);

            if (location->kind == e_ship_location::at_star) {
                uint8_t need_to_move = 1;
                auto dest_star = targets.at(legacy_world::Star_Id(loc)).destination;
                const auto errand = errands.find(ship_idx);
                if (errand != errands.end() && errand->second != static_cast<int32_t>(loc)) dest_star.reset();

                if (dest_star) {
                    auto route = Move_Ships_With_Possible_Intermediate(ctx, ship_arr, legacy_world::Star_Id(*dest_star));
                    if (route) {
                        auto destination_index = legacy_world::Index(route->next_star);
                        if (!destination_index) continue;
                        const int16_t out_dest = *destination_index;
                        const uint16_t out_eta = route->turns;
                        if (out_eta >= targets.at(*dest_star).outpost_turn - 1) {
                            s_ship_move_info move_info;
                            ai_compat::Evaluate_Fleet_Move(ship_arr, legacy_world::Star_Id(out_dest), &move_info);
                            ai_compat::Order_Fleet_Move(ship_arr, legacy_world::Star_Id(out_dest), &move_info);
                        } else if (targets.at(*dest_star).colony_turn - out_eta == 1) {
                            s_ship_move_info move_info;
                            ai_compat::Evaluate_Fleet_Move(ship_arr, legacy_world::Star_Id(out_dest), &move_info);
                            ai_compat::Order_Fleet_Move(ship_arr, legacy_world::Star_Id(out_dest), &move_info);
                        }
                        need_to_move = 0;
                    }
                }

                if (need_to_move) {
                    bool found_better = false;
                    std::optional<id_star> best_dest;
                    int16_t best_eta = 0x7FFF;

                    for (int16_t i = 0; i < world->Star_Count(); i++) {
                        if (by_need && (errand == errands.end() || errand->second != i)) continue;
                        uint8_t t_colony = targets.at(legacy_world::Star_Id(i)).colony_turn;
                        uint8_t t_outpost = targets.at(legacy_world::Star_Id(i)).outpost_turn;

                        if (t_colony == 0 && t_outpost == 0) continue;

                        if (t_colony <= FORECAST_TURN_COUNT && targets.at(legacy_world::Star_Id(loc)).colony_turn >= 2) {
                            if (AIDATA::Is_Fleeing(ctx->work, legacy_world::Star_Id(i), t_colony - 1)) continue;
                        }
                        if (t_outpost <= FORECAST_TURN_COUNT && targets.at(legacy_world::Star_Id(loc)).outpost_turn >= 2) {
                            if (AIDATA::Is_Fleeing(ctx->work, legacy_world::Star_Id(i), t_outpost - 1)) continue;
                        }

                        auto route = Move_Ships_With_Possible_Intermediate(ctx, ship_arr, legacy_world::Star_Id(i));
                        if (!route) continue;
                        auto destination_index = legacy_world::Index(route->next_star);
                        if (!destination_index) continue;
                        const int16_t out_dest = *destination_index;
                        int16_t out_eta = (int16_t)route->turns;

                        bool better = false;
                        bool worse = false;

                        if (out_eta < (int16_t)t_outpost - 1) {
                            better = true;
                            out_eta = (int16_t)t_colony - 1;
                        } else {
                            int16_t t_colony_minus_1 = (int16_t)t_colony - 1;
                            if (out_eta < t_colony_minus_1) {
                                better = true;
                                out_eta = (int16_t)t_colony - 1;
                            } else {
                                if ((t_colony_minus_1 < out_eta && t_outpost == 0 && !by_need) || out_eta >= FORECAST_TURN_COUNT || AIDATA::Is_Fleeing(ctx->work, legacy_world::Star_Id(i), out_eta)) {
                                    worse = true;
                                }
                            }
                        }

                        if (!worse && out_eta < best_eta) {
                            best_dest = legacy_world::Star_Id(out_dest);
                            best_eta = out_eta;
                            found_better = better;
                        }
                    }

                    if (by_need && errand != errands.end() && errand->second != static_cast<int32_t>(loc) && (!best_dest || found_better) && decision_log::Listens()) {
                        const auto& target = targets.at(legacy_world::Star_Id(errand->second));
                        const auto route = Move_Ships_With_Possible_Intermediate(ctx, ship_arr, legacy_world::Star_Id(errand->second));
                        const int32_t turns = route ? static_cast<int32_t>(route->turns) : -1;
                        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "troops: stardate %d, player %d, a transport at star %d stays, its siege is at star %d in %d turns: %s; "
                            "warships there %d, theirs in %d and %d", (int)MOX::stardate, (int)i_ai, (int)loc, (int)errand->second, (int)turns,
                            turns < 0 ? "no way" : found_better ? "it waits for the fleet" : turns >= FORECAST_TURN_COUNT ? "too far" : "danger there",
                            (int)target.held, (int)target.colony_turn, (int)target.outpost_turn);
                    }
                    if (best_dest) {
                        if (!found_better) {
                            s_ship_move_info move_info;
                            ai_compat::Evaluate_Fleet_Move(ship_arr, legacy_world::Star_Id(*best_dest), &move_info);
                            ai_compat::Order_Fleet_Move(ship_arr, legacy_world::Star_Id(*best_dest), &move_info);
                        }
                    } else {
                        int16_t stagepoint = p_ai->offensive_stagepoint;
                        need_to_move = 0;
                        if (!AIDATA::Is_Fleeing(ctx->work, legacy_world::Star_Id(stagepoint), LAST_FORECAST_TURN) &&
                            ((world->stars[stagepoint].blockaded >> ai_shift) & 1) == 0 &&
                            loc != stagepoint) {
                            s_ship_move_info move_info;
                            ai_compat::Evaluate_Fleet_Move(ship_arr, legacy_world::Star_Id(stagepoint), &move_info);
                            if (move_info.moving != 0) {
                                ai_compat::Order_Fleet_Move(ship_arr, legacy_world::Star_Id(stagepoint), &move_info);
                                need_to_move = 1;
                            }
                        }

                        if (!need_to_move && AIDATA::Is_Fleeing(ctx->work, legacy_world::Star_Id(loc), 1)) {
                            int32_t best_eta_32 = 0x7FFF;
                            std::optional<id_star> best_dest_32;
                            for (int16_t i = 0; i < world->Star_Count(); i++) {
                                if (!AIDATA::Is_Fleeing(ctx->work, legacy_world::Star_Id(i), LAST_FORECAST_TURN) &&
                                    ((world->stars[i].has_colony >> ai_shift) & 1) != 0) {
                                    s_ship_move_info move_info;
                                    ai_compat::Evaluate_Fleet_Move(ship_arr, legacy_world::Star_Id(i), &move_info);
                                    if (move_info.moving != 0) {
                                        if (ai->stars[legacy_world::Star_Id(i)].neighborhood.per_player[i_ai].other_player_arrivals) {
                                            move_info.turns_left -= 24;
                                        }
                                        if ((int32_t)move_info.turns_left < best_eta_32) {
                                            best_eta_32 = move_info.turns_left;
                                            best_dest_32 = legacy_world::Star_Id(i);
                                        }
                                    }
                                }
                            }

                            if (best_dest_32) {
                                s_ship_move_info move_info;
                                ai_compat::Evaluate_Fleet_Move(ship_arr, legacy_world::Star_Id(*best_dest_32), &move_info);
                                ai_compat::Order_Fleet_Move(ship_arr, legacy_world::Star_Id(*best_dest_32), &move_info);
                            }
                        }
                    }
                }
            }
        }
    }

    void __cdecl Gather_Intercepting_Ships(AIDATA::s_state* ai, s_ai_movement_context* ctx, id_ship* ships_list, int32_t* ship_count, const std::unordered_map<id_star, uint32_t>* intercept_map) {
        const auto* world = ctx->world;
        const uint32_t i_ai = legacy_world::Slot(ctx->player_idx);
        *ship_count = 0;

        for (int32_t i = 0; i < (int32_t)ai->combat_ships.size(); ++i) {
            const uint32_t ship_idx = legacy_world::Slot(ai->combat_ships[i]);
            s_ship_data* ship = &world->ships[ship_idx];

            if (ship->owner == i_ai) {
                bool should_gather = false;

                if (SHIPMOVE::Can_Order_Ship(ship)) {
                    // Check if mission is one of the interceptable/idle types
                    switch (ship->mission) {
                        case 0:
                        case 2:
                        case 3:
                        case 5:
                        case 7:
                            should_gather = true;
                            break;
                        default:
                            break;
                    }
                } else {
                    // Ship is already moving, check if it's arriving at a target star
                    int16_t dest_star = SHIPMOVE::Ship_Destination_Star(ship);
                    if (dest_star != -1 && intercept_map->find(legacy_world::Star_Id(dest_star)) != intercept_map->end()) {
                        should_gather = true;
                    }
                }

                if (should_gather) {
                    ships_list[*ship_count] = ai->combat_ships[i];
                    *ship_count = *ship_count + 1;
                }
            }
        }
    }

    int64_t Distance_From_Colonies(const game::s_view* world, int16_t star, int16_t player) {
        int64_t nearest = -1;
        for (int16_t c = 0; c < world->Colony_Count(); ++c) {
            const s_colony& colony = world->colonies[c];
            if (colony.owner != (int8_t)player || colony.planet < 0) continue;
            const s_star_data& home = world->stars[world->planets[colony.planet].star_index];
            const int64_t dx = (int64_t)home.x - world->stars[star].x;
            const int64_t dy = (int64_t)home.y - world->stars[star].y;
            if (nearest < 0 || dx * dx + dy * dy < nearest) nearest = dx * dx + dy * dy;
        }
        return nearest;
    }

    // Advisor outposts: every idle outpost ship goes to the star farthest from our colonies that is
    // within its range, visited, has a free asteroid or gas giant and is not already the target of
    // another of our outpost ships. A new outpost there extends the empire's reach the most. With no such
    // site left a prudent empire holds a free planet with it (prudence::Outpost_Planet_Target).
    void Dispatch_Advisor_Outpost_Ships(AIDATA::s_state* ai, s_ai_movement_context* ctx) {
        const auto* world = ctx->world;
        const uint32_t i_ai = legacy_world::Slot(ctx->player_idx);
        const bool careful = prudence::Enabled(static_cast<int16_t>(i_ai));
        const bool by_worth = colony_worth::Enabled(static_cast<int16_t>(i_ai));
        if (!careful && !by_worth && !advisor::Outpost_Push(static_cast<uint8_t>(i_ai))) return;

        std::vector<uint8_t> targeted(world->Star_Count(), 0);
        for (int16_t s = 0; s < world->Ship_Count(); ++s) {
            s_ship_data* ship = &world->ships[s];
            if (ship->owner == (int8_t)i_ai && ship->d.ship_type == SHIP_TYPE_OUTPOST && ship->status == 1) {
                const int16_t destination = SHIPMOVE::Ship_Destination_Star(ship);
                if (destination >= 0 && destination < world->Star_Count()) targeted[destination] = 1;
            }
        }

        for (int16_t s = 0; s < world->Ship_Count(); ++s) {
            s_ship_data* ship = &world->ships[s];
            if (ship->owner != (int8_t)i_ai || ship->d.ship_type != SHIP_TYPE_OUTPOST || ship->status != 0 ||
                !SHIPMOVE::Can_Order_Ship(ship)) {
                continue;
            }
            const int16_t here = ship->location;
            bool site_here = false;
            if (here >= 0 && here < world->Star_Count() && COLONIZE::Star_N_Outpostable_Planets(&world->stars[here]) > 0) {
                for (int p = 0; p < 5; ++p) {
                    const int16_t planet_idx = world->stars[here].planet_index[p];
                    site_here = site_here || (planet_idx != -1 && world->planets[planet_idx].colony_index == -1 &&
                                                 world->planets[planet_idx].planet_type != PLANET_TYPE_PLANET);
                }
                if (site_here && !by_worth) continue;  // AI_Colonize settles it this turn
            }

            int16_t best = -1;  // by_worth: -1 also when nothing in reach is worth the outpost any more
            int16_t farthest = -1;
            int64_t best_distance = -1;
            if (by_worth) {
                const int32_t planet = colony_worth::Outpost_Site((int16_t)i_ai, here, targeted);
                if (planet >= 0) best = world->planets[planet].star_index;
                if (best < 0 ? site_here : best == here) continue;  // AI_Colonize settles it this turn
            }
            // Nothing in reach is worth the outpost any more: a ship already built still stands best where the range grows most.
            for (int16_t star = 0; star < world->Star_Count() && best < 0; ++star) {
                if (targeted[star] || ((ai->stars[legacy_world::Star_Id(star)].in_range >> i_ai) & 1) == 0 ||
                    ((world->stars[star].visited >> i_ai) & 1) == 0) {
                    continue;
                }
                bool site = false;
                for (int p = 0; p < 5; ++p) {
                    const int16_t planet_idx = world->stars[star].planet_index[p];
                    site = site || (planet_idx != -1 && world->planets[planet_idx].colony_index == -1 &&
                                       world->planets[planet_idx].planet_type != PLANET_TYPE_PLANET);
                }
                if (!site || (careful && Star_Has_Monster(world, legacy_world::Star_Id(star)))) continue;
                const int64_t nearest = Distance_From_Colonies(world, star, (int16_t)i_ai);
                if (nearest > best_distance) {
                    best_distance = nearest;
                    farthest = star;
                }
            }
            if (best < 0) best = farthest;
            for (int32_t skip = 0; careful && best < 0 && skip < world->Star_Count(); ++skip) {
                int32_t planet = prudence::Outpost_Planet_Target((int16_t)i_ai, ship->x, ship->y, true, skip, nullptr);
                if (planet < 0) planet = prudence::Outpost_Planet_Target((int16_t)i_ai, ship->x, ship->y, false, skip, nullptr);
                if (planet < 0) break;
                const int16_t star = world->planets[planet].star_index;
                if (star == here) break;  // AI_Colonize settles it this turn
                if (!targeted[star] && !Star_Has_Monster(world, legacy_world::Star_Id(star))) best = star;
            }
            if (best < 0) continue;
            const std::array<id_ship, 1> ship_list{legacy_world::Ship_Id(s)};
            s_ship_move_info move_info{};
            ai_compat::Evaluate_Fleet_Move(ship_list, legacy_world::Star_Id(best), &move_info);
            if (move_info.moving != 0) {
                ai_compat::Order_Fleet_Move(ship_list, legacy_world::Star_Id(best), &move_info);
                targeted[best] = 1;
            }
        }
    }

    void Assign_New_Colony_Ship_Destinations(AIDATA::s_state* ai, s_ai_movement_context* ctx, std::vector<AIDATA::s_colonization_candidate>* planets) {
        const auto* world = ctx->world;
        const uint32_t i_ai = legacy_world::Slot(ctx->player_idx);
        s_player* p_ai = ctx->player;
        std::vector<id_ship> my_colony_ships;
        std::vector<id_ship> competing_colony_ships;

        for (int16_t i = 0; i < world->Ship_Count(); i++) {
            s_ship_data* ship = &world->ships[i];
            if (ship->d.ship_type == SHIP_TYPE_COLONY) {
                if (ship->owner == i_ai) {
                    if (SHIPMOVE::Can_Order_Ship(ship)) {
                        my_colony_ships.push_back(legacy_world::Ship_Id(i));
                    } else if (ship->status < 3) {
                        competing_colony_ships.push_back(legacy_world::Ship_Id(i));
                    }
                } else if (ship->status < 3) {
                    competing_colony_ships.push_back(legacy_world::Ship_Id(i));
                }
            }
        }

        // The legacy buffer was filled backwards; keep that tie-breaking order.
        std::reverse(competing_colony_ships.begin(), competing_colony_ships.end());

        while (!planets->empty()) {
            if (my_colony_ships.empty()) return;
            int16_t star_idx = world->planets[legacy_world::Slot(planets->back().planet_id)].star_index;

            // A ship that is at the star already needs neither a flight nor an escort: COLONIZE::AI_Colonize lands it this turn. The original
            // sends no ship without an escort to a star in another empire's reach, and so sent the one that was there away again. In the
            // player's seat this holds whatever the rules: the advice would send the ship back and forth.
            if ((AIBUILD::best_play || colony_worth::Enabled(static_cast<int16_t>(i_ai))) && world->stars[star_idx].colonize_player == static_cast<int32_t>(i_ai)) {
                const auto there = std::find_if(my_colony_ships.begin(), my_colony_ships.end(), [&](id_ship id) {
                    const s_ship_data& ship = world->ships[legacy_world::Slot(id)];
                    return ship.status == 0 && legacy_world::Orbit_Star(&ship) == legacy_world::Star_Id(star_idx);
                });
                if (there != my_colony_ships.end()) {
                    my_colony_ships.erase(there);
                    planets->pop_back();
                    continue;
                }
            }

            if ((~((1 << i_ai)) & ai->stars[legacy_world::Star_Id(star_idx)].in_extended_range) == 0 &&
                !ai->stars[legacy_world::Star_Id(star_idx)].neighborhood.per_player[i_ai].other_player_arrivals &&
                !AIMOVE::Star_Has_Monster(world, legacy_world::Star_Id(star_idx))) {
                if (world->settings->game_difficulty >= GAME_DIFFICULTY_AVERAGE ||
                    (world->settings->game_difficulty >= GAME_DIFFICULTY_EASY && p_ai->objectives == PLAYER_OBJECTIVE_EXPANSIONIST) ||
                    ((ai->stars[legacy_world::Star_Id(star_idx)].in_range >> i_ai) & 1) != 0) {
                    AIMOVE::Dispatch_Unescorted_Colony_Ship(ctx, &my_colony_ships, legacy_world::Star_Id(star_idx));
                }
            } else {
                auto competing_ship = AIMOVE::I_Soonest_Enemy_Colony_Ship(world, competing_colony_ships, legacy_world::Star_Id(star_idx));
                int16_t max_eta = 0x7FFF;

                if (competing_ship) {
                    max_eta = (uint8_t)world->ships[legacy_world::Slot(competing_colony_ships[*competing_ship])].turns_left;
                }

                if (!AIMOVE::Dispatch_Escorted_Colony_Ship(ai, ctx, &my_colony_ships, legacy_world::Star_Id(star_idx), max_eta)) {
                    if (competing_ship) {
                        competing_colony_ships[*competing_ship] = competing_colony_ships.front();
                        competing_colony_ships.erase(competing_colony_ships.begin());
                    }
                }
            }

            planets->pop_back();
        }

        if (!my_colony_ships.empty()) {
            std::vector<uint8_t> star_added(world->Star_Count(), 0);

            int16_t num_candidates = 0;
            std::vector<id_star> candidate_stars(world->Star_Count());

            for (int16_t i = 0; i < world->Star_Count(); i++) {
                s_star_data* star = &world->stars[i];
                if (((star->is_stagepoint >> i_ai) & 1) != 0 &&
                    ((star->blockaded >> i_ai) & 1) == 0) {
                    if (star_added[i] == 0 && prudence::Star_Known(static_cast<int16_t>(i_ai), i)) {
                        candidate_stars[num_candidates++] = legacy_world::Star_Id(i);
                        star_added[i] = 1;
                    }
                }
            }

            for (uint32_t i = 0; i < my_colony_ships.size(); i++) {
                const auto orbit = legacy_world::Orbit_Star(&world->ships[legacy_world::Slot(my_colony_ships[i])]);
                if (orbit && ctx->work->escort_star >= 0 && decision_log::Listens()) {
                    decision_log::Why(static_cast<int16_t>(i_ai), decision_log::SETTLERS, static_cast<int32_t>(legacy_world::Slot(*orbit)), decision_log::Print(
                        "no escort for the flight to star %d: player %d, with no treaty, could come there", ctx->work->escort_star, ctx->work->escort_threat));
                }
                if (orbit && prudence::Colony_Ship_Waits(static_cast<int16_t>(i_ai), static_cast<int32_t>(legacy_world::Slot(*orbit)))) continue;
                ai_compat::Shuffle_Stars({candidate_stars.data(), (size_t)num_candidates});

                s_candidate_sort_context sort{&ai->stars, ctx->player_idx, (int16_t)world->Player_Count()};
                qsort(candidate_stars.data(), num_candidates, sizeof(id_star), AIMOVE::Sort_candidate_stars, &sort);

                if (num_candidates > 0) {
                    for (int j = 0; j < num_candidates; j++) {
                        const id_star star_idx = candidate_stars[j];
                        const std::array<id_ship, 1> ship_idx_list{my_colony_ships[i]};
                        s_ship_move_info move_info{};

                        ai_compat::Evaluate_Fleet_Move(ship_idx_list, legacy_world::Star_Id(star_idx), &move_info);

                        if (move_info.moving != 0) {
                            num_candidates--;
                            ai_compat::Order_Fleet_Move(ship_idx_list, legacy_world::Star_Id(star_idx), &move_info);
                            candidate_stars[j] = candidate_stars[num_candidates];
                            break;
                        }
                    }
                }
            }
        }
    }

    void __cdecl Interceptions(AIDATA::s_state* ai, s_ai_movement_context* ctx, s_interception_target* intercepts, int* count, const std::unordered_map<id_star, uint32_t>* star_to_intercept_idx, int is_desperate) {
        const auto* world = ctx->world;
        const uint32_t i_ai = legacy_world::Slot(ctx->player_idx);
        int32_t num_intercepting_ships;
        auto& work = ctx->work->interception;
        work.ships.resize(world->Ship_Count());
        work.assignments.clear();
        work.stars.clear();

        Gather_Intercepting_Ships(ai, ctx, work.ships.data(), &num_intercepting_ships, star_to_intercept_idx);
        work.ships.resize(num_intercepting_ships);
        Knock_Out_Impossible_Interceptions(ai, ctx, intercepts, count, is_desperate);

        while (true) {
            if (*count <= 0) {
                return;
            }

            for (auto& [id, assignment] : work.assignments) assignment.reset();
            for (auto& [id, star] : work.stars) star = {};

            if (num_intercepting_ships > 0) {
                for (int ship_list_index = 0; ship_list_index < num_intercepting_ships; ++ship_list_index) {
                    const id_ship ship_id = work.ships[ship_list_index];
                    auto& assignment = work.assignments[ship_id];
                    bool has_special_bit_11 = struct_::Test_Bit_Field(world->ships[legacy_world::Slot(ship_id)].d.special_device_flags, 11);
                    int best_target = -1;

                    if (*count > 0) {
                        for (int target_index = 0; target_index < *count; ++target_index) {
                            s_interception_target* target = &intercepts[target_index];
                            const id_star star_idx = target->star_id;

                            work.stars[legacy_world::Star_Id(star_idx)].candidate_strength = Ship_Min_Strength_Versus_Players_At_Star(ai, world, legacy_world::Ship_Id(ship_id), target->player_mask, legacy_world::Star_Id(star_idx));

                            std::optional<AIDATA::s_route> route;

                            auto orbit = legacy_world::Orbit_Star(&world->ships[legacy_world::Slot(ship_id)]);
                            if (orbit) {
                                route = AIDATA::Player_N_Turns_From_Star_To_Star_With_Intermediate(
                                    ai, world,
                                    ctx->player_idx,
                                    *orbit,
                                    legacy_world::Star_Id(star_idx),
                                    has_special_bit_11);
                            } else {
                                route = AIDATA::Ship_N_Turns_To_Star_With_Intermediate(
                                    ai, world,
                                    legacy_world::Ship_Id(ship_id),
                                    legacy_world::Star_Id(star_idx));
                            }

                            if (!route) continue;
                            const uint16_t eta = route->turns;
                            if (eta < FORECAST_TURN_COUNT) {
                                bool update_target = false;

                                if (!assignment || eta < assignment->arrival_turn) {
                                    update_target = true;
                                } else if (eta == assignment->arrival_turn) {
                                    if (best_target != -1) {
                                        auto turn = First_Threat_Turn(&target->strengths, &intercepts[best_target].strengths, eta);
                                        if (!turn || target->strengths[*turn] == 0) {
                                            // Condition implicitly fails, update_target remains false
                                        } else if (intercepts[best_target].strengths[*turn] == 0) {
                                            update_target = true;
                                        } else {
                                            int cmp = RUSS::Compare_Ratios(
                                                work.stars.at(target->star_id).assigned_strength[*turn],
                                                target->strengths[*turn],
                                                work.stars.at(intercepts[best_target].star_id).assigned_strength[*turn],
                                                intercepts[best_target].strengths[*turn]);
                                            if (cmp < 0) {
                                                update_target = true;
                                            }
                                        }
                                    } else {
                                        update_target = true;
                                    }
                                }

                                if (update_target) {
                                    best_target = target_index;
                                    assignment = AIDATA::s_interception_assignment{target->star_id, route->next_star, (uint8_t)eta};
                                }
                            }
                        }
                    }

                    if (best_target != -1) {
                        uint8_t min_eta = assignment->arrival_turn;
                        if (min_eta < FORECAST_TURN_COUNT) {
                            int rem = FORECAST_TURN_COUNT - min_eta;
                            auto& selected = work.stars.at(intercepts[best_target].star_id);
                            uint32_t* ptr = &selected.assigned_strength[min_eta];
                            int16_t min_str = selected.candidate_strength;

                            do {
                                *ptr += min_str;
                                ptr++;
                                rem--;
                            } while (rem != 0);
                        }
                    }
                }
            }

            bool loop_again = false;
            if (*count > 0) {
                for (int target_index = 0; target_index < *count; ++target_index) {
                    s_interception_target* target = &intercepts[target_index];
                    const id_star star_idx = target->star_id;
                    auto& star_work = work.stars[star_idx];
                    bool target_met = false;

                    star_work.surplus_turn = FORECAST_TURN_COUNT;
                    star_work.sufficient_turn = 0;

                    for (int e = 0; e < FORECAST_TURN_COUNT; ++e) {
                        uint32_t strength_needed = (uint32_t)target->strengths[e];

                        if (strength_needed != 0 || target->strengths[LAST_FORECAST_TURN] == 0) {
                            if (star_work.assigned_strength[e] >= strength_needed) {
                                if (!target_met) {
                                    star_work.sufficient_turn = (char)e;
                                }
                                target_met = true;
                                if (star_work.assigned_strength[e] > strength_needed * 4 + 8) {
                                    star_work.surplus_turn = (char)e;
                                    break;
                                }
                            }
                        }
                    }

                    if (!target_met && is_desperate == 0) {
                        star_work.sufficient_turn = -1;
                        loop_again = true;
                    }
                }
            }

            if (loop_again) {
                (*count)--;
            } else {
                if (num_intercepting_ships > 0) {
                    for (int ship_list_index = 0; ship_list_index < num_intercepting_ships; ++ship_list_index) {
                        const id_ship ship_id = work.ships[ship_list_index];
                        const auto& assignment = work.assignments.at(ship_id);

                        if (assignment && SHIPMOVE::Can_Order_Ship(&world->ships[legacy_world::Slot(ship_id)])) {
                            s_ship_move_info move_info;
                            const std::array<id_ship, 1> ship_list{legacy_world::Ship_Id(ship_id)};
                            auto destination_index = legacy_world::Index(assignment->next_star);
                            if (!destination_index) continue;
                            int16_t target_star = *destination_index;
                            ai_compat::Evaluate_Fleet_Move(ship_list, legacy_world::Star_Id(target_star), &move_info);

                            const auto& target_work = work.stars.at(assignment->target_star);
                            if (move_info.turns_left <= target_work.surplus_turn) {
                                s_ship_data* ship = &world->ships[legacy_world::Slot(ship_id)];
                                int16_t ship_loc = HAROLD::XY_To_Star_Id(ship->x, ship->y);
                                ship->mission = 5;

                                bool issue_order = false;
                                if (move_info.turns_left < target_work.sufficient_turn) {
                                    if (ship->status == 1) {
                                        issue_order = true;
                                    } else if (ship->status == 2) {
                                        SHIPMOVE::Stop_Ship_Transit(ship, legacy_world::Nonnegative_Slot(ship_loc));
                                    }
                                } else {
                                    issue_order = true;
                                }

                                if (issue_order) {
                                    ai_compat::Order_Fleet_Move(ship_list, legacy_world::Star_Id(target_star), &move_info);
                                    // Redirected ships in transit may not be at any star.
                                    if (ship_loc != -1) {
                                        ai->players[i_ai].combat_ship_groups.erase(legacy_world::Star_Id(ship_loc));
                                    }
                                }
                            }
                        }
                    }
                }

                return;
            }
        }
    }

    void Intercept_Invaders(AIDATA::s_state* ai, s_ai_movement_context* ctx) {
        const auto* world = ctx->world;
        const uint32_t i_ai = legacy_world::Slot(ctx->player_idx);
        int i = 0;
        std::vector<s_interception_target> intercepts(world->Star_Count());
        std::unordered_map<id_star, uint32_t> star_to_intercept_idx;

        if (world->Star_Count() > 0) {
            for (int16_t star_idx = 0; star_idx < world->Star_Count(); star_idx++) {
                if ((world->stars[star_idx].has_colony >> i_ai) & 1) {
                    for (int p = 0; p < world->Player_Count(); p++) {
                        if (p != i_ai) {
                            if (ai->stars[legacy_world::Star_Id(star_idx)].enroute_ships[p][LAST_FORECAST_TURN] != 0 &&
                                (ai->stars[legacy_world::Star_Id(star_idx)].enroute_ships[p][0] != 0 ||
                                    ai->stars[legacy_world::Star_Id(star_idx)].enroute_nonstealthy_ships[p] != 0)) {
                                int eta = 0;
                                while (ai->stars[legacy_world::Star_Id(star_idx)].enroute_ships[p][eta] == 0) {
                                    eta++;
                                    if (eta >= FORECAST_TURN_COUNT) break;
                                }

                                if (eta < FORECAST_TURN_COUNT) {
                                    auto found = star_to_intercept_idx.find(legacy_world::Star_Id(star_idx));
                                    uint32_t idx;
                                    if (found == star_to_intercept_idx.end()) {
                                        intercepts[i].star_id = legacy_world::Star_Id(star_idx);
                                        intercepts[i].earliest_arrival.reset();
                                        star_to_intercept_idx.emplace(legacy_world::Star_Id(star_idx), i);
                                        idx = i;
                                        i++;
                                    } else {
                                        idx = found->second;
                                    }

                                    intercepts[idx].player_mask |= (1 << p);
                                    if (!intercepts[idx].earliest_arrival || eta < *intercepts[idx].earliest_arrival) {
                                        intercepts[idx].earliest_arrival = eta;
                                    }

                                    if (eta < FORECAST_TURN_COUNT) {
                                        for (int j = 0; j < FORECAST_TURN_COUNT - eta; j++) {
                                            intercepts[idx].strengths[eta + j] +=
                                                ai->stars[legacy_world::Star_Id(star_idx)].enroute_strengths[p][i_ai][eta + j];
                                        }
                                    }

                                    intercepts[idx].present_players[p] = true;
                                }
                            }
                        }
                    }

                    auto found = star_to_intercept_idx.find(legacy_world::Star_Id(star_idx));
                    if (found != star_to_intercept_idx.end()) {
                        uint32_t idx = found->second;
                        if (intercepts[idx].earliest_arrival && *intercepts[idx].earliest_arrival < FORECAST_TURN_COUNT) {
                            for (int j = 0; j < FORECAST_TURN_COUNT - *intercepts[idx].earliest_arrival; j++) {
                                if (intercepts[idx].strengths[*intercepts[idx].earliest_arrival + j] == 0) {
                                    intercepts[idx].strengths[*intercepts[idx].earliest_arrival + j] = 1;
                                }
                            }
                        }
                    }
                }
            }
        }

        constexpr int nonplayer_owner_count = NONPLAYER_SHIP_TYPE_HYDRA - MAX_PLAYERS + 1;
        std::vector<std::array<s_nonplayer_arrival, nonplayer_owner_count>> alien_str(world->Star_Count());

        bool aliens_present = false;

        for (int16_t s = 0; s < world->Ship_Count(); s++) {
            s_ship_data* ship = &world->ships[s];
            if (ship->owner >= MAX_PLAYERS && ship->owner <= NONPLAYER_SHIP_TYPE_HYDRA && ship->d.speed != 0) {
                const auto location = legacy_world::Read_Ship_Location(ship);
                if (!location || legacy_world::Slot(location->star_id) >= (uint32_t)world->Star_Count()) continue;
                if (ship->status == 0) // In orbit
                {
                    const uint32_t star_idx = legacy_world::Slot(location->star_id);
                    if ((world->stars[star_idx].has_colony >> i_ai) & 1) {
                        uint32_t strength = (uint16_t)AIPOWER::Ship_Strength_Vs_Ships(world, legacy_world::Ship_Id(s), ctx->player_idx);
                        alien_str[star_idx][ship->owner - MAX_PLAYERS].strength += strength;
                        if (alien_str[star_idx][ship->owner - MAX_PLAYERS].strength == 0) {
                            alien_str[star_idx][ship->owner - MAX_PLAYERS].strength = 1;
                        }
                        alien_str[star_idx][ship->owner - MAX_PLAYERS].arrival_turn = 0;
                        aliens_present = true;
                    }
                } else if (ship->status > 0 && ship->status <= 2) // En-route
                {
                    const uint32_t star_idx = legacy_world::Slot(location->star_id);
                    if ((world->stars[star_idx].has_colony >> i_ai) & 1) {
                        uint32_t strength = (uint16_t)AIPOWER::Ship_Strength_Vs_Ships(world, legacy_world::Ship_Id(s), ctx->player_idx);
                        alien_str[star_idx][ship->owner - MAX_PLAYERS].strength += strength;
                        if (alien_str[star_idx][ship->owner - MAX_PLAYERS].strength == 0) {
                            alien_str[star_idx][ship->owner - MAX_PLAYERS].strength = 1;
                        }

                        // Preserve the original zero-initialized arrival estimate.
                        if (ship->turns_left < alien_str[star_idx][ship->owner - MAX_PLAYERS].arrival_turn) {
                            alien_str[star_idx][ship->owner - MAX_PLAYERS].arrival_turn = ship->turns_left;
                        }
                        aliens_present = true;
                    }
                }
            }
        }

        if (aliens_present) {
            for (int o = 0; o < nonplayer_owner_count; o++) {
                for (int16_t star_idx = 0; star_idx < world->Star_Count(); star_idx++) {
                    if (alien_str[star_idx][o].strength != 0) {
                        auto found = star_to_intercept_idx.find(legacy_world::Star_Id(star_idx));
                        uint32_t idx;
                        if (found == star_to_intercept_idx.end()) {
                            intercepts[i].star_id = legacy_world::Star_Id(star_idx);
                            intercepts[i].earliest_arrival.reset();
                            star_to_intercept_idx.emplace(legacy_world::Star_Id(star_idx), i);
                            idx = i;
                            i++;
                        } else {
                            idx = found->second;
                        }

                        intercepts[idx].player_mask |= (1 << (o + MAX_PLAYERS));

                        if (!intercepts[idx].earliest_arrival || alien_str[star_idx][o].arrival_turn < *intercepts[idx].earliest_arrival) {
                            intercepts[idx].earliest_arrival = alien_str[star_idx][o].arrival_turn;
                        }

                        if (intercepts[idx].earliest_arrival && *intercepts[idx].earliest_arrival < FORECAST_TURN_COUNT) {
                            for (int j = 0; j < FORECAST_TURN_COUNT - *intercepts[idx].earliest_arrival; j++) {
                                intercepts[idx].strengths[*intercepts[idx].earliest_arrival + j] += alien_str[star_idx][o].strength;
                            }
                        }
                    }
                }
            }
        }

        if (i > 0) {
            bool is_desperate = (ai->players[i_ai].empire.colonized_star_count <= 3);
            AIMOVE::Interceptions(ai, ctx, intercepts.data(), &i, &star_to_intercept_idx, is_desperate);
        }
    }

    void Find_Best_Attack_From_Star(AIDATA::s_state* ai, s_ai_movement_context* ctx, id_star star_id, s_attack_info* target_info, int mission_type, int min_pop) {
        const uint32_t star_idx = legacy_world::Slot(star_id);
        const auto* world = ctx->world;
        const uint32_t i_ai = legacy_world::Slot(ctx->player_idx);
        s_attack_info target_info_copy;
        s_attack_info* filtered_attack = nullptr;
        uint16_t max_score = 0;
        bool valid_target_found = false;

        int32_t stands_over = -1;
        double stay_rate = 0;
        double go_rate = 0;

        s_ship_move_info move_info;
        std::vector<uint8_t> visited_stars(world->Star_Count(), 0);
        std::vector<int8_t> mission_array(world->Colony_Count());
        std::vector<uint16_t> scores(world->Colony_Count(), 0);
        std::vector<int32_t> defences(world->Colony_Count(), 0);
        std::vector<id_ship> ship_list;

        // Initialize copy of target_info
        if (target_info != nullptr) {
            target_info_copy = *target_info;

            filtered_attack = &target_info_copy;
        }

        Gather_Player_Ships_At_Star(ai, ctx, ctx->player_idx, star_id, &ship_list);

        if (world->Colony_Count() > 0) {
            for (int16_t i = 0; i < world->Colony_Count(); i++) {
                int8_t owner = world->colonies[i].owner;

                if (owner != -1) {
                    if (target_info == nullptr) {
                        if (!AI_May_Attack_Player(world, ctx->player_idx, legacy_world::Player_Id(owner))) {
                            continue;
                        }
                    } else {
                        if (target_info->target_player != legacy_world::Player_Id(owner)) {
                            continue;
                        }
                    }

                    int16_t planet_idx = world->colonies[i].planet;
                    int16_t target_star = world->planets[planet_idx].star_index;

                    if (visited_stars[target_star] == 0) {
                        if (((ai->stars[legacy_world::Star_Id(target_star)].in_range >> i_ai) & 1) != 0) {
                            ai_compat::Evaluate_Fleet_Move(ship_list, legacy_world::Star_Id(target_star), &move_info);

                            if (move_info.moving != 0 && (uint8_t)move_info.turns_left < FORECAST_TURN_COUNT) {
                                uint16_t score = Compute_Attack_Worthiness(ai, ctx, legacy_world::Colony_Id(i), ship_list, (uint8_t)move_info.turns_left, &mission_array[i], &visited_stars[target_star], filtered_attack, min_pop);
                                scores[i] = score;
                                defences[i] = ctx->work->defence_percent;
                                if (ctx->work->raid_stands && (stands_over < 0 || ctx->work->raid_rate > stay_rate)) {
                                    stands_over = i;
                                    stay_rate = ctx->work->raid_rate;
                                } else if (!ctx->work->raid_stands && score != 0 && mission_array[i] != 2) {
                                    go_rate = std::max(go_rate, ctx->work->raid_rate);
                                }

                                if (score != 0) {
                                    int8_t mission = mission_array[i];

                                    if (mission == 1) {
                                        if (mission_type != 1) {
                                            scores[i] = 0;
                                            continue;
                                        }
                                        if (max_score < score) {
                                            max_score = score;
                                            if (filtered_attack != nullptr && filtered_attack->target_planet) {
                                                target_info->target_planet = filtered_attack->target_planet;
                                                target_info->colony_value = filtered_attack->colony_value;
                                                target_info->strength_ratio_percent = filtered_attack->strength_ratio_percent;
                                            }
                                        }
                                    } else if (mission == 2) {
                                        if (mission_type != 2) {
                                            scores[i] = 0;
                                            continue;
                                        }
                                        if (max_score < score) {
                                            max_score = score;
                                        }
                                    } else if (mission == 6) {
                                        if (mission_type != 6) {
                                            scores[i] = 0;
                                            continue;
                                        }
                                        if (max_score < score) {
                                            max_score = score;
                                        }
                                    } else {
                                        // Bypasses validation setup entirely, leaves initial calculated score intact
                                        continue;
                                    }

                                    valid_target_found = true;
                                    continue;
                                }
                            }
                        }
                    }
                }
                scores[i] = 0;
            }
        }

        // A fleet over a colony stays for the next turn's worth when no other target brings more a turn; else that colony is off its list.
        if (stands_over >= 0 && target_info == nullptr) {
            const bool stays = stay_rate >= go_rate && stay_rate > 0;
            if (decision_log::Listens()) {
                decision_log::Why(static_cast<int16_t>(i_ai), decision_log::FLEET, static_cast<int32_t>(star_idx), decision_log::Print(
                    "over colony %d the next turn brings %.0f, the best other target %.0f a turn: %s", (int)stands_over, stay_rate, go_rate, stays ? "stays" : "leaves"));
            }
            max_score = 0;
            for (int16_t i = 0; i < world->Colony_Count(); i++) {
                const bool here = world->colonies[i].owner != -1 && legacy_world::Star_Id(world->planets[world->colonies[i].planet].star_index) == star_id;
                if (mission_type != 2 && here != stays) scores[i] = 0;
                max_score = std::max(max_score, scores[i]);
            }
            valid_target_found = max_score > 0;
        }

        if (valid_target_found && target_info == nullptr) {
            for (int16_t i = 0; i < world->Colony_Count(); i++) {
                // Drop scores below 2/3 of maximum
                if ((uint32_t)scores[i] * 3 < (uint32_t)max_score * 2) {
                    scores[i] = 0;
                }
            }

            auto best_colony = RUSS::Choose_Weighted_Index_U16(scores.data(), world->Colony_Count());
            if (!best_colony) {
                return;
            }
            const uint32_t best_colony_idx = *best_colony;

            int8_t best_mission = mission_array[best_colony_idx];
            int16_t best_planet_idx = world->colonies[best_colony_idx].planet;
            int16_t best_star_idx = world->planets[best_planet_idx].star_index;

            ai->players[i_ai].combat_ship_groups.erase(star_id);

            ai_compat::Evaluate_Fleet_Move(ship_list, legacy_world::Star_Id(best_star_idx), &move_info);
            ai_compat::Order_Fleet_Move(ship_list, legacy_world::Star_Id(best_star_idx), &move_info);

            for (auto ship = ship_list.rbegin(); ship != ship_list.rend(); ++ship) {
                world->ships[legacy_world::Slot(*ship)].mission = best_mission;
            }
            ctx->work->sorties.push_back({star_id, static_cast<int32_t>(best_colony_idx), best_mission, defences[best_colony_idx]});
        }
    }

    void __cdecl Knock_Out_Impossible_Interceptions(
        AIDATA::s_state* ai, s_ai_movement_context* ctx,
        s_interception_target* intercept_entries,
        int* num_entries,
        int keep_one_entry) {
        const auto* world = ctx->world;
        const uint32_t i_ai = legacy_world::Slot(ctx->player_idx);

        for (int entry_idx = *num_entries - 1; entry_idx >= 0; --entry_idx) {
            s_interception_target* current_entry = &intercept_entries[entry_idx];
            bool can_intercept = false;
            const id_star star_idx = current_entry->star_id;

            for (int class_idx = 0; class_idx < FORECAST_TURN_COUNT; ++class_idx) {
                uint32_t min_possible = 0xFFFFFFFF;
                uint32_t total_enroute = 0;

                if (world->Player_Count() > 0) {
                    for (int p = 0; p < world->Player_Count(); ++p) {
                        if (current_entry->present_players[p]) {
                            uint32_t possible = (uint32_t)(ai->stars[legacy_world::Star_Id(star_idx)].possible_strengths[i_ai][p][class_idx]);

                            if (possible < min_possible) {
                                min_possible = possible;
                            }

                            total_enroute += (uint32_t)(ai->stars[legacy_world::Star_Id(star_idx)].enroute_strengths[p][i_ai][class_idx]);
                        }
                    }
                }

                if (total_enroute < min_possible) {
                    can_intercept = true;
                    break;
                }
            }

            if (!can_intercept && (keep_one_entry == 0 || *num_entries > 1)) {
                (*num_entries)--;
                int num_to_move = *num_entries - entry_idx;

                std::move(current_entry + 1, current_entry + 1 + num_to_move, current_entry);

                ctx->work->flee_stars[star_idx].fill(1);
            }
        }
    }


    int8_t Player_Is_Hostile_To_Player(const game::s_view* world, id_player player_a, id_player player_b) {
        const uint32_t player_idx_a = legacy_world::Slot(player_a);
        const uint32_t player_idx_b = legacy_world::Slot(player_b);
        int8_t result = 2;
        const s_player* p_a = &world->players[player_idx_a];

        // Check if a specific high-level treaty exists (e.g., Non-Aggression or Alliance)
        if (p_a->treaty[player_idx_b] >= 4 && p_a->treaty[player_idx_b] <= 6) {
            result = 1; /* Not Hostile */
        }

        if (result == 2) {
            switch (p_a->personality) {
                case PLAYER_PERSONALITY_XENOPHOBIC:
                case PLAYER_PERSONALITY_RUTHLESS:
                case PLAYER_PERSONALITY_AGGRESSIVE:
                case PLAYER_PERSONALITY_ERRATIC:
                    result = 1; /* Not Hostile */
                    break;
                case PLAYER_PERSONALITY_HONORABLE:
                case PLAYER_PERSONALITY_PACIFIST:
                    result = 0; /* Hostile */
                    break;
                default:
                    // Keep result as 2 to proceed to objective check
                    break;
            }

            if (result != 2) {
                return result;
            }

            // Fallback to checking objectives if personality was not recognized or is neutral
            if (p_a->objectives == PLAYER_OBJECTIVE_MILITARIST) {
                result = 1;
            }
        }

        // Final safety fallback: default to Not Hostile (1)
        if (result == 2) {
            result = 1;
        }

        return result;
    }

    int8_t AI_May_Attack_Player(const game::s_view* world, id_player player_id, id_player target_id) {
        const uint32_t player_idx = legacy_world::Slot(player_id);
        const uint32_t target_idx = legacy_world::Slot(target_id);
        int8_t may_attack = 0;

        if (target_idx != player_idx) {
            s_player* plr = &world->players[player_idx];

            if (plr->stop_blockading_duration[target_idx] == 0 &&
                plr->trade_treaty[target_idx] == 0 &&
                plr->research_treaty[target_idx] == 0 &&
                plr->treaty[target_idx] >= 4 &&
                plr->treaty[target_idx] <= 6) {
                may_attack = 1;
            }
        }

        return may_attack;
    }

    uint16_t Compute_Attack_Worthiness(
        AIDATA::s_state* ai, s_ai_movement_context* ctx,
        id_colony colony_id,
        std::span<const id_ship> ships,
        uint8_t eta,
        int8_t* out_attack_type,
        uint8_t* out_flee,
        s_attack_info* target_info,
        int32_t min_pop) {
        const uint32_t colony_idx = legacy_world::Slot(colony_id);
        const auto* world = ctx->world;
        const uint32_t i_ai = legacy_world::Slot(ctx->player_idx);
        s_player* p_ai = ctx->player;
        s_colony* colony = &world->colonies[colony_idx];
        int8_t owner = colony->owner;
        int16_t planet_idx = colony->planet;
        int16_t star_idx = world->planets[planet_idx].star_index;

        ctx->work->raid_rate = 0;
        ctx->work->raid_stands = false;

        uint32_t attack_worthiness = 0;
        uint32_t total_space_strength = 0;
        uint32_t total_bomb_strength = 0;
        bool in_nebula = world->stars[star_idx].in_nebula != 0;
        uint32_t hostility_bonus = (uint8_t)Player_Is_Hostile_To_Player(world, ctx->player_idx, legacy_world::Player_Id(owner));
        uint32_t total_ship_size = 0;

        bool can_attack = true;
        uint32_t n_pops = (uint8_t)colony->n_pops;
        if ((int32_t)n_pops < min_pop && colony->outpost_flag == 0 && p_ai->personality != PLAYER_PERSONALITY_RUTHLESS && n_pops != 0) {
            for (uint32_t i = 0; i < n_pops; ++i) {
                if (POP::Get_Race(colony->pop[i]) == (uint32_t)i_ai) {
                    can_attack = false;
                }
            }
        }

        if (!can_attack) {
            return 0;
        }

        int16_t shield = COLCALC::Colony_Planetary_Shield(colony);

        for (id_ship ship_id : ships) {
            const uint32_t ship_idx = legacy_world::Slot(ship_id);
            uint16_t space_str = in_nebula ? ai->ships[legacy_world::Ship_Id(ship_idx)].strengths_in_nebula[owner] : ai->ships[legacy_world::Ship_Id(ship_idx)].strengths[owner];
            total_space_strength += space_str;

            uint16_t bomb_str = ai->ships[legacy_world::Ship_Id(ship_idx)].bomb_strengths[shield];
            total_bomb_strength += bomb_str;

            total_ship_size += (1 << (world->ships[ship_idx].d.size & 0x1F));
        }

        if (target_info == nullptr && total_ship_size > 0x96) {
            uint32_t scaled = (total_space_strength / 0x96) * total_ship_size;
            if (total_space_strength < scaled) {
                total_space_strength = scaled;
            }
        }

        uint32_t possible_space_strength = ai->stars[legacy_world::Star_Id(star_idx)].possible_strengths[owner][i_ai][eta];
        uint32_t added_strength = 0;
        int producing_idx = 0;
        int32_t current_bc = world->players[owner].bc;
        int32_t spent = colony->production_spent;

        for (int i = 0; i < 7; ++i) {
            if (current_bc + spent < 1 || eta <= producing_idx) break;

            int16_t prod_id = colony->producing[i];
            if (COLBLDG::Colony_Production_Is_Queued_Ship(prod_id)) {
                int16_t ship_design_idx = COLBLDG::Colony_Production_Ship_Index(prod_id);
                if (world->ships[ship_design_idx].d.ship_type == SHIP_TYPE_COMBAT) {
                    int32_t cost = world->ships[ship_design_idx].d.cost;
                    if (cost > spent) {
                        int32_t buy_cost = COLCALC::Colony_Cost_To_Buy_Given_Product(colony, prod_id, spent);
                        if (buy_cost <= current_bc) {
                            spent = 0;
                            added_strength += AIPOWER::Ship_Strength_Vs_Ships(world, legacy_world::Ship_Id(ship_design_idx), ctx->player_idx);
                            producing_idx++;
                            current_bc -= buy_cost;
                        }
                    } else {
                        added_strength += AIPOWER::Ship_Strength_Vs_Ships(world, legacy_world::Ship_Id(ship_design_idx), ctx->player_idx);
                        spent -= cost;
                        producing_idx++;
                    }
                }
            }
        }

        possible_space_strength += added_strength;

        // By worth (war_odds.h): every enemy ship that could be here by then is counted at each of their stars at once, so half of those not
        // here now are expected; the sortie is made when what it wins outweighs what it may lose.
        const bool by_worth = war_odds::Attacks_By_Worth(static_cast<int16_t>(i_ai));
        double sortie = 0;
        double prize = 0;
        // Bomb and go (raid_worth.h): the same outcome a turn, with the way there, and nothing for a colony where all that can be done is done.
        const bool by_raid = by_worth && raid_worth::Enabled(static_cast<int16_t>(i_ai));
        if (by_worth) {
            const uint32_t here = std::min<uint32_t>(possible_space_strength, ai->stars[legacy_world::Star_Id(star_idx)].possible_strengths[owner][i_ai][0]);
            possible_space_strength = here + (possible_space_strength - here) / 2;
            double cost = 0;
            for (const id_ship ship_id : ships) cost += world->ships[legacy_world::Slot(ship_id)].d.cost;
            const uint32_t held = possible_space_strength + (AIPOWER::Colony_Space_Strength_Vs_Player(world, colony_id, ctx->player_idx) & 0xFFFF);
            prize = colony_worth::Of_Enemy(static_cast<int16_t>(i_ai), *colony);
            sortie = war_odds::Sortie(total_space_strength, held, cost, prize,
                world->settings->strategic_combat_flag == 0);
            if (by_raid) {
                const int16_t player = static_cast<int16_t>(i_ai);
                double hits = 0;
                for (const id_ship ship_id : ships) {
                    auto known = ctx->work->hits.find(ship_id);
                    if (known == ctx->work->hits.end()) known = ctx->work->hits.emplace(ship_id, raid_worth::Ship_Hits(static_cast<int32_t>(legacy_world::Slot(ship_id)))).first;
                    hits += known->second[shield];
                }
                ctx->work->raid_stands = eta == 0 && held == 0 && !ctx->work->troops_come && ((world->stars[star_idx].blockaded_by[owner] >> i_ai) & 1) != 0;
                ctx->work->raid_rate = ctx->work->raid_stands ? raid_worth::Stay(player, static_cast<int32_t>(colony_idx), hits)
                    : raid_worth::Go(player, static_cast<int32_t>(colony_idx), hits, eta,
                        war_odds::Battle(total_space_strength, held, world->settings->strategic_combat_flag == 0), cost,
                        troops_worth::Landing(player, static_cast<int32_t>(colony_idx), eta, &ctx->work->reserve));
                if (ctx->work->raid_rate < raid_worth::NOTHING) ctx->work->raid_rate = 0;
            }
        }

        // For the log of the decisions: the figures below are scaled down on the way.
        const uint32_t ours_space = total_space_strength, ours_ground = total_bomb_strength;
        const uint32_t theirs_space = !decision_log::Listens() ? 0 : possible_space_strength + (AIPOWER::Colony_Space_Strength_Vs_Player(world, colony_id, ctx->player_idx) & 0xFFFF);
        const uint32_t theirs_ground = !decision_log::Listens() ? 0 : AIPOWER::Colony_Ground_Strength_Vs_Player(world, colony_id, ctx->player_idx) & 0xFFFF;

        if (total_bomb_strength + total_space_strength == 0 ||
            (by_worth ? total_space_strength < possible_space_strength : total_space_strength * 3 < possible_space_strength * 4)) {
            *out_flee = 1;
            if (eta < FORECAST_TURN_COUNT) {
                for (int i = eta; i < FORECAST_TURN_COUNT; ++i) {
                    ctx->work->flee_stars[legacy_world::Star_Id(star_idx)][i] = 1;
                }
            }
        } else {
            uint32_t colony_worth = Enemy_Colony_Worth_To_Player(ai, world, colony_id, ctx->player_idx);
            uint32_t defending_space = possible_space_strength + (AIPOWER::Colony_Space_Strength_Vs_Player(world, colony_id, ctx->player_idx) & 0xFFFF);
            const bool undefended = defending_space == 0;
            const auto percent = [strength = std::max<uint64_t>(1, total_space_strength)](uint64_t against) {
                return static_cast<int32_t>(std::min<uint64_t>(INT32_MAX, against * 100 / strength));
            };
            ctx->work->defence_percent = percent(defending_space);
            uint32_t defending_ground = AIPOWER::Colony_Ground_Strength_Vs_Player(world, colony_id, ctx->player_idx) & 0xFFFF;

            uint32_t attack_space = total_space_strength + hostility_bonus;
            uint32_t attack_ground = total_bomb_strength + hostility_bonus;

            bool success = true;
            if (attack_space <= defending_space || attack_ground <= defending_ground) {
                success = false;
            }
            // Advisor (Lanchester): decisive force only; 100 % keeps the original "any edge" rule.
            // Rule 408: none in a joint war on a would-be winner (the coalition shares the losses).
            const uint64_t margin = static_cast<uint64_t>(advisor::Attack_Margin_Percent_Vs(
                static_cast<uint8_t>(legacy_world::Slot(ctx->player_idx)), static_cast<uint8_t>(owner)));
            if (by_raid ? ctx->work->raid_rate <= 0 : by_worth ? sortie <= 0 : margin > 100 && static_cast<uint64_t>(attack_space) * 100 < static_cast<uint64_t>(defending_space) * margin) {
                success = false;
            }

            if (success) {
                *out_attack_type = 1;
                if (defending_space * 3 < total_space_strength) {
                    total_space_strength = 3;
                    defending_space = 1;
                } else if (total_space_strength == 0) {
                    total_space_strength = 1;
                    defending_space = 1;
                }

                if (defending_ground * 3 < total_bomb_strength) {
                    total_bomb_strength = 3;
                    defending_ground = 1;
                } else if (total_bomb_strength == 0) {
                    total_bomb_strength = 1;
                    defending_ground = 1;
                }

                if (target_info == nullptr && total_space_strength == 3 && defending_space == 1) {
                    *out_attack_type = 6;
                }

                if (defending_space >= 0x10000) {
                    defending_space >>= 8;
                    total_space_strength >>= 8;
                }
                if (defending_ground >= 0x10000) {
                    defending_ground >>= 8;
                    total_bomb_strength >>= 8;
                }

                int32_t reachable = N_Enemy_Stars_Reachable(world, ctx->player_idx, owner, legacy_world::Star_Id(star_idx));
                uint32_t reachable_sq = special::isqrt(reachable * 100);

                // By worth: the original's figure for a prize nobody defends, less the part the risk takes.
                uint32_t attack_strength = by_raid ? static_cast<uint32_t>(std::max(1.0, 3.0 * ctx->work->raid_rate)) : by_worth
                    ? static_cast<uint32_t>(std::max(1.0, 3.0 * colony_worth * std::min(1.0, sortie / std::max(1.0, war_odds::CHANGES_HANDS * prize))))
                    : (colony_worth * total_space_strength) / defending_space;
                attack_strength = (attack_strength * total_bomb_strength) / defending_ground;

                attack_worthiness = (reachable_sq * attack_strength) / 10;
                // Advisor (Byzantine rule IV): raids on undefended colonies first; 100 % otherwise.
                attack_worthiness = static_cast<uint32_t>(static_cast<uint64_t>(attack_worthiness) *
                    advisor::Raid_Worthiness_Percent(static_cast<uint8_t>(legacy_world::Slot(ctx->player_idx)), undefended) / 100);
                // Rule 408: the coalition's target first.
                attack_worthiness = static_cast<uint32_t>(static_cast<uint64_t>(attack_worthiness) *
                    advisor::Coalition_Worthiness_Percent(static_cast<uint8_t>(legacy_world::Slot(ctx->player_idx)), static_cast<uint8_t>(owner)) / 100);
                // War goals (tier 6): the main rival's colonies first.
                attack_worthiness = static_cast<uint32_t>(static_cast<uint64_t>(attack_worthiness) *
                    advisor::Target_Worth_Percent(static_cast<uint8_t>(legacy_world::Slot(ctx->player_idx)), static_cast<uint8_t>(owner)) / 100);

                if (target_info != nullptr) {
                    uint32_t target_val = (total_space_strength * 100 / defending_space * total_bomb_strength) / defending_ground;

                    target_info->strength_ratio_percent = (int16_t)target_val;

                    if (target_info->minimum_strength_ratio_percent < (int16_t)target_val) {
                        target_info->target_planet = legacy_world::Planet_Id(planet_idx);
                        target_info->colony_value = (int16_t)colony_worth;
                    } else {
                        attack_worthiness = 0;
                    }
                }
            } else {
                *out_attack_type = 2;
                ctx->work->defence_percent = percent(possible_space_strength);
                if (possible_space_strength * 3 < total_space_strength) {
                    total_space_strength = 3;
                    possible_space_strength = 1;
                } else if (total_space_strength == 0) {
                    total_space_strength = 1;
                    possible_space_strength = 1;
                }

                attack_worthiness = (colony_worth * total_space_strength) / (possible_space_strength * 2);

                if ((world->stars[star_idx].blockaded >> owner) & 1) {
                    uint8_t blocked_by = world->stars[star_idx].blockaded_by[owner];
                    if ((blocked_by & ~(1 << i_ai)) != 0 || ((blocked_by >> i_ai) & 1) == 0) {
                        attack_worthiness = 0;
                    }
                }
                if (ctx->work->raid_stands) attack_worthiness = 0;  // over this one there is nothing left to do
            }
        }

        if (target_info == nullptr && decision_log::Listens() && !ships.empty()) {
            const auto from = legacy_world::Read_Ship_Location(&world->ships[legacy_world::Slot(ships[0])]);
            const bool strong = !(total_bomb_strength + total_space_strength == 0 || *out_flee != 0);
            if (from) {
                std::string rate;
                if (by_raid) {
                    const int16_t player = static_cast<int16_t>(i_ai);
                    const auto landing = troops_worth::Landing(player, static_cast<int32_t>(colony_idx), eta, &ctx->work->reserve);
                    double hits = 0;
                    for (const id_ship ship_id : ships) hits += ctx->work->hits[ship_id][shield];
                    rate = decision_log::Print(", %.0f a turn%s (%.1f hits a day, troops %.0f in %d days)", ctx->work->raid_rate, ctx->work->raid_stands ? " to stay" : "", hits,
                        landing.worth, (int)landing.turns);
                }
                decision_log::Why(static_cast<int16_t>(i_ai), decision_log::FLEET, static_cast<int32_t>(legacy_world::Slot(from->star_id)), decision_log::Print(
                    "colony %d of player %d, %d turns away: ours %u in space and %u against the ground, theirs %u and %u, prize %.0f, a sortie is worth %+.0f%s: %s", (int)colony_idx,
                    (int)owner, (int)eta, ours_space, ours_ground, theirs_space, theirs_ground, prize, sortie,
                    rate.c_str(),
                    !strong ? "too strong, keeps away" : attack_worthiness == 0 ? "worth nothing" : *out_attack_type == 2 ? "a blockade at most" : "an attack"));
            }
        }

        if (eta < 2) {
            attack_worthiness += attack_worthiness / 6;
        }

        if (attack_worthiness > 0xFFFF) {
            attack_worthiness = 0xFFFF;
        }

        return (uint16_t)attack_worthiness;
    }

    uint16_t __cdecl Ship_Min_Strength_Versus_Players_At_Star(AIDATA::s_state* ai, const game::s_view* world, id_ship ship_id, uint16_t player_mask, id_star star_id) {
        const uint32_t ship_idx = legacy_world::Slot(ship_id);
        const uint32_t star_idx = legacy_world::Slot(star_id);
        uint16_t min_strength = 0x7fff;
        bool in_nebula = world->stars[star_idx].in_nebula != 0;

        // Check empire players (indices 0 to 7)
        if ((uint8_t)player_mask != 0) {
            for (int32_t i = 0; i < world->Player_Count(); ++i) {
                if ((player_mask >> i) & 1) {
                    const auto& assessment = ai->ships[ship_id];
                    uint16_t strength = in_nebula ? assessment.strengths_in_nebula[i] : assessment.strengths[i];
                    if (strength < min_strength) {
                        min_strength = strength;
                    }
                }
            }
        }

        // Check special entities or high-index players (indices 8 to 14)
        if ((uint8_t)(player_mask >> MAX_PLAYERS) != 0) {
            for (int32_t i = MAX_PLAYERS; i < 15; ++i) {
                if ((player_mask >> i) & 1) {
                    uint16_t strength;
                    if (in_nebula) {
                        strength = AIPOWER::Ship_Strength_Vs_Ships_In_Nebula(world, ship_id, legacy_world::Player_Id(i));
                    } else {
                        strength = AIPOWER::Ship_Strength_Vs_Ships(world, ship_id, legacy_world::Player_Id(i));
                    }

                    if (strength < min_strength) {
                        min_strength = strength;
                    }
                }
            }
        }

        return min_strength;
    }

    bool Dispatch_Escorted_Colony_Ship(AIDATA::s_state* ai, s_ai_movement_context* ctx, std::vector<id_ship>* colony_ships, id_star star_id, int16_t max_turns) {
        const uint32_t star_idx = legacy_world::Slot(star_id);
        const auto* world = ctx->world;
        const uint32_t i_ai = legacy_world::Slot(ctx->player_idx);
        s_player* p_ai = ctx->player;
        int32_t enemy_strength[ENEMY_STRENGTH_TURN_WINDOW] = {0};
        int32_t enemy_strength2[ENEMY_STRENGTH_TURN_WINDOW];
        int32_t total_enemy_strength[ENEMY_STRENGTH_TURN_WINDOW];

        for (int i = 0; i < ENEMY_STRENGTH_TURN_WINDOW; ++i) {
            total_enemy_strength[i] = 0;
        }

        Get_Enemy_Strength_On_Turn(ai, ctx, star_id, enemy_strength, enemy_strength2);

        if (world->Player_Count() > 0) {
            for (int p = 0; p < world->Player_Count(); ++p) {
                if (p != i_ai) {
                    int8_t treaty = p_ai->treaty[p];
                    if (treaty < 1 || treaty > 3 || world->players[p].objectives == PLAYER_OBJECTIVE_HUMAN) {
                        for (int t = 0; t < ENEMY_STRENGTH_TURN_WINDOW; ++t) {
                            total_enemy_strength[t] += ai->stars[star_id].possible_strengths[p][i_ai][t];
                        }
                    }
                }
            }
        }

        enum class e_strategy { current_route, redirect_transit, assign_escorts, alone };
        struct s_escort_choice {
            uint32_t colony_position;
            uint16_t turns;
            e_strategy strategy;
            id_star destination;
            uint32_t escort_count;
            uint32_t available_escorts;
        };
        std::optional<s_escort_choice> best;
        std::vector<id_ship> fleet;

        if (!colony_ships->empty()) {
            uint32_t c = 0;
            do {
                int32_t num_escorts_total = 0;
                fleet.assign(1, (*colony_ships)[c]);
                const auto location = legacy_world::Read_Ship_Location(&world->ships[legacy_world::Slot(fleet[0])]);
                if (!location) { ++c; continue; }

                if (location->kind == e_ship_location::at_star) {
                    const auto* group = ai->players[i_ai].Find_Combat_Ships(location->star_id);
                    if (group) {
                        int32_t total_escort_strength = 0;
                        bool is_valid_strength = false;
                        if (max_turns < ENEMY_STRENGTH_TURN_WINDOW || enemy_strength2[ENEMY_STRENGTH_TURN_WINDOW - 1] != 0) {
                            is_valid_strength = true;
                        }

                        uint32_t all_ship_idx = group->next;
                        while (all_ship_idx < group->end) {
                            const uint32_t s_idx = legacy_world::Slot(ai->combat_ships[all_ship_idx]);
                            if (world->ships[s_idx].owner == i_ai && legacy_world::Same_Location_Tag(&world->ships[s_idx], &world->ships[legacy_world::Slot(fleet[0])])) {
                                all_ship_idx++;
                                total_escort_strength += (int16_t)AIMOVE::Ship_Rough_Strength_At_Star(ai, ctx, legacy_world::Ship_Id(s_idx), star_id);
                                num_escorts_total++;
                            } else {
                                break;
                            }
                        }

                        all_ship_idx = group->next;
                        int32_t strength = 0;
                        while (all_ship_idx < group->end) {
                            const uint32_t s_idx = legacy_world::Slot(ai->combat_ships[all_ship_idx]);
                            if (world->ships[s_idx].owner == i_ai && legacy_world::Same_Location_Tag(&world->ships[s_idx], &world->ships[legacy_world::Slot(fleet[0])])) {
                                all_ship_idx++;
                                strength += (int16_t)AIMOVE::Ship_Rough_Strength_At_Star(ai, ctx, legacy_world::Ship_Id(s_idx), star_id);
                                fleet.push_back(legacy_world::Ship_Id(s_idx));

                                auto route = AIMOVE::Move_Ships_With_Possible_Intermediate(ctx, fleet, star_id);
                                if (!route || route->turns > max_turns) {
                                    break;
                                }
                                const id_star dest_star = route->next_star;
                                const uint16_t turns = route->turns;

                                if (is_valid_strength || total_escort_strength <= strength * 2) {
                                    if (turns < ENEMY_STRENGTH_TURN_WINDOW && (!best || turns < best->turns)) {
                                        int32_t t2 = turns + 2;
                                        if (t2 >= ENEMY_STRENGTH_TURN_WINDOW) {
                                            t2 = ENEMY_STRENGTH_TURN_WINDOW - 1;
                                        }
                                        if (enemy_strength2[t2] < strength) {
                                            bool can_escort = true;
                                            int32_t t = turns + 1;
                                            if (total_enemy_strength[turns] > strength && total_escort_strength > strength) {
                                                can_escort = false;
                                            }
                                            if (t < ENEMY_STRENGTH_TURN_WINDOW) {
                                                for (; t < ENEMY_STRENGTH_TURN_WINDOW; ++t) {
                                                    if (enemy_strength[t] > strength) {
                                                        can_escort = false;
                                                    }
                                                }
                                            }
                                            if (can_escort) {
                                                best = s_escort_choice{c, turns, e_strategy::assign_escorts,
                                                    dest_star, (uint32_t)fleet.size() - 1, (uint32_t)num_escorts_total};
                                            }
                                        }
                                    }
                                }

                                if (!is_valid_strength && total_escort_strength <= strength * 2) {
                                    break;
                                }
                            } else {
                                break;
                            }
                        }
                    }
                } else {
                    int32_t strength = 0;
                    for (int16_t i = 0; i < world->Ship_Count(); ++i) {
                        s_ship_data* ship = &world->ships[i];
                        if (ship->owner == i_ai && legacy_world::Same_Location_Tag(ship, &world->ships[legacy_world::Slot(fleet[0])])) {
                            if (ship->status < 3 && legacy_world::Same_Ship_Position(ship, &world->ships[legacy_world::Slot(fleet[0])])) {
                                strength += (int16_t)AIMOVE::Ship_Rough_Strength_At_Star(ai, ctx, legacy_world::Ship_Id(i), star_id);
                                fleet.push_back(legacy_world::Ship_Id(i));
                            }
                        }
                    }

                    if (location->kind == e_ship_location::in_flight && location->star_id == star_id) {
                        uint8_t turns = world->ships[legacy_world::Slot(fleet[0])].turns_left;
                        if (turns < ENEMY_STRENGTH_TURN_WINDOW && turns <= max_turns) {
                            if ((!best || turns < best->turns) && enemy_strength2[turns] < strength) {
                                bool can_escort = true;
                                for (int32_t t = turns + 1; t < ENEMY_STRENGTH_TURN_WINDOW; ++t) {
                                    if (enemy_strength[t] > strength) {
                                        can_escort = false;
                                        break;
                                    }
                                }
                                if (can_escort) {
                                    best = s_escort_choice{c, turns, e_strategy::current_route, star_id,
                                        (uint32_t)fleet.size() - 1, (uint32_t)fleet.size() - 1};
                                }
                            }
                        }
                    } else {
                        auto route = AIMOVE::Move_Ships_With_Possible_Intermediate(ctx, fleet, star_id);
                        if (route && route->turns < ENEMY_STRENGTH_TURN_WINDOW && route->turns <= max_turns) {
                            const id_star dest_star = route->next_star;
                            const uint16_t turns = route->turns;
                            if ((!best || turns < best->turns) && enemy_strength2[turns] < strength) {
                                bool can_escort = true;
                                for (int32_t t = turns + 1; t < ENEMY_STRENGTH_TURN_WINDOW; ++t) {
                                    if (enemy_strength[t] > strength) {
                                        can_escort = false;
                                        break;
                                    }
                                }
                                if (can_escort) {
                                    best = s_escort_choice{c, turns, e_strategy::redirect_transit, dest_star,
                                        (uint32_t)fleet.size() - 1, (uint32_t)fleet.size() - 1};
                                }
                            }
                        }
                    }
                }
                ++c;
            } while (c < colony_ships->size());
        }

        // The original asks for warships at every star another empire reaches, be there a treaty with all of them. Where nobody could bring
        // an armed ship before the settlers have landed, waiting for an escort costs turns and saves nothing.
        const bool by_worth = AIBUILD::best_play || colony_worth::Enabled(static_cast<int16_t>(i_ai));
        const bool guarded = by_worth && Star_Has_Monster(world, star_id);
        for (uint32_t c = 0; by_worth && !guarded && !best && c < colony_ships->size(); ++c) {
            fleet.assign(1, (*colony_ships)[c]);
            const auto route = AIMOVE::Move_Ships_With_Possible_Intermediate(ctx, fleet, star_id);
            if (!route || route->turns + 1 >= ENEMY_STRENGTH_TURN_WINDOW || route->turns > max_turns) continue;
            if (total_enemy_strength[route->turns + 1] <= 0) {
                best = s_escort_choice{c, route->turns, e_strategy::alone, route->next_star, 0, 0};
                break;
            }
            if (ctx->work->escort_star >= 0) continue;
            // Who it is that could be there by then: the strongest of them.
            int32_t strongest = 0;
            for (int p = 0; p < world->Player_Count(); ++p) {
                const int32_t strength = ai->stars[star_id].possible_strengths[p][i_ai][route->turns + 1];
                const bool bound = p_ai->treaty[p] >= 1 && p_ai->treaty[p] <= 3 && world->players[p].objectives != PLAYER_OBJECTIVE_HUMAN;
                if (p == static_cast<int>(i_ai) || bound || strength <= strongest) continue;
                strongest = strength;
                ctx->work->escort_star = static_cast<int32_t>(star_idx);
                ctx->work->escort_threat = p;
            }
        }

        if (best) {
            fleet.assign(1, (*colony_ships)[best->colony_position]);

            if (best->strategy == e_strategy::redirect_transit) {
                for (int16_t i = 0; i < world->Ship_Count(); ++i) {
                    s_ship_data* ship = &world->ships[i];
                    if (ship->owner == i_ai && legacy_world::Same_Location_Tag(ship, &world->ships[legacy_world::Slot(fleet[0])])) {
                        if (ship->status < 3 && legacy_world::Same_Ship_Position(ship, &world->ships[legacy_world::Slot(fleet[0])])) {
                            ship->mission = 4;
                            fleet.push_back(legacy_world::Ship_Id(i));
                        }
                    }
                }
            } else if (best->strategy == e_strategy::assign_escorts) {
                auto location = legacy_world::Orbit_Star(&world->ships[legacy_world::Slot(fleet[0])]);
                if (!location) return true;
                auto* group = ai->players[i_ai].Find_Combat_Ships(*location);
                if (group == nullptr) return true;
                uint32_t all_ship_idx = group->next;
                if (best->escort_count > 0) {
                    for (uint32_t i = 0; i < best->escort_count; ++i) {
                        const uint32_t s_idx = legacy_world::Slot(ai->combat_ships[all_ship_idx++]);
                        world->ships[s_idx].mission = 4;
                        fleet.push_back(legacy_world::Ship_Id(s_idx));
                    }
                }
                if (best->escort_count < best->available_escorts) {
                    group->next += best->escort_count;
                    if (group->next == group->end) ai->players[i_ai].combat_ship_groups.erase(*location);
                } else {
                    ai->players[i_ai].combat_ship_groups.erase(*location);
                }
            }

            if (best->strategy != e_strategy::current_route) {
                s_ship_move_info move_info;
                ai_compat::Evaluate_Fleet_Move(fleet, legacy_world::Star_Id(best->destination), &move_info);
                ai_compat::Order_Fleet_Move(fleet, legacy_world::Star_Id(best->destination), &move_info);
            }

            (*colony_ships)[best->colony_position] = colony_ships->back();
            colony_ships->pop_back();
            return true;
        }

        return false;
    }

    std::optional<s_attack_choice> Find_Opportunity_Attack_Aux(
        AIDATA::s_state* ai, const game::s_view* world,
        id_player player,
        id_player target_player,
        int16_t min_value,
        id_star star_id) {
        const uint32_t player_id = legacy_world::Slot(player);
        if (ai->players[player_id].Find_Combat_Ships(star_id) &&
            world->settings->game_difficulty > GAME_DIFFICULTY_EASY) {
            AIDATA::s_movement_workspace work;
            s_ai_movement_context context{player, &world->players[player_id], &work, world};
            s_attack_info attack_info{};

            attack_info.target_player = target_player;
            attack_info.minimum_strength_ratio_percent = min_value;

            Find_Best_Attack_From_Star(ai, &context, star_id, &attack_info, 1, 2);

            if (attack_info.target_planet) {
                return s_attack_choice{*attack_info.target_planet, attack_info.colony_value, (int32_t)attack_info.strength_ratio_percent};
            }

        }
        return std::nullopt;
    }

    int __cdecl Sort_candidate_stars(void* context, const void* a, const void* b) {
        const auto* sort = static_cast<s_candidate_sort_context*>(context);
        const uint32_t i_ai = legacy_world::Slot(sort->player_id);
        const id_star candidate_star_a = legacy_world::Read_Star_Id(a);
        const id_star candidate_star_b = legacy_world::Read_Star_Id(b);
        uint32_t weakest_strength_a = 0xffffffffu;
        uint32_t weakest_strength_b = 0xffffffffu;

        if (sort->player_count > 0) {
            for (int16_t player_idx = 0; player_idx < sort->player_count; ++player_idx) {
                if (player_idx != i_ai) {
                    const id_star star_a = candidate_star_a;
                    if ((sort->stars->at(star_a).in_range >> (player_idx & 0x1f)) & 1) {
                        const uint32_t strength_a =
                            (uint32_t)sort->stars->at(star_a).possible_strengths[i_ai][player_idx][0];
                        if (strength_a < weakest_strength_a) {
                            weakest_strength_a = strength_a;
                        }

                        const id_star star_b = candidate_star_b;
                        const uint32_t strength_b =
                            (uint32_t)sort->stars->at(star_b).possible_strengths[i_ai][player_idx][0];
                        if (strength_b < weakest_strength_b) {
                            weakest_strength_b = strength_b;
                        }
                    }
                }
            }
        }

        if (weakest_strength_a == 0xffffffffu) {
            weakest_strength_a = 0;
        }
        if (weakest_strength_b == 0xffffffffu) {
            weakest_strength_b = 0;
        }

        if (weakest_strength_b > weakest_strength_a) {
            return -1;
        }

        return weakest_strength_b < weakest_strength_a;
    }
} // namespace AIMOVE