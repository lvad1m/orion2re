#include "pch.h"

#include "game/race_habit.h"

#include <algorithm>

#include "game/advisor.h"
#include "game/ai_prudence.h"
#include "game/building_worth.h"
#include "game/diplomac.h"
#include "game/race_taste.h"
#include "game/war_odds.h"

namespace race_habit {
    namespace {
        constexpr int16_t HATRED = -24;      // the deepest dislike of the game's table
        constexpr int16_t COLONY_LOST = 10;  // what a lost colony adds to colony_war_losses (invasion.cpp, bomb.cpp)
        constexpr int8_t AT_WAR = 4;         // and above

        bool Rule_On_() { return advisor::enabled && advisor::rules_race_habits; }

        bool Is_(int16_t player, uint8_t race) { return Enabled(player) && MOX::player[player].race == race; }

        bool Quiet_(int16_t player, int16_t other, int32_t turns) {
            return static_cast<uint8_t>(MOX::player[player].time_since_last_attack[other]) >= turns;
        }

        // The fleets of today: what was lost is lost, and the fleet after the losses says it already (prudence::Losing counts the losses of the war as
        // well, and there the first ship lost to a star base is enough: half of the wars fought on would end by that).
        bool Outgunned_(int16_t player, int16_t enemy) {
            return 2 * static_cast<int64_t>(MOX::player[enemy].total_ship_strength[player]) > 3 * static_cast<int64_t>(MOX::player[player].total_ship_strength[enemy]);
        }

        bool Beaten_(int16_t player) {
            int32_t settled = 0;
            for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) settled += MOX::colony[i].owner == player && MOX::colony[i].outpost_flag == 0;
            return settled <= LEFT_ALONE;
        }

        bool Has_Prize_(int16_t player, int16_t enemy) { return MOX::player[enemy].colony_war_losses[player] >= COLONY_LOST; }
    } // namespace

    int16_t broker = -1;
    bool paid = false;

    s_cause::s_cause(int16_t mediator, bool hired) {
        broker = mediator;
        paid = hired;
    }

    s_cause::~s_cause() {
        broker = -1;
        paid = false;
    }

    bool Enabled(int16_t player) {
        return prudence::seated != player && building_worth::Seated(player, advisor::rules_race_habits, 0) &&
            MOX::player[player].objectives != PLAYER_OBJECTIVE_HUMAN;
    }

    bool Old_Foes(int16_t player, int16_t other) {
        if (player < 0 || player >= MAX_PLAYERS || other < 0 || other >= MAX_PLAYERS || player == other) return false;
        if (!(prudence::seated == player ? Rule_On_() : Enabled(player))) return false;
        const uint8_t mine = MOX::player[player].race;
        const uint8_t theirs = MOX::player[other].race;
        return mine < diplomac::STARTING_RELATIONS_RACE_COUNT && theirs < diplomac::STARTING_RELATIONS_RACE_COUNT &&
            diplomac::starting_relations[mine][theirs] <= HATRED;
    }

    e_stand Fights_On(int16_t player, int16_t enemy) {
        if (!Enabled(player) || enemy < 0 || enemy >= MAX_PLAYERS || MOX::player[player].treaty[enemy] < AT_WAR) return STAND_NONE;
        if (Outgunned_(player, enemy) || (Quiet_(player, enemy, DEAD_WAR) && Quiet_(enemy, player, DEAD_WAR))) return STAND_NONE;
        const uint8_t race = MOX::player[player].race;
        if (race == STOCK_RACE_KLACKON) return war_odds::War_Worth(player, enemy) > 0 ? STAND_FINISH : STAND_NONE;
        if (Beaten_(enemy)) return STAND_NONE;
        if (race == STOCK_RACE_SILICOID) return STAND_STUBBORN;
        if (race == STOCK_RACE_BULRATHI) return Has_Prize_(player, enemy) ? STAND_NONE : STAND_PRIZE;
        if (race != STOCK_RACE_MEKLAR) return STAND_NONE;
        return war_odds::War_Worth(player, enemy) > 0 ? STAND_PAYS : STAND_NONE;
    }

    const char* Name(e_stand stand) {
        constexpr const char* NAMES[STAND_COUNT] = {"", "pays", "prize", "stubborn", "finish"};
        return stand < STAND_COUNT ? NAMES[stand] : "";
    }

    bool Spares_Beaten(e_stand stand) { return stand != STAND_FINISH; }

    bool Has_Enough(int16_t player, int16_t enemy) {
        if (!Quiet_(player, enemy, diplomac::PEACE_QUIET_TURNS)) return false;
        return (Is_(player, STOCK_RACE_BULRATHI) && Has_Prize_(player, enemy)) ||
            (Is_(player, STOCK_RACE_MEKLAR) && war_odds::War_Worth(player, enemy) <= 0);
    }

    void Log_Peace(int16_t player, int16_t enemy) {
        if (!Enabled(player)) return;
        const s_player& me = MOX::player[player];
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "habit: stardate %d, player %d (race %d) lets go of its war with player %d: strength %d vs %d, quiet %d and %d, worth %d, taken %d",
            static_cast<int>(MOX::stardate), static_cast<int>(player), static_cast<int>(me.race), static_cast<int>(enemy),
            static_cast<int>(me.total_ship_strength[enemy]), static_cast<int>(MOX::player[enemy].total_ship_strength[player]),
            static_cast<int>(static_cast<uint8_t>(me.time_since_last_attack[enemy])),
            static_cast<int>(static_cast<uint8_t>(MOX::player[enemy].time_since_last_attack[player])),
            static_cast<int>(war_odds::War_Worth(player, enemy)), static_cast<int>(MOX::player[enemy].colony_war_losses[player]));
    }

    bool Always_Frames(int16_t player) { return Is_(player, STOCK_RACE_DARLOK); }

    bool Never_Fooled(int16_t player) {
        return Rule_On_() && player >= 0 && player < MAX_PLAYERS && MOX::player[player].traits[TRAIT_TELEPATHIC] != 0;
    }

    bool Names_Odds(int16_t player) { return Is_(player, STOCK_RACE_MEKLAR) && war_odds::Wars_By_Worth(player); }

    bool Mediates(int16_t player) { return Is_(player, STOCK_RACE_TRILARIAN); }

    bool Hires(int16_t player) { return Is_(player, STOCK_RACE_GNOLAM); }

    int32_t Envy(int16_t player, int16_t other) {
        constexpr int32_t MOST_PEOPLE = 256;  // the graph's numbers are bytes
        return war_odds::Graph(other).people + (Old_Foes(player, other) ? MOST_PEOPLE : 0);
    }

    bool Tells_Peace() { return Rule_On_(); }

    int16_t War_Motive(int16_t declarer, int16_t target) {
        static_assert(race_taste::FOE_COUNT <= ODDS_UNIT);
        if (paid && Rule_On_()) {
            paid = false;  // the wars it draws the allies into are their own
            return race_taste::FOE_PAID;
        }
        const race_taste::e_foe motive = race_taste::Motive(declarer, target);
        if (motive != race_taste::FOE_ANY || !Names_Odds(declarer)) return motive;
        const war_odds::s_war odds = war_odds::War_Percent(war_odds::Graph(declarer), war_odds::Graph(target), war_odds::Refitted(declarer));
        return static_cast<int16_t>(race_taste::FOE_SUREST + ODDS_UNIT * odds.gain);
    }
} // namespace race_habit
