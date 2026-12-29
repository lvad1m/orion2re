#include "pch.h"

#include "doctest/doctest.h"
#include "../fixtures/game_state.h"
#include "game/advisor.h"
#include "game/ai_prudence.h"
#include "game/dice.h"
#include "game/diplomac.h"
#include "game/diplodef.h"
#include "game/espionage.h"
#include "game/intrigue.h"
#include "game/news.h"
#include "game/npcdiplo.h"
#include "game/opinion.h"
#include "game/orders.h"
#include "game/overtures.h"
#include "game/race_habit.h"
#include "game/race_taste.h"
#include "game/spy.h"
#include "game/spy_ops.h"
#include "game/war_odds.h"

#include <algorithm>
#include <iterator>

namespace {
    struct s_habit_scope {
        test::s_saved_value<bool> advised{advisor::enabled}, habits{advisor::rules_race_habits}, tastes{advisor::rules_race_taste};
        test::s_saved_value<bool> wars{advisor::rules_war_worth}, age{advisor::rules_war_age}, prudent{advisor::rules_prudence};
        test::s_saved_value<bool> proxies{intrigue::proxy_wars}, letters{intrigue::forged_letters}, network{espionage::network};
        test::s_saved_value<bool> overture{overtures::enabled}, opinions{opinion::enabled}, told{news::enabled}, acts{orders::enabled};
        test::s_saved_value<int32_t> operations{spy_ops::operations};
        test::s_saved_value<uint8_t> roll_kind{dice::roll_kind};
        test::s_saved_value<decltype(MOX::stardate)> date{MOX::stardate};
        test::s_saved_value<int16_t> council{diplodef::COUNCIL_FLAG};
        s_habit_scope() {
            Clear_();
            advisor::enabled = advisor::rules_race_habits = advisor::rules_race_taste = advisor::rules_war_worth = advisor::rules_war_age = true;
            advisor::rules_prudence = opinion::enabled = news::enabled = true;
            overtures::enabled = intrigue::proxy_wars = intrigue::forged_letters = espionage::network = false;
            dice::roll_kind = dice::ROLL_TWO_D10;
            diplodef::COUNCIL_FLAG = 0;
        }
        ~s_habit_scope() { Clear_(); }
        static void Clear_() {
            opinion::Clear();
            news::Clear();
            overtures::Clear();
            intrigue::Clear();
            espionage::Clear();
        }
    };

    // Five computer empires that know each other, of no race with a habit, at peace, with three settled colonies each; player 0 is the human.
    void Setup_(test::s_game_state* state) {
        MOX::NUM_PLAYERS = 5;
        MOX::NUM_COLONIES = 15;
        for (int i = 0; i < 15; ++i) state->colonies[i].owner = static_cast<int8_t>(i / 3);
        MOX::NUM_SHIPS = 0;
        MOX::stardate = 35151;
        for (int i = 0; i < 5; ++i) {
            s_player& p = state->players[i];
            p.objectives = i == 0 ? PLAYER_OBJECTIVE_HUMAN : PLAYER_OBJECTIVE_MILITARIST;
            p.race = STOCK_RACE_HUMAN;
            p.total_pop = 100;
            for (int j = 0; j < 5; ++j) {
                p.contact[j] = i == j ? 0 : 1;
                p.within_range[j] = 1;
                p.total_ship_strength[j] = 100;
            }
        }
    }

    void Graph_(test::s_game_state* state, int p, int32_t fleet, int32_t technology, int32_t people) {
        s_player& player = state->players[p];
        std::fill_n(player.fleet_history, std::size(player.fleet_history), static_cast<int8_t>(fleet));
        std::fill_n(player.tech_history, std::size(player.tech_history), static_cast<int8_t>(technology));
        std::fill_n(player.population_history, std::size(player.population_history), static_cast<int8_t>(people));
    }

    // At war, the last attack of either side `turns` ago.
    void War_(test::s_game_state* state, int a, int b, int turns) {
        for (const auto& [x, y] : {std::pair{a, b}, std::pair{b, a}}) {
            state->players[x].treaty[y] = 4;
            state->players[x].time_since_last_attack[y] = static_cast<uint8_t>(turns);
            state->players[x].colony_war_losses[y] = 0;
            state->players[x].ship_war_losses[y] = 0;
        }
    }
} // namespace

DOCTEST_TEST_SUITE("race habits") {

DOCTEST_TEST_CASE("what keeps a race in a war, and what ends it") {
    s_habit_scope scope;
    test::s_game_state state;
    Setup_(&state);
    using namespace race_habit;
    s_player& me = state.players[1];
    Graph_(&state, 1, 120, 60, 60);
    Graph_(&state, 2, 20, 30, 30);
    War_(&state, 1, 2, 12);
    DOCTEST_CHECK(Fights_On(1, 2) == STAND_NONE);  // Humans have no such habit
    me.race = STOCK_RACE_KLACKON;
    DOCTEST_REQUIRE(war_odds::War_Worth(1, 2) > 0);
    DOCTEST_CHECK(Fights_On(1, 2) == STAND_FINISH);
    DOCTEST_CHECK(Fights_On(1, 3) == STAND_NONE);  // no war there
    advisor::rules_race_habits = false;
    DOCTEST_CHECK(Fights_On(1, 2) == STAND_NONE);
    advisor::rules_race_habits = true;
    me.objectives = PLAYER_OBJECTIVE_HUMAN;
    DOCTEST_CHECK(Fights_On(1, 2) == STAND_NONE);  // a human decides alone
    me.objectives = PLAYER_OBJECTIVE_MILITARIST;
    {
        const prudence::s_seat seat(1, 0);  // and so does the computer that plays for it
        DOCTEST_CHECK(Fights_On(1, 2) == STAND_NONE);
    }

    // It pays no longer.
    Graph_(&state, 1, 20, 30, 30);
    Graph_(&state, 2, 120, 60, 60);
    DOCTEST_CHECK(Fights_On(1, 2) == STAND_NONE);
    // Silicoid go on without that, until they are losing.
    me.race = STOCK_RACE_SILICOID;
    DOCTEST_CHECK(Fights_On(1, 2) == STAND_STUBBORN);
    me.ship_war_losses[2] = 40;  // ships lost, the fleet still a match for theirs
    DOCTEST_REQUIRE(prudence::Losing(1, 2));
    DOCTEST_CHECK(Fights_On(1, 2) == STAND_STUBBORN);
    state.players[2].total_ship_strength[1] = 151;
    DOCTEST_CHECK(Fights_On(1, 2) == STAND_NONE);
    state.players[2].total_ship_strength[1] = 100;
    War_(&state, 1, 2, DEAD_WAR);
    DOCTEST_CHECK(Fights_On(1, 2) == STAND_NONE);  // a war nobody fights
    War_(&state, 1, 2, 12);

    // Bulrathi want one colony, and then peace.
    me.race = STOCK_RACE_BULRATHI;
    DOCTEST_CHECK(Fights_On(1, 2) == STAND_PRIZE);
    DOCTEST_CHECK_FALSE(Has_Enough(1, 2));
    state.players[2].colony_war_losses[1] = 10;
    DOCTEST_CHECK(Fights_On(1, 2) == STAND_NONE);
    DOCTEST_CHECK(Has_Enough(1, 2));
    me.time_since_last_attack[2] = 5;
    DOCTEST_CHECK_FALSE(Has_Enough(1, 2));  // it is being attacked
    // Meklar go by the sums.
    me.race = STOCK_RACE_MEKLAR;
    me.time_since_last_attack[2] = 12;
    DOCTEST_REQUIRE(war_odds::War_Worth(1, 2) <= 0);
    DOCTEST_CHECK(Has_Enough(1, 2));
    Graph_(&state, 1, 120, 60, 60);
    Graph_(&state, 2, 20, 30, 30);
    DOCTEST_CHECK_FALSE(Has_Enough(1, 2));
    DOCTEST_CHECK(Fights_On(1, 2) == STAND_PAYS);
    // An old enemy is attacked first, but it gets its peace.
    me.race = STOCK_RACE_ALKARI;
    state.players[2].race = STOCK_RACE_DARLOK;
    DOCTEST_REQUIRE(Old_Foes(1, 2));
    DOCTEST_CHECK(Fights_On(1, 2) == STAND_NONE);
    // An enemy with two settled colonies left is let go by every race but the Klackon; its outposts do not count.
    for (const uint8_t race : {STOCK_RACE_KLACKON, STOCK_RACE_SILICOID, STOCK_RACE_BULRATHI, STOCK_RACE_MEKLAR}) {
        me.race = race;
        state.players[2].colony_war_losses[1] = 0;
        DOCTEST_CHECK(Fights_On(1, 2) != STAND_NONE);
        state.colonies[6].outpost_flag = 1;
        DOCTEST_CHECK(Fights_On(1, 2) == (race == STOCK_RACE_KLACKON ? STAND_FINISH : STAND_NONE));
        DOCTEST_CHECK(Spares_Beaten(STAND_FINISH) == false);
        state.colonies[6].outpost_flag = 0;
    }
    // The Klackon let a beaten enemy go as any other once the war pays no longer, or once they are outgunned.
    me.race = STOCK_RACE_KLACKON;
    state.colonies[6].outpost_flag = 1;
    state.players[2].total_ship_strength[1] = 151;
    DOCTEST_CHECK(Fights_On(1, 2) == STAND_NONE);
    state.players[2].total_ship_strength[1] = 100;
    DOCTEST_CHECK(Fights_On(1, 2) == STAND_FINISH);
    Graph_(&state, 1, 20, 30, 30);
    Graph_(&state, 2, 120, 60, 60);
    DOCTEST_CHECK(Fights_On(1, 2) == STAND_NONE);
}

DOCTEST_TEST_CASE("the computers' negotiations: a peace bought by the loser is refused by the race that fights on, and the news tells of a peace") {
    s_habit_scope scope;
    test::s_game_state state;
    Setup_(&state);
    Graph_(&state, 1, 120, 60, 60);
    Graph_(&state, 2, 20, 30, 30);
    state.players[1].race = STOCK_RACE_KLACKON;
    // Its own guns speak every few turns, the other side's have been silent for long: the other asks for peace.
    War_(&state, 1, 2, 100);
    state.players[2].time_since_last_attack[1] = 5;
    npcdiplo::NPC_Peace_Negotiations();
    DOCTEST_CHECK(state.players[1].treaty[2] == 4);
    DOCTEST_CHECK(news::Count() == 0);
    const int16_t bar = diplomac::Peace_Bar(1, 2);
    advisor::rules_race_habits = false;
    DOCTEST_CHECK(diplomac::Peace_Bar(1, 2) == bar - race_habit::REFUSAL);  // the human hears a no as well
    npcdiplo::NPC_Peace_Negotiations();
    DOCTEST_CHECK(state.players[1].treaty[2] == 3);
    DOCTEST_CHECK(news::Count() == 0);  // the game itself is silent about it

    advisor::rules_race_habits = true;
    state.players[1].race = STOCK_RACE_BULRATHI;
    War_(&state, 1, 2, 12);
    npcdiplo::NPC_Peace_Negotiations();
    DOCTEST_CHECK(state.players[1].treaty[2] == 4);
    state.players[2].colony_war_losses[1] = 10;  // the prize
    npcdiplo::NPC_Peace_Negotiations();
    DOCTEST_CHECK(state.players[1].treaty[2] == 3);
    DOCTEST_REQUIRE(news::Count() == 1);
    DOCTEST_CHECK(news::Nth_Newest(0)->kind == news::KIND_PEACE);
    DOCTEST_CHECK(news::Nth_Newest(0)->value == 0);
}

DOCTEST_TEST_CASE("an old enemy is attacked first from half of the best on, and the news says why; Meklar name their odds, the hired their pay") {
    s_habit_scope scope;
    test::s_game_state state;
    Setup_(&state);
    s_player& me = state.players[1];
    me.race = STOCK_RACE_GNOLAM;  // no taste of its own
    state.players[3].race = STOCK_RACE_ELERIAN;
    Graph_(&state, 1, 120, 60, 60);
    Graph_(&state, 2, 10, 20, 20);
    Graph_(&state, 3, 40, 40, 30);
    Graph_(&state, 4, 40, 40, 30);
    const int32_t best = war_odds::War_Worth(1, 2), old = war_odds::War_Worth(1, 3);
    DOCTEST_REQUIRE(old < best);
    DOCTEST_REQUIRE(2 * old >= best);
    DOCTEST_CHECK(race_taste::Foe(1, 2, 0) == 3);
    DOCTEST_CHECK(race_taste::Reason(1, 3) == race_taste::FOE_FEUD);
    DOCTEST_CHECK(race_taste::Motive(1, 3) == race_taste::FOE_FEUD);
    DOCTEST_CHECK(race_taste::Foe(1, 2, 1 << 3) == 2);  // not one it may not attack
    advisor::rules_race_habits = false;
    DOCTEST_CHECK(race_taste::Foe(1, 2, 0) == 2);
    DOCTEST_CHECK(race_taste::Motive(1, 3) == race_taste::FOE_ANY);
    advisor::rules_race_habits = true;
    {
        const prudence::s_seat seat(1, 0);  // the mentat names the old enemy beside the sums
        DOCTEST_CHECK(race_taste::Reason(1, 3) == race_taste::FOE_FEUD);
    }

    me.race = STOCK_RACE_MEKLAR;
    const war_odds::s_war odds = war_odds::War_Percent(war_odds::Graph(1), war_odds::Graph(2), true);
    DOCTEST_CHECK(race_habit::War_Motive(1, 2) == race_taste::FOE_SUREST + race_habit::ODDS_UNIT * odds.gain);
    {
        const race_habit::s_cause cause(-1, true);
        DOCTEST_CHECK(race_habit::War_Motive(4, 2) == race_taste::FOE_PAID);
        DOCTEST_CHECK(race_habit::War_Motive(4, 3) == race_taste::FOE_ANY);  // the wars that follow have their own
    }
    DOCTEST_CHECK_FALSE(race_habit::paid);
}

DOCTEST_TEST_CASE("telepaths are not fooled: no frame-up, no forged letter, no false flag; Darlok frame every time") {
    s_habit_scope scope;
    test::s_game_state state;
    Setup_(&state);
    int16_t framed = 1;
    DOCTEST_CHECK(spy::Frame_Another(1, 2, &framed, -1));
    DOCTEST_CHECK(framed != 1);
    state.players[2].traits[TRAIT_TELEPATHIC] = 1;
    framed = 1;
    DOCTEST_CHECK_FALSE(spy::Frame_Another(1, 2, &framed, -1));
    DOCTEST_CHECK(framed == 1);
    DOCTEST_CHECK(race_habit::Never_Fooled(2));
    state.players[0].traits[TRAIT_TELEPATHIC] = 1;
    DOCTEST_CHECK(race_habit::Never_Fooled(0));  // the player's too

    espionage::network = intrigue::forged_letters = true;
    state.players[1].spies[2] = 4;
    espionage::State()->points[1][2] = 100;
    const int32_t best[2] = {10, 10};
    DOCTEST_CHECK_FALSE(intrigue::Forge_Letter_With_Dice(1, 2, 3, best));
    DOCTEST_CHECK(opinion::Relations(2, 3) == 0);
    DOCTEST_CHECK(opinion::Relations(2, 1) < 0);  // the forger is known

    orders::enabled = true;
    spy_ops::operations = 1 << spy_ops::OP_FALSE_FLAG;
    state.players[0].spies[2] = 4;
    espionage::State()->points[0][2] = 100;
    DOCTEST_CHECK(orders::Why_Not(orders::KIND_SPY_OP, 0, 2, spy_ops::OP_FALSE_FLAG, 3, false) == orders::WHY_NEVER_FOOLED);
    advisor::rules_race_habits = false;
    DOCTEST_CHECK(orders::Why_Not(orders::KIND_SPY_OP, 0, 2, spy_ops::OP_FALSE_FLAG, 3, false) != orders::WHY_NEVER_FOOLED);
    advisor::rules_race_habits = true;

    DOCTEST_CHECK_FALSE(race_habit::Always_Frames(1));
    state.players[1].race = STOCK_RACE_DARLOK;
    DOCTEST_CHECK(race_habit::Always_Frames(1));
    state.players[0].race = STOCK_RACE_DARLOK;
    DOCTEST_CHECK_FALSE(race_habit::Always_Frames(0));  // the player's spies are the player's
}

DOCTEST_TEST_CASE("Gnolam pay for a war without being in one: on the old enemy, else on the largest") {
    s_habit_scope scope;
    test::s_game_state state;
    Setup_(&state);
    intrigue::proxy_wars = true;
    for (int p = 1; p < 5; ++p) Graph_(&state, p, 50, 50, 50);
    state.players[1].race = STOCK_RACE_GNOLAM;
    state.players[1].bc = 200;
    Graph_(&state, 3, 50, 50, 90);
    state.players[2].relations[3] = state.players[3].relations[2] = -20;  // 2 would gladly fight 3
    state.players[4].relations[2] = state.players[2].relations[4] = -20;  // and 4 would fight 2
    const auto period = [] {
        for (int turn = 0; turn < 10; ++turn) {
            ++MOX::stardate;
            intrigue::Turn();
        }
    };
    advisor::rules_race_habits = false;
    period();
    DOCTEST_CHECK(state.players[1].bc == 200);
    advisor::rules_race_habits = true;
    state.players[1].bc = 149;  // too little to have 50 left
    period();
    DOCTEST_CHECK(state.players[1].bc == 149);
    state.players[1].bc = 200;
    period();
    DOCTEST_CHECK(state.players[1].bc == 100);
    DOCTEST_CHECK(state.players[2].treaty[3] >= 4);
    DOCTEST_REQUIRE(news::Count() >= 1);
    DOCTEST_CHECK(news::Nth_Newest(0)->value == race_taste::FOE_PAID);

    // Elerian among them: they before the largest.
    state.players[2].race = STOCK_RACE_ELERIAN;
    state.players[1].bc = 200;
    DOCTEST_CHECK(race_habit::Envy(1, 2) > race_habit::Envy(1, 3));
    period();
    DOCTEST_CHECK(state.players[4].treaty[2] >= 4);
}

DOCTEST_TEST_CASE("Trilarian mediate in the wars of others every ten turns, and the news names them") {
    s_habit_scope scope;
    test::s_game_state state;
    Setup_(&state);
    overtures::enabled = true;
    War_(&state, 2, 3, 5);
    War_(&state, 0, 4, 5);  // the player's war is the player's
    MOX::stardate = 35150;
    overtures::Turn();
    DOCTEST_CHECK(overtures::State()->count == 0);
    state.players[1].race = STOCK_RACE_TRILARIAN;
    MOX::stardate = 35159;
    overtures::Turn();
    DOCTEST_CHECK(overtures::State()->count == 0);
    MOX::stardate = 35160;
    overtures::Turn();
    DOCTEST_REQUIRE(overtures::State()->count == 1);
    DOCTEST_CHECK(overtures::State()->record[0].kind == overtures::KIND_MEDIATOR);
    DOCTEST_CHECK(overtures::State()->record[0].player == 1);
    DOCTEST_CHECK(overtures::State()->record[0].target == 2);
    {
        const race_habit::s_cause cause(1, false);
        diplomac::Declare_Peace(2, 3);
    }
    DOCTEST_REQUIRE(news::Count() >= 1);
    DOCTEST_CHECK(news::Nth_Newest(0)->value == 2);
    overtures::Clear();
    War_(&state, 2, 3, 5);
    state.players[1].relations[2] = state.players[2].relations[1] = -5;  // one side thinks ill of it
    MOX::stardate = 35170;
    overtures::Turn();
    DOCTEST_CHECK(overtures::State()->count == 0);
}

} // DOCTEST_TEST_SUITE
