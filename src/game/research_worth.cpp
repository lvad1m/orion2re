#include "pch.h"

#include "game/decision_log.h"
#include "game/research_worth.h"

#include <algorithm>

#include "game/advisor.h"
#include "game/arms_worth.h"
#include "game/building_worth.h"
#include "game/fleet_worth.h"
#include "game/race_taste.h"
#include "game/tax_worth.h"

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

        // The form of government the application brings at once (COLCALC::Player_Gets_Tech_App), -1: none.
        int32_t Government_Of_(int16_t application) {
            switch (application) {
                case TECH_APP_CONFEDERATION: return GOVERNMENT_CONFEDERATION;
                case TECH_APP_FEDERATION: return GOVERNMENT_FEDERATION;
                case TECH_APP_GALACTIC_UNIFICATION: return GOVERNMENT_GALACTIC_UNIFICATION;
                case TECH_APP_IMPERIUM: return GOVERNMENT_IMPERIUM;
                default: return -1;
            }
        }

        // Communications give points to every station (colcalc_main.cpp), the best of them alone counting. A point is worth what it saves, as with
        // a Star Base (defence_worth.cpp): with the fleet at its limit, the upkeep of the ships over it or of the next one.
        double Command_(int16_t player, int16_t application) {
            const s_player& me = MOX::player[player];
            const std::pair<int16_t, int32_t> kinds[] = {{TECH_APP_TACHYON_COMMUNICATIONS, COLCALC::command_points.tachyon_communications},
                {TECH_APP_SUB_SPACE_COMMUNICATIONS, COLCALC::command_points.sub_space_communications},
                {TECH_APP_HYPERSPACE_COMMUNICATIONS, COLCALC::command_points.hyperspace_communications}};
            int32_t now = 0, then = -1;
            for (const auto& [kind, points] : kinds) {
                if (kind == application) then = points;
                else if (me.tech_applications[kind] == TECH_RESEARCH_STATUS_RESEARCHED) now = points;
            }
            if (then <= now) return 0;
            int32_t stations = 0;
            for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                const s_colony& colony = MOX::colony[i];
                if (colony.owner != player || colony.outpost_flag != 0) continue;
                stations += colony.buildings[BUILDING_STAR_BASE] != 0 || colony.buildings[BUILDING_BATTLESTATION] != 0 || colony.buildings[BUILDING_STAR_FORTRESS] != 0;
            }
            int32_t more = (then - now) * stations;
            if (me.traits[TRAIT_CURRENT_GOVERNMENT] == GOVERNMENT_IMPERIUM) more += more / 2;
            const int32_t over = fleet_worth::Command_Used(player) - me.command_points + 1;
            return std::clamp(over, 0, more) * prudence::COMMAND_POINT_BC * tax_worth::Price(player) * advisor::building_horizon;
        }
    } // namespace

    bool Enabled(int16_t player) { return building_worth::Seated(player, advisor::rules_research_worth, advisor::worth_scope); }
    bool One_Scale(int16_t player) { return Enabled(player) && building_worth::Seated(player, advisor::rules_arms_worth, advisor::arms_worth_scope); }

    double Of_Application(int16_t player, int16_t application) {
        if (application <= 0 || application >= TECH_APP_BIOLOGY) return 0;
        if (!One_Scale(player)) return building_worth::Of_Technology(player, application, Building_Of_(application));
        return building_worth::Of_Technology(player, application, Building_Of_(application), Government_Of_(application)) + Command_(player, application);
    }

    namespace {
        // The dice name it for the economy: a building of the economy, whatever it would add now, or anything else that adds to it.
        bool Economy_(int16_t player, int16_t application) {
            if (application <= 0 || application >= TECH_APP_BIOLOGY) return false;
            return Building_Of_(application) != BUILDING_NO_BUILDING || Of_Application(player, application) > 0;
        }

        bool Open_(const s_player& me, int16_t application) {
            if (application <= 0 || application >= TECH_APP_BIOLOGY || me.tech_applications[application] != TECH_RESEARCH_STATUS_AVAILABLE) return false;
            return MOX::settings.strategic_combat_flag == 0 || TECHDATA::technology_applications[application].in_strategic != 0;
        }

        // What a field gives: its most useful application, or all of them to a creative race. `only`: that application, whatever the others.
        struct s_gain {
            int16_t application = 0;
            double gives = 0, arms = 0, stronger = 1;
        };
        s_gain Gain_(int16_t player, const arms_worth::s_yard& yard, int16_t field, int16_t only) {
            const s_player& me = MOX::player[player];
            const bool all = me.traits[TRAIT_CREATIVE] == 1;
            s_gain gain;
            double most = 0;
            for (const int16_t application : TECHDATA::technology_fields[field].tech) {
                if (!Open_(me, application) || (!all && only > 0 && application != only)) continue;
                const double economy = Of_Application(player, application), stronger = yard.Stronger(application), arms = (stronger - 1) * yard.Warship();
                const double gives = economy + arms;
                if (gives <= 0) continue;
                gain.gives = all ? gain.gives + gives : std::max(gain.gives, gives);
                gain.arms = all ? gain.arms + arms : gives > most ? arms : gain.arms;
                if (gives <= most) continue;
                most = gives;
                gain.application = application;
                gain.stronger = stronger;
            }
            return gain;
        }

        // The field `offered` by the best beginning of its branch. `only`: with that application taken in it.
        s_field Branch_(int16_t player, const arms_worth::s_yard& yard, int16_t offered, int16_t only) {
            s_field found;
            found.field = offered;
            double sum = 0, most = 0;
            int32_t turns = 0, top_turns = 0;
            int16_t top = 0;
            for (int16_t field = offered; field > 0 && field < TECH_FIELD_BIOLOGY; field = TECHDATA::technology_fields[field].next_field_id) {
                const int32_t needs = prudence::Research_Turns(player, field);
                if (needs < 0) break;
                turns += std::max(1, needs);
                const s_gain gain = Gain_(player, yard, field, field == offered ? only : 0);
                const double then = gain.gives * building_worth::Discount(turns);
                sum += then;
                if (field == offered) {
                    found.application = gain.application;
                    found.turns = turns;
                    found.gives = gain.gives;
                    found.arms = gain.arms;
                    found.stronger = static_cast<int32_t>((gain.stronger - 1) * 100 + 0.5);
                }
                if (then > most) {
                    most = then;
                    top = field == offered ? 0 : gain.application;
                    top_turns = field == offered ? 0 : turns;
                }
                if (sum / turns > found.worth) {
                    found.worth = sum / turns;
                    found.leads = top;
                    found.leads_turns = top_turns;
                }
                if (turns >= advisor::building_horizon) break;
            }
            return found;
        }

        std::vector<s_field> Branches_(int16_t player, const arms_worth::s_yard& yard) {
            std::vector<s_field> fields;
            const s_player& me = MOX::player[player];
            for (int16_t field = 1; field < TECH_FIELD_BIOLOGY; ++field) {
                if (me.tech_fields[field] != OFFERED) continue;
                const s_field found = Branch_(player, yard, field, 0);
                if (found.worth > 0) fields.push_back(found);
            }
            if (std::any_of(fields.begin(), fields.end(), [](const s_field& f) { return f.application == 0; })) {
                const std::vector<newtech::s_tech_choice> liked = newtech::Tech_Choices(player);
                for (s_field& f : fields) {
                    if (f.application != 0) continue;
                    const auto choice = std::find_if(liked.begin(), liked.end(), [&f](const newtech::s_tech_choice& c) { return c.field == f.field; });
                    if (choice != liked.end()) {
                        f.application = choice->application;
                        continue;
                    }
                    for (const int16_t application : TECHDATA::technology_fields[f.field].tech) {
                        if (f.application == 0 && Open_(me, application)) f.application = application;
                    }
                }
                std::erase_if(fields, [](const s_field& f) { return f.application == 0; });
            }
            std::stable_sort(fields.begin(), fields.end(), [](const s_field& a, const s_field& b) { return a.worth > b.worth; });
            return fields;
        }
    } // namespace

    std::vector<s_field> Fields(int16_t player) {
        std::vector<s_field> fields;
        const s_player& me = MOX::player[player];
        if (!Basics_Known_(me)) return fields;
        if (One_Scale(player)) return Branches_(player, arms_worth::s_yard(player));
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

    s_sums By_Sums(int16_t player) {
        s_sums sums;
        if (!One_Scale(player) || !Basics_Known_(MOX::player[player]) || race_taste::Warship_Share(player) >= 1) return sums;
        const std::vector<s_field> liked = Fields(player), plain = Branches_(player, arms_worth::s_yard(player, false));
        if (liked.empty() || plain.empty() || liked[0].field == plain[0].field) return sums;
        const auto same = std::find_if(plain.begin(), plain.end(), [&liked](const s_field& f) { return f.field == liked[0].field; });
        if (same == plain.end()) return sums;
        sums = {plain[0].field, plain[0].application, static_cast<int32_t>(100 * (plain[0].worth / same->worth - 1) + 0.5)};
        return sums.percent > 0 ? sums : s_sums{};
    }

    int16_t Instead_Of(int16_t player, int16_t drawn) {
        if (One_Scale(player)) {
            if (!Basics_Known_(MOX::player[player])) return drawn;
            const arms_worth::s_yard yard(player);
            const std::vector<s_field> fields = Branches_(player, yard);
            if (fields.empty()) return drawn;
            const bool open = drawn > 0 && drawn < TECH_APP_BIOLOGY;
            const double worth = open ? Branch_(player, yard, TECHDATA::technology_applications[drawn].tech_field_id, drawn).worth : 0;
            const int16_t taken = worth >= DRAWN * fields[0].worth ? drawn : fields[0].application;
            if (decision_log::Listens()) {
                std::string best;
                for (size_t k = 0; k < std::min<size_t>(3, fields.size()); ++k) {
                    best += decision_log::Print("%sfield %d application %d worth %.2f a turn (colonies %.0f, warships %.0f, %d turns)", k ? "; " : "", (int)fields[k].field,
                        (int)fields[k].application, fields[k].worth, fields[k].gives, fields[k].arms, (int)fields[k].turns);
                }
                decision_log::Why(player, decision_log::RESEARCH, 0, best + decision_log::Print("; the dice drew %d, worth %.2f", (int)drawn, worth));
            }
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "research: stardate %d, player %d, drawn %d, taken %d, field %d, gives %.0f, turns %d, arms %.0f, leads %d, worth %.2f, drawn worth %.2f",
                (int)MOX::stardate, (int)player, (int)drawn, (int)taken, (int)fields[0].field, fields[0].gives, (int)fields[0].turns, fields[0].arms, (int)fields[0].leads, fields[0].worth, worth);
            return taken;
        }
        if (!Economy_(player, drawn)) return drawn;
        const std::vector<s_field> fields = Fields(player);
        if (fields.empty()) return drawn;
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "research: stardate %d, player %d, drawn %d, taken %d, field %d, gives %.0f, turns %d", (int)MOX::stardate,
            (int)player, (int)drawn, (int)fields[0].application, (int)fields[0].field, fields[0].gives, (int)fields[0].turns);
        decision_log::Why(player, decision_log::RESEARCH, 0, decision_log::Print("field %d gives the economy most, %.0f in %d turns; the dice drew %d", (int)fields[0].field,
            fields[0].gives, (int)fields[0].turns, (int)drawn));
        return fields[0].application;
    }

    void Arrange(int16_t player, const std::vector<newtech::s_tech_choice>& choices, std::vector<prudence::s_choice>* order) {
        const std::vector<s_field> fields = Fields(player);
        if (One_Scale(player)) {
            std::vector<prudence::s_choice> best;
            const auto open = [&best](int16_t field) { return std::none_of(best.begin(), best.end(), [field](const prudence::s_choice& c) { return c.field == field; }); };
            for (const prudence::s_choice& choice : *order) {
                if (choice.need != prudence::NEED_NONE) best.push_back(choice);
            }
            for (const s_field& f : fields) {
                if (open(f.field)) best.push_back({f.application, f.field, prudence::NEED_NONE});
            }
            for (const prudence::s_choice& choice : *order) {
                if (open(choice.field)) best.push_back(choice);
            }
            *order = std::move(best);
            return;
        }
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
