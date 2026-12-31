#include "pch.h"

#include "game/ai_prudence.h"
#include "game/colony_worth.h"
#include "game/defence_worth.h"
#include "game/fleet_worth.h"
#include "game/raid_worth.h"
#include "game/tax_worth.h"
#include "game/research_worth.h"
#include "game/troops_worth.h"

// The rules of prudence and those by worth switched off, for the tests that link a part of the computer without the rest of the game.
namespace prudence {
    bool Enabled(int16_t) { return false; }
    bool Provokes(int16_t, int16_t) { return false; }
    bool Fleet_Affordable(int16_t, int32_t, bool) { return true; }
    bool Can_Settle(int16_t, int32_t) { return false; }
    bool Settlers_Wanted(int16_t) { return false; }
    s_settling Instead_Of_Colony_Ship(int16_t, int32_t) { return {}; }
    std::vector<s_choice> Research_First(int16_t) { return {}; }
    std::vector<s_choice> Research_Order(int16_t) { return {}; }
    int32_t Research_Turns(int16_t, int32_t) { return 0; }
    bool Worth_Changing(int16_t, int32_t) { return false; }
} // namespace prudence

namespace colony_worth {
    bool Enabled(int16_t) { return false; }
    double Of_Planet(int16_t, int32_t) { return 0; }
    std::vector<s_order> Orders(int16_t, std::vector<int32_t>, bool, bool) { return {}; }
} // namespace colony_worth

namespace fleet_worth {
    bool Enabled(int16_t) { return false; }
    bool Before_Buildings(int16_t, s_colony*, int32_t, int32_t, race_taste::s_favourite*) { return false; }
} // namespace fleet_worth

namespace troops_worth {
    bool Enabled(int16_t) { return false; }
    std::vector<s_order> Orders(int16_t, std::vector<int32_t>, const std::vector<int32_t>&, bool) { return {}; }
    std::vector<s_errand> Errands(int16_t) { return {}; }
    bool At_War(int16_t) { return false; }
    int32_t Target_At(int16_t, int32_t, bool) { return -1; }
    s_landing Landing(int16_t, int32_t, int32_t, s_reserve*) { return {}; }
    e_siege Siege(int16_t, int16_t*, int32_t, int32_t) { return BOMBS; }
    bool Will_Win(int16_t*, int32_t, int32_t) { return false; }
    bool Worth_Landing(int16_t*, int32_t, int32_t) { return false; }
    bool Worth_Trying(int16_t*, int32_t, int32_t) { return false; }
    bool Stays(int16_t, int32_t) { return false; }
} // namespace troops_worth

namespace tax_worth {
    bool Covers(int16_t) { return false; }
} // namespace tax_worth

namespace raid_worth {
    bool Enabled(int16_t) { return false; }
    std::array<double, 4> Ship_Hits(int32_t) { return {}; }
    double Stay(int16_t, int32_t, double) { return 0; }
    double Go(int16_t, int32_t, double, int32_t, const war_odds::s_battle&, double, const troops_worth::s_landing&) { return 0; }
} // namespace raid_worth

namespace defence_worth {
    int16_t Sooner(s_colony*, int16_t, const uint16_t*, bool, race_taste::s_favourite*) { return BUILDING_NO_BUILDING; }
} // namespace defence_worth

namespace research_worth {
    bool Enabled(int16_t) { return false; }
    int16_t Instead_Of(int16_t, int16_t drawn) { return drawn; }
} // namespace research_worth
