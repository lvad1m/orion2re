#pragma once

#include <cstdint>
#include <string>

#include "game/consts.h"
#include "game/advisor_race.h"
#include "game/world_view.h"

// An empire's view of the galaxy, gathered for a directive source and the turn journal, and
// formatted as a compact English summary for a language model.
//
// The view holds beliefs, not truth (docs/LocalLLM/mechanics.md 3.5.7): every fact about
// another empire carries its source, the stardate it was learned and a confidence. Stage 1
// fills facts only from honest sources (own records, diplomacy, own sensors); spy reports,
// rumours and disinformation come later through the same fields.
//
// Own data is complete. Other empires appear only after contact, their colonies only at stars
// this empire has visited, and their fleets only as this empire detects them; with our spies in
// an empire its colonies, fleet and technologies come from the spy report (FACT_SPY)
// (SHIPSTAK::Is_Ship_Detected_By, the rule of Remove_Non_Detected_Ships for any observer).
namespace advisor {

    inline constexpr int32_t VIEW_NAME_LENGTH = 21;

    enum e_fact_source : uint8_t {
        FACT_UNKNOWN = 0,
        FACT_OWN_RECORDS = 1,  // our own bookkeeping (losses, visited stars)
        FACT_DIPLOMACY = 2,    // what the diplomacy screen shows (relations, treaties)
        FACT_SENSORS = 3,      // seen this turn by our scanners
        FACT_BATTLE = 4,       // seen in combat (later)
        FACT_SPY = 5,          // spy report (later)
        FACT_RUMOR = 6,        // hearsay, possibly planted (later)
    };

    enum e_confidence : uint8_t {
        CONFIDENCE_NONE = 0,
        CONFIDENCE_LOW = 1,
        CONFIDENCE_MEDIUM = 2,
        CONFIDENCE_HIGH = 3,
    };

    struct s_fact {
        int32_t value = 0;
        uint8_t source = FACT_UNKNOWN;     // e_fact_source
        uint8_t confidence = CONFIDENCE_NONE;
        int32_t stardate = 0;              // when it was learned
    };

    struct s_view_self {
        uint8_t player = 0;
        char race_name[VIEW_NAME_LENGTH] = {};
        char leader_name[VIEW_NAME_LENGTH] = {};
        uint8_t objective = 0;
        uint8_t personality = 0;
        int32_t stardate = 0;
        int32_t treasury_bc = 0;
        int32_t income_bc = 0;            // per turn, may be negative
        int32_t industry = 0;
        int32_t research = 0;
        int32_t food_surplus = 0;         // may be negative (famine)
        int32_t population = 0;
        int32_t colonies = 0;
        int32_t ships = 0;
        int32_t fleet_strength = 0;
        int32_t combat_ships = 0;         // ships with a combat strength above zero
        int32_t command_points = 0;
        int32_t command_points_used = 0;
        int32_t stars_explored = 0;
        int32_t stars_total = 0;
        // Uncolonized regular planets at stars we have visited and within our extended ship
        // range: the targets the AI colonization code could send a colony ship to.
        int32_t free_planets_in_reach = 0;
        // Uncolonized asteroids and gas giants at visited stars within extended range: outpost sites.
        int32_t free_outpost_sites_in_reach = 0;
        int32_t outposts = 0;             // our colonies without population (included in `colonies`)
        int32_t techs_known = 0;          // researched technology applications
        s_race_leanings race;             // from our race's traits (advisor_race.h)
        // Colony stability (stability.h; 0 with the flag off): settled colonies below zero, and the lowest.
        int32_t unstable_colonies = 0;
        int32_t worst_stability = 0;
        // Leader loyalty (loyalty.h; 0 leaders with the flag off): our tracked leaders, average and lowest.
        int32_t loyal_leaders = 0;
        int32_t average_loyalty = 0;
        int32_t lowest_loyalty = 0;
    };

    struct s_view_contact {
        uint8_t player = 0;
        char race_name[VIEW_NAME_LENGTH] = {};
        char leader_name[VIEW_NAME_LENGTH] = {};
        uint8_t personality = 0;          // shown on the diplomacy screen
        s_fact relations;                 // -100..100
        s_fact treaty;                    // s_player::treaty value
        s_fact trade_treaty;              // 0/1
        s_fact research_treaty;           // 0/1
        s_fact known_colonies;            // at stars we have visited
        s_fact population;                // spies: exact; known colonies x our population per colony; else unknown
        s_fact visible_ships;             // detected this turn
        s_fact visible_fleet_strength;    // same measure as s_view_self::fleet_strength
        s_fact visible_combat_ships;      // detected ships with a combat strength above zero
        s_fact techs_known;               // researched applications; only from our spies there
        s_fact our_ship_losses;           // ships we lost to them, by size: a frigate 2, a destroyer 4, a cruiser 8
        s_fact their_ship_losses;         // ships they lost to us
        s_fact our_colony_losses;         // colonies we lost to them
        uint8_t our_spies = 0;            // our spies in their empire
        uint8_t at_war_with = 0;          // bit k: this empire is at war with player k (public)
        uint8_t allied_with = 0;          // bit k: this empire has an alliance with player k (public)
        uint8_t in_range = 0;             // 1: our ships reach their colonies (s_player::within_range)
        // Intel memory (advisor_intel.h): what we saw of their warships in battle, fading.
        uint16_t seen_warships = 0;
        uint8_t seen_threat = 0;          // e_seen_threat
        uint8_t seen_missile_screen = 0;  // 1: their ships screen missiles well
        // Military report (advisor_reports.h): the fighting power they claim near our colonies,
        // times the share of it we believe; source FACT_DIPLOMACY when they sent one this turn.
        s_fact reported_power;
        // Opinion modifiers (opinion.h): why we feel as we do about them, by opinion::e_reason;
        // all zero with the flag off.
        int8_t opinion[32] = {};
        // Rivalry (rivalry.h): 1 when we declared them our rival / they declared us theirs.
        uint8_t our_rival = 0;
        uint8_t their_rival = 0;
        // Defence pacts (pacts.h): 1 for a pact between us / our guarantee of them / theirs of us.
        uint8_t pact = 0;
        uint8_t we_guarantee = 0;
        uint8_t they_guarantee = 0;
        // Embargo (embargo.h): 1 when we hold one on them / they hold one on us.
        uint8_t our_embargo = 0;
        uint8_t their_embargo = 0;
        // Spy network (espionage.h): our network points in their empire.
        int16_t network_points = 0;
        // Neighbour model (beliefs.h): how likely we think it, in percent, that they will attack us,
        // keep their treaties, tell the truth; 0 with the model off.
        uint8_t belief_hostile = 0;
        uint8_t belief_faithful = 0;
        uint8_t belief_honest = 0;
        // Stains and titles (reputation.h): bit reputation::e_title for each title they hold.
        uint32_t titles = 0;
        // Vassals (vassals.h): 1 when they are our overlord / our vassal.
        uint8_t our_overlord = 0;
        uint8_t our_vassal = 0;
        // Covenants (covenants.h): 1 when we are bound to them by marriage; the empire a secret clause
        // we share with them is aimed at (-1 none) and its name.
        uint8_t married = 0;
        int8_t clause_against = -1;
        char clause_against_name[VIEW_NAME_LENGTH] = {};
        // Hostages and prisoners (hostages.h): how many leaders of ours they hold / of theirs we hold.
        uint8_t holds_ours = 0;
        uint8_t we_hold = 0;
    };

    // News (news.h; none with the flag off): the newest facts the empire may read and the last ranking.
    constexpr int32_t VIEW_NEWS_LINES = 8;
    constexpr int32_t VIEW_NEWS_LENGTH = 120;
    constexpr int32_t VIEW_RATINGS_LENGTH = 400;

    struct s_empire_view {
        s_view_self self;
        int32_t news_count = 0;
        char news_lines[VIEW_NEWS_LINES][VIEW_NEWS_LENGTH] = {};
        char ratings[VIEW_RATINGS_LENGTH] = {};
        int32_t contact_count = 0;
        s_view_contact contacts[MAX_PLAYERS];
    };

    // Fills `out` with what `player` knows. Returns false, leaving `out` cleared, when the
    // world is missing or the player is out of range or eliminated. Reads game state only.
    bool Build_Empire_View(const game::s_view* world, uint8_t player, s_empire_view* out);

    // A free world for `player`'s settling ships, the AI's colonization targets (aimove.cpp Get_Colonizable_Planets): an
    // uncolonized planet of the regular type, or with `outpost_sites` of the other types (asteroids, gas giants), at a star
    // the empire has visited, within its extended reach. The view counts them (free_planets_in_reach,
    // free_outpost_sites_in_reach); the mentat names the one nearest to an idle settling ship. Reads game state only.
    bool Free_World_In_Reach(const game::s_view* world, uint8_t player, int32_t planet, bool outpost_sites);

    // Replaces `out` with a short English summary (about 20-40 lines) in the format the
    // benchmark used: facts tagged "[source, stardate, confidence]".
    void Format_Empire_Summary(const s_empire_view* view, std::string* out);

    const char* Objective_Name(uint8_t objective);
    const char* Personality_Name(uint8_t personality);
    const char* Treaty_Name(int32_t treaty);
    const char* Fact_Source_Name(uint8_t source);
    const char* Confidence_Name(uint8_t confidence);

} // namespace advisor
