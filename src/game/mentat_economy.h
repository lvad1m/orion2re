#pragma once

#include "game/mentat.h"

#include <cstdint>
#include <vector>

struct s_player;

namespace mentat {

    // M4 (docs/LocalLLM/mentat.md): the economy advice of the human's own colonies and research. Read-only: it reads the
    // fields the colony and science screens show (production, maintenance, imports, morale, pollution, the build queue,
    // the research state) and calls only COLCALC::Colony_Can_Build_Product, Colony_Product_Cost and
    // Colony_Cost_To_Buy_Given_Product (tables and the colony's own fields: no cache, no queue, no draw). The classic
    // calculations that rebuild colony numbers (Recalculate_Colony, Update_Player_Stats, the build-array builders) are never
    // called. Appends to `out`; Build_Advice ranks and cuts the list.
    // `free_planets` and `free_sites`: the explored planets and outpost sites in the human's reach (from the empire view);
    // `research_focus`: the advisor's directive focus (advisor::RESEARCH_*), or -1 when the advisor gave no directive.
    void Economy_Advice(int16_t player, int32_t free_planets, int32_t free_sites, int32_t research_focus, std::vector<s_advice>* out);

    // The kinds of building the empire needs now and knows none of (M4's research rule, in its order): food when a colony
    // starves or the empire runs short, morale when a colony's morale is low, production when a colony has the industry for
    // one. Read-only, over the same stored fields as Economy_Advice.
    struct s_building_need {
        const char* why = nullptr;       // mentat.advice_why.economy.<why>: research_need_food / _morale / _production
        std::vector<int16_t> buildings;  // the buildings that would answer it, in the list's order
    };
    std::vector<s_building_need> Building_Needs(int16_t player);

    // The field the science screen offers now on the way to `field` (TECH::Init_Entry_Data's rule: in the field's group,
    // the first field in progress, status 2, at or before it in the chain): `field` itself when it is offered, an earlier
    // one of its group when the way goes through it; -1 when the way has no such field (researched, or out of the chains).
    // The current field counts (the caller compares it with s_player::current_research_field). Reads the tables only.
    int32_t Research_Path_Field(const s_player& me, int32_t field);

} // namespace mentat
