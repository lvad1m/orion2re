#include "pch.h"

#include "game/research_worth.h"

#include <algorithm>

#include "game/advisor.h"
#include "game/building_worth.h"

namespace research_worth {
    namespace {
        constexpr int32_t OFFERED = 2;  // s_player::tech_fields: on the science screen now

        // The building of the economy the application makes known, BUILDING_NO_BUILDING: none.
        int16_t Building_Of_(int16_t application) {
            for (int16_t building = BUILDING_NO_BUILDING + 1; building < BUILDING_COUNT; ++building) {
                if (TECHDATA::buildings[building].tech_app == static_cast<uint16_t>(application) && building_worth::Of_Economy(building)) return building;
            }
            return BUILDING_NO_BUILDING;
        }

        // The basic fields come first, by the original's own order: until they are known nothing else is on offer to a computer.
        bool Basics_Known_(const s_player& me) {
            for (const int16_t field : {TECH_FIELD_CHEMISTRY, TECH_FIELD_COLD_FUSION, TECH_FIELD_ELECTRONICS, TECH_FIELD_ENGINEERING,
                     TECH_FIELD_NUCLEAR_FISSION, TECH_FIELD_PHYSICS}) {
                if (me.tech_fields[field] != 3) return false;
            }
            return true;
        }
    } // namespace

    bool Enabled(int16_t player) { return building_worth::Seated(player, advisor::rules_research_worth, advisor::worth_scope); }

    double Of_Application(int16_t player, int16_t application) {
        if (application <= 0 || application >= TECH_APP_BIOLOGY) return 0;
        return building_worth::Of_Technology(player, application, Building_Of_(application));
    }

    namespace {
        // The dice name it for the economy: a building of the economy, whatever it would add now, or anything else that adds to it.
        bool Economy_(int16_t player, int16_t application) {
            if (application <= 0 || application >= TECH_APP_BIOLOGY) return false;
            return Building_Of_(application) != BUILDING_NO_BUILDING || Of_Application(player, application) > 0;
        }
    } // namespace

    std::vector<s_field> Fields(int16_t player) {
        std::vector<s_field> fields;
        const s_player& me = MOX::player[player];
        if (!Basics_Known_(me)) return fields;
        const bool all = me.traits[TRAIT_CREATIVE] == 1;
        for (int16_t field = 1; field < TECH_FIELD_BIOLOGY; ++field) {
            if (me.tech_fields[field] != OFFERED) continue;
            s_field found;
            found.field = field;
            double most = 0;
            for (const int16_t application : TECHDATA::technology_fields[field].tech) {
                if (application <= 0 || application >= TECH_APP_COUNT || me.tech_applications[application] != TECH_RESEARCH_STATUS_AVAILABLE) continue;
                if (MOX::settings.strategic_combat_flag != 0 && TECHDATA::technology_applications[application].in_strategic == 0) continue;
                const double gives = Of_Application(player, application);
                if (gives <= 0) continue;
                found.gives = all ? found.gives + gives : std::max(found.gives, gives);
                if (gives > most) {
                    most = gives;
                    found.application = application;
                }
            }
            if (found.application == 0) continue;
            found.turns = prudence::Research_Turns(player, field);
            if (found.turns < 0) continue;
            found.turns = std::max(1, found.turns);
            found.worth = found.gives * building_worth::Discount(found.turns) / found.turns;
            fields.push_back(found);
        }
        std::stable_sort(fields.begin(), fields.end(), [](const s_field& a, const s_field& b) { return a.worth > b.worth; });
        return fields;
    }

    int16_t Instead_Of(int16_t player, int16_t drawn) {
        if (!Economy_(player, drawn)) return drawn;
        const std::vector<s_field> fields = Fields(player);
        if (fields.empty()) return drawn;
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "research: stardate %d, player %d, drawn %d, taken %d, field %d, gives %.0f, turns %d", (int)MOX::stardate,
            (int)player, (int)drawn, (int)fields[0].application, (int)fields[0].field, fields[0].gives, (int)fields[0].turns);
        return fields[0].application;
    }

    void Arrange(int16_t player, const std::vector<newtech::s_tech_choice>& choices, std::vector<prudence::s_choice>* order) {
        const std::vector<s_field> fields = Fields(player);
        std::vector<newtech::s_tech_choice> economy, others;
        for (const newtech::s_tech_choice& choice : choices) (Economy_(player, choice.application) ? economy : others).push_back(choice);

        std::vector<prudence::s_choice> arranged;
        const auto open = [&arranged](int16_t field) {
            return std::none_of(arranged.begin(), arranged.end(), [field](const prudence::s_choice& c) { return c.field == field; });
        };
        for (const prudence::s_choice& choice : *order) {
            if (choice.need != prudence::NEED_NONE) arranged.push_back(choice);
        }
        for (;;) {
            const auto best = std::find_if(fields.begin(), fields.end(), [&open](const s_field& f) { return open(f.field); });
            const auto other = std::find_if(others.begin(), others.end(), [&open](const newtech::s_tech_choice& c) { return open(c.field); });
            uint64_t weight = 0;
            for (const newtech::s_tech_choice& choice : economy) weight += open(choice.field) ? choice.weight : 0;
            if (best != fields.end() && (other == others.end() || weight >= other->weight)) {
                arranged.push_back({best->application, best->field, prudence::NEED_NONE});
            } else if (other != others.end()) {
                arranged.push_back({other->application, other->field, prudence::NEED_NONE});
            } else {
                break;
            }
        }
        for (const prudence::s_choice& choice : *order) {  // the economy's fields that would add nothing now
            if (open(choice.field)) arranged.push_back(choice);
        }
        *order = std::move(arranged);
    }
} // namespace research_worth
