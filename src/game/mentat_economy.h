#pragma once

#include "game/ai_prudence.h"
#include "game/mentat.h"

#include <cstdint>
#include <vector>

struct s_player;
namespace mentat {
    struct s_computer_turn;  // mentat_computer.h
}

namespace mentat {

    // The settling ships and the scouts of the computer's turn, in words. `free_planets` and `free_sites`: the explored planets and outpost
    // sites in the human's reach (from the empire view). Appends to `out`; Build_Advice ranks and cuts the list.
    void Economy_Advice(int16_t player, int32_t free_planets, int32_t free_sites, const s_computer_turn& turn, std::vector<s_advice>* out);

    // The figures of the computer's rules (ai_prudence.h), for the reasons the lines give.
    using prudence::At_War;
    using prudence::At_War_With;
    using prudence::Boxed_In;
    using prudence::BANKRUPTCY_TURNS;
    using prudence::COMMAND_POINT_BC;
    using prudence::Fleet_Affordable;
    using prudence::In_Peace;
    using prudence::Planets_Covered;
    using prudence::Queue_Turns;
    using prudence::Queued_Ship;
    using prudence::Running_Costs;
    using prudence::Settler_Ships;
    using prudence::Trade_Income;
    using prudence::True_Income;
    using prudence::Warships_Near_Colonies;
    constexpr int32_t SHIP_TURNS = prudence::LONG_TURNS;
    // The name of what a queue holds or a build list offers, as the colony screen shows it (the game's own Option_String is not called:
    // it reads the colony screen's handle and waits for a key on an unknown product).
    std::string Product_Name(int16_t player, int16_t product);

    // The diplomacy screen offers a treaty between the two: a repulsive race, yours or theirs, has only war, peace and
    // surrender there (dip_scrn_main.cpp, Get_Main_Repulsive_Diplomacy_Choices).
    bool Treaties_Possible(int16_t player, int32_t other);

    // The turns until `other`'s ambassador hears yours, 0 when it does now: DIP_SCRN::Diplomacy_Screen turns yours away while the
    // worst modifier between you is AUDIENCE_CLOSED or lower (a declared war sets -200), and each comes back by ten a turn. In a
    // network game the screen always opens.
    constexpr int32_t AUDIENCE_CLOSED = -100;
    constexpr int32_t MODIFIER_STEP = 10;
    int32_t Audience_Turns(int16_t player, int32_t other);

    // The armed combat ship made for the queue item `item` (Queued_Ship); nullptr when the item is no such ship.
    const s_ship_data* Queued_Warship(int16_t item);

    // The colony's population limit as the game shows it (COLCALC::Planet_Max_Population_For_Player; reads only).
    // s_colony::max_population is not kept by the engine (the playtest of 07.12.2026: "full (3 of 0)").
    int32_t Colony_Max_Population(const s_colony& colony);

} // namespace mentat
