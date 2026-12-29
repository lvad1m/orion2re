#pragma once

#include <cstdint>

#include "game/battle_lessons.h"

// How much stronger a technology makes the warships an empire builds for the same money, and what that is worth beside the technologies of
// the economy (docs/LocalLLM/mentat.md 12.19).
//
// The computer's own designer draws the ship the empire would build today and the one it would build knowing the technology, smaller and
// cheaper weapons of the whole branch included. Both are weighed against today's ship, as if the enemy were an equal:
//
//   strength = sqrt(harm it does / harm it takes * hits it stands) / cost
//
// The root is Lanchester's square law: twice the ships do twice the harm and stand twice as long, so harm and hits count half of what
// numbers do. The harm is the damage of the weapons past the shield (battle_lessons.h), with the yield seen in battles, moved by what the
// technology changes in the beams' attack and defence and in the jammers. In the recorded battles a fleet of ships twice as strong by this
// sum wins as often as one of twice as many ships.
//
//   gives = (strength - 1) * warships * what a warship adds to the economy (fleet_worth.h) * horizon
//
// Twice that for a race that likes warships (race_taste::Warship_Share): it takes them where they are worth half of the best building.
//
// Nothing is drawn from game_random for good, and the player is put back as it was.
namespace arms_worth {
    // The ship a design makes of today's knowledge.
    struct s_craft {
        s_ship_design design = {};
        lessons::s_fighter_arms arms = {};
        int32_t shield = 0;
        int16_t attack = 0, defense = 0, evasion = 0;
        int32_t scanner = 0;  // what the shooter's scanners take off the jammers of the target
        double hits = 0;
    };

    // Times stronger for the same money the ship `then` is than the ship `now`, in a war of `player` with `rival`.
    double Ratio(const s_craft& then, const s_craft& now, int16_t player, int16_t rival);

    // Today's ship of an empire: made once, each technology is weighed against it.
    class s_yard {
    public:
        // `taste` false: the sums alone, without the race's liking for warships.
        explicit s_yard(int16_t player, bool taste = true);
        // Times stronger for the same money with `application` known, never less than 1.
        double Stronger(int16_t application) const;
        // What a fleet twice as strong gives over the horizon, in units of industry (building_worth.h).
        double Warship() const { return warship_; }

    private:
        int16_t player_;
        int16_t rival_;
        uint32_t seed_;
        double warship_;  // what a warship adds over the horizon, times the warships
        s_craft now_;
    };
} // namespace arms_worth
