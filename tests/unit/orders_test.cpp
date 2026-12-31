#include "pch.h"

#include "doctest/doctest.h"
#include "../fixtures/game_state.h"
#include "game/covenants.h"
#include "game/dice.h"
#include "game/embargo.h"
#include "game/espionage.h"
#include "game/opinion.h"
#include "game/orders.h"
#include "game/pacts.h"
#include "game/random.h"
#include "game/rivalry.h"
#include "game/secrets.h"
#include "game/serialization.h"
#include "game/spy_ops.h"
#include "game/vassals.h"
#include "game/world_events.h"

#include <algorithm>
#include <memory>
#include <string>

namespace {
    struct s_orders_scope {
        test::s_saved_value<bool> enabled{orders::enabled};
        test::s_saved_value<int32_t> operations{spy_ops::operations};
        test::s_saved_value<bool> network{espionage::network};
        test::s_saved_value<bool> ci{espionage::counterintelligence};
        test::s_saved_value<bool> smear{secrets::smear};
        test::s_saved_value<bool> secrets_enabled{secrets::enabled};
        test::s_saved_value<int32_t> smear_cost{secrets::smear_cost};
        test::s_saved_value<bool> opinion_enabled{opinion::enabled};
        test::s_saved_value<uint8_t> roll_kind{dice::roll_kind};
        test::s_saved_value<int8_t> game_type{MOX::game_type};
        test::s_saved_value<decltype(NETMOX::net.is_network_active)> net_active{NETMOX::net.is_network_active};
        test::s_saved_value<uint32_t> seed{game_random::random_seed};

        s_orders_scope() {
            orders::Clear();
            spy_ops::Clear();
            espionage::Clear();
            secrets::Clear();
            opinion::Clear();
            orders::enabled = true;
            spy_ops::operations = 63;
            espionage::network = true;
            espionage::counterintelligence = true;
            secrets::smear = true;
            secrets::enabled = false;
            secrets::smear_cost = 20;
            opinion::enabled = true;
            dice::roll_kind = dice::ROLL_TWO_D10;
            MOX::game_type = 0;
            NETMOX::net.is_network_active = 0;
        }
        ~s_orders_scope() {
            orders::Clear();
            spy_ops::Clear();
            espionage::Clear();
            secrets::Clear();
            opinion::Clear();
        }
    };

    // Player 0 is the human, 1 and 2 are computers; all know each other. Player 0 has 4 spies and 30 network points
    // at player 1, whose colony 0 is not its capitol. Stardate 35001: no computer turn.
    void Setup_(test::s_game_state* state) {
        MOX::NUM_PLAYERS = 3;
        MOX::NUM_COLONIES = 1;
        MOX::stardate = 35001;
        for (int i = 0; i < 3; ++i) {
            state->players[i].objectives = i == 0 ? PLAYER_OBJECTIVE_HUMAN : PLAYER_OBJECTIVE_MILITARIST;
            for (int j = 0; j < 3; ++j) state->players[i].contact[j] = i == j ? 0 : 1;
        }
        state->players[0].spies[1] = 4;
        espionage::State()->points[0][1] = 30;
        s_colony& c = state->colonies[0];
        c.owner = 1;
        c.n_pops = 5;
        for (int i = 0; i < 5; ++i) c.pop[i] = 2;
    }

    orders::s_order Op_(int player, int target, spy_ops::e_op op, int third = -1) {
        orders::s_order o;
        o.kind = orders::KIND_SPY_OP;
        o.player = static_cast<int8_t>(player);
        o.target = static_cast<int8_t>(target);
        o.op = op;
        o.third = static_cast<int8_t>(third);
        return o;
    }

    orders::s_order Smear_(int player, int target) {
        orders::s_order o;
        o.kind = orders::KIND_SMEAR;
        o.player = static_cast<int8_t>(player);
        o.target = static_cast<int8_t>(target);
        return o;
    }
} // namespace

DOCTEST_TEST_SUITE("human orders") {

DOCTEST_TEST_CASE("Human_Acts: the setting, a living human, no network game") {
    s_orders_scope scope;
    test::s_game_state state;
    Setup_(&state);
    DOCTEST_CHECK(orders::Human_Acts(0));
    DOCTEST_CHECK_FALSE(orders::Human_Acts(1));   // a computer
    DOCTEST_CHECK_FALSE(orders::Human_Acts(-1));
    DOCTEST_CHECK_FALSE(orders::Human_Acts(5));   // no such empire
    state.players[0].eliminated = 1;
    DOCTEST_CHECK_FALSE(orders::Human_Acts(0));
    state.players[0].eliminated = 0;
    MOX::game_type = 2;
    DOCTEST_CHECK_FALSE(orders::Human_Acts(0));
    DOCTEST_CHECK_FALSE(orders::Panel_Available());
    MOX::game_type = 0;
    NETMOX::net.is_network_active = 1;
    DOCTEST_CHECK_FALSE(orders::Human_Acts(0));
    NETMOX::net.is_network_active = 0;
    DOCTEST_CHECK(orders::Panel_Available());
    orders::enabled = false;
    DOCTEST_CHECK_FALSE(orders::Human_Acts(0));
    DOCTEST_CHECK_FALSE(orders::Panel_Available());
    DOCTEST_CHECK_FALSE(orders::Add(Op_(0, 1, spy_ops::OP_UNREST)));  // nothing is queued with the setting off
    DOCTEST_CHECK(orders::Empty());
}

DOCTEST_TEST_CASE("add, cancel, list and the limit of 32") {
    s_orders_scope scope;
    test::s_game_state state;
    Setup_(&state);
    DOCTEST_CHECK_FALSE(orders::Add(Op_(1, 0, spy_ops::OP_UNREST)));        // a computer
    DOCTEST_CHECK_FALSE(orders::Add(Op_(0, 0, spy_ops::OP_UNREST)));        // itself
    DOCTEST_CHECK_FALSE(orders::Add(Op_(0, 7, spy_ops::OP_UNREST)));        // no such empire
    DOCTEST_CHECK_FALSE(orders::Add(Op_(0, 1, spy_ops::OP_COUNT)));         // no such operation
    orders::s_order bad = Op_(0, 1, spy_ops::OP_FALSE_FLAG, 9);
    DOCTEST_CHECK_FALSE(orders::Add(bad));                                  // a third empire out of range
    orders::s_order none = Op_(0, 1, spy_ops::OP_UNREST);
    none.kind = orders::KIND_NONE;
    DOCTEST_CHECK_FALSE(orders::Add(none));
    DOCTEST_CHECK(orders::Empty());

    DOCTEST_REQUIRE(orders::Add(Op_(0, 1, spy_ops::OP_UNREST)));
    DOCTEST_REQUIRE(orders::Add(Op_(0, 1, spy_ops::OP_DATA)));
    DOCTEST_REQUIRE(orders::Add(Op_(0, 2, spy_ops::OP_FALSE_FLAG, 1)));
    DOCTEST_CHECK(orders::Count(0) == 3);
    DOCTEST_CHECK(orders::Count(1) == 0);
    DOCTEST_REQUIRE(orders::Nth(0, 1) != nullptr);
    DOCTEST_CHECK(orders::Nth(0, 1)->op == spy_ops::OP_DATA);
    DOCTEST_CHECK(orders::Nth(0, 1)->issued == 35001);
    DOCTEST_CHECK(orders::Nth(0, 3) == nullptr);
    DOCTEST_CHECK_FALSE(orders::Cancel(0, 3));
    DOCTEST_CHECK_FALSE(orders::Cancel(1, 0));
    DOCTEST_REQUIRE(orders::Cancel(0, 1));
    DOCTEST_CHECK(orders::Count(0) == 2);
    DOCTEST_CHECK(orders::Nth(0, 1)->op == spy_ops::OP_FALSE_FLAG);  // the order given is kept
    while (orders::Count(0) < orders::MAX_ORDERS) DOCTEST_REQUIRE(orders::Add(Op_(0, 1, spy_ops::OP_DATA)));
    DOCTEST_CHECK_FALSE(orders::Add(Op_(0, 1, spy_ops::OP_DATA)));  // full
    DOCTEST_CHECK(orders::State()->count == orders::MAX_ORDERS);
}

DOCTEST_TEST_CASE("Why_Not names the reason: the checks a computer goes through") {
    s_orders_scope scope;
    test::s_game_state state;
    Setup_(&state);
    using spy_ops::e_op;
    const auto why = [](e_op op, int target, int third = -1, bool pending = true) {
        return orders::Why_Not(orders::KIND_SPY_OP, 0, static_cast<int16_t>(target), op, static_cast<int16_t>(third), pending);
    };
    DOCTEST_CHECK(why(spy_ops::OP_UNREST, 1) == orders::WHY_OK);
    DOCTEST_CHECK(why(spy_ops::OP_UNREST, 2) == orders::WHY_NO_SPIES);
    state.players[0].contact[2] = 0;
    DOCTEST_CHECK(why(spy_ops::OP_UNREST, 2) == orders::WHY_NO_CONTACT);
    state.players[0].contact[2] = 1;
    spy_ops::operations = 63 & ~(1 << spy_ops::OP_UNREST);
    DOCTEST_CHECK(why(spy_ops::OP_UNREST, 1) == orders::WHY_OFF);
    spy_ops::operations = 63;
    DOCTEST_CHECK(why(spy_ops::OP_FALSE_FLAG, 1) == orders::WHY_NEEDS_THIRD);
    DOCTEST_CHECK(why(spy_ops::OP_FALSE_FLAG, 1, 1) == orders::WHY_NEEDS_THIRD);  // the target itself
    DOCTEST_CHECK(why(spy_ops::OP_FALSE_FLAG, 1, 2) == orders::WHY_OK);
    espionage::State()->points[0][1] = 9;  // unrest costs 10
    DOCTEST_CHECK(why(spy_ops::OP_UNREST, 1) == orders::WHY_POINTS);
    espionage::State()->points[0][1] = 20;
    DOCTEST_CHECK(why(spy_ops::OP_UNREST, 1) == orders::WHY_OK);
    DOCTEST_REQUIRE(orders::Add(Op_(0, 1, spy_ops::OP_UNREST)));
    DOCTEST_REQUIRE(orders::Add(Op_(0, 1, spy_ops::OP_UNREST)));
    DOCTEST_CHECK(orders::Points_Left(0, 1) == 20 - 2 * spy_ops::Cost(spy_ops::OP_UNREST));
    DOCTEST_CHECK(why(spy_ops::OP_UNREST, 1) == orders::WHY_POINTS);                 // the orders keep the points
    DOCTEST_CHECK(why(spy_ops::OP_UNREST, 1, -1, false) == orders::WHY_OK);          // the points are there when it runs
    espionage::network = false;
    DOCTEST_CHECK(why(spy_ops::OP_UNREST, 1) == orders::WHY_OFF);
    espionage::network = true;
    state.players[0].objectives = PLAYER_OBJECTIVE_MILITARIST;
    DOCTEST_CHECK(why(spy_ops::OP_UNREST, 1) == orders::WHY_NOT_HUMAN);
    DOCTEST_CHECK(std::string(orders::Why_Key(orders::WHY_POINTS)) == "actions.spy.why.points");
}

DOCTEST_TEST_CASE("an order is carried out in spy_ops::Turn through Execute, with the same result as a computer's call") {
    s_orders_scope scope;
    int32_t points_turn = 0;
    int32_t unrest_turn = 0;
    uint32_t seed_turn = 0;
    {
        test::s_game_state state;
        Setup_(&state);
        game_random::Set_Random_Seed(777);
        DOCTEST_REQUIRE(orders::Add(Op_(0, 1, spy_ops::OP_UNREST)));
        spy_ops::Turn();
        DOCTEST_CHECK(orders::Empty());  // executed and removed
        points_turn = espionage::Points(0, 1);
        unrest_turn = spy_ops::Unrest(0);
        seed_turn = game_random::Get_Random_Seed();
        DOCTEST_CHECK(points_turn == 20);       // the points are spent
        DOCTEST_CHECK(seed_turn != 777);        // the dice were thrown
    }
    spy_ops::Clear();
    espionage::Clear();
    orders::Clear();
    {
        test::s_game_state state;
        Setup_(&state);
        game_random::Set_Random_Seed(777);
        spy_ops::Execute(0, spy_ops::OP_UNREST, 1, -1);
        DOCTEST_CHECK(espionage::Points(0, 1) == points_turn);
        DOCTEST_CHECK(spy_ops::Unrest(0) == unrest_turn);
        DOCTEST_CHECK(game_random::Get_Random_Seed() == seed_turn);
    }
}

DOCTEST_TEST_CASE("orders run in the order given; one that is impossible is removed with no effect and no dice") {
    s_orders_scope scope;
    test::s_game_state state;
    Setup_(&state);
    espionage::State()->points[0][1] = 10;  // enough for one unrest
    DOCTEST_REQUIRE(orders::Add(Op_(0, 1, spy_ops::OP_UNREST)));
    DOCTEST_REQUIRE(orders::Add(Op_(0, 1, spy_ops::OP_UNREST)));  // the points are used up by the first
    game_random::Set_Random_Seed(4242);
    spy_ops::Turn();
    DOCTEST_CHECK(orders::Empty());
    DOCTEST_CHECK(espionage::Points(0, 1) == 0);
    const uint32_t after_two = game_random::Get_Random_Seed();

    // Only the impossible order: nothing is thrown and nothing is spent.
    spy_ops::Clear();
    espionage::State()->points[0][1] = 5;
    DOCTEST_REQUIRE(orders::Add(Op_(0, 1, spy_ops::OP_UNREST)));
    state.players[0].spies[1] = 0;  // the spies are gone
    game_random::Set_Random_Seed(4242);
    spy_ops::Turn();
    DOCTEST_CHECK(orders::Empty());
    DOCTEST_CHECK(espionage::Points(0, 1) == 5);  // nothing was spent
    DOCTEST_CHECK(game_random::Get_Random_Seed() == 4242);
    DOCTEST_CHECK(after_two != 4242);
}

DOCTEST_TEST_CASE("the setting off executes nothing") {
    s_orders_scope scope;
    test::s_game_state state;
    Setup_(&state);
    DOCTEST_REQUIRE(orders::Add(Op_(0, 1, spy_ops::OP_UNREST)));
    DOCTEST_REQUIRE(orders::Add(Smear_(0, 1)));
    orders::enabled = false;
    game_random::Set_Random_Seed(99);
    spy_ops::Turn();
    secrets::Turn();
    DOCTEST_CHECK(orders::State()->count == 2);
    DOCTEST_CHECK(espionage::Points(0, 1) == 30);
    DOCTEST_CHECK(game_random::Get_Random_Seed() == 99);
}

DOCTEST_TEST_CASE("smear: one campaign in a period, run in secrets::Turn through Smear") {
    s_orders_scope scope;
    test::s_game_state state;
    Setup_(&state);
    DOCTEST_REQUIRE(orders::Add(Smear_(0, 1)));
    DOCTEST_CHECK_FALSE(orders::Add(Smear_(0, 2)));  // one campaign is ordered already
    DOCTEST_CHECK(orders::Why_Not(orders::KIND_SMEAR, 0, 1, 0, -1, true) == orders::WHY_SMEAR_WAIT);
    game_random::Set_Random_Seed(31);
    secrets::Turn();  // stardate 35001: the computers' campaigns run on this phase; none has spies or a foe here
    DOCTEST_CHECK(orders::Empty() == false);  // last_smear is kept
    DOCTEST_CHECK(orders::Count(0) == 0);
    DOCTEST_CHECK(orders::State()->last_smear[0] == 35001);
    DOCTEST_CHECK(espionage::Points(0, 1) == 10);  // the cost of a campaign was paid
    DOCTEST_CHECK_FALSE(orders::Add(Smear_(0, 1)));  // the same turn
    MOX::stardate = 35010;
    DOCTEST_CHECK_FALSE(orders::Add(Smear_(0, 1)));  // 9 turns later
    MOX::stardate = 35011;
    DOCTEST_CHECK(orders::Add(Smear_(0, 1)));        // a period later
    // Too few points at the time: dropped, no campaign counted.
    orders::State()->last_smear[0] = 0;
    espionage::State()->points[0][1] = 5;
    secrets::Turn();
    DOCTEST_CHECK(orders::Count(0) == 0);
    DOCTEST_CHECK(orders::State()->last_smear[0] == 0);
    DOCTEST_CHECK(espionage::Points(0, 1) == 5);
}

DOCTEST_TEST_CASE("estimate: the mentat's chance is the dice rule's") {
    s_orders_scope scope;
    test::s_game_state state;
    Setup_(&state);
    const int32_t expect = dice::Success_Chance_Percent(dice::ROLL_TWO_D10, spy_ops::Bonus(0, 1),
        spy_ops::Difficulty(0, spy_ops::OP_UNREST, 1));
    DOCTEST_CHECK(orders::Estimate_Percent(orders::KIND_SPY_OP, 0, 1, spy_ops::OP_UNREST) == expect);
    const int32_t smear = dice::Success_Chance_Percent(dice::ROLL_TWO_D10, spy_ops::Bonus(0, 1),
        spy_ops::Difficulty(0, spy_ops::OP_FALSE_FLAG, 1));
    DOCTEST_CHECK(orders::Estimate_Percent(orders::KIND_SMEAR, 0, 1, 0) == smear);
    DOCTEST_CHECK(orders::Cost(orders::KIND_SMEAR, 0) == 20);
    DOCTEST_CHECK(orders::Cost(orders::KIND_SPY_OP, spy_ops::OP_UNREST) == spy_ops::Cost(spy_ops::OP_UNREST));
}

DOCTEST_TEST_CASE("a game without a human draws and plays exactly as before") {
    // All computers, spies and points everywhere, a computer turn (stardate ends in 0, smear phase 1): the setting
    // changes nothing, because no order can exist.
    uint32_t seed_off = 0;
    uint32_t seed_on = 0;
    int32_t points_off = 0;
    int32_t points_on = 0;
    for (const bool on : {false, true}) {
        s_orders_scope scope;
        orders::enabled = on;
        test::s_game_state state;
        Setup_(&state);
        state.players[0].objectives = PLAYER_OBJECTIVE_MILITARIST;
        for (int a = 0; a < 3; ++a) {
            for (int t = 0; t < 3; ++t) {
                if (a == t) continue;
                state.players[a].spies[t] = 4;
                espionage::State()->points[a][t] = 40;
            }
            state.players[a].relations[(a + 1) % 3] = -80;
        }
        DOCTEST_CHECK_FALSE(orders::Add(Op_(0, 1, spy_ops::OP_UNREST)));  // nobody is human
        game_random::Set_Random_Seed(2024);
        MOX::stardate = 35010;
        spy_ops::Turn();
        MOX::stardate = 35011;
        secrets::Turn();
        (on ? seed_on : seed_off) = game_random::Get_Random_Seed();
        (on ? points_on : points_off) = espionage::Points(0, 1) * 100 + espionage::Points(1, 2) * 10 + espionage::Points(2, 0);
        DOCTEST_CHECK(orders::Empty());
    }
    DOCTEST_CHECK(seed_on == seed_off);
    DOCTEST_CHECK(points_on == points_off);
}

DOCTEST_TEST_CASE("save: round trip, only with the setting on, bad payloads refused") {
    s_orders_scope scope;
    test::s_game_state state;
    Setup_(&state);
    DOCTEST_CHECK(orders::Empty());
    DOCTEST_REQUIRE(orders::Add(Op_(0, 2, spy_ops::OP_FALSE_FLAG, 1)));
    DOCTEST_REQUIRE(orders::Add(Smear_(0, 1)));
    orders::State()->last_smear[0] = 35000;
    const uint32_t size = orders::Save_Size();
    auto buffer = std::make_unique<uint8_t[]>(size);
    SERIAL::Writer_ writer(buffer.get(), size, "test overflow");
    orders::Write_Save(&writer);
    DOCTEST_REQUIRE(writer.Length() == size);
    orders::Clear();
    DOCTEST_CHECK(orders::Empty());
    SERIAL::Reader_ reader(buffer.get(), size, "test underflow", true);
    std::string error;
    DOCTEST_REQUIRE(orders::Parse_Save(&reader, &error));
    DOCTEST_CHECK(orders::Empty());  // parsed into pending only
    orders::Commit_Save();
    DOCTEST_REQUIRE(orders::State()->count == 2);
    const orders::s_order& r = orders::State()->order[0];
    DOCTEST_CHECK(r.kind == orders::KIND_SPY_OP);
    DOCTEST_CHECK(r.player == 0);
    DOCTEST_CHECK(r.target == 2);
    DOCTEST_CHECK(r.op == spy_ops::OP_FALSE_FLAG);
    DOCTEST_CHECK(r.third == 1);
    DOCTEST_CHECK(r.issued == 35001);
    DOCTEST_CHECK(orders::State()->order[1].kind == orders::KIND_SMEAR);
    DOCTEST_CHECK(orders::State()->last_smear[0] == 35000);
    DOCTEST_CHECK_FALSE(orders::Empty());

    const auto refuse = [&](uint32_t offset, uint8_t value) {
        auto bad = std::make_unique<uint8_t[]>(size);
        std::copy(buffer.get(), buffer.get() + size, bad.get());
        bad[offset] = value;
        SERIAL::Reader_ r2(bad.get(), size, "test underflow", true);
        return !orders::Parse_Save(&r2, &error);
    };
    // version (2 bytes), count, then 13 bytes a record: kind, player, target, op, third, issued (4), value (4)
    DOCTEST_CHECK(refuse(3, 0));      // kind
    DOCTEST_CHECK(refuse(3, 7));      // kind: unknown (6 is a mole hunt)
    DOCTEST_CHECK(refuse(4, 9));      // player
    DOCTEST_CHECK(refuse(4, 0xFF));
    DOCTEST_CHECK(refuse(5, 0));      // target = player
    DOCTEST_CHECK(refuse(5, 9));
    DOCTEST_CHECK(refuse(6, 14));     // operation
    DOCTEST_CHECK(refuse(7, 9));      // third
    DOCTEST_CHECK(refuse(7, 0xFE));
    DOCTEST_CHECK(refuse(11, 0x80));  // issued: negative
    DOCTEST_CHECK(refuse(15, 0x80));  // value: negative
    DOCTEST_CHECK(refuse(2, 33));     // too many records
    DOCTEST_CHECK(refuse(0, 7));      // the version
    DOCTEST_CHECK(refuse(size - 1, 0x80));  // the last smear: negative
    SERIAL::Reader_ r4(buffer.get(), size - 1, "test underflow", true);
    DOCTEST_CHECK_FALSE(orders::Parse_Save(&r4, &error));
    DOCTEST_CHECK(orders::State()->count == 2);  // the failed parses left the state alone
}

// R3, piece B: the orders on secrets are saved with the stamp of the secret; the version 1 payload is still read.
DOCTEST_TEST_CASE("secret orders: add, save round trip, bad values, version 1 payload") {
    s_orders_scope scope;
    test::s_game_state state;
    Setup_(&state);
    secrets::enabled = true;
    state.players[1].sneak_attack_planet = 5;  // player 1 plans to attack player 2: player 0 learns it
    state.players[1].sneak_attack_player = 2;
    DOCTEST_REQUIRE(secrets::Learn(0, secrets::KIND_PLAN, 1, 2, -1));
    orders::s_order o;
    o.kind = orders::KIND_SECRET;
    o.player = 0;
    o.target = 0;  // the slot
    o.op = orders::SECRET_PUBLIC;
    DOCTEST_CHECK(orders::Secret_Why(0, 0, orders::SECRET_PUBLIC, -1, true) == orders::WHY_OK);
    DOCTEST_CHECK(orders::Secret_Why(0, 0, orders::SECRET_PUBLIC, 12345, true) == orders::WHY_STALE);  // another secret
    DOCTEST_CHECK(orders::Secret_Why(0, 3, orders::SECRET_PUBLIC, -1, true) == orders::WHY_STALE);     // an empty slot
    DOCTEST_CHECK(orders::Secret_Why(1, 0, orders::SECRET_PUBLIC, -1, true) == orders::WHY_NOT_HUMAN);
    DOCTEST_CHECK(orders::Secret_Why(0, 0, orders::SECRET_OP_COUNT, -1, true) == orders::WHY_OFF);
    DOCTEST_CHECK(orders::Secret_Why(0, 0, orders::SECRET_BLACKMAIL_VOTE, -1, true) == orders::WHY_NO_VOTE);  // no session
    DOCTEST_REQUIRE(orders::Add(o));
    DOCTEST_CHECK(orders::State()->order[0].value == 35001);  // the stamp of the secret
    DOCTEST_CHECK(orders::Secret_Why(0, 0, orders::SECRET_SELL, -1, true) == orders::WHY_ORDERED);
    DOCTEST_CHECK_FALSE(orders::Add(o));                      // one order for a secret
    DOCTEST_CHECK(orders::Cost(orders::KIND_SECRET, orders::SECRET_PUBLIC) == 0);

    const uint32_t size = orders::Save_Size();
    auto buffer = std::make_unique<uint8_t[]>(size);
    SERIAL::Writer_ writer(buffer.get(), size, "test overflow");
    orders::Write_Save(&writer);
    DOCTEST_REQUIRE(writer.Length() == size);
    orders::Clear();
    SERIAL::Reader_ reader(buffer.get(), size, "test underflow", true);
    std::string error;
    DOCTEST_REQUIRE(orders::Parse_Save(&reader, &error));
    orders::Commit_Save();
    DOCTEST_REQUIRE(orders::State()->count == 1);
    const orders::s_order& r = orders::State()->order[0];
    DOCTEST_CHECK(r.kind == orders::KIND_SECRET);
    DOCTEST_CHECK(r.player == 0);
    DOCTEST_CHECK(r.target == 0);
    DOCTEST_CHECK(r.op == orders::SECRET_PUBLIC);
    DOCTEST_CHECK(r.value == 35001);

    const auto refuse = [&](uint32_t offset, uint8_t value) {
        auto bad = std::make_unique<uint8_t[]>(size);
        std::copy(buffer.get(), buffer.get() + size, bad.get());
        bad[offset] = value;
        SERIAL::Reader_ r2(bad.get(), size, "test underflow", true);
        return !orders::Parse_Save(&r2, &error);
    };
    DOCTEST_CHECK(refuse(5, 32));   // the slot out of range
    DOCTEST_CHECK(refuse(5, 0xFF));
    DOCTEST_CHECK(refuse(6, 6));    // the action out of range
    DOCTEST_CHECK_FALSE(refuse(5, 31));

    // A version 1 payload: one spy operation, no `value`.
    constexpr uint32_t v1_size = 2 + 1 + 9 + 8 * 4;
    uint8_t v1[v1_size] = {};
    SERIAL::Writer_ w1(v1, v1_size, "test overflow");
    w1.Write_Uint16(1);
    w1.Write_Uint8(1);
    w1.Write_Uint8(orders::KIND_SPY_OP);
    w1.Write_Int8(0);
    w1.Write_Int8(1);
    w1.Write_Uint8(spy_ops::OP_UNREST);
    w1.Write_Int8(-1);
    w1.Write_Int32(35000);
    for (int i = 0; i < 8; ++i) w1.Write_Int32(0);
    DOCTEST_REQUIRE(w1.Length() == v1_size);
    orders::Clear();
    SERIAL::Reader_ r1(v1, v1_size, "test underflow", true);
    DOCTEST_REQUIRE(orders::Parse_Save(&r1, &error));
    orders::Commit_Save();
    DOCTEST_REQUIRE(orders::State()->count == 1);
    DOCTEST_CHECK(orders::State()->order[0].op == spy_ops::OP_UNREST);
    DOCTEST_CHECK(orders::State()->order[0].issued == 35000);
    DOCTEST_CHECK(orders::State()->order[0].value == 0);
}

} // DOCTEST_TEST_SUITE

namespace {
    // The Diplomacy tab's modules (R4-A).
    struct s_dip_scope {
        test::s_saved_value<bool> rivalry_on{rivalry::enabled};
        test::s_saved_value<int32_t> rivalry_opinion{rivalry::opinion_value};
        test::s_saved_value<bool> pacts_on{pacts::enabled};
        test::s_saved_value<int32_t> pacts_opinion{pacts::opinion_min};
        test::s_saved_value<int32_t> guarantees{pacts::guarantees_max};
        test::s_saved_value<bool> embargo_on{embargo::enabled};
        test::s_saved_value<int32_t> embargo_opinion{embargo::opinion_value};
        test::s_saved_value<int32_t> embargo_min{embargo::min_turns};

        s_dip_scope() {
            rivalry::Clear();
            pacts::Clear();
            embargo::Clear();
            rivalry::enabled = true;
            rivalry::opinion_value = -20;
            pacts::enabled = true;
            pacts::opinion_min = 20;
            pacts::guarantees_max = 2;
            embargo::enabled = true;
            embargo::opinion_value = -30;
            embargo::min_turns = 20;
        }
        ~s_dip_scope() {
            rivalry::Clear();
            pacts::Clear();
            embargo::Clear();
        }
    };

    void Setup_Range_(test::s_game_state* state) {
        Setup_(state);
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 3; ++j) state->players[i].within_range[j] = i == j ? 0 : 1;
        }
    }
} // namespace

DOCTEST_TEST_SUITE("human diplomacy acts") {

DOCTEST_TEST_CASE("the rival: declared through rivalry::Declare under a computer's contact conditions, replaced, dropped") {
    s_orders_scope scope;
    s_dip_scope dip;
    test::s_game_state state;
    Setup_Range_(&state);
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_RIVAL, 0, 1) == orders::DIP_OK);
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_RIVAL_DROP, 0, 1) == orders::DIP_NOTHING);
    DOCTEST_CHECK(orders::Dip_Do(orders::DIP_RIVAL, 0, 1) == orders::DIP_OK);
    DOCTEST_CHECK(rivalry::Rival_Of(0) == 1);
    DOCTEST_CHECK(rivalry::Rival_Since(0) == MOX::stardate);
    DOCTEST_CHECK(opinion::Modifier(1, 0, opinion::REASON_RIVAL) == -20);  // the same effect as a computer's declaration
    DOCTEST_CHECK(rivalry::Strength_Percent(0, 1) == rivalry::strength_percent);
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_RIVAL, 0, 1) == orders::DIP_ALREADY);
    DOCTEST_CHECK(orders::Dip_Do(orders::DIP_RIVAL, 0, 2) == orders::DIP_OK);  // replaces the earlier one
    DOCTEST_CHECK(rivalry::Rival_Of(0) == 2);
    DOCTEST_CHECK(orders::Dip_Do(orders::DIP_RIVAL_DROP, 0, 2) == orders::DIP_OK);
    DOCTEST_CHECK(rivalry::Rival_Of(0) == rivalry::NO_RIVAL);
    state.players[0].treaty[1] = 3;  // peace
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_RIVAL, 0, 1) == orders::DIP_FRIENDS);
    state.players[0].treaty[1] = 0;
    state.players[0].within_range[1] = 0;
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_RIVAL, 0, 1) == orders::DIP_NO_RANGE);
    DOCTEST_CHECK(orders::Dip_Do(orders::DIP_RIVAL, 0, 1) == orders::DIP_NO_RANGE);
    DOCTEST_CHECK(rivalry::Empty());
}

DOCTEST_TEST_CASE("the pact and the guarantee: the computer's answer and the module's conditions") {
    s_orders_scope scope;
    s_dip_scope dip;
    test::s_game_state state;
    Setup_Range_(&state);
    // 1 and 2 are computers: 1 likes the human, both think ill of 2? Make 1 the partner and 2 the common threat.
    state.players[1].relations[0] = 30;
    state.players[1].relations[2] = -10;
    state.players[2].total_ship_strength[1] = 100;
    state.players[1].total_ship_strength[2] = 50;
    state.players[2].total_ship_strength[0] = 100;
    state.players[0].total_ship_strength[2] = 50;
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_PACT, 0, 1) == orders::DIP_OK);
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_PACT_END, 0, 1) == orders::DIP_NOTHING);
    state.players[1].relations[0] = 10;  // it thinks too ill of the human: the proposal may be made, the answer is no
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_PACT, 0, 1) == orders::DIP_OK);
    DOCTEST_CHECK(orders::Dip_Do(orders::DIP_PACT, 0, 1) == orders::DIP_REFUSE_OPINION);
    DOCTEST_CHECK(pacts::Empty());
    state.players[1].relations[0] = 30;
    DOCTEST_CHECK(orders::Dip_Do(orders::DIP_PACT, 0, 1) == orders::DIP_OK);
    DOCTEST_CHECK(pacts::Has_Pact(0, 1));
    DOCTEST_CHECK(pacts::Has_Pact(1, 0));
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_PACT, 0, 1) == orders::DIP_ALREADY);
    DOCTEST_CHECK(orders::Dip_Do(orders::DIP_PACT_END, 0, 1) == orders::DIP_OK);
    DOCTEST_CHECK(pacts::Empty());
    // A guarantee of 1, which 2 threatens, by a human twice as strong.
    state.players[0].total_ship_strength[1] = 300;
    state.players[1].total_ship_strength[0] = 100;
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_GUARANTEE, 0, 1) == orders::DIP_OK);
    DOCTEST_CHECK(orders::Dip_Do(orders::DIP_GUARANTEE, 0, 1) == orders::DIP_OK);
    DOCTEST_CHECK(pacts::Guarantees(0, 1));
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_GUARANTEE, 0, 1) == orders::DIP_ALREADY);
    DOCTEST_CHECK(orders::Dip_Do(orders::DIP_GUARANTEE_END, 0, 1) == orders::DIP_OK);
    DOCTEST_CHECK_FALSE(pacts::Guarantees(0, 1));
    state.players[0].total_ship_strength[1] = 150;
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_GUARANTEE, 0, 1) == orders::DIP_NOT_STRONGER);
    pacts::enabled = false;
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_PACT, 0, 1) == orders::DIP_OFF);
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_GUARANTEE, 0, 1) == orders::DIP_OFF);
}

DOCTEST_TEST_CASE("the embargo: declare on a bad name, join, leave after min_turns, treaties broken") {
    s_orders_scope scope;
    s_dip_scope dip;
    test::s_game_state state;
    Setup_Range_(&state);
    state.players[0].trade_treaty[1] = 1;
    state.players[1].trade_treaty[0] = 1;
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_EMBARGO, 0, 1) == orders::DIP_NO_GROUNDS);
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_EMBARGO_JOIN, 0, 1) == orders::DIP_NO_EMBARGO);
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_EMBARGO_LEAVE, 0, 1) == orders::DIP_NOTHING);
    state.players[0].broken_treaties_modifier[1] = -1;
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_EMBARGO, 0, 1) == orders::DIP_OK);
    state.players[0].treaty[1] = 2;  // allied
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_EMBARGO, 0, 1) == orders::DIP_FRIENDS);
    state.players[0].treaty[1] = 0;
    DOCTEST_CHECK(orders::Dip_Do(orders::DIP_EMBARGO, 0, 1) == orders::DIP_OK);
    DOCTEST_CHECK(embargo::Participates(0, 1));
    DOCTEST_CHECK(embargo::Record(1)->initiator == 0);
    DOCTEST_CHECK(state.players[0].trade_treaty[1] == 0);
    DOCTEST_CHECK(state.players[1].trade_treaty[0] == 0);
    DOCTEST_CHECK(opinion::Modifier(1, 0, opinion::REASON_EMBARGO) == -30);
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_EMBARGO, 0, 1) == orders::DIP_ALREADY);
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_EMBARGO_JOIN, 0, 1) == orders::DIP_ALREADY);
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_EMBARGO_LEAVE, 0, 1) == orders::DIP_TOO_SOON);
    MOX::stardate += 20;
    DOCTEST_CHECK(orders::Dip_Do(orders::DIP_EMBARGO_LEAVE, 0, 1) == orders::DIP_OK);
    DOCTEST_CHECK_FALSE(embargo::Active(1));  // the only member left: no embargo
    // Joining one a computer declared; a council embargo cannot be left.
    embargo::Declare(2, 1, false);
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_EMBARGO_JOIN, 0, 1) == orders::DIP_OK);
    DOCTEST_CHECK(orders::Dip_Do(orders::DIP_EMBARGO_JOIN, 0, 1) == orders::DIP_OK);
    DOCTEST_CHECK(embargo::Participates(0, 1));
    DOCTEST_CHECK(embargo::Participates(2, 1));
    embargo::Record(1)->by_council = 1;
    MOX::stardate += 100;
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_EMBARGO_LEAVE, 0, 1) == orders::DIP_COUNCIL);
    embargo::enabled = false;
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_EMBARGO_LEAVE, 0, 1) == orders::DIP_OFF);
}

DOCTEST_TEST_CASE("the acts are for a human who may act: a computer, the setting off and a network game get nothing") {
    s_orders_scope scope;
    s_dip_scope dip;
    test::s_game_state state;
    Setup_Range_(&state);
    for (uint8_t act = 0; act < orders::DIP_ACT_COUNT; ++act) {
        DOCTEST_CHECK(orders::Dip_Why(act, 1, 2) == orders::DIP_NOT_HUMAN);  // a computer
    }
    DOCTEST_CHECK(orders::Dip_Do(orders::DIP_RIVAL, 1, 2) == orders::DIP_NOT_HUMAN);
    orders::enabled = false;
    DOCTEST_CHECK(orders::Dip_Do(orders::DIP_RIVAL, 0, 1) == orders::DIP_NOT_HUMAN);
    DOCTEST_CHECK(orders::Dip_Do(orders::DIP_EMBARGO, 0, 1) == orders::DIP_NOT_HUMAN);
    orders::enabled = true;
    MOX::game_type = 2;
    DOCTEST_CHECK(orders::Dip_Do(orders::DIP_RIVAL, 0, 1) == orders::DIP_NOT_HUMAN);
    MOX::game_type = 0;
    state.players[0].contact[1] = 0;
    DOCTEST_CHECK(orders::Dip_Do(orders::DIP_RIVAL, 0, 1) == orders::DIP_NO_CONTACT);
    DOCTEST_CHECK(orders::Dip_Why(99, 0, 1) == orders::DIP_OFF);
    DOCTEST_CHECK(rivalry::Empty());
    DOCTEST_CHECK(pacts::Empty());
    DOCTEST_CHECK(embargo::Empty());
}

} // DOCTEST_TEST_SUITE

namespace {
    // The R4-B acts: marriage and secret clauses, vassalage.
    struct s_dip2_scope {
        test::s_saved_value<bool> marriages{covenants::marriages};
        test::s_saved_value<bool> clauses{covenants::secret_clauses};
        test::s_saved_value<bool> vassals_on{vassals::enabled};

        s_dip2_scope() {
            covenants::Clear();
            vassals::Clear();
            covenants::marriages = true;
            covenants::secret_clauses = true;
            vassals::enabled = true;
        }
        ~s_dip2_scope() {
            covenants::Clear();
            vassals::Clear();
        }
    };

    // The human (0) proposes to computer 1 at peace; returns whether they are married after the review turn, and what the
    // computer's own dice say for that seed.
    void Marriage_Run_(uint32_t seed, bool* married, bool* expected) {
        s_orders_scope scope;
        s_dip2_scope dip2;
        test::s_game_state state;
        Setup_Range_(&state);
        state.players[0].treaty[1] = state.players[1].treaty[0] = 1;
        state.players[1].relations[0] = 40;
        const uint32_t before = game_random::Get_Random_Seed();
        DOCTEST_CHECK(orders::Dip_Do(orders::DIP_MARRY, 0, 1) == orders::DIP_QUEUED);
        // The computers marry on every tenth turn only, and the proposal waits for it: the turns told are those until the answer is seen.
        const int32_t today = MOX::stardate;
        for (MOX::stardate = 35120; MOX::stardate < 35130; ++MOX::stardate) {
            const int32_t answered = MOX::stardate + orders::Turns_To_Answer(orders::DIP_MARRY);
            DOCTEST_CHECK(answered - 1 >= MOX::stardate);
            DOCTEST_CHECK((answered - 1) % covenants::PERIOD == covenants::PHASE);
            DOCTEST_CHECK(orders::Turns_To_Answer(orders::DIP_MARRY) <= covenants::PERIOD);
            DOCTEST_CHECK((MOX::stardate + orders::Turns_To_Answer(orders::DIP_HIRE_RAID) - 1) % world_events::HIRE_PERIOD == world_events::HIRE_PHASE);
        }
        MOX::stardate = today;
        DOCTEST_CHECK(game_random::Get_Random_Seed() == before);  // the order itself draws nothing
        DOCTEST_CHECK(covenants::Spouse(0) == -1);
        DOCTEST_CHECK(orders::Count(0) == 1);
        DOCTEST_CHECK(orders::Dip_Why(orders::DIP_MARRY, 0, 1) == orders::DIP_ORDERED);
        game_random::Set_Random_Seed(seed);
        *expected = static_cast<int32_t>(game_random::Random(100)) < covenants::MARRY_PERCENT;
        game_random::Set_Random_Seed(seed);
        MOX::stardate = 35004;
        covenants::Turn();
        DOCTEST_CHECK(orders::Count(0) == 1);  // not the review phase: the order waits
        MOX::stardate = 35003;
        covenants::Turn();
        DOCTEST_CHECK(orders::Empty());
        *married = covenants::Spouse(0) == 1;
    }
} // namespace

DOCTEST_TEST_SUITE("human diplomacy acts R4-B") {

DOCTEST_TEST_CASE("marriage: the conditions are the computer's, the proposal is an order, its dice are rolled in the review turn") {
    {
        s_orders_scope scope;
        s_dip2_scope dip2;
        test::s_game_state state;
        Setup_Range_(&state);
        DOCTEST_CHECK(orders::Dip_Why(orders::DIP_MARRY, 0, 1) == orders::DIP_NO_TREATY);
        state.players[0].treaty[1] = state.players[1].treaty[0] = 1;
        DOCTEST_CHECK(orders::Dip_Why(orders::DIP_MARRY, 0, 1) == orders::DIP_REFUSE_OPINION);  // it must think well of the human
        state.players[1].relations[0] = 40;
        DOCTEST_CHECK(orders::Dip_Why(orders::DIP_MARRY, 0, 1) == orders::DIP_OK);
        state.players[1].treaty[0] = 4;
        DOCTEST_CHECK(orders::Dip_Why(orders::DIP_MARRY, 0, 1) == orders::DIP_AT_WAR);
        state.players[1].treaty[0] = 1;
        DOCTEST_CHECK(covenants::Marry(1, 2));  // computers marry among themselves
        DOCTEST_CHECK(orders::Dip_Why(orders::DIP_MARRY, 0, 1) == orders::DIP_MARRIED);
        covenants::Clear();
        covenants::marriages = false;
        DOCTEST_CHECK(orders::Dip_Why(orders::DIP_MARRY, 0, 1) == orders::DIP_OFF);
        DOCTEST_CHECK(orders::Dip_Do(orders::DIP_MARRY, 0, 1) == orders::DIP_OFF);
        DOCTEST_CHECK(orders::Empty());
    }
    int32_t yes = 0;
    int32_t no = 0;
    for (uint32_t seed = 1; seed <= 12; ++seed) {
        bool married = false;
        bool expected = false;
        Marriage_Run_(seed, &married, &expected);
        DOCTEST_CHECK(married == expected);  // the computer's dice (MARRY_PERCENT), one roll
        (expected ? yes : no) += 1;
    }
    DOCTEST_CHECK(yes > 0);
    DOCTEST_CHECK(no > 0);
}

DOCTEST_TEST_CASE("marriage: a married human breaks it, the wronged side and the others remember") {
    s_orders_scope scope;
    s_dip2_scope dip2;
    test::s_game_state state;
    Setup_Range_(&state);
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_DIVORCE, 0, 1) == orders::DIP_NOTHING);
    DOCTEST_REQUIRE(covenants::Marry(0, 1));
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_DIVORCE, 0, 1) == orders::DIP_OK);
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_DIVORCE, 0, 2) == orders::DIP_NOTHING);
    DOCTEST_CHECK(orders::Dip_Do(orders::DIP_DIVORCE, 0, 1) == orders::DIP_OK);
    DOCTEST_CHECK(covenants::Spouse(0) == -1);
    DOCTEST_CHECK(covenants::Spouse(1) == -1);
    DOCTEST_CHECK(opinion::Modifier(1, 0, opinion::REASON_BROKE_ITS_WORD) == covenants::BROKEN_OPINION);
    DOCTEST_CHECK(opinion::Modifier(2, 0, opinion::REASON_BAD_RUMOURS) == covenants::RUMOUR_OPINION);
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_DIVORCE, 0, 1) == orders::DIP_NOTHING);
}

DOCTEST_TEST_CASE("secret clause: signed at once under the computer's terms, ended by the human; a human guarantor is not dragged to war") {
    s_orders_scope scope;
    s_dip2_scope dip2;
    test::s_game_state state;
    Setup_Range_(&state);
    state.players[1].relations[0] = 30;
    state.players[1].relations[2] = -30;
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_CLAUSE, 0, 1, 2) == orders::DIP_OK);
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_CLAUSE, 0, 1, 1) == orders::DIP_NO_CONTACT);  // the third must be another empire
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_CLAUSE_END, 0, 1, 2) == orders::DIP_NOTHING);
    state.players[1].relations[0] = 10;
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_CLAUSE, 0, 1, 2) == orders::DIP_REFUSE_OPINION);
    state.players[1].relations[0] = 30;
    state.players[1].relations[2] = 0;
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_CLAUSE, 0, 1, 2) == orders::DIP_NO_HATRED);
    state.players[1].relations[2] = -30;
    state.players[0].treaty[2] = 2;
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_CLAUSE, 0, 1, 2) == orders::DIP_ALLIED);
    state.players[0].treaty[2] = 0;
    state.players[0].treaty[1] = 4;
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_CLAUSE, 0, 1, 2) == orders::DIP_AT_WAR);
    state.players[0].treaty[1] = 0;
    DOCTEST_CHECK(orders::Dip_Do(orders::DIP_CLAUSE, 0, 1, 2) == orders::DIP_OK);
    DOCTEST_CHECK(covenants::State()->count == 2);
    const int32_t a = covenants::Find_Clause(0, 1, 2);
    const int32_t b = covenants::Find_Clause(1, 0, 2);
    DOCTEST_REQUIRE((a >= 0 && b >= 0));
    DOCTEST_CHECK(covenants::State()->clauses[a].since == MOX::stardate);  // the same record Sign makes
    DOCTEST_CHECK(covenants::State()->clauses[a].revealed == 0);
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_CLAUSE, 0, 1, 2) == orders::DIP_ALREADY);
    // 2 attacks 1: the human guarantor is not forced into a war; 2 attacks the human: computer 1 answers by its clause.
    covenants::On_Aggression(2, 1);
    DOCTEST_CHECK(state.players[0].treaty[2] < 4);
    DOCTEST_CHECK(covenants::State()->count == 2);
    DOCTEST_CHECK(orders::Dip_Do(orders::DIP_CLAUSE_END, 0, 1, 2) == orders::DIP_OK);
    DOCTEST_CHECK(covenants::Empty());
    covenants::secret_clauses = false;
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_CLAUSE, 0, 1, 2) == orders::DIP_OFF);
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_CLAUSE_END, 0, 1, 2) == orders::DIP_OFF);
}

DOCTEST_TEST_CASE("vassalage: the computer answers by the rule it applies to a computer that asks; breaking away costs opinion") {
    s_orders_scope scope;
    s_dip2_scope dip2;
    test::s_game_state state;
    Setup_Range_(&state);
    state.players[0].total_ship_strength[1] = 600;
    state.players[1].total_ship_strength[0] = 1000;
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_VASSAL_ASK, 0, 1) == orders::DIP_OK);  // the request may be made
    DOCTEST_CHECK(orders::Dip_Do(orders::DIP_VASSAL_ASK, 0, 1) == orders::DIP_REFUSE_STRONG);  // 60 % of its fleet: no need
    DOCTEST_CHECK(vassals::Overlord(0) == -1);
    state.players[0].total_ship_strength[1] = 400;
    state.players[1].relations[0] = -5;
    DOCTEST_CHECK(orders::Dip_Do(orders::DIP_VASSAL_ASK, 0, 1) == orders::DIP_REFUSE_OPINION);
    state.players[1].relations[0] = 0;
    state.players[1].treaty[0] = 4;
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_VASSAL_ASK, 0, 1) == orders::DIP_AT_WAR);
    state.players[1].treaty[0] = 0;
    state.players[1].within_range[0] = 0;
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_VASSAL_ASK, 0, 1) == orders::DIP_NO_RANGE);
    state.players[1].within_range[0] = 1;
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_VASSAL_FREE, 0, 1) == orders::DIP_NOTHING);
    DOCTEST_CHECK(orders::Dip_Do(orders::DIP_VASSAL_ASK, 0, 1) == orders::DIP_OK);
    DOCTEST_CHECK(vassals::Overlord(0) == 1);  // the same change as vassals::Bind
    DOCTEST_CHECK(state.players[0].tribute_treaty[1] == vassals::VASSAL_TRIBUTE);
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_VASSAL_ASK, 0, 2) == orders::DIP_BUSY);
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_VASSAL_FREE, 0, 2) == orders::DIP_NOTHING);
    DOCTEST_CHECK(orders::Dip_Do(orders::DIP_VASSAL_FREE, 0, 1) == orders::DIP_OK);
    DOCTEST_CHECK(vassals::Overlord(0) == -1);
    DOCTEST_CHECK(state.players[0].tribute_treaty[1] == 0);
    DOCTEST_CHECK(opinion::Modifier(1, 0, opinion::REASON_OVERLORD) == vassals::FAILED_OPINION);
    vassals::enabled = false;
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_VASSAL_ASK, 0, 1) == orders::DIP_OFF);
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_VASSAL_FREE, 0, 1) == orders::DIP_OFF);
}

DOCTEST_TEST_CASE("a game without a human draws and plays as before with the setting on: the computers marry and sign alone") {
    uint32_t seeds[2] = {};
    int16_t spouse[2] = {};
    for (const bool on : {false, true}) {
        s_orders_scope scope;
        s_dip2_scope dip2;
        orders::enabled = on;
        test::s_game_state state;
        Setup_Range_(&state);
        state.players[0].objectives = PLAYER_OBJECTIVE_MILITARIST;
        state.players[1].treaty[2] = state.players[2].treaty[1] = 1;
        state.players[1].relations[2] = state.players[2].relations[1] = 40;
        game_random::Set_Random_Seed(5);
        MOX::stardate = 35003;
        covenants::Turn();
        seeds[on ? 1 : 0] = game_random::Get_Random_Seed();
        spouse[on ? 1 : 0] = covenants::Spouse(1);
        DOCTEST_CHECK(orders::Empty());
    }
    DOCTEST_CHECK(seeds[0] == seeds[1]);
    DOCTEST_CHECK(spouse[0] == spouse[1]);
}

} // DOCTEST_TEST_SUITE
