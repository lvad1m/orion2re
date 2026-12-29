#include "pch.h"

#include "doctest/doctest.h"
#include "../fixtures/game_state.h"
#include "game/battle_plan.h"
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
    line.attacker_strength = 1200;
    line.defender_strength = 850;
    tacbattle::Format_Battle_Line(text, sizeof(text), line);
    DOCTEST_CHECK(std::string(text).ends_with("rounds 6, strength 1200 vs 850"));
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

DOCTEST_TEST_CASE("loaded launchers only: off by default, for the players of the scope, monsters never") {
    DOCTEST_CHECK_FALSE(battle_plan::counts_loaded_only);
    DOCTEST_CHECK_FALSE(battle_plan::Counts_Loaded_Only(0));
    battle_plan::counts_loaded_only = true;
    tacbattle::ai_tactics_scope = 1;
    DOCTEST_CHECK(battle_plan::Counts_Loaded_Only(2));
    DOCTEST_CHECK_FALSE(battle_plan::Counts_Loaded_Only(3));
    DOCTEST_CHECK_FALSE(battle_plan::Counts_Loaded_Only(MAX_PLAYERS));
    battle_plan::counts_loaded_only = false;
    tacbattle::ai_tactics_scope = 0;
}

DOCTEST_TEST_CASE("a siege: a ship goes where its loaded weapons hurt the planet most, and stays when it gains nothing") {
    DOCTEST_CHECK_FALSE(tacbattle::ai_siege);
    // Only beams are left: nothing reaches from afar, a little from the middle.
    DOCTEST_CHECK(tacbattle::Siege_Class({60, 25, 0}, 2) == 0);
    // Rockets do the same from everywhere.
    DOCTEST_CHECK(tacbattle::Siege_Class({40, 40, 40}, 2) == 2);
    DOCTEST_CHECK(tacbattle::Siege_Class({40, 40, 40}, 1) == 1);
    // As good from the middle as from close by: no farther than it has to.
    DOCTEST_CHECK(tacbattle::Siege_Class({41, 40, 10}, 2) == 1);
    // A tenth is the rounding of whole numbers.
    DOCTEST_CHECK(tacbattle::Siege_Class({11, 10, 10}, 2) == 2);
    // The planet's shield lets nothing through, or nothing is loaded.
    DOCTEST_CHECK(tacbattle::Siege_Class({0, 0, 0}, 2) == 2);
}

DOCTEST_TEST_CASE("focus fire helpers: finish test, focus score order, capped boost") {
    DOCTEST_CHECK(tacbattle::Can_Finish(100, 100));
    DOCTEST_CHECK_FALSE(tacbattle::Can_Finish(99, 100));
    DOCTEST_CHECK_FALSE(tacbattle::Can_Finish(0, 0));
    DOCTEST_CHECK_FALSE(tacbattle::Can_Finish(50, 0));

    // Threat x the share of the hits this ship can destroy: a big dangerous ship beats a small one
    // once the share is fair; with full destruction possible the bigger threat wins.
    DOCTEST_CHECK(tacbattle::Focus_Score(60, 100, 100) == 6000);
    DOCTEST_CHECK(tacbattle::Focus_Score(60, 100, 500) == 6000);  // overkill earns nothing more
    DOCTEST_CHECK(tacbattle::Focus_Score(60, 200, 100) == 3000);
    DOCTEST_CHECK(tacbattle::Focus_Score(100, 400, 200) > tacbattle::Focus_Score(10, 20, 200));
    DOCTEST_CHECK(tacbattle::Focus_Score(0, 50, 50) == 0);
    DOCTEST_CHECK(tacbattle::Focus_Score(10, 50, 0) == 0);
    DOCTEST_CHECK(tacbattle::Focus_Score(10, 0, 5) == 1000);
    // No credit for overkill.
    DOCTEST_CHECK(tacbattle::Overkill_Scale(300, 30, 10) == 100);
    DOCTEST_CHECK(tacbattle::Overkill_Scale(300, 10, 10) == 300);
    DOCTEST_CHECK(tacbattle::Overkill_Scale(300, 5, 10) == 300);
    DOCTEST_CHECK(tacbattle::Overkill_Scale(2, 1000, 1) == 1);
    DOCTEST_CHECK(tacbattle::Overkill_Scale(-5, 30, 10) == -5);

    DOCTEST_CHECK(tacbattle::Boost_Score(100, tacbattle::FINISH_PERCENT) == 150);
    DOCTEST_CHECK(tacbattle::Boost_Score(100, tacbattle::FOCUS_PERCENT) == 200);
    DOCTEST_CHECK(tacbattle::Boost_Score(30000, 400) == tacbattle::SCORE_CAP);
    DOCTEST_CHECK(tacbattle::Boost_Score(0, 400) == 0);
    DOCTEST_CHECK(tacbattle::Boost_Score(-50, 400) == -50);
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

DOCTEST_TEST_CASE("keep range: the preferred range is the largest probe within 75 percent of the best") {
    DOCTEST_CHECK_FALSE(tacbattle::ai_keep_range);
    // probes at 1, 3, 5, 8, 12
    const int32_t flat[5] = {40, 40, 40, 40, 40};           // loses nothing: stays far
    DOCTEST_CHECK(tacbattle::Preferred_Range(flat) == 12);
    const int32_t brawler[5] = {100, 60, 30, 10, 0};        // only close
    DOCTEST_CHECK(tacbattle::Preferred_Range(brawler) == 1);
    const int32_t fading[5] = {100, 90, 80, 74, 50};        // 75 % of 100 = 75: 5 is the last that holds
    DOCTEST_CHECK(tacbattle::Preferred_Range(fading) == 5);
    const int32_t exact[5] = {100, 100, 75, 74, 0};
    DOCTEST_CHECK(tacbattle::Preferred_Range(exact) == 5);
    const int32_t rising[5] = {10, 20, 50, 90, 100};
    DOCTEST_CHECK(tacbattle::Preferred_Range(rising) == 12);
    const int32_t none[5] = {0, 0, 0, 0, 0};
    DOCTEST_CHECK(tacbattle::Preferred_Range(none) == 0);
}

DOCTEST_TEST_CASE("keep range: step back only from an enemy that gains from closeness") {
    DOCTEST_CHECK(tacbattle::Wants_Step_Back(14, 12, 3, 12, 80, 20));
    DOCTEST_CHECK_FALSE(tacbattle::Wants_Step_Back(14, 12, 3, 12, 20, 20));    // no gain from closeness
    DOCTEST_CHECK_FALSE(tacbattle::Wants_Step_Back(14, 12, 3, 12, 10, 20));
    DOCTEST_CHECK_FALSE(tacbattle::Wants_Step_Back(14, 12, 12, 12, 80, 20));   // already at the range
    DOCTEST_CHECK_FALSE(tacbattle::Wants_Step_Back(14, 12, 15, 12, 80, 20));
    DOCTEST_CHECK_FALSE(tacbattle::Wants_Step_Back(14, 12, 3, 0, 80, 20));     // no preference
    DOCTEST_CHECK_FALSE(tacbattle::Wants_Step_Back(12, 12, 3, 12, 80, 20));   // an enemy as fast is there again in its own turn
    DOCTEST_CHECK_FALSE(tacbattle::Wants_Step_Back(12, 14, 3, 12, 80, 20));
}

DOCTEST_TEST_CASE("keep range: a long-range ship that cannot reach closes to its range") {
    DOCTEST_CHECK(tacbattle::Wants_Close_Range(2, 0, 30, 12));
    DOCTEST_CHECK_FALSE(tacbattle::Wants_Close_Range(2, 5, 30, 12));   // already hits
    DOCTEST_CHECK_FALSE(tacbattle::Wants_Close_Range(1, 0, 30, 12));   // the original rule handles it
    DOCTEST_CHECK_FALSE(tacbattle::Wants_Close_Range(2, 0, 12, 12));
    DOCTEST_CHECK_FALSE(tacbattle::Wants_Close_Range(2, 0, 30, 0));
}

DOCTEST_TEST_CASE("the improvement counters ride on the battle line only with a setting on") {
    tacbattle::s_battle_line line;
    line.stardate = 5;
    line.finish_changes = 3;
    line.focus_changes = 2;
    line.keep_range_moves = 4;
    line.close_range_moves = 1;
    line.withdrawn = 5;
    line.stayed = 6;
    line.held = 7;
    line.value_targets = 8;
    char plain[512];
    tacbattle::Format_Battle_Line(plain, sizeof(plain), line);
    DOCTEST_CHECK(std::string(plain).find("improved") == std::string::npos);

    line.improved = true;
    char text[512];
    tacbattle::Format_Battle_Line(text, sizeof(text), line);
    const std::string suffix = ", improved: finish 3, focus 2, keep-range 4, close-range 1, withdrawn 5, stayed 6, held 7, value-target 8";
    const std::string full = text;
    DOCTEST_CHECK(full.size() == std::string(plain).size() + suffix.size());
    DOCTEST_CHECK(full.compare(full.size() - suffix.size(), suffix.size(), suffix) == 0);
    DOCTEST_CHECK(full.compare(0, std::string(plain).size(), plain) == 0);

    DOCTEST_CHECK_FALSE(tacbattle::Improvement_Counters_On());
    tacbattle::ai_keep_range = true;
    DOCTEST_CHECK(tacbattle::Improvement_Counters_On());
    tacbattle::ai_keep_range = false;
    tacbattle::ai_focus_fire = true;
    DOCTEST_CHECK(tacbattle::Improvement_Counters_On());
    tacbattle::ai_focus_fire = false;
    tacbattle::ai_withdraw_damaged = true;
    DOCTEST_CHECK(tacbattle::Improvement_Counters_On());
    tacbattle::ai_withdraw_damaged = false;
    tacbattle::ai_value_retreat = true;
    DOCTEST_CHECK(tacbattle::Improvement_Counters_On());
    tacbattle::ai_value_retreat = false;

    tacbattle::finish_changes = 9;
    tacbattle::stayed = 9;
    tacbattle::held = 9;
    tacbattle::value_targets = 9;
    tacbattle::withdrawn = 9;
    tacbattle::close_range_moves = 9;
    tacbattle::Reset_Counters();
    DOCTEST_CHECK(tacbattle::finish_changes == 0);
    DOCTEST_CHECK(tacbattle::focus_changes == 0);
    DOCTEST_CHECK(tacbattle::keep_range_moves == 0);
    DOCTEST_CHECK(tacbattle::close_range_moves == 0);
    DOCTEST_CHECK(tacbattle::withdrawn == 0);
    DOCTEST_CHECK(tacbattle::stayed == 0);
    DOCTEST_CHECK(tacbattle::held == 0);
    DOCTEST_CHECK(tacbattle::value_targets == 0);
}

DOCTEST_TEST_CASE("withdraw: below 30 percent of the start durability, only while others stay") {
    DOCTEST_CHECK_FALSE(tacbattle::ai_withdraw_damaged);
    DOCTEST_CHECK(tacbattle::Should_Withdraw(100, 29, true));
    DOCTEST_CHECK_FALSE(tacbattle::Should_Withdraw(100, 30, true));   // the boundary: 30 percent stays
    DOCTEST_CHECK_FALSE(tacbattle::Should_Withdraw(100, 80, true));
    DOCTEST_CHECK(tacbattle::Should_Withdraw(100, 0, true));
    DOCTEST_CHECK_FALSE(tacbattle::Should_Withdraw(100, 10, false));  // the last ship of a side never
    DOCTEST_CHECK_FALSE(tacbattle::Should_Withdraw(0, 0, true));      // start not recorded: no withdrawal
    DOCTEST_CHECK_FALSE(tacbattle::Should_Withdraw(-5, -9, true));
}

DOCTEST_TEST_CASE("withdraw: durability is armor left plus structure left, recorded at the start") {
    const int16_t saved_total = MOX::combat_total_ship_count;
    static s_combat_data local[4];
    s_combat_data* const saved_data = MOX::combat_data;
    MOX::combat_data = local;
    MOX::combat_total_ship_count = 4;
    for (int i = 0; i < 4; ++i) {
        s_combat_data& s = MOX::combat_data[i];
        memset(&s, 0, sizeof(s));
        s.ship_idx = (int16_t)(i == 0 ? -1 : i);
        s.owner = (int8_t)(i == 3 ? 2 : 1);
        s.structure_max = 60;
        s.armor_remaining = 40;
    }
    tacbattle::Record_Start_Durability();
    DOCTEST_CHECK(tacbattle::Start_Durability(1) == 100);
    DOCTEST_CHECK(tacbattle::Start_Durability(0) == 0);
    DOCTEST_CHECK_FALSE(tacbattle::Wants_Withdraw(1));
    MOX::combat_data[1].armor_remaining = 0;
    MOX::combat_data[1].structure_damage = 40;          // 0 + 60 - 40 = 20 < 30
    DOCTEST_CHECK(tacbattle::Current_Durability(1) == 20);
    DOCTEST_CHECK(tacbattle::Wants_Withdraw(1));         // ship 2 of the same owner stays
    MOX::combat_data[2].is_retreating = 1;
    DOCTEST_CHECK_FALSE(tacbattle::Wants_Withdraw(1));   // the only other one is leaving; the enemy does not count
    MOX::combat_data[2].is_retreating = 0;
    MOX::combat_data[1].is_retreating = 1;
    DOCTEST_CHECK_FALSE(tacbattle::Wants_Withdraw(1));   // already leaving
    MOX::combat_data[1].is_retreating = 0;
    tacbattle::Record_Start_Durability();                // recorded again from the damaged state: 20 is the start
    DOCTEST_CHECK_FALSE(tacbattle::Wants_Withdraw(1));
    MOX::combat_data = saved_data;
    MOX::combat_total_ship_count = saved_total;
    tacbattle::Record_Start_Durability();
}

namespace {
    // A fighter of the estimate: side, value, durability.
    tacbattle::s_sim_ship F_(int side, int value, int durability, bool planet = false) {
        tacbattle::s_sim_ship f;
        f.side = side;
        f.planet = planet;
        f.value = value;
        f.durability = durability;
        return f;
    }
} // namespace

DOCTEST_TEST_CASE("value: a ship costs more with a veteran crew, the quality is clamped") {
    DOCTEST_CHECK_FALSE(tacbattle::ai_value_retreat);
    DOCTEST_CHECK(tacbattle::Ship_Value(400, 0) == 400);
    DOCTEST_CHECK(tacbattle::Ship_Value(400, 2) == 600);
    DOCTEST_CHECK(tacbattle::Ship_Value(400, 4) == 800);
    DOCTEST_CHECK(tacbattle::Ship_Value(400, 9) == 800);
    DOCTEST_CHECK(tacbattle::Ship_Value(400, -3) == 400);
    DOCTEST_CHECK(tacbattle::Ship_Value(0, 4) == 0);
    DOCTEST_CHECK(tacbattle::Value_Density(500, 100) == 5000);
    DOCTEST_CHECK(tacbattle::Value_Density(500, 0) == 500000);   // durability below 1 counts as 1
    DOCTEST_CHECK(tacbattle::Value_Density(0, 100) == 0);
}

DOCTEST_TEST_CASE("estimate: a one-sided wipe") {
    const tacbattle::s_sim_ship ships[3] = {F_(0, 100, 50), F_(0, 100, 50), F_(1, 300, 40)};
    const int32_t damage[9] = {0, 0, 60,
                               0, 0, 60,
                               0, 0, 0};
    const tacbattle::s_sim_result r = tacbattle::Simulate_Battle(ships, 3, damage, tacbattle::SIM_ROUNDS);
    DOCTEST_CHECK(r.enemy_lost == 300);
    DOCTEST_CHECK(r.own_lost == 0);
    DOCTEST_CHECK(r.own_alive == 2);
    DOCTEST_CHECK(r.enemy_alive == 0);
}

DOCTEST_TEST_CASE("estimate: a mutual kill, simultaneous within a round") {
    const tacbattle::s_sim_ship ships[2] = {F_(0, 100, 50), F_(1, 200, 50)};
    const int32_t damage[4] = {0, 50,
                               50, 0};
    const tacbattle::s_sim_result r = tacbattle::Simulate_Battle(ships, 2, damage, 10);
    DOCTEST_CHECK(r.own_lost == 100);
    DOCTEST_CHECK(r.enemy_lost == 200);
    DOCTEST_CHECK(r.own_alive == 0);
    DOCTEST_CHECK(r.enemy_alive == 0);
}

DOCTEST_TEST_CASE("estimate: this side goes for the expensive ship, the enemy for the one it hurts most") {
    // Ship 0 (side 0) can hit 2 (cheap) and 3 (expensive) for 30 each, both have 30 durability.
    // Ship 2 hurts ship 0 most (80), ship 3 hurts ship 1 most (80); both own ships have 100 durability.
    const tacbattle::s_sim_ship ships[4] = {F_(0, 100, 100), F_(0, 400, 100), F_(1, 50, 30), F_(1, 500, 30)};
    const int32_t damage[16] = {0, 0, 30, 30,
                                0, 0, 0, 0,
                                80, 5, 0, 0,
                                5, 80, 0, 0};
    const tacbattle::s_sim_result one = tacbattle::Simulate_Battle(ships, 4, damage, 1);
    DOCTEST_CHECK(one.enemy_lost == 500);      // ship 0 chose the 500 one
    DOCTEST_CHECK(one.own_lost == 0);          // 80 against 100: both of ours survive round 1
    const tacbattle::s_sim_result two = tacbattle::Simulate_Battle(ships, 4, damage, 2);
    DOCTEST_CHECK(two.enemy_lost == 550);      // round 2: ship 0 finishes ship 2 ...
    DOCTEST_CHECK(two.own_lost == 100);        // ... while ship 2 still kills ship 0 (ship 3 died in round 1)
    DOCTEST_CHECK(two.own_alive == 1);
    DOCTEST_CHECK(two.enemy_alive == 0);
}

DOCTEST_TEST_CASE("estimate: a veteran is worth more, the planet is worth nothing and is not a ship") {
    const int32_t veteran = tacbattle::Ship_Value(100, 4);
    const tacbattle::s_sim_ship ships[3] = {F_(0, 100, 30), F_(1, veteran, 30), F_(1, 0, 100, true)};
    const int32_t damage[9] = {0, 40, 40,
                               0, 0, 0,
                               50, 0, 0};
    const tacbattle::s_sim_result r = tacbattle::Simulate_Battle(ships, 3, damage, 10);
    DOCTEST_CHECK(r.enemy_lost == veteran);    // the planet (value 0) is hit afterwards but adds nothing
    DOCTEST_CHECK(r.own_lost == 100);
    DOCTEST_CHECK(r.enemy_alive == 0);         // a planet is not counted among the ships alive
    DOCTEST_CHECK(r.own_alive == 0);
    // Nothing can hurt anybody: nothing changes.
    const int32_t none[9] = {};
    const tacbattle::s_sim_result idle = tacbattle::Simulate_Battle(ships, 3, none, 10);
    DOCTEST_CHECK(idle.own_alive == 1);
    DOCTEST_CHECK(idle.own_lost == 0);
    DOCTEST_CHECK(tacbattle::Simulate_Battle(ships, 0, none, 10).own_alive == 0);
}

DOCTEST_TEST_CASE("estimate: damage is value lost in proportion to the hits") {
    tacbattle::s_sim_ship ships[2];
    ships[0].side = 0; ships[0].value = 74; ships[0].durability = 12;
    ships[1].side = 1; ships[1].value = 179; ships[1].durability = 41;
    const int32_t damage[4] = {0, 6, 6, 0};   // 6 a round each way: ours dies in round 2 (12 hits)
    const tacbattle::s_sim_result r = tacbattle::Simulate_Battle(ships, 2, damage, tacbattle::SIM_ROUNDS);
    DOCTEST_CHECK(r.own_lost == 74);
    DOCTEST_CHECK(r.own_damaged == 74);
    DOCTEST_CHECK(r.enemy_lost == 0);
    DOCTEST_CHECK(r.enemy_hits_start == 41);
    DOCTEST_CHECK(r.enemy_hits_taken == 12);
    DOCTEST_CHECK(r.enemy_damaged == 179 * 12 / 41);
    DOCTEST_CHECK(r.own_alive == 0);
}

DOCTEST_TEST_CASE("decision: damage, the colony, the last fleet, otherwise leave") {
    tacbattle::s_sim_result r;
    r.own_damaged = 100;
    r.own_alive = 0;
    r.enemy_damaged = 60;
    r.enemy_hits_start = 40;
    r.enemy_hits_taken = 10;            // a quarter of the attacker's hits
    // no colony: 60 against 100 -> leave
    DOCTEST_CHECK(tacbattle::Value_Decision(r, 0, false, true) == tacbattle::STAY_NO);
    // colony 250, no transports: exposed 125, saved a quarter = 31 -> 91 < 100 -> leave
    DOCTEST_CHECK(tacbattle::Colony_Saved(r, 250, false) == 31);
    DOCTEST_CHECK(tacbattle::Value_Decision(r, 250, false, false) == tacbattle::STAY_NO);
    // with transports: exposed 250, saved 62 -> 122 >= 100 -> stay for the colony
    DOCTEST_CHECK(tacbattle::Colony_Saved(r, 250, true) == 62);
    DOCTEST_CHECK(tacbattle::Value_Decision(r, 250, true, false) == tacbattle::STAY_HOLD);
    // ships alive at the end: the whole exposed colony is saved
    r.own_alive = 1;
    DOCTEST_CHECK(tacbattle::Colony_Saved(r, 250, false) == 125);
    DOCTEST_CHECK(tacbattle::Value_Decision(r, 250, false, false) == tacbattle::STAY_HOLD);
    // the damage alone pays: trade (but not for the last fleet without a colony)
    r.enemy_damaged = 100;
    DOCTEST_CHECK(tacbattle::Value_Decision(r, 0, false, true) == tacbattle::STAY_TRADE);
    DOCTEST_CHECK(tacbattle::Value_Decision(r, 0, false, false) == tacbattle::STAY_NO);
    DOCTEST_CHECK(tacbattle::Value_Decision(r, 250, false, false) == tacbattle::STAY_TRADE);
    r.enemy_damaged = 99;
    DOCTEST_CHECK(tacbattle::Value_Decision(r, 0, false, true) == tacbattle::STAY_NO);
    // nothing inflicted and nothing to defend: leave
    r.own_damaged = 0;
    r.enemy_damaged = 0;
    DOCTEST_CHECK(tacbattle::Value_Decision(r, 0, false, true) == tacbattle::STAY_NO);
    DOCTEST_CHECK(tacbattle::Colony_Saved(r, 0, true) == 0);
}

DOCTEST_TEST_CASE("value: the side flag is per owner and reset with the focus state; Improved gates it") {
    tacbattle::Set_Value_Stay(3, true);
    DOCTEST_CHECK(tacbattle::Get_Value_Stay(3));
    DOCTEST_CHECK_FALSE(tacbattle::Get_Value_Stay(2));
    DOCTEST_CHECK_FALSE(tacbattle::Get_Value_Stay(-1));
    tacbattle::Reset_Focus();
    DOCTEST_CHECK_FALSE(tacbattle::Get_Value_Stay(3));
    tacbattle::ai_tactics_scope = 1;
    DOCTEST_CHECK(tacbattle::Improved(2));
    DOCTEST_CHECK_FALSE(tacbattle::Improved(3));
    DOCTEST_CHECK_FALSE(tacbattle::Improved(MAX_PLAYERS));
    tacbattle::ai_tactics_scope = 0;
}

DOCTEST_TEST_CASE("value: the battle site tells a populated colony, enemy transports and warships elsewhere") {
    test::s_game_state state;
    MOX::NUM_COLONIES = 2;
    state.colonies[1].owner = 4;
    state.colonies[1].n_pops = 3;
    tacbattle::Record_Battle_Site(7, 1);
    DOCTEST_CHECK(tacbattle::Defends_Populated_Colony(4));
    DOCTEST_CHECK_FALSE(tacbattle::Defends_Populated_Colony(5));
    state.colonies[1].n_pops = 0;
    DOCTEST_CHECK_FALSE(tacbattle::Defends_Populated_Colony(4));
    tacbattle::Record_Battle_Site(7, -1);
    DOCTEST_CHECK_FALSE(tacbattle::Defends_Populated_Colony(4));

    MOX::NUM_SHIPS = 5;
    Ship_(&state, 0, 5, SHIP_TYPE_TRANSPORT, 50);
    Ship_(&state, 1, 4, SHIP_TYPE_COMBAT, 100);
    Ship_(&state, 2, 4, SHIP_TYPE_COMBAT, 100);
    Ship_(&state, 3, 4, SHIP_TYPE_TRANSPORT, 50);
    tacbattle::Record_Battle_Site(7, -1);
    DOCTEST_CHECK(tacbattle::Enemy_Transports_Here(4));         // ship 0 of player 5, waiting at star 7
    DOCTEST_CHECK(tacbattle::Enemy_Transports_Here(5));         // ship 3, a transport of player 4
    state.ships[0].status = 1;                                  // a moving transport does not count
    DOCTEST_CHECK_FALSE(tacbattle::Enemy_Transports_Here(4));
    state.ships[0].status = 0;
    state.ships[0].location = 9;                                // another star
    DOCTEST_CHECK_FALSE(tacbattle::Enemy_Transports_Here(4));
    state.ships[0].location = 7;
    tacbattle::Record_Battle_Site(8, -1);
    DOCTEST_CHECK_FALSE(tacbattle::Enemy_Transports_Here(4));

    const int16_t saved_total = MOX::combat_total_ship_count;
    static s_combat_data local[3];
    s_combat_data* const saved_data = MOX::combat_data;
    MOX::combat_data = local;
    MOX::combat_total_ship_count = 3;
    memset(local, 0, sizeof(local));
    local[0].ship_idx = -1;
    local[1].ship_idx = 1;
    local[2].ship_idx = 2;
    DOCTEST_CHECK_FALSE(tacbattle::Warships_Elsewhere(4));      // both warships fight here
    state.ships[2].status = 1;
    local[2].ship_idx = 3;                                      // ship 2 is not in the battle, and it is moving
    DOCTEST_CHECK(tacbattle::Warships_Elsewhere(4));
    state.ships[2].status = 5;                                  // destroyed
    DOCTEST_CHECK_FALSE(tacbattle::Warships_Elsewhere(4));
    MOX::combat_data = saved_data;
    MOX::combat_total_ship_count = saved_total;
    tacbattle::Record_Battle_Site(-1, -1);
}

DOCTEST_TEST_CASE("strategic designs get a combat speed only in an unwatched computers' battle") {
    DOCTEST_CHECK(tacbattle::Needs_Design_Combat_Speed(true, 0, MAX_PLAYERS, 0, true));
    DOCTEST_CHECK_FALSE(tacbattle::Needs_Design_Combat_Speed(false, 0, MAX_PLAYERS, 0, true));  // watched or off
    DOCTEST_CHECK_FALSE(tacbattle::Needs_Design_Combat_Speed(true, 0, MAX_PLAYERS, 12, true));  // has a speed
    DOCTEST_CHECK_FALSE(tacbattle::Needs_Design_Combat_Speed(true, 0, MAX_PLAYERS, 0, false));  // no drive
    DOCTEST_CHECK_FALSE(tacbattle::Needs_Design_Combat_Speed(true, MAX_PLAYERS, MAX_PLAYERS, 0, true));  // monster
    DOCTEST_CHECK_FALSE(tacbattle::Needs_Design_Combat_Speed(true, -1, MAX_PLAYERS, 0, true));
}

DOCTEST_TEST_CASE("the retreat ratio applies to the chosen role") {
    DOCTEST_CHECK(tacbattle::Ratio_Role_Allows(0, true));
    DOCTEST_CHECK(tacbattle::Ratio_Role_Allows(0, false));
    DOCTEST_CHECK(tacbattle::Ratio_Role_Allows(1, false));
    DOCTEST_CHECK_FALSE(tacbattle::Ratio_Role_Allows(1, true));
    DOCTEST_CHECK(tacbattle::Ratio_Role_Allows(2, true));
    DOCTEST_CHECK_FALSE(tacbattle::Ratio_Role_Allows(2, false));
}

DOCTEST_TEST_CASE("improvements stay off for monsters and outside the scope") {
    tacbattle::ai_tactics_scope = 2;
    DOCTEST_CHECK_FALSE(tacbattle::Improved(0));
    DOCTEST_CHECK(tacbattle::Improved(1));
    DOCTEST_CHECK_FALSE(tacbattle::Improved(MAX_PLAYERS));
    tacbattle::ai_tactics_scope = 0;
}

} // DOCTEST_TEST_SUITE
