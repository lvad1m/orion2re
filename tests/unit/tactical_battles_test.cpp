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

} // DOCTEST_TEST_SUITE
