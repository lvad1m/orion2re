#include "pch.h"

#include "legacy_world.h"

#include "game/ai_prudence.h"
#include "game/research_worth.h"
#include "game/tech.h"

namespace aitech {

    static bool AI_Hypertech_Thresholds_Reached(const s_rules* research_rules, const s_player* player) {
        for (int32_t i = 0; i < TECH_APP_COUNT - TECH_APP_BIOLOGY; ++i) {
            if (player->hyper_advanced_tech[i] < research_rules->hypertech_threshold[i]) {
                return false;
            }
        }

        return true;
    }

    static int16_t Choose_AI_Tech_Application(const s_rules* research_rules, game::id_player player_id, s_player* player) {
        const auto legacy_player = legacy_world::Index(player_id);
        if (!legacy_player) return -1;
        int16_t app_id = newtech::Choose_Tech_Application(*legacy_player);

        while (app_id >= TECH_APP_BIOLOGY && app_id <= TECH_APP_SOCIOLOGY) {
            int32_t hypertech_idx = app_id - TECH_APP_BIOLOGY;
            if (player->hyper_advanced_tech[hypertech_idx] <
                research_rules->hypertech_threshold[hypertech_idx]) {
                return app_id;
            }

            if (AI_Hypertech_Thresholds_Reached(research_rules, player)) {
                player->do_not_research = 1;
                return app_id;
            }

            app_id = (int16_t)newtech::Choose_Hyper_Advanced_Tech();
        }

        return app_id;
    }

    void __cdecl AI_Tech_Select(const game::s_view* world, s_player* player) {
        bool needs_new_tech = false;
        const uint32_t player_idx = (uint32_t)(player - world->players);
        const bool by_worth = research_worth::Enabled(static_cast<int16_t>(player_idx));
        // A technology got elsewhere (stolen, traded, found) is no reason to leave a field half done, unless it is the one in work.
        const uint8_t in_work = (uint8_t)player->current_research_application;
        const bool other_app = by_worth && player->research_breakthrough == 0 && in_work > 0 && in_work < TECH_APP_COUNT &&
            player->tech_applications[in_work] == TECH_RESEARCH_STATUS_AVAILABLE;

        // Check if current field research is completed or if a new app was recently acquired
        if (player->tech_fields[(uint8_t)player->current_research_field] == 3 ||
            (player->got_new_app != 0 && !other_app) ||
            player->research_breakthrough != 0) {
            needs_new_tech = true;
        }

        player->got_new_app = 0;

        // A prudent empire takes what it needs before what the weights say, and leaves a field without an end in sight.
        const bool careful = prudence::Enabled(static_cast<int16_t>(player_idx));
        int16_t first = 0;
        if (careful && needs_new_tech) {
            const std::vector<prudence::s_choice> needs = prudence::Research_First(static_cast<int16_t>(player_idx));
            if (!needs.empty()) first = needs[0].application;
        } else if (careful && prudence::Research_Turns(static_cast<int16_t>(player_idx), static_cast<uint8_t>(player->current_research_field)) > prudence::LONG_TURNS) {
            const std::vector<prudence::s_choice> order = prudence::Research_Order(static_cast<int16_t>(player_idx));
            if (!order.empty() && prudence::Worth_Changing(static_cast<int16_t>(player_idx), order[0].field)) {
                first = order[0].application;
                needs_new_tech = true;
            }
        }

        if (needs_new_tech) {
            int16_t app_id = first;
            if (first == 0) {
                app_id = Choose_AI_Tech_Application(&rules, legacy_world::Player_Id(player_idx), player);
                if (by_worth) app_id = research_worth::Instead_Of(static_cast<int16_t>(player_idx), app_id);
            }

            player->current_research_application = (int8_t)app_id;

            // Look up field ID from technology applications table
            int8_t field_id = (int8_t)TECHDATA::technology_applications[app_id].tech_field_id;
            player->current_research_field = field_id;
            player->research_breakthrough = 0;
        }
    }
} // namespace aitech

namespace TECH {

    s_list_item_research* __cdecl Get_Selected_Entry(
        s_list_item_research* entries) {
        s_list_item_research* current = entries;
        s_list_item_research* end = &entries[8];

        do {
            if (current->current_app_index != 0) {
                return current;
            }
            current++;
        } while (current != end);

        return nullptr;
    }

    bool __cdecl Commit_Selected_Entry(
        s_player* player, const s_list_item_research* selected_entry) {
        if (player == nullptr || selected_entry == nullptr ||
            selected_entry->selected_app_index < 0 ||
            selected_entry->selected_app_index >= 4) {
            return false;
        }
        player->current_research_field =
            static_cast<int8_t>(selected_entry->tech_field_id);
        player->current_research_application = static_cast<int8_t>(
            selected_entry->app_ids[selected_entry->selected_app_index]);
        return true;
    }

} // namespace TECH