#pragma once

#include "game/mentat.h"

#include <cstdint>
#include <vector>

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

} // namespace mentat
