#include "pch.h"

#include "game/advisor_apply.h"
#include "game/advisor_intel.h"
#include "game/battle_lessons.h"
#include "game/tactical_battles.h"
#include "game/techdata.h"

namespace test_aidesign {
    // What the faked intel memory reports; tests set and reset these.
    advisor::e_seen_threat seen_threat = advisor::SEEN_THREAT_NONE;
    bool avoid_missiles = false;
    // The battles of the past: whether the player's designs heed them, and whether they speak for beams or against.
    bool improved = false;
    bool beams_do_well = true;
} // namespace test_aidesign

namespace advisor {
    // The advisor is off in these tests: ships are designed against the original reference.
    int16_t Design_Reference_Enemy(uint8_t, int16_t fallback) {
        return fallback;
    }

    e_seen_threat Design_Seen_Threat(uint8_t, int16_t) {
        return test_aidesign::seen_threat;
    }

    bool Design_Avoid_Missiles(uint8_t, int16_t) {
        return test_aidesign::avoid_missiles;
    }

    const s_seen_ships& Seen_Ships(uint8_t, uint8_t) {
        static const s_seen_ships none;
        return none;
    }

    e_seen_threat Seen_Threat(const s_seen_ships&) {
        return test_aidesign::seen_threat;
    }
} // namespace advisor

namespace tacbattle {
    bool Improved(int16_t) {
        return test_aidesign::improved;
    }
} // namespace tacbattle

namespace lessons {
    s_power Power(const s_ship_design& design, int32_t, const s_fighter_arms&) {
        s_power power;
        for (const s_ship_weapons& mount : design.ship_weapon) {
            if (mount.type > 0 && mount.count > 0 && TECHDATA::weapons[mount.type].type == WEAPON_TYPE_BEAM) power.volley[BEAM] += mount.count;
        }
        return power;
    }

    int32_t Battle_Worth(const s_power& power, int32_t, int32_t) {
        return test_aidesign::beams_do_well == (power.volley[BEAM] > 0) ? 1000 : 10;
    }

    int32_t Seen_Shield(int32_t, int32_t) {
        return 0;
    }

    int32_t Rival(int32_t) {
        return -1;
    }
} // namespace lessons
