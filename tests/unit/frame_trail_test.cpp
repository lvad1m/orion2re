#include "pch.h"

#include "doctest/doctest.h"
#include "../fixtures/game_state.h"
#include "game/advisor.h"
#include "game/dice.h"
#include "game/diplodef.h"
#include "game/frame_trail.h"
#include "game/opinion.h"
#include "game/orders.h"
#include "game/serialization.h"
#include "game/war_odds.h"

#include <algorithm>
#include <iterator>
#include <string>
#include <vector>

namespace {
    struct s_frame_scope {
        test::s_saved_value<bool> trail{frame_trail::enabled};
        test::s_saved_value<bool> opinions{opinion::enabled};
        test::s_saved_value<bool> acts{orders::enabled};
        test::s_saved_value<uint8_t> roll_kind{dice::roll_kind};
        test::s_saved_value<decltype(MOX::stardate)> date{MOX::stardate};
        test::s_saved_value<int16_t> council{diplodef::COUNCIL_FLAG};
        s_frame_scope() {
            frame_trail::Clear();
            opinion::Clear();
            frame_trail::enabled = true;
            opinion::enabled = true;
            dice::roll_kind = dice::ROLL_TWO_D10;
            diplodef::COUNCIL_FLAG = 0;
        }
        ~s_frame_scope() {
            frame_trail::Clear();
            opinion::Clear();
        }
    };

    const int32_t TRIUMPH[2] = {10, 10};
    const int32_t CATASTROPHE[2] = {1, 1};
    constexpr int16_t CULPRIT = 1;
    constexpr int16_t VICTIM = 2;
    constexpr int16_t FRAMED = 3;
    constexpr int16_t WHAT = 7;

    // Four empires that know each other, all computers; the framed one keeps four spies at home.
    void Setup_(test::s_game_state* state) {
        MOX::NUM_PLAYERS = 4;
        MOX::NUM_COLONIES = 0;
        MOX::stardate = 35050;
        for (int i = 0; i < 4; ++i) {
            state->players[i].objectives = PLAYER_OBJECTIVE_MILITARIST;
            for (int j = 0; j < 4; ++j) state->players[i].contact[j] = i == j ? 0 : 1;
        }
        state->players[FRAMED].spies[FRAMED] = 4;
    }

    void Relations_(test::s_game_state* state, int16_t a, int16_t b, int8_t value) {
        state->players[a].relations[b] = state->players[b].relations[a] = value;
    }

    // The culprit's theft from the victim, blamed on the framed empire: 12 points of their relations went from 20.
    void Frame_(test::s_game_state* state) {
        Relations_(state, VICTIM, FRAMED, 8);
        frame_trail::On_Framed(CULPRIT, VICTIM, FRAMED, frame_trail::DEED_THEFT, WHAT, -1, -9, 20);
    }
} // namespace

DOCTEST_TEST_SUITE("frame-ups") {

DOCTEST_TEST_CASE("a frame-up is kept with what it took; nothing is kept with the rule off or without a frame") {
    s_frame_scope scope;
    test::s_game_state state;
    Setup_(&state);
    frame_trail::enabled = false;
    Frame_(&state);
    DOCTEST_CHECK(frame_trail::Empty());
    frame_trail::enabled = true;
    frame_trail::On_Framed(CULPRIT, VICTIM, CULPRIT, frame_trail::DEED_THEFT, WHAT, -1, -9, 20);  // nobody was framed
    DOCTEST_CHECK(frame_trail::Empty());
    Frame_(&state);
    DOCTEST_REQUIRE(frame_trail::State()->count == 1);
    const frame_trail::s_frame& f = frame_trail::State()->frame[0];
    DOCTEST_CHECK(f.culprit == CULPRIT);
    DOCTEST_CHECK(f.framed == FRAMED);
    DOCTEST_CHECK(f.before == 20);
    DOCTEST_CHECK(f.taken == 12);
    DOCTEST_CHECK(f.penalty == 9);
    DOCTEST_CHECK(f.found == 0);
    DOCTEST_CHECK(frame_trail::Proof(FRAMED, VICTIM) < 0);  // the culprit is not known yet

    for (int i = 0; i < frame_trail::MAX_FRAMES + 3; ++i) frame_trail::On_Framed(CULPRIT, VICTIM, FRAMED, frame_trail::DEED_SABOTAGE, static_cast<int16_t>(i), 0, -5, 8);
    DOCTEST_CHECK(frame_trail::State()->count == frame_trail::MAX_FRAMES);
    DOCTEST_CHECK(frame_trail::State()->frame[0].what == 3);  // the oldest went
}

DOCTEST_TEST_CASE("only an empire with agents looks for the culprit") {
    s_frame_scope scope;
    test::s_game_state state;
    Setup_(&state);
    Frame_(&state);
    state.players[FRAMED].spies[FRAMED] = 0;
    DOCTEST_CHECK(frame_trail::Agents(FRAMED) == 0);
    DOCTEST_CHECK(frame_trail::Chance_Percent(FRAMED, CULPRIT) == 0);
    DOCTEST_CHECK_FALSE(frame_trail::Investigate(0, TRIUMPH));

    state.players[FRAMED].spies[FRAMED] = 2;
    const int32_t two = frame_trail::Chance_Percent(FRAMED, CULPRIT);
    DOCTEST_CHECK(two == dice::Success_Chance_Percent(dice::ROLL_TWO_D10, 1, frame_trail::DIFFICULTY));
    state.players[FRAMED].spies[FRAMED] = 20;
    DOCTEST_CHECK(frame_trail::Chance_Percent(FRAMED, CULPRIT) == dice::Success_Chance_Percent(dice::ROLL_TWO_D10, frame_trail::AGENTS_MAX, frame_trail::DIFFICULTY));
    state.players[CULPRIT].traits[TRAIT_SPYING_BONUS] = 20;  // a master of the trade, as the Darlok
    DOCTEST_CHECK(frame_trail::Chance_Percent(FRAMED, CULPRIT) == dice::Success_Chance_Percent(dice::ROLL_TWO_D10, frame_trail::AGENTS_MAX - 2, frame_trail::DIFFICULTY));

    DOCTEST_CHECK_FALSE(frame_trail::Investigate(0, CATASTROPHE));
    DOCTEST_CHECK(frame_trail::State()->frame[0].found == 0);
    const int32_t thought = opinion::Relations(FRAMED, CULPRIT);
    DOCTEST_CHECK(frame_trail::Investigate(0, TRIUMPH));
    DOCTEST_CHECK(opinion::Relations(FRAMED, CULPRIT) < thought);
    DOCTEST_CHECK(frame_trail::Proof(FRAMED, VICTIM) == 0);
    DOCTEST_CHECK_FALSE(frame_trail::Investigate(0, TRIUMPH));  // found is found
}

DOCTEST_TEST_CASE("the proof gives back what is not forgotten and charges the culprit") {
    s_frame_scope scope;
    test::s_game_state state;
    Setup_(&state);
    Relations_(&state, VICTIM, CULPRIT, 30);
    Frame_(&state);
    DOCTEST_REQUIRE(frame_trail::Investigate(0, TRIUMPH));
    DOCTEST_CHECK(frame_trail::Given_Back(frame_trail::State()->frame[0]) == 12);
    MOX::stardate += 4 * frame_trail::DRIFT_TURNS;  // from 20 down to a base of 0 four points are forgotten
    DOCTEST_CHECK(frame_trail::Given_Back(frame_trail::State()->frame[0]) == 8);
    Relations_(&state, VICTIM, FRAMED, 15);  // it made friends by itself meanwhile
    DOCTEST_CHECK(frame_trail::Given_Back(frame_trail::State()->frame[0]) == 1);
    Relations_(&state, VICTIM, FRAMED, 8);

    DOCTEST_CHECK(frame_trail::Shows(FRAMED, VICTIM));
    DOCTEST_CHECK(frame_trail::Answer(FRAMED, VICTIM) == frame_trail::ANSWER_RELATIONS);
    DOCTEST_CHECK(frame_trail::Show(FRAMED, VICTIM) == frame_trail::ANSWER_RELATIONS);
    DOCTEST_CHECK(state.players[VICTIM].relations[FRAMED] == 16);
    DOCTEST_CHECK(state.players[FRAMED].relations[VICTIM] == 16);
    DOCTEST_CHECK(state.players[VICTIM].relations[CULPRIT] < 30);
    DOCTEST_CHECK(frame_trail::Empty());
    DOCTEST_CHECK(frame_trail::Show(FRAMED, VICTIM) == frame_trail::ANSWER_NONE);  // once
}

DOCTEST_TEST_CASE("a computer shows its proof in its turn, a human by the act of the Diplomacy tab") {
    s_frame_scope scope;
    test::s_game_state state;
    Setup_(&state);
    Frame_(&state);
    DOCTEST_REQUIRE(frame_trail::Investigate(0, TRIUMPH));
    MOX::stardate = 35051;  // no tries on this date
    frame_trail::Turn();
    DOCTEST_CHECK(frame_trail::Empty());

    Frame_(&state);
    DOCTEST_REQUIRE(frame_trail::Investigate(0, TRIUMPH));
    state.players[FRAMED].objectives = PLAYER_OBJECTIVE_HUMAN;
    orders::enabled = true;
    frame_trail::Turn();
    DOCTEST_CHECK(frame_trail::State()->count == 1);
    orders::enabled = false;  // no tab, no button: it is shown for the human
    frame_trail::Turn();
    DOCTEST_CHECK(frame_trail::Empty());

    orders::enabled = true;
    Frame_(&state);
    DOCTEST_REQUIRE(frame_trail::Investigate(0, TRIUMPH));
    state.players[VICTIM].eliminated = 1;  // nobody is left to prove it to
    frame_trail::Turn();
    DOCTEST_CHECK(frame_trail::Empty());
}

DOCTEST_TEST_CASE("a war begun over the frame is weighed anew; a war for another cause goes on") {
    s_frame_scope scope;
    test::s_game_state state;
    Setup_(&state);
    test::s_saved_value<bool> advised{advisor::enabled};
    test::s_saved_value<bool> rule{advisor::rules_war_worth};
    advisor::enabled = true;
    advisor::rules_war_worth = true;
    const auto graph = [&](int16_t p, int32_t value) {
        s_player& player = state.players[p];
        for (int8_t* history : {player.fleet_history, player.tech_history, player.population_history}) std::fill_n(history, std::size(player.fleet_history), static_cast<int8_t>(value));
    };
    const auto war = [&](int8_t cause) {
        frame_trail::Clear();
        Frame_(&state);
        DOCTEST_REQUIRE(frame_trail::Investigate(0, TRIUMPH));
        state.players[VICTIM].treaty[FRAMED] = state.players[FRAMED].treaty[VICTIM] = 5;
        state.players[VICTIM].last_bad_diplomatic_incident[FRAMED] = cause;
        state.players[VICTIM].dishonored_flag[FRAMED] = 1;
        Relations_(&state, VICTIM, FRAMED, -60);
    };
    state.players[FRAMED].objectives = PLAYER_OBJECTIVE_HUMAN;

    graph(VICTIM, 40);
    graph(FRAMED, 60);
    war(2);  // the theft it blames on the framed empire
    DOCTEST_CHECK(frame_trail::Shows(FRAMED, VICTIM));
    DOCTEST_REQUIRE(war_odds::War_Points(VICTIM, FRAMED) <= 0);
    DOCTEST_CHECK(frame_trail::Answer(FRAMED, VICTIM) == frame_trail::ANSWER_PEACE);
    frame_trail::Show(FRAMED, VICTIM);
    DOCTEST_CHECK(state.players[VICTIM].treaty[FRAMED] == 3);
    DOCTEST_CHECK(state.players[FRAMED].treaty[VICTIM] == 3);
    DOCTEST_CHECK(state.players[VICTIM].dishonored_flag[FRAMED] == 0);

    graph(VICTIM, 120);
    graph(FRAMED, 10);
    war(2);
    DOCTEST_REQUIRE(war_odds::War_Points(VICTIM, FRAMED) > 0);
    DOCTEST_CHECK(frame_trail::Answer(FRAMED, VICTIM) == frame_trail::ANSWER_WAR);
    frame_trail::Show(FRAMED, VICTIM);
    DOCTEST_CHECK(state.players[VICTIM].treaty[FRAMED] == 5);
    DOCTEST_CHECK(state.players[VICTIM].dishonored_flag[FRAMED] == 0);
    DOCTEST_CHECK(state.players[VICTIM].last_bad_diplomatic_incident[FRAMED] == 0);

    war(9);  // the war has another cause: a computer would not show the proof now
    DOCTEST_CHECK_FALSE(frame_trail::Shows(FRAMED, VICTIM));
    DOCTEST_CHECK(frame_trail::Answer(FRAMED, VICTIM) == frame_trail::ANSWER_RELATIONS);

    war(2);
    diplodef::COUNCIL_FLAG = 3;  // the final war knows no peace
    DOCTEST_CHECK_FALSE(frame_trail::Shows(FRAMED, VICTIM));
}

DOCTEST_TEST_CASE("the trail is kept in a save, a damaged one is refused") {
    s_frame_scope scope;
    test::s_game_state state;
    Setup_(&state);
    Frame_(&state);
    frame_trail::On_Framed(FRAMED, CULPRIT, VICTIM, frame_trail::DEED_SABOTAGE, 4, 11, -20, -30);
    DOCTEST_REQUIRE(frame_trail::Investigate(0, TRIUMPH));
    std::vector<uint8_t> bytes(frame_trail::Save_Size());
    SERIAL::Writer_ writer(bytes.data(), static_cast<uint32_t>(bytes.size()), "test overflow");
    frame_trail::Write_Save(&writer);
    frame_trail::Clear();

    std::string error;
    SERIAL::Reader_ reader(bytes.data(), static_cast<uint32_t>(bytes.size()), "test underflow", true);
    DOCTEST_REQUIRE(frame_trail::Parse_Save(&reader, &error));
    DOCTEST_CHECK(frame_trail::Empty());  // until it is committed
    frame_trail::Commit_Save();
    DOCTEST_REQUIRE(frame_trail::State()->count == 2);
    DOCTEST_CHECK(frame_trail::State()->frame[0].found == 1);
    DOCTEST_CHECK(frame_trail::State()->frame[0].taken == 12);
    const frame_trail::s_frame& f = frame_trail::State()->frame[1];
    DOCTEST_CHECK(f.deed == frame_trail::DEED_SABOTAGE);
    DOCTEST_CHECK(f.what == 4);
    DOCTEST_CHECK(f.planet == 11);
    DOCTEST_CHECK(f.before == -30);
    DOCTEST_CHECK(f.turn == 35050);

    const auto refused = [&](std::vector<uint8_t> bad) {
        SERIAL::Reader_ broken(bad.data(), static_cast<uint32_t>(bad.size()), "test underflow", true);
        return !frame_trail::Parse_Save(&broken, &error);
    };
    DOCTEST_CHECK(refused(std::vector<uint8_t>(bytes.begin(), bytes.end() - 1)));
    std::vector<uint8_t> bad = bytes;
    bad[2] = 99;  // the count
    DOCTEST_CHECK(refused(bad));
    bad = bytes;
    bad[3] = bad[4];  // the culprit robbed itself
    DOCTEST_CHECK(refused(bad));
    bad = bytes;
    bad[6] = 9;  // the deed
    DOCTEST_CHECK(refused(bad));
}

} // DOCTEST_TEST_SUITE
