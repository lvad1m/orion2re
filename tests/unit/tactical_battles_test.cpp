#include "pch.h"

#include "doctest/doctest.h"
#include "../fixtures/game_state.h"
#include "game/tactical_battles.h"

#include <string>

namespace {
    void Ship_(test::s_game_state* state, int idx, int owner, int type, int cost) {
        state->ships[idx].owner = (int8_t)owner;
        state->ships[idx].d.ship_type = (decltype(state->ships[idx].d.ship_type))type;
        state->ships[idx].d.cost = cost;
        state->ships[idx].status = 0;
        state->ships[idx].location = 7;
    }
} // namespace

DOCTEST_TEST_SUITE("tactical battles") {

DOCTEST_TEST_CASE("the setting is off by default") {
    DOCTEST_CHECK_FALSE(tacbattle::ai_tactical_battles);
}

DOCTEST_TEST_CASE("fleets count warships and their cost; survivors leave out the dead and the captured") {
    test::s_game_state state;
    MOX::NUM_SHIPS = 6;
    Ship_(&state, 0, 1, SHIP_TYPE_COMBAT, 100);
    Ship_(&state, 1, 1, SHIP_TYPE_COMBAT, 250);
    Ship_(&state, 2, 1, SHIP_TYPE_COMBAT, 40);
    Ship_(&state, 3, 1, SHIP_TYPE_TRANSPORT, 500);   // not a warship
    Ship_(&state, 4, 1, SHIP_TYPE_COMBAT, 60);
    const int16_t fleet[5] = {0, 1, 2, 3, 4};
    const tacbattle::s_fleet before = tacbattle::Count_Warships(fleet, 5);
    DOCTEST_CHECK(before.ships == 4);
    DOCTEST_CHECK(before.cost == 450);

    state.ships[1].status = 5;                       // destroyed
    state.ships[1].location = -1;
    state.ships[2].owner = 2;                        // captured
    const tacbattle::s_fleet left = tacbattle::Count_Survivors(fleet, 5, 1);
    DOCTEST_CHECK(left.ships == 2);
    DOCTEST_CHECK(left.cost == 160);
    DOCTEST_CHECK(tacbattle::Count_Warships(fleet, 0).ships == 0);
}

DOCTEST_TEST_CASE("the battle line carries every number") {
    tacbattle::s_battle_line line;
    line.stardate = 35120;
    line.star = 12;
    line.attacker = 2;
    line.attacker_before = {5, 900};
    line.defender = 3;
    line.defender_before = {4, 700};
    line.colony = 9;
    line.tactical = true;
    line.result = 1;
    line.attacker_left = {3, 520};
    line.defender_left = {0, 0};
    line.attacker_retreated = 1;
    line.defender_retreated = 2;
    line.rounds = 6;
    char text[512];
    tacbattle::Format_Battle_Line(text, sizeof(text), line);
    DOCTEST_CHECK(std::string(text) ==
        "battle: stardate 35120, star 12, attacker 2 (5 ships, cost 900) vs defender 3 (4 ships, cost 700), "
        "colony 9, mode tactical, result 1, attacker left 3 ships (cost 520), defender left 0 ships (cost 0), "
        "attacker retreated 1, defender retreated 2, rounds 6");
}

DOCTEST_TEST_CASE("the tactics scope picks the players by index; monsters never") {
    DOCTEST_CHECK_FALSE(tacbattle::ai_focus_fire);
    DOCTEST_CHECK(tacbattle::ai_tactics_scope == 0);
    DOCTEST_CHECK(tacbattle::Scope_Allows(0, 0, 8));
    DOCTEST_CHECK(tacbattle::Scope_Allows(0, 7, 8));
    DOCTEST_CHECK(tacbattle::Scope_Allows(1, 2, 8));
    DOCTEST_CHECK_FALSE(tacbattle::Scope_Allows(1, 3, 8));
    DOCTEST_CHECK(tacbattle::Scope_Allows(2, 3, 8));
    DOCTEST_CHECK_FALSE(tacbattle::Scope_Allows(2, 0, 8));
    for (int32_t scope = 0; scope <= 2; ++scope) {
        DOCTEST_CHECK_FALSE(tacbattle::Scope_Allows(scope, 8, 8));    // monsters, Antarans
        DOCTEST_CHECK_FALSE(tacbattle::Scope_Allows(scope, -1, 8));
    }
    tacbattle::ai_tactics_scope = 1;
    DOCTEST_CHECK(tacbattle::Improved(0));
    DOCTEST_CHECK_FALSE(tacbattle::Improved(1));
    DOCTEST_CHECK_FALSE(tacbattle::Improved(MAX_PLAYERS));
    tacbattle::ai_tactics_scope = 0;
    DOCTEST_CHECK(tacbattle::Improved(1));
}

DOCTEST_TEST_CASE("focus fire helpers: finish test, focus score order, capped boost") {
    DOCTEST_CHECK(tacbattle::Can_Finish(100, 100));
    DOCTEST_CHECK_FALSE(tacbattle::Can_Finish(99, 100));
    DOCTEST_CHECK_FALSE(tacbattle::Can_Finish(0, 0));
    DOCTEST_CHECK_FALSE(tacbattle::Can_Finish(50, 0));

    // more firepower per remaining hit point ranks higher
    DOCTEST_CHECK(tacbattle::Focus_Score(60, 100) > tacbattle::Focus_Score(60, 200));
    DOCTEST_CHECK(tacbattle::Focus_Score(90, 300) > tacbattle::Focus_Score(60, 300));
    DOCTEST_CHECK(tacbattle::Focus_Score(0, 50) == 0);
    DOCTEST_CHECK(tacbattle::Focus_Score(10, 0) == 10000);

    DOCTEST_CHECK(tacbattle::Boost_Score(100, tacbattle::FINISH_FACTOR) == 400);
    DOCTEST_CHECK(tacbattle::Boost_Score(100, tacbattle::FOCUS_FACTOR) == 300);
    DOCTEST_CHECK(tacbattle::Boost_Score(30000, 4) == tacbattle::SCORE_CAP);
    DOCTEST_CHECK(tacbattle::Boost_Score(0, 4) == 0);
    DOCTEST_CHECK(tacbattle::Boost_Score(-50, 4) == -50);
}

DOCTEST_TEST_CASE("the focus target is kept per side and reset") {
    tacbattle::Reset_Focus();
    DOCTEST_CHECK(tacbattle::Get_Focus(1) == -1);
    tacbattle::Set_Focus(1, 5);
    tacbattle::Set_Focus(2, 7);
    DOCTEST_CHECK(tacbattle::Get_Focus(1) == 5);
    DOCTEST_CHECK(tacbattle::Get_Focus(2) == 7);
    DOCTEST_CHECK(tacbattle::Get_Focus(99) == -1);
    tacbattle::Reset_Focus();
    DOCTEST_CHECK(tacbattle::Get_Focus(1) == -1);
}

} // DOCTEST_TEST_SUITE
