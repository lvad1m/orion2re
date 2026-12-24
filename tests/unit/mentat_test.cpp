#include "pch.h"

#include "doctest/doctest.h"
#include "../fixtures/game_state.h"
#include "../fixtures/texts_fixture.h"
#include "game/advisor.h"
#include "game/advisor_directive.h"
#include "game/advisor_intel.h"
#include "game/beasts.h"
#include "game/aipower.h"
#include "game/choices.h"
#include "game/council.h"
#include "game/covenants.h"
#include "game/embargo.h"
#include "game/espionage.h"
#include "game/orders.h"
#include "game/pacts.h"
#include "game/rivalry.h"
#include "game/secrets.h"
#include "game/spy_ops.h"
#include "game/vassals.h"
#include "game/world_events.h"
#include "game/crises.h"
#include "game/diplodef.h"
#include "game/hostages.h"
#include "game/mentat.h"
#include "game/mentat_economy.h"
#include "game/colbldg.h"
#include "game/colcalc.h"
#include "game/officer.h"
#include "game/techdata.h"
#include "game/texts.h"
#include "game/msg.h"
#include "game/news.h"
#include "game/opinion.h"
#include "game/legacy_world.h"
#include "game/random.h"
#include "game/spy_ranks.h"
#include "game/stability.h"
#include "game/ultimatums.h"

#include <algorithm>
#include <cstring>
#include <string>

namespace {
    // The mentat's settings, the game's globals it reads and its memory, put back at the end of each case.
    struct s_scope {
        test::s_saved_value<uint8_t> mode{mentat::mode};
        test::s_saved_value<uint8_t> detail{mentat::detail};
        test::s_saved_value<uint8_t> open_when{mentat::open_when};
        test::s_saved_value<int32_t> period{mentat::period};
        test::s_saved_value<bool> alerts{mentat::alerts};
        test::s_saved_value<uint8_t> language{text_language::language};
        test::s_saved_value<int16_t> council_flag{diplodef::COUNCIL_FLAG};
        test::s_saved_value<int16_t> council_next{diplodef::next_council_meeting_turn};
        test::s_saved_value<int8_t> game_type{MOX::game_type};
        test::s_saved_value<bool> situations{crises::situations};
        test::s_saved_value<bool> stability_enabled{stability::enabled};
        test::s_saved_value<int32_t> stability_threshold{stability::rebellion_threshold};
        test::s_saved_value<bool> choices_enabled{choices::enabled};
        test::s_saved_value<bool> opinion_enabled{opinion::enabled};
        test::s_saved_value<bool> news_enabled{news::enabled};
        test::s_saved_value<bool> beasts_enabled{beasts::enabled};

        s_scope() {
            mentat::mode = mentat::MODE_SUMMARY;
            mentat::detail = mentat::DETAIL_BRIEF;
            mentat::open_when = mentat::OPEN_CRITICAL;
            mentat::period = 5;
            mentat::alerts = true;
            beasts::enabled = true;  // the records alone are not enough (mentat.md 11.3)
            text_language::language = text_language::LANGUAGE_EN;
            MOX::game_type = 0;
            test::Load_Base_Texts();
            Clear_();
        }
        ~s_scope() {
            Clear_();
            texts::Reset();
        }
        static void Clear_() {
            mentat::Clear();
            beasts::Clear();
            ultimatums::Clear();
            hostages::Clear();
            crises::Clear();
            choices::Clear();
            opinion::Clear();
            news::Clear();
            stability::Clear();
            memset(MSG_::first_msg, 0, sizeof(MSG_::first_msg));
            memset(MSG_::n_msgs, 0, sizeof(MSG_::n_msgs));
            memset(MSG_::msgs, 0, sizeof(MSG_::msgs));
        }
    };

    // Four empires; player 0 is the human and knows 1 and 3 (2 is unknown to it); race names Aaaa, Bbbb, Cccc, Dddd.
    // One colony of the human at star 0 (100, 100). Nobody is at war.
    void Setup_(test::s_game_state* state) {
        MOX::NUM_PLAYERS = 4;
        MOX::stardate = 35100;
        MOX::PLAYER_NUM = 0;
        MOX::NUM_SHIPS = 0;
        const char* names[4] = {"Aaaa", "Bbbb", "Cccc", "Dddd"};
        for (int i = 0; i < 4; ++i) {
            s_player& player = state->players[i];
            player.objectives = i == 0 ? PLAYER_OBJECTIVE_HUMAN : PLAYER_OBJECTIVE_MILITARIST;
            player.eliminated = 0;
            player.sneak_attack_player = -1;
            player.council_voted_for = -1;
            player.officer_for_hire = -1;  // no leader offers service (initgame_rules.cpp)
            strcpy(player.race_name, names[i]);
            for (int j = 0; j < 4; ++j) {
                player.contact[j] = 0;
                player.treaty[j] = 3;
            }
        }
        state->players[0].contact[1] = 1;
        state->players[0].contact[3] = 1;
        state->players[1].contact[0] = 1;
        state->players[3].contact[0] = 1;
        state->players[0].bc = 500;
        state->players[0].surplus_bc = 20;
        state->players[0].command_points = 20;
        for (int j = 1; j < 4; ++j) state->players[0].within_range[j] = 1;
        strcpy(state->stars[0].name, "Sol");
        state->stars[0].x = 100;
        state->stars[0].y = 100;
        MOX::NUM_STARS = 1;
        state->planets[0].star_index = 0;
        state->planets[0].colony_index = 0;
        MOX::planet_count = 1;
        state->colonies[0].owner = 0;
        state->colonies[0].planet = 0;
        state->colonies[0].n_pops = 1;
        MOX::NUM_COLONIES = 1;
    }

    void War_(test::s_game_state* state, int a, int b) {
        state->players[a].treaty[b] = 4;
        state->players[b].treaty[a] = 4;
    }

    void Add_Msg_(int player, const s_MSG& msg) {
        MSG_::first_msg[player] = 0;
        MSG_::msgs[MSG_::n_msgs[player]] = msg;
        ++MSG_::n_msgs[player];
    }

    s_MSG Diplomacy_Msg_(int code, int a, int b) {
        s_MSG msg = {};
        msg.msg_type = MSG_TYPE_DIPLOMACY;
        msg.u.diplomacy.diplomacy_idx = static_cast<int8_t>(code);
        msg.u.diplomacy.plr_a = static_cast<int8_t>(a);
        msg.u.diplomacy.plr_b = static_cast<int8_t>(b);
        return msg;
    }

    // A warship of `owner` at the map point (x, y); `status` 0 in orbit at `star`.
    void Ship_(test::s_game_state* state, int index, int owner, int star, int x, int y) {
        s_ship_data& ship = state->ships[index];
        ship = s_ship_data{};
        ship.owner = static_cast<int8_t>(owner);
        ship.status = 0;
        ship.location = static_cast<int16_t>(star);
        ship.x = static_cast<int16_t>(x);
        ship.y = static_cast<int16_t>(y);
        ship.d.ship_type = SHIP_TYPE_COMBAT;
        ship.officer_index = -1;
        if (index + 1 > MOX::NUM_SHIPS) MOX::NUM_SHIPS = static_cast<int16_t>(index + 1);
    }

    // A record of the beasts (the mentat only reads them).
    void Put_Beast_(beasts::e_kind kind, int player, int target, int other, int option, int value, int started, int ends) {
        beasts::s_record r;
        r.kind = kind;
        r.player = static_cast<int8_t>(player);
        r.target = static_cast<int16_t>(target);
        r.other = static_cast<int16_t>(other);
        r.option = static_cast<int8_t>(option);
        r.value = static_cast<int16_t>(value);
        r.started = started;
        r.ends = ends;
        beasts::State()->record[beasts::State()->count++] = r;
    }

    // The unused ship slots of the fixture are zeroed (location 0, status 0): the rule that wears the harvesters down counts them.
    void Empty_Ship_Slots_(test::s_game_state* state) {
        for (s_ship_data& ship : state->ships) {
            ship.location = -1;
            ship.status = 5;
        }
    }

    // A second star (Zeta, no colony); harvesters at Sol with a base at Zeta, a predator at Zeta holding the human's ship.
    void Beasts_Records_(test::s_game_state* state) {
        strcpy(state->stars[1].name, "Zeta");
        state->stars[1].x = 400;
        MOX::NUM_STARS = 2;
        Put_Beast_(beasts::KIND_HARVESTERS, -1, 0, -1, 0, 6, MOX::stardate - 4, 0);
        Put_Beast_(beasts::KIND_BASE, -1, 1, 0, 0, 10, MOX::stardate, MOX::stardate + 3);
        Put_Beast_(beasts::KIND_AMBUSH, 0, 1, 0, 1, 2, MOX::stardate, MOX::stardate + 30);
    }

    std::vector<uint8_t> Beasts_Bytes_() {
        std::vector<uint8_t> bytes(sizeof(beasts::s_state));
        memcpy(bytes.data(), beasts::State(), bytes.size());
        return bytes;
    }

    bool Stands_(mentat::e_alert kind, mentat::s_alert* out = nullptr) {
        mentat::s_alert alert;
        const bool stands = mentat::Check(kind, 0, &alert);
        if (out != nullptr) *out = alert;
        return stands;
    }

    // Players 0..3 with 10, 6, 3 and 2 votes (21 in all, 14 needed); a session in three turns.
    void Council_(test::s_game_state* state) {
        const int16_t population[4] = {100, 60, 30, 20};
        for (int i = 0; i < 4; ++i) state->players[i].total_pop = population[i];
        MOX::stardate = 35200;
        diplodef::COUNCIL_FLAG = 1;
        diplodef::next_council_meeting_turn = 203;
    }

    bool Has_Text_(const std::string& text, const char* part) {
        return text.find(part) != std::string::npos;
    }

    std::string All_Lines_(const mentat::s_summary& summary) {
        std::string all;
        for (const mentat::s_section& section : summary.sections) {
            for (const mentat::s_text& line : section.lines) all += mentat::Utf8(line) + "\n";
        }
        for (const mentat::s_alert& alert : summary.alerts) all += mentat::Utf8(alert.text) + "\n" + mentat::Utf8(alert.why) + "\n";
        for (const mentat::s_text& line : summary.why) all += mentat::Utf8(line) + "\n";
        return all;
    }
} // namespace

DOCTEST_TEST_SUITE("mentat") {

DOCTEST_TEST_CASE("war: a war that began with you this turn") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_WAR));
    War_(&state, 0, 1);
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_WAR));  // the game said nothing this turn
    Add_Msg_(0, Diplomacy_Msg_(0, 0, 1));
    mentat::s_alert alert;
    DOCTEST_REQUIRE(Stands_(mentat::ALERT_WAR, &alert));
    DOCTEST_CHECK(mentat::Utf8(alert.text) == "War: Bbbb is at war with you now.");
    // A war between others, or a peace, is no alert; a war that ended again is none either.
    state.players[0].treaty[1] = 3;
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_WAR));
}

DOCTEST_TEST_CASE("fleet: a detected enemy fleet near a colony, stronger than your ships there") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    Ship_(&state, 0, 0, 0, 100, 100);  // yours at the colony
    Ship_(&state, 1, 1, -1, 100, 100);  // theirs, at the colony's star too
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_FLEET));  // not at war
    War_(&state, 0, 1);
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_FLEET));  // one hull each: not stronger
    Ship_(&state, 2, 1, -1, 110, 100);  // a second one, near
    mentat::s_alert alert;
    DOCTEST_REQUIRE(Stands_(mentat::ALERT_FLEET, &alert));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(alert.text), "Bbbb"));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(alert.text), "Sol"));
    DOCTEST_CHECK(mentat::Utf8(alert.why) == "Near Sol: their strength 2 against your 1 there.");
    // Far away, or a friend's fleet: no alert.
    state.ships[2].x = 400;
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_FLEET));
    state.ships[2].x = 110;
    state.players[0].treaty[1] = 3;
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_FLEET));
}

DOCTEST_TEST_CASE("council: the expected vote goes against you, or you fall a few votes short") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    Council_(&state);
    // No session close: nothing.
    diplodef::next_council_meeting_turn = 230;
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_COUNCIL_LOSE));
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_COUNCIL_SHORT));
    diplodef::next_council_meeting_turn = 203;

    // Player 0 (10 votes) is a nominee with 1 (6 votes). Member 2 is at peace with 0 and at war with 1, member 3
    // at war with 0: expected 10 + 3 = 13 votes of 14 needed, so a vote short; the rival gets 6 + 2.
    state.players[2].treaty[0] = 2;
    state.players[2].treaty[1] = 4;
    state.players[3].treaty[0] = 4;
    state.players[3].treaty[1] = 2;
    mentat::s_alert alert;
    DOCTEST_REQUIRE(Stands_(mentat::ALERT_COUNCIL_SHORT, &alert));
    DOCTEST_CHECK(mentat::Utf8(alert.text) == "Council session in 3 turns: you fall 1 vote short of the two thirds.");
    DOCTEST_CHECK(mentat::Utf8(alert.why) == "You are expected to get 13 of 21 votes, 14 are needed.");
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_COUNCIL_LOSE));

    // The rival is the bigger empire (10 votes against 6), and both members stand for it: it is elected, against 0.
    state.players[0].total_pop = 60;
    state.players[1].total_pop = 100;
    state.players[2].treaty[0] = 4;
    state.players[2].treaty[1] = 2;
    DOCTEST_REQUIRE(Stands_(mentat::ALERT_COUNCIL_LOSE, &alert));
    DOCTEST_CHECK(mentat::Utf8(alert.text) == "Council session in 3 turns: Bbbb is likely to be elected.");
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_COUNCIL_SHORT));  // 10 votes of 14: far short

    // Nobody close to two thirds: neither.
    state.players[2].treaty[1] = 4;
    state.players[3].treaty[1] = 4;
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_COUNCIL_LOSE));
}

DOCTEST_TEST_CASE("other empires' reckoning (the vote prediction, the council alerts) only at the detailed level") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    Council_(&state);
    state.players[2].treaty[0] = 2;
    state.players[2].treaty[1] = 4;
    state.players[3].treaty[0] = 4;
    state.players[3].treaty[1] = 2;
    mentat::s_alert standing;
    DOCTEST_CHECK(mentat::Check(mentat::ALERT_COUNCIL_SHORT, 0, &standing, mentat::DETAIL_DETAILED));
    for (const uint8_t level : {mentat::DETAIL_BRIEF, mentat::DETAIL_MEDIUM}) {
        mentat::s_alert alert;
        DOCTEST_CHECK_FALSE(mentat::Check(mentat::ALERT_COUNCIL_SHORT, 0, &alert, level));
        DOCTEST_CHECK_FALSE(mentat::Check(mentat::ALERT_COUNCIL_LOSE, 0, &alert, level));
        for (const mentat::s_alert& found : mentat::Find_Alerts(0, level)) {
            DOCTEST_CHECK(found.kind != mentat::ALERT_COUNCIL_SHORT);
            DOCTEST_CHECK(found.kind != mentat::ALERT_COUNCIL_LOSE);
        }
        mentat::s_summary summary;
        mentat::Build_Summary(0, level, &summary);
        const std::string all = All_Lines_(summary);
        DOCTEST_CHECK(Has_Text_(all, "Council session in 3 turns; the nominees are Aaaa (10 votes) and Bbbb (6 votes)."));
        DOCTEST_CHECK_FALSE(Has_Text_(all, "expected"));  // no prediction
        DOCTEST_CHECK_FALSE(Has_Text_(all, "needed"));
        DOCTEST_CHECK(summary.why.empty());
    }
    mentat::s_summary detailed;
    mentat::Build_Summary(0, mentat::DETAIL_DETAILED, &detailed);
    DOCTEST_CHECK(Has_Text_(All_Lines_(detailed), "you are a nominee"));
    bool short_alert = false;
    for (const mentat::s_alert& found : detailed.alerts) short_alert = short_alert || found.kind == mentat::ALERT_COUNCIL_SHORT;
    DOCTEST_CHECK(short_alert);
    // The opinion reasons likewise.
    opinion::enabled = true;
    opinion::Add(1, 0, opinion::REASON_EMBARGO, -20);
    for (const uint8_t level : {mentat::DETAIL_BRIEF, mentat::DETAIL_MEDIUM}) {
        mentat::s_summary summary;
        mentat::Build_Summary(0, level, &summary);
        DOCTEST_CHECK_FALSE(Has_Text_(All_Lines_(summary), "remembers"));
    }
    mentat::s_summary reasons;
    mentat::Build_Summary(0, mentat::DETAIL_DETAILED, &reasons);
    DOCTEST_CHECK(Has_Text_(All_Lines_(reasons), "remembers: an embargo -20."));
}

DOCTEST_TEST_CASE("unrest: rebels in a colony, or a colony in unrest") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_UNREST));
    state.colonies[0].pop[0] = 0x400 | 1;  // a rebel of empire 1
    mentat::s_alert alert;
    DOCTEST_REQUIRE(Stands_(mentat::ALERT_UNREST, &alert));
    DOCTEST_CHECK(mentat::Utf8(alert.text) == "Rebels at Sol I: 1.");
    state.colonies[0].pop[0] = 1;
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_UNREST));
    stability::enabled = true;
    stability::rebellion_threshold = -3;
    *stability::Stability_Slot(0) = -5;
    DOCTEST_REQUIRE(Stands_(mentat::ALERT_UNREST, &alert));
    DOCTEST_CHECK(mentat::Utf8(alert.text) == "Unrest is growing at Sol I.");
    *stability::Unrest_Slot(0) = static_cast<uint8_t>(stability::UNREST_TURNS);
    DOCTEST_REQUIRE(Stands_(mentat::ALERT_UNREST, &alert));
    DOCTEST_CHECK(mentat::Utf8(alert.text) == "Unrest at Sol I: the colony may secede.");
    *stability::Stability_Slot(0) = 5;
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_UNREST));
}

DOCTEST_TEST_CASE("spy: your spy was caught this turn") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_SPY));
    s_MSG msg = {};
    msg.msg_type = MSG_TYPE_LOST_ATTACKING_SPY;
    msg.u.lost_attacking_spy.player_idx = 3;
    Add_Msg_(0, msg);
    mentat::s_alert alert;
    DOCTEST_REQUIRE(Stands_(mentat::ALERT_SPY, &alert));
    DOCTEST_CHECK(mentat::Utf8(alert.text) == "Your spy was caught in the empire of Dddd: 1.");
}

DOCTEST_TEST_CASE("ultimatum and prisoner: a deadline within three turns") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_ULTIMATUM));
    ultimatums::s_state* ultimatum = ultimatums::State();
    ultimatum->count = 1;
    ultimatum->record[0].demander = 1;
    ultimatum->record[0].victim = 0;
    ultimatum->record[0].state = ultimatums::STATE_OPEN;
    ultimatum->record[0].amount = 80;
    ultimatum->record[0].deadline = MOX::stardate + 8;
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_ULTIMATUM));  // eight turns left
    ultimatum->record[0].deadline = MOX::stardate + 2;
    mentat::s_alert alert;
    DOCTEST_REQUIRE(Stands_(mentat::ALERT_ULTIMATUM, &alert));
    DOCTEST_CHECK(mentat::Utf8(alert.text) == "Ultimatum of Bbbb: 2 turns left.");
    ultimatum->record[0].victim = 3;  // somebody else's
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_ULTIMATUM));

    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_PRISONER));
    strcpy(state.leaders[5].name, "Zed");
    hostages::s_state* held = hostages::State();
    held->count = 1;
    held->held[0].leader = 5;
    held->held[0].owner = 0;
    held->held[0].holder = 1;
    held->held[0].kind = hostages::KIND_PRISONER;
    held->held[0].since = MOX::stardate - 10;
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_PRISONER));
    held->held[0].since = MOX::stardate - (hostages::PRISONER_TURNS - 2);
    DOCTEST_REQUIRE(Stands_(mentat::ALERT_PRISONER, &alert));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(alert.text), "Zed"));
    held->held[0].kind = hostages::KIND_HOSTAGE;  // a hostage comes home by itself
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_PRISONER));
}

DOCTEST_TEST_CASE("bankruptcy: the treasury runs out within three turns") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_BANKRUPTCY));
    state.players[0].bc = 500;
    state.players[0].surplus_bc = -20;
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_BANKRUPTCY));  // 25 turns
    state.players[0].bc = 50;
    mentat::s_alert alert;
    DOCTEST_REQUIRE(Stands_(mentat::ALERT_BANKRUPTCY, &alert));
    DOCTEST_CHECK(mentat::Utf8(alert.text) == "The treasury runs out in 3 turns at the present income.");
    state.players[0].bc = 90;
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_BANKRUPTCY));  // runs out in 5
    state.players[0].bc = -5;
    state.players[0].surplus_bc = 10;
    DOCTEST_REQUIRE(Stands_(mentat::ALERT_BANKRUPTCY, &alert));  // already in debt
    DOCTEST_CHECK(mentat::Utf8(alert.text) == "The treasury is in debt: -5 BC.");
}

DOCTEST_TEST_CASE("war weariness: the next stage within three turns, only in a war") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    crises::situations = true;
    crises::Extra()->scale[0].kind = crises::SCALE_WAR_WEARINESS;
    crises::Extra()->scale[0].player = 0;
    crises::Extra()->scale[0].value = 17;
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_WEARINESS));  // at peace the scale only falls
    War_(&state, 0, 1);
    mentat::s_alert alert;
    DOCTEST_REQUIRE(Stands_(mentat::ALERT_WEARINESS, &alert));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(alert.text), "stage 1"));
    crises::Extra()->scale[0].value = 5;
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_WEARINESS));
    crises::Extra()->scale[0].kind = crises::SCALE_NONE;
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_WEARINESS));
}

DOCTEST_TEST_CASE("crisis: a check of yours due next turn") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_CRISIS));
    crises::s_active& slot = crises::Slots()[0];
    slot.crisis = crises::CRISIS_ASTEROID;
    slot.player = 0;
    slot.option = 1;
    slot.result = crises::RESULT_PENDING;
    slot.due = MOX::stardate + 1;
    mentat::s_alert alert;
    DOCTEST_REQUIRE(Stands_(mentat::ALERT_CRISIS, &alert));
    DOCTEST_CHECK(mentat::Utf8(alert.text) == "A check of your crisis (asteroid) is due next turn.");
    slot.due = MOX::stardate + 3;
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_CRISIS));
    slot.due = MOX::stardate + 1;
    slot.option = -1;  // not chosen yet
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_CRISIS));
    slot.option = 1;
    slot.player = 3;  // another empire's
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_CRISIS));
}

DOCTEST_TEST_CASE("Antarans near a colony") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_ANTARANS));
    Ship_(&state, 0, 8, -1, 100, 100);
    mentat::s_alert alert;
    DOCTEST_REQUIRE(Stands_(mentat::ALERT_ANTARANS, &alert));
    DOCTEST_CHECK(mentat::Utf8(alert.text) == "Antaran ships near Sol.");
    state.ships[0].x = 500;
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_ANTARANS));
}

DOCTEST_TEST_CASE("the summary at the three levels: keys present, placeholders filled, only what the human knows") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    War_(&state, 0, 1);
    Add_Msg_(0, Diplomacy_Msg_(0, 0, 1));
    Add_Msg_(0, Diplomacy_Msg_(1, 1, 3));
    s_MSG lost = {};
    lost.msg_type = MSG_TYPE_LOST_COLONY;
    Add_Msg_(0, lost);
    // A war between two empires the human has not met (player 2 is unknown to it; 1 and 3 are known): nothing of it.
    state.players[2].treaty[3] = 4;
    state.players[3].treaty[2] = 4;
    news::enabled = true;
    news::Add(news::KIND_WAR, 2, 3, 0);
    news::Add(news::KIND_COLONY_FOUNDED, 2, -1, 4);
    // The memory of 1 about us: an embargo.
    opinion::enabled = true;
    opinion::Add(1, 0, opinion::REASON_EMBARGO, -20);
    choices::enabled = true;
    choices::s_choice pending;
    pending.module = choices::MODULE_INCIDENTS;
    pending.player = 0;
    DOCTEST_REQUIRE(choices::Add(pending));

    for (const uint8_t detail : {mentat::DETAIL_BRIEF, mentat::DETAIL_MEDIUM, mentat::DETAIL_DETAILED}) {
        mentat::s_summary summary;
        mentat::Build_Summary(0, detail, &summary);
        DOCTEST_CAPTURE(static_cast<int>(detail));
        DOCTEST_REQUIRE(!summary.sections.empty());
        const std::string all = All_Lines_(summary);
        DOCTEST_CHECK_FALSE(Has_Text_(all, "{"));
        DOCTEST_CHECK_FALSE(Has_Text_(all, "mentat."));  // no key shows through
        DOCTEST_CHECK_FALSE(Has_Text_(all, "Cccc"));     // the unknown empire is not named anywhere
        DOCTEST_CHECK(Has_Text_(all, "At war with: Bbbb."));
        DOCTEST_CHECK(Has_Text_(all, "Waiting for your decision: 1."));
        DOCTEST_CHECK(Has_Text_(all, "Colonies this turn: 1 lost."));
        DOCTEST_CHECK(Has_Text_(all, "Bbbb and Dddd made peace."));
        DOCTEST_CHECK(summary.alerts.size() == 1);  // the war with 1
        if (detail == mentat::DETAIL_BRIEF) {
            DOCTEST_CHECK(summary.sections.size() == 1);
            DOCTEST_CHECK(summary.sections[0].lines.size() >= 3);
            DOCTEST_CHECK(summary.sections[0].lines.size() <= static_cast<size_t>(mentat::MAX_LINES));
            DOCTEST_CHECK(summary.why.empty());
        } else {
            DOCTEST_CHECK(summary.sections.size() == 6);
            DOCTEST_CHECK(Has_Text_(all, "Treasury 500 BC, income 20 per turn."));
            DOCTEST_CHECK(Has_Text_(all, "No spy network yet."));
        }
        if (detail == mentat::DETAIL_DETAILED) {
            DOCTEST_CHECK(Has_Text_(all, "Bbbb: relations"));              // the reason behind the war
            DOCTEST_CHECK(Has_Text_(all, "Bbbb remembers: an embargo -20."));  // what the neighbour remembers
        } else {
            DOCTEST_CHECK(summary.why.empty());
        }
    }
    // Every line of every level has its text in both languages.
    text_language::language = text_language::LANGUAGE_RU;
    mentat::s_summary russian;
    mentat::Build_Summary(0, mentat::DETAIL_DETAILED, &russian);
    const std::string ru = All_Lines_(russian);
    DOCTEST_CHECK_FALSE(Has_Text_(ru, "mentat."));
    DOCTEST_CHECK_FALSE(Has_Text_(ru, "{"));
}

DOCTEST_TEST_CASE("the ranking and the colonies the news names are read through the viewer's eyes") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    state.players[0].total_pop = 10;
    state.players[1].total_pop = 30;
    state.players[2].total_pop = 20;
    state.players[3].total_pop = 5;
    news::enabled = true;
    news::Make_Ratings();
    mentat::s_summary summary;
    mentat::Build_Summary(0, mentat::DETAIL_BRIEF, &summary);
    const std::string all = All_Lines_(summary);
    // Among the empires it knows (0, 1 and 3) the human is second by population (1 has more, 3 less).
    DOCTEST_CHECK(Has_Text_(all, "Ranking of turn 100 among the empires you know: population #2"));
}

DOCTEST_TEST_CASE("the ranking counts the leader the galaxy news names, even one the human has not met") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    for (int j = 0; j < 4; ++j) state.players[0].contact[j] = 0;  // no empire met
    state.players[0].total_pop = 10;
    state.players[1].total_pop = 30;
    state.players[2].total_pop = 20;
    state.players[3].total_pop = 5;
    news::enabled = true;
    news::Make_Ratings();
    mentat::s_summary summary;
    mentat::Build_Summary(0, mentat::DETAIL_BRIEF, &summary);
    // The news names empire 1 first by population: the human is second among the empires it knows, not first (the
    // author's game on turn 25: "population #1" beside the news naming the Mrrshan first). Empire 2, unmet and not
    // named, is not counted.
    DOCTEST_CHECK(Has_Text_(All_Lines_(summary), "Ranking of turn 100 among the empires you know: population #2"));
}

DOCTEST_TEST_CASE("reading changes nothing: no draw from the game's random, no state altered") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    Council_(&state);
    War_(&state, 0, 1);
    Add_Msg_(0, Diplomacy_Msg_(0, 0, 1));
    Ship_(&state, 0, 0, 0, 100, 100);
    Ship_(&state, 1, 1, -1, 105, 100);
    Ship_(&state, 2, 1, -1, 105, 100);
    const std::vector<s_player> players = state.players;
    const std::vector<s_ship_data> ships = state.ships;
    const std::vector<s_colony> colonies = state.colonies;
    Beasts_Records_(&state);
    const std::vector<uint8_t> beasts_before = Beasts_Bytes_();
    game_random::Set_Random_Seed(4242);
    for (const uint8_t detail : {mentat::DETAIL_BRIEF, mentat::DETAIL_MEDIUM, mentat::DETAIL_DETAILED}) {
        mentat::s_summary summary;
        mentat::Build_Summary(0, detail, &summary);
    }
    DOCTEST_CHECK_FALSE(mentat::Find_Alerts(0).empty());
    DOCTEST_CHECK(Stands_(mentat::ALERT_BEASTS));
    DOCTEST_CHECK(Beasts_Bytes_() == beasts_before);
    DOCTEST_CHECK(game_random::Get_Random_Seed() == 4242);
    DOCTEST_CHECK(memcmp(players.data(), state.players.data(), players.size() * sizeof(s_player)) == 0);
    DOCTEST_CHECK(memcmp(ships.data(), state.ships.data(), ships.size() * sizeof(s_ship_data)) == 0);
    DOCTEST_CHECK(memcmp(colonies.data(), state.colonies.data(), colonies.size() * sizeof(s_colony)) == 0);
}

DOCTEST_TEST_CASE("off, and off in a network game") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    state.players[0].bc = 10;
    state.players[0].surplus_bc = -9;  // a critical situation stands
    DOCTEST_CHECK(mentat::Available());
    mentat::mode = mentat::MODE_OFF;
    DOCTEST_CHECK_FALSE(mentat::Available());
    mentat::Turn_Start(0);
    DOCTEST_CHECK(mentat::Current() == nullptr);
    DOCTEST_CHECK(mentat::Alert_Step(0, false) == 0);
    mentat::mode = mentat::MODE_SUMMARY;
    MOX::game_type = 2;  // a network game: off whatever the settings say
    DOCTEST_CHECK_FALSE(mentat::Available());
    mentat::Turn_Start(0);
    DOCTEST_CHECK(mentat::Current() == nullptr);
    DOCTEST_CHECK_FALSE(mentat::Take_Open_Request());
    DOCTEST_CHECK(mentat::Alert_Step(0, false) == 0);
    MOX::game_type = 0;
    mentat::Turn_Start(0);
    DOCTEST_CHECK(mentat::Current() != nullptr);
}

DOCTEST_TEST_CASE("the start of the turn: the panel opens as the settings say, the alert shows when the panel stays closed") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    state.players[0].bc = 10;
    state.players[0].surplus_bc = -9;  // bankruptcy in 2 turns

    // critical: the panel opens by itself, so the game-style alert stays quiet.
    mentat::open_when = mentat::OPEN_CRITICAL;
    mentat::Turn_Start(0);
    DOCTEST_REQUIRE(mentat::Current() != nullptr);
    DOCTEST_CHECK(mentat::Current()->alerts.size() == 1);
    DOCTEST_CHECK(mentat::Take_Open_Request());
    DOCTEST_CHECK_FALSE(mentat::Take_Open_Request());
    DOCTEST_CHECK(mentat::Alert_Step(0, false) == 0);
    DOCTEST_CHECK(mentat::New_Count() > 0);
    mentat::Mark_Seen();
    DOCTEST_CHECK(mentat::New_Count() == 0);

    // key: the panel stays shut and the alert is offered (once built this turn, once shown).
    mentat::Clear();
    mentat::open_when = mentat::OPEN_KEY;
    mentat::Turn_Start(0);
    DOCTEST_CHECK_FALSE(mentat::Take_Open_Request());
    DOCTEST_CHECK(mentat::Alert_Step(0, false) == 1);
    DOCTEST_CHECK(mentat::Alert_Text(*mentat::Current()) == "Mentat: The treasury runs out in 2 turns at the present income. (F11 for details)");
    mentat::alerts = false;  // the setting of the alert line
    DOCTEST_CHECK(mentat::Alert_Step(0, false) == 0);
    mentat::alerts = true;

    // every turn, and every N turns.
    mentat::Clear();
    mentat::open_when = mentat::OPEN_TURN;
    mentat::Turn_Start(0);
    DOCTEST_CHECK(mentat::Take_Open_Request());
    mentat::Clear();
    mentat::open_when = mentat::OPEN_PERIOD;
    mentat::period = 5;
    MOX::stardate = 35103;
    mentat::Turn_Start(0);
    DOCTEST_CHECK_FALSE(mentat::Take_Open_Request());
    MOX::stardate = 35105;
    mentat::Turn_Start(0);
    DOCTEST_CHECK(mentat::Take_Open_Request());

    // No alert on a quiet turn, whatever the settings.
    mentat::Clear();
    state.players[0].surplus_bc = 5;
    mentat::open_when = mentat::OPEN_KEY;
    mentat::Turn_Start(0);
    DOCTEST_CHECK(mentat::Alert_Step(0, false) == 0);
    DOCTEST_CHECK(mentat::Current()->alerts.empty());
    // A computer empire is never given a summary.
    mentat::Clear();
    mentat::Turn_Start(1);
    DOCTEST_CHECK(mentat::Current() == nullptr);
}

DOCTEST_TEST_CASE("texts: the alert line in the game's bytes (CP866 in Russian), the panel in UTF-8") {
    s_scope scope;
    const mentat::s_text debt{"mentat.alert.bankrupt_now", {{"bc", "-5"}}};
    text_language::language = text_language::LANGUAGE_EN;
    DOCTEST_CHECK(mentat::Game(debt) == "The treasury is in debt: -5 BC.");
    DOCTEST_CHECK(mentat::Utf8(debt) == "The treasury is in debt: -5 BC.");
    text_language::language = text_language::LANGUAGE_RU;
    const std::string utf8 = "Казна в долгу: -5 МК.";
    std::string cp866;
    DOCTEST_REQUIRE(text_language::From_Utf8(utf8, &cp866));
    DOCTEST_CHECK(mentat::Utf8(debt) == utf8);
    DOCTEST_CHECK(mentat::Game(debt) == cp866);
    DOCTEST_CHECK(cp866 != utf8);
    // The game's own names (CP866 bytes in a Russian game) become UTF-8 in the panel and stay bytes in the alert.
    std::string name;
    DOCTEST_REQUIRE(text_language::From_Utf8("Люди", &name));
    const mentat::s_text war{"mentat.alert.war", {{"name", name}}};
    DOCTEST_CHECK(mentat::Utf8(war) == "Война: Люди теперь воюет с вами.");
    DOCTEST_CHECK(mentat::Game(war).find(name) != std::string::npos);
    DOCTEST_CHECK(text_language::To_Utf8(name) == "Люди");
    text_language::language = text_language::LANGUAGE_EN;
    DOCTEST_CHECK(text_language::To_Utf8("Abc") == "Abc");
    // Get_Utf8 falls back to English like Get.
    DOCTEST_REQUIRE(texts::Load_Source(text_language::LANGUAGE_EN, R"({only_en: "English only"})"));
    text_language::language = text_language::LANGUAGE_RU;
    DOCTEST_CHECK(std::string(texts::Get_Utf8("only_en")) == "English only");
}

}

// ---- M2: the advice ----

namespace {
    // Whatever the mentat tells the human to do comes with its reason (the author's word of 24.12.2026). Every scenario of
    // this file goes through it; without the texts loaded only the keys are looked at.
    void Explained_(const mentat::s_text& text, const mentat::s_text& why) {
        DOCTEST_INFO(text.key);
        DOCTEST_CHECK_FALSE(why.key.empty());
        if (mentat::Utf8(text) != text.key) DOCTEST_CHECK(mentat::Utf8(why) != why.key);
    }

    // The advice of player 0 at `detail`, no cut (detailed) unless asked.
    std::vector<mentat::s_advice> Advice_(uint8_t detail = mentat::DETAIL_DETAILED) {
        std::vector<mentat::s_advice> advice;
        mentat::Build_Advice(0, detail, &advice);
        for (const mentat::s_advice& line : advice) Explained_(line.text, line.why);
        return advice;
    }

    const mentat::s_advice* Find_(const std::vector<mentat::s_advice>& advice, mentat::e_advice kind) {
        for (const mentat::s_advice& line : advice) {
            if (line.kind == kind) return &line;
        }
        return nullptr;
    }

    // A fighting ship of `owner`: three beams of damage 10 (the tables of the game are empty in a test).
    void Armed_Ship_(test::s_game_state* state, int index, int owner, int star, int x, int y) {
        Ship_(state, index, owner, star, x, y);
        s_ship_weapons& mount = state->ships[index].d.ship_weapon[0];
        mount.type = 2;
        mount.count = 3;
        mount.current_count = 3;
    }

    struct s_weapon_scope {
        s_tech_weapon_data saved = TECHDATA::weapons[2];
        s_weapon_scope() {
            TECHDATA::weapons[2].max_damage = 10;
            TECHDATA::weapons[2].type = WEAPON_TYPE_BEAM;
        }
        ~s_weapon_scope() { TECHDATA::weapons[2] = saved; }
    };

    // The bytes of what the advisor keeps per empire: its directives and the memory of ships seen in battle.
    struct s_directive_table_ {
        std::vector<uint8_t> bytes;
        void Take() {
            bytes.clear();
            for (uint8_t p = 0; p < MAX_PLAYERS; ++p) {
                const advisor::s_directive* directive = advisor::Get_Directive(p);
                const uint8_t has = directive != nullptr ? 1 : 0;
                bytes.push_back(has);
                if (directive != nullptr) {
                    const uint8_t* raw = reinterpret_cast<const uint8_t*>(directive);
                    bytes.insert(bytes.end(), raw, raw + sizeof(advisor::s_directive));
                }
                for (uint8_t q = 0; q < MAX_PLAYERS; ++q) {
                    const advisor::s_seen_ships& seen = advisor::Seen_Ships(p, q);
                    const uint8_t* raw = reinterpret_cast<const uint8_t*>(&seen);
                    bytes.insert(bytes.end(), raw, raw + sizeof(advisor::s_seen_ships));
                }
            }
        }
        bool Same(const s_directive_table_& other) const { return bytes == other.bytes; }
    };

    // Texts of every line, for the checks that no key or placeholder shows.
    std::string Advice_Texts_(const std::vector<mentat::s_advice>& advice) {
        std::string all;
        for (const mentat::s_advice& line : advice) all += mentat::Utf8(line.text) + "\n" + mentat::Utf8(line.why) + "\n";
        return all;
    }
} // namespace

DOCTEST_TEST_SUITE("mentat advice") {

DOCTEST_TEST_CASE("advice: threats first, a lost war means peace, the reasons in words") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    Ship_(&state, 0, 0, 0, 100, 100);
    Ship_(&state, 1, 1, -1, 100, 100);
    Ship_(&state, 2, 1, -1, 110, 100);
    state.colonies[0].pop[0] = 0x400 | 1;  // a rebel
    DOCTEST_CHECK(Advice_().empty() == false);  // the rebels
    War_(&state, 0, 1);
    DOCTEST_CHECK(Find_(Advice_(), mentat::ADVICE_PEACE) == nullptr);  // the war is not going badly yet
    state.players[0].ship_war_losses[1] = 4;
    const std::vector<mentat::s_advice> advice = Advice_();
    const mentat::s_advice* defend = Find_(advice, mentat::ADVICE_DEFEND);
    const mentat::s_advice* peace = Find_(advice, mentat::ADVICE_PEACE);
    const mentat::s_advice* unrest = Find_(advice, mentat::ADVICE_UNREST);
    DOCTEST_REQUIRE(defend != nullptr);
    DOCTEST_REQUIRE(peace != nullptr);
    DOCTEST_REQUIRE(unrest != nullptr);
    DOCTEST_CHECK(mentat::Utf8(defend->text) == "Fleet: send ships to Sol.");
    DOCTEST_CHECK(mentat::Utf8(defend->why) ==
                  "Near Sol: their strength 2 against your 1 there. Left alone, the colony can be bombarded or invaded.");
    DOCTEST_CHECK(mentat::Utf8(peace->text) == "Diplomacy: propose peace to Bbbb.");
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(peace->why), "ships lost: yours 4, theirs 0"));
    DOCTEST_CHECK(mentat::Utf8(unrest->text) == "Colony: calm the colony at Sol I.");
    // The threats are the first lines.
    DOCTEST_REQUIRE(advice.size() >= 3);
    for (size_t i = 0; i < 3; ++i) DOCTEST_CHECK(advice[i].urgency == 0);
    for (size_t i = 1; i < advice.size(); ++i) DOCTEST_CHECK(advice[i - 1].urgency <= advice[i].urgency);
    const std::string all = Advice_Texts_(advice);
    DOCTEST_CHECK_FALSE(Has_Text_(all, "{"));
    DOCTEST_CHECK_FALSE(Has_Text_(all, "mentat."));
    DOCTEST_CHECK_FALSE(Has_Text_(all, "rule"));
    // At peace again the advice to make peace goes.
    state.players[0].treaty[1] = 3;
    state.players[1].treaty[0] = 3;
    DOCTEST_CHECK(Find_(Advice_(), mentat::ADVICE_PEACE) == nullptr);
}

DOCTEST_TEST_CASE("advice: the war is going badly when their fleet in view is stronger") {
    s_scope scope;
    s_weapon_scope weapons;
    test::s_game_state state;
    Setup_(&state);
    Armed_Ship_(&state, 0, 0, 0, 100, 100);
    Armed_Ship_(&state, 1, 1, -1, 105, 100);
    Armed_Ship_(&state, 2, 1, -1, 105, 100);
    Armed_Ship_(&state, 3, 1, -1, 105, 100);
    War_(&state, 0, 1);
    const std::vector<mentat::s_advice> advice = Advice_();
    const mentat::s_advice* peace = Find_(advice, mentat::ADVICE_PEACE);
    DOCTEST_REQUIRE(peace != nullptr);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(peace->why), "against your"));
}

DOCTEST_TEST_CASE("advice: peace in a war with an empire whose colonies the ships do not reach") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    War_(&state, 0, 1);
    DOCTEST_CHECK(Find_(Advice_(), mentat::ADVICE_PEACE) == nullptr);
    state.players[0].within_range[1] = 0;
    const std::vector<mentat::s_advice> advice = Advice_();
    const mentat::s_advice* peace = Find_(advice, mentat::ADVICE_PEACE);
    DOCTEST_REQUIRE(peace != nullptr);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(peace->text), "propose peace to Bbbb."));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(peace->why), "your ships do not reach that empire's colonies"));
    // Within reach, but the war's weariness costs BC every turn and the treasury shrinks (the author's game on turn 132).
    state.players[0].within_range[1] = 1;
    crises::situations = true;
    crises::Extra()->scale[0].kind = crises::SCALE_WAR_WEARINESS;
    crises::Extra()->scale[0].player = 0;
    crises::Extra()->scale[0].value = 30;
    crises::Extra()->war_since[0] = static_cast<int32_t>(MOX::stardate - 100);
    DOCTEST_REQUIRE(crises::Weariness_Cost(0) == 5);
    DOCTEST_CHECK(Find_(Advice_(), mentat::ADVICE_PEACE) == nullptr);  // 20 BC a turn come in
    state.players[0].surplus_bc = 4;
    const std::vector<mentat::s_advice> drained = Advice_();
    peace = Find_(drained, mentat::ADVICE_PEACE);
    DOCTEST_REQUIRE(peace != nullptr);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(peace->why), "The war with Bbbb costs you 5 BC a turn, and the treasury loses 1 BC a turn: peace is cheaper."));
    state.players[0].treaty[1] = 3;
    state.players[1].treaty[0] = 3;
    DOCTEST_CHECK(Find_(Advice_(), mentat::ADVICE_PEACE) == nullptr);
}

DOCTEST_TEST_CASE("advice: spies, from no spies to theft, and the new colony products") {
    s_scope scope;
    test::s_game_state state;
    test::s_saved_value<bool> counter_flag{spy_ranks::counter_agents};
    test::s_saved_value<bool> ranks_flag{spy_ranks::ranks};
    Setup_(&state);
    state.players[0].relations[1] = -10;  // the coldest: the target
    const std::vector<mentat::s_advice> none = Advice_();
    const mentat::s_advice* send = Find_(none, mentat::ADVICE_SPY_SEND);
    DOCTEST_REQUIRE(send != nullptr);
    DOCTEST_CHECK(mentat::Utf8(send->text) == "Races/spies: train spies and send them to Bbbb.");
    state.players[0].spies[0] = 2;  // two at home: send those
    const std::vector<mentat::s_advice> home = Advice_();
    DOCTEST_REQUIRE(Find_(home, mentat::ADVICE_SPY_SEND) != nullptr);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Find_(home, mentat::ADVICE_SPY_SEND)->text), "send the spies who sit at home ("));
    state.players[0].spies[0] = 0;
    state.players[0].spies[1] = 2;
    const std::vector<mentat::s_advice> some = Advice_();
    const mentat::s_advice* steal = Find_(some, mentat::ADVICE_SPY_STEAL);
    DOCTEST_REQUIRE(steal != nullptr);
    DOCTEST_CHECK(mentat::Utf8(steal->text) == "Races/spies: set your spies at Bbbb (2 now) to steal technology.");
    DOCTEST_CHECK(Find_(some, mentat::ADVICE_SPY_SEND) == nullptr);
    // In a war the spies sabotage.
    War_(&state, 0, 1);
    DOCTEST_CHECK(Find_(Advice_(), mentat::ADVICE_SPY_SABOTAGE) != nullptr);
    War_(&state, 0, 1);
    state.players[0].treaty[1] = 3;
    state.players[1].treaty[0] = 3;
    // A caught spy and a counter-agent; a resident for the empire the spies work in (the products need the flags and the tech).
    DOCTEST_CHECK(Find_(Advice_(), mentat::ADVICE_COUNTER_AGENT) == nullptr);
    DOCTEST_CHECK(Find_(Advice_(), mentat::ADVICE_RESIDENT) == nullptr);
    spy_ranks::counter_agents = true;
    spy_ranks::ranks = true;
    state.players[0].tech_applications[TECH_APP_SPY_NETWORK] = TECH_RESEARCH_STATUS_RESEARCHED;
    s_MSG msg = {};
    msg.msg_type = MSG_TYPE_LOST_ATTACKING_SPY;
    msg.u.lost_attacking_spy.player_idx = 1;
    Add_Msg_(0, msg);
    const std::vector<mentat::s_advice> products = Advice_();
    const mentat::s_advice* counter = Find_(products, mentat::ADVICE_COUNTER_AGENT);
    const mentat::s_advice* resident = Find_(products, mentat::ADVICE_RESIDENT);
    DOCTEST_REQUIRE(counter != nullptr);
    DOCTEST_REQUIRE(resident != nullptr);
    DOCTEST_CHECK(mentat::Utf8(counter->text) == "Colony: build a counter-agent at Sol I.");
    DOCTEST_CHECK(mentat::Utf8(resident->text) == "Colony: build a resident at Sol I for Bbbb.");
}

DOCTEST_TEST_CASE("advice: the diplomacy screen's chances, one proposal per neighbour") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    state.players[0].relations[1] = 70;
    state.players[0].relations[3] = 25;
    std::vector<mentat::s_advice> advice = Advice_();
    const mentat::s_advice* alliance = Find_(advice, mentat::ADVICE_ALLIANCE);
    const mentat::s_advice* trade = Find_(advice, mentat::ADVICE_TRADE);
    DOCTEST_REQUIRE(alliance != nullptr);
    DOCTEST_REQUIRE(trade != nullptr);
    DOCTEST_CHECK(mentat::Utf8(alliance->text) == "Diplomacy: propose an alliance to Bbbb.");
    DOCTEST_CHECK(mentat::Utf8(trade->text) == "Diplomacy: propose a trade treaty to Dddd.");
    DOCTEST_CHECK(Find_(advice, mentat::ADVICE_RESEARCH_TREATY) == nullptr);
    state.players[0].relations[3] = 45;
    DOCTEST_CHECK(Find_(Advice_(), mentat::ADVICE_RESEARCH_TREATY) != nullptr);
    // A treaty already made is not proposed again; no treaty at all asks for a pact first.
    state.players[0].trade_treaty[3] = 1;
    state.players[0].research_treaty[3] = 1;
    state.players[0].treaty[1] = 2;
    state.players[0].research_treaty[1] = 1;
    state.players[0].trade_treaty[1] = 1;
    advice = Advice_();
    DOCTEST_CHECK(Find_(advice, mentat::ADVICE_ALLIANCE) == nullptr);
    DOCTEST_CHECK(Find_(advice, mentat::ADVICE_TRADE) == nullptr);
    DOCTEST_CHECK(Find_(advice, mentat::ADVICE_RESEARCH_TREATY) == nullptr);
    state.players[0].treaty[3] = 0;
    DOCTEST_CHECK(Find_(Advice_(), mentat::ADVICE_PACT) != nullptr);
    // A repulsive race, theirs or yours, has no treaty on the diplomacy screen (the author's game: a pact with the Silicoids).
    state.players[3].traits[TRAIT_REPULSIVE] = 1;
    DOCTEST_CHECK(Find_(Advice_(), mentat::ADVICE_PACT) == nullptr);
    state.players[3].traits[TRAIT_REPULSIVE] = 0;
    state.players[0].traits[TRAIT_REPULSIVE] = 1;
    DOCTEST_CHECK(Find_(Advice_(), mentat::ADVICE_PACT) == nullptr);
    state.players[0].traits[TRAIT_REPULSIVE] = 0;
    DOCTEST_CHECK(Find_(Advice_(), mentat::ADVICE_PACT) != nullptr);
    // At war with a neighbour no treaty is offered to it.
    War_(&state, 0, 3);
    DOCTEST_CHECK(Find_(Advice_(), mentat::ADVICE_PACT) == nullptr);
}

DOCTEST_TEST_CASE("advice: famine, the treasury, waiting choices, colony ships, range research") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    state.players[0].surplus_food = -4;
    state.players[0].bc = 50;
    state.players[0].surplus_bc = -20;
    choices::enabled = true;
    choices::s_choice pending;
    pending.module = choices::MODULE_INCIDENTS;
    pending.player = 0;
    DOCTEST_REQUIRE(choices::Add(pending));
    // A free planet in reach at the colony's star, and two stars not visited yet (the early game).
    state.planets[1].star_index = 0;
    state.planets[1].colony_index = -1;
    state.planets[1].planet_type = PLANET_TYPE_PLANET;
    MOX::planet_count = 2;
    state.stars[0].visited = 1;
    state.stars[1].x = 400;
    state.stars[2].x = 800;
    MOX::NUM_STARS = 3;
    state.players[0].ship_range = 3;
    state.colonies[0].production[ECON_INDUSTRY] = 20;  // a colony ship within SHIP_TURNS
    MOX::stardate = 35050;
    // Range is a fuel cell the science screen offers (field 5 being worked on); nothing offered, no range advice.
    DOCTEST_CHECK(Find_(Advice_(), mentat::ADVICE_FOCUS) == nullptr);
    test::s_saved_value<char*> fuel_name{TECHDATA::technology_applications[TECH_APP_STANDARD_FUEL_CELLS].name};
    test::s_saved_value<int16_t> fuel_field{TECHDATA::technology_applications[TECH_APP_STANDARD_FUEL_CELLS].tech_field_id};
    TECHDATA::technology_applications[TECH_APP_STANDARD_FUEL_CELLS].name = const_cast<char*>("Fuel Cells");
    TECHDATA::technology_applications[TECH_APP_STANDARD_FUEL_CELLS].tech_field_id = 5;
    state.players[0].tech_fields[5] = 2;
    state.players[0].tech_applications[TECH_APP_STANDARD_FUEL_CELLS] = TECH_RESEARCH_STATUS_AVAILABLE;
    const std::vector<mentat::s_advice> advice = Advice_();
    DOCTEST_CHECK(Find_(advice, mentat::ADVICE_FAMINE) != nullptr);
    DOCTEST_CHECK(Find_(advice, mentat::ADVICE_BANKRUPT) != nullptr);
    DOCTEST_CHECK(Find_(advice, mentat::ADVICE_CHOICES) != nullptr);
    const mentat::s_advice* colonize = Find_(advice, mentat::ADVICE_COLONIZE);
    const mentat::s_advice* focus = Find_(advice, mentat::ADVICE_FOCUS);
    DOCTEST_REQUIRE(colonize != nullptr);
    DOCTEST_REQUIRE(focus != nullptr);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(colonize->text), "1 free planets"));
    // Only what there is: no outpost ships for 0 sites (the author's game, turn 2); an asteroid belt alone is a site.
    DOCTEST_CHECK_FALSE(Has_Text_(mentat::Utf8(colonize->text), "outpost"));
    state.planets[1].planet_type = PLANET_TYPE_ASTEROID;
    const std::vector<mentat::s_advice> only_sites = Advice_();
    const mentat::s_advice* outposts = Find_(only_sites, mentat::ADVICE_COLONIZE);
    DOCTEST_REQUIRE(outposts != nullptr);
    DOCTEST_CHECK(mentat::Utf8(outposts->text) == "Colony: build outpost ships (1 sites) within reach.");
    state.planets[1].planet_type = PLANET_TYPE_PLANET;
    // A colony ship the best builder needs more than 40 turns for is not asked for (the author's game on turn 11: 3 a turn).
    state.colonies[0].production[ECON_INDUSTRY] = 1;
    DOCTEST_REQUIRE(mentat::Best_Build_Turns(0, COLONY_PRODUCTION_COLONY_SHIP) > mentat::SHIP_TURNS);
    DOCTEST_CHECK(Find_(Advice_(), mentat::ADVICE_COLONIZE) == nullptr);
    state.colonies[0].production[ECON_INDUSTRY] = 20;
    // A colony ship in a queue, as the game queues it, covers the free planet (as Recommend; the author's game on turn 15
    // was told to build outposts for 3 sites with 2 outpost ships queued).
    const int16_t first_item = state.colonies[0].producing[0];
    Ship_(&state, 1, 0, 0, 100, 100);  // slot 1: a higher one would raise NUM_SHIPS over empty slots
    state.ships[1].status = 6;
    state.ships[1].d.ship_type = SHIP_TYPE_COLONY;
    state.colonies[0].producing[0] = COLBLDG::Colony_Production_From_Ship_Index(1);
    DOCTEST_CHECK(mentat::Settler_Ships(0, COLONY_PRODUCTION_COLONY_SHIP, SHIP_TYPE_COLONY) == 1);
    DOCTEST_CHECK(Find_(Advice_(), mentat::ADVICE_COLONIZE) == nullptr);
    // An outpost ship there takes the planet when no outpost site is in reach (Planets_Covered: the author's decision of
    // 17.12.2026); with an asteroid belt in reach it goes there and leaves the planet free. A long queue ahead of a new
    // colony ship makes it too slow.
    state.ships[1].d.ship_type = SHIP_TYPE_OUTPOST;
    DOCTEST_CHECK(Find_(Advice_(), mentat::ADVICE_COLONIZE) == nullptr);
    state.planets[2].star_index = 0;
    state.planets[2].colony_index = -1;
    state.planets[2].planet_type = PLANET_TYPE_ASTEROID;
    MOX::planet_count = 3;
    DOCTEST_CHECK(Find_(Advice_(), mentat::ADVICE_COLONIZE) != nullptr);
    state.ships[1].d.cost = 1000;
    DOCTEST_CHECK(mentat::Best_Build_Turns(0, COLONY_PRODUCTION_COLONY_SHIP) > mentat::SHIP_TURNS);
    DOCTEST_CHECK(Find_(Advice_(), mentat::ADVICE_COLONIZE) == nullptr);
    state.ships[1].status = 5;
    state.colonies[0].producing[0] = first_item;
    MOX::planet_count = 2;
    DOCTEST_CHECK(mentat::Utf8(focus->text) == "Science: research Fuel Cells for more range.");
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(focus->why), "1 of 3 stars explored"));
    // No unexplored star within the ships' range (no colony star marked here), at peace: range before the research for a
    // building, as Recommend ranks it (the author's decision of 09.12.2026); a star in reach: its usual place.
    DOCTEST_CHECK(focus->urgency == 2);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(focus->why), "no unexplored star lies within your ships' range"));
    state.stars[0].has_colony = 1;  // player 0's bit: the range is measured from Sol
    for (const int star : {1, 2}) state.stars[star].wormhole_star_id = -1;
    state.players[0].ship_range = 12;  // star 1, 10 parsecs away
    const std::vector<mentat::s_advice> in_reach = Advice_();
    DOCTEST_REQUIRE(Find_(in_reach, mentat::ADVICE_FOCUS) != nullptr);
    DOCTEST_CHECK(Find_(in_reach, mentat::ADVICE_FOCUS)->urgency == 4);
    DOCTEST_CHECK_FALSE(Has_Text_(mentat::Utf8(Find_(in_reach, mentat::ADVICE_FOCUS)->why), "no unexplored star"));
    state.stars[0].has_colony = 0;
    for (const int star : {1, 2}) state.stars[star].wormhole_star_id = 0;
    state.players[0].ship_range = 3;
    // A drive is not range; once the research is on the fuel cells the advice goes.
    state.players[0].current_research_field = 5;
    state.players[0].current_research_application = TECH_APP_STANDARD_FUEL_CELLS;
    DOCTEST_CHECK(Find_(Advice_(), mentat::ADVICE_FOCUS) == nullptr);
    state.players[0].current_research_field = 0;
    state.players[0].current_research_application = 0;
    // The Russian lines have no key or placeholder showing.
    text_language::language = text_language::LANGUAGE_RU;
    const std::string ru = Advice_Texts_(Advice_());
    DOCTEST_CHECK_FALSE(Has_Text_(ru, "mentat."));
    DOCTEST_CHECK_FALSE(Has_Text_(ru, "{"));
    DOCTEST_CHECK(Has_Text_(ru, "Колония: "));
}

DOCTEST_TEST_CASE("advice: what rests on another empire's hidden state appears only at the detailed level") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    opinion::enabled = true;
    opinion::Add(1, 0, opinion::REASON_EMBARGO, -20);  // Bbbb remembers an embargo against you
    for (const uint8_t detail : {mentat::DETAIL_BRIEF, mentat::DETAIL_MEDIUM}) {
        DOCTEST_CAPTURE(static_cast<int>(detail));
        const std::vector<mentat::s_advice> advice = Advice_(detail);
        DOCTEST_CHECK(Find_(advice, mentat::ADVICE_OPINION) == nullptr);
        for (const mentat::s_advice& line : advice) DOCTEST_CHECK_FALSE(line.estimate);
    }
    const std::vector<mentat::s_advice> detailed = Advice_(mentat::DETAIL_DETAILED);
    const mentat::s_advice* grudge = Find_(detailed, mentat::ADVICE_OPINION);
    DOCTEST_REQUIRE(grudge != nullptr);
    DOCTEST_CHECK(grudge->estimate);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(grudge->text), "an embargo"));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(grudge->text), "estimate"));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(grudge->why), "-20"));
}

DOCTEST_TEST_CASE("advice: a leader's war on a weak neighbour is an estimate, detailed only") {
    s_scope scope;
    s_weapon_scope weapons;
    test::s_saved_value<bool> phases{advisor::rules_phases};
    test::s_saved_value<int32_t> parts{advisor::phase_parts};
    test::s_game_state state;
    Setup_(&state);
    advisor::rules_phases = true;
    advisor::phase_parts = advisor::PHASE_PART_LEADER;
    MOX::stardate = 35200;
    // Three colonies and a fleet of ours; spies at both neighbours; a stronger neighbour (1) and a weak one (3) in range.
    for (int i = 1; i < 3; ++i) {
        state.planets[i].star_index = 0;
        state.planets[i].colony_index = static_cast<int16_t>(i);
        state.colonies[i].owner = 0;
        state.colonies[i].planet = static_cast<int16_t>(i);
        state.colonies[i].n_pops = 1;
    }
    MOX::planet_count = 3;
    MOX::NUM_COLONIES = 3;
    for (int i = 0; i < 4; ++i) state.players[i].total_pop = 100;
    Armed_Ship_(&state, 0, 0, 0, 100, 100);
    Armed_Ship_(&state, 1, 0, 0, 100, 100);
    Armed_Ship_(&state, 2, 1, -1, 105, 100);
    state.players[0].spies[1] = 1;
    state.players[0].spies[3] = 1;
    state.players[0].within_range[1] = 1;
    state.players[0].within_range[3] = 1;
    state.stars[0].visited = 1;
    const std::vector<mentat::s_advice> detailed = Advice_(mentat::DETAIL_DETAILED);
    const mentat::s_advice* war = Find_(detailed, mentat::ADVICE_WAR);
    DOCTEST_REQUIRE(war != nullptr);
    DOCTEST_CHECK(war->estimate);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(war->text), "Dddd"));
    DOCTEST_CHECK(Find_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_WAR) == nullptr);
    DOCTEST_CHECK(Find_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_WAR) == nullptr);
}

DOCTEST_TEST_CASE("advice: the line count by level, and none outside the advice mode") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    for (int i = 0; i < 4; ++i) state.players[i].total_pop = 100;
    state.players[0].relations[1] = 70;
    state.players[0].relations[3] = 70;
    state.players[0].surplus_food = -4;
    state.players[0].bc = 50;
    state.players[0].surplus_bc = -20;
    state.colonies[0].pop[0] = 0x400 | 1;
    choices::enabled = true;
    choices::s_choice pending;
    pending.module = choices::MODULE_INCIDENTS;
    pending.player = 0;
    DOCTEST_REQUIRE(choices::Add(pending));
    DOCTEST_CHECK(Advice_(mentat::DETAIL_BRIEF).size() == 3);
    DOCTEST_CHECK(Advice_(mentat::DETAIL_MEDIUM).size() == 6);
    DOCTEST_CHECK(Advice_(mentat::DETAIL_DETAILED).size() > 6);
    mentat::s_summary summary;
    mentat::mode = mentat::MODE_SUMMARY;
    mentat::Build_Summary(0, mentat::DETAIL_DETAILED, &summary);
    DOCTEST_CHECK(summary.advice.empty());
    mentat::mode = mentat::MODE_ADVICE;
    mentat::Build_Summary(0, mentat::DETAIL_BRIEF, &summary);
    DOCTEST_CHECK(summary.advice.size() == 3);
    mentat::Build_Summary(0, mentat::DETAIL_DETAILED, &summary);
    DOCTEST_CHECK(summary.advice.size() > 6);
}

DOCTEST_TEST_CASE("advice reads only: no draw, no game state, no ship design, no advisor table changes") {
    s_scope scope;
    s_weapon_scope weapons;
    test::s_saved_value<bool> phases{advisor::rules_phases};
    test::s_saved_value<int32_t> parts{advisor::phase_parts};
    test::s_saved_value<bool> counter_flag{spy_ranks::counter_agents};
    test::s_saved_value<bool> ranks_flag{spy_ranks::ranks};
    test::s_saved_value<uint8_t> combat_flag{MOX::settings.strategic_combat_flag};
    test::s_game_state state;
    Setup_(&state);
    Council_(&state);
    advisor::rules_phases = true;
    advisor::phase_parts = advisor::PHASE_PART_ALL;
    spy_ranks::counter_agents = true;
    spy_ranks::ranks = true;
    opinion::enabled = true;
    opinion::Add(1, 0, opinion::REASON_EMBARGO, -20);
    news::enabled = true;
    MOX::settings.strategic_combat_flag = 1;  // the case where the classic strength measure refreshes ship designs
    War_(&state, 0, 1);
    state.players[0].spies[1] = 2;
    state.players[0].ship_war_losses[1] = 5;
    Armed_Ship_(&state, 0, 0, 0, 100, 100);
    Armed_Ship_(&state, 1, 1, -1, 105, 100);
    Armed_Ship_(&state, 2, 1, -1, 105, 100);
    for (const int index : {0, 1, 2}) {
        state.ships[index].d.armor_type = 7;  // not the best the owner could have: a refresh would rewrite it
        state.ships[index].d.shield_type = 7;
        state.ships[index].d.computer_type = 7;
    }
    state.colonies[0].pop[0] = 0x400 | 1;
    s_MSG msg = {};
    msg.msg_type = MSG_TYPE_LOST_ATTACKING_SPY;
    msg.u.lost_attacking_spy.player_idx = 1;
    Add_Msg_(0, msg);

    // The probe: with the switch off the classic measure does rewrite a design (the check below can fail).
    {
        const std::vector<s_ship_data> before = state.ships;
        (void)AIPOWER::Ship_Strength_Vs_Ships(&game::current, legacy_world::Ship_Id(0), legacy_world::Player_Id(0));
        DOCTEST_CHECK(memcmp(before.data(), state.ships.data(), sizeof(s_ship_data) * 3) != 0);
        for (const int index : {0, 1, 2}) {
            state.ships[index].d.armor_type = 7;
            state.ships[index].d.shield_type = 7;
            state.ships[index].d.computer_type = 7;
        }
    }
    DOCTEST_CHECK_FALSE(AIPOWER::read_only_strength);

    const std::vector<s_player> players = state.players;
    const std::vector<s_ship_data> ships = state.ships;
    const std::vector<s_colony> colonies = state.colonies;
    const std::vector<s_planet_data> planets = state.planets;
    const std::vector<s_star_data> stars = state.stars;
    const s_current_design design = state.design;
    s_directive_table_ directives_before;
    directives_before.Take();
    game_random::Set_Random_Seed(4242);
    const int32_t stardate = MOX::stardate;
    for (const uint8_t detail : {mentat::DETAIL_BRIEF, mentat::DETAIL_MEDIUM, mentat::DETAIL_DETAILED}) {
        DOCTEST_CAPTURE(static_cast<int>(detail));
        DOCTEST_CHECK_FALSE(Advice_(detail).empty());
        mentat::s_summary summary;
        mentat::mode = mentat::MODE_ADVICE;
        mentat::Build_Summary(0, detail, &summary);
        DOCTEST_CHECK_FALSE(summary.advice.empty());
        DOCTEST_CHECK_FALSE(AIPOWER::read_only_strength);  // the switch is back
    }
    DOCTEST_CHECK(game_random::Get_Random_Seed() == 4242);
    DOCTEST_CHECK(MOX::stardate == stardate);
    DOCTEST_CHECK(memcmp(players.data(), state.players.data(), players.size() * sizeof(s_player)) == 0);
    DOCTEST_CHECK(memcmp(ships.data(), state.ships.data(), ships.size() * sizeof(s_ship_data)) == 0);
    DOCTEST_CHECK(memcmp(colonies.data(), state.colonies.data(), colonies.size() * sizeof(s_colony)) == 0);
    DOCTEST_CHECK(memcmp(planets.data(), state.planets.data(), planets.size() * sizeof(s_planet_data)) == 0);
    DOCTEST_CHECK(memcmp(stars.data(), state.stars.data(), stars.size() * sizeof(s_star_data)) == 0);
    DOCTEST_CHECK(memcmp(&design, &state.design, sizeof(s_current_design)) == 0);
    s_directive_table_ directives_after;
    directives_after.Take();
    DOCTEST_CHECK(directives_before.Same(directives_after));
}

}

// ---- M2b: advice on the actions of the human's Espionage and Diplomacy tabs ----

namespace {
    // The mechanics the tabs act through, on and cleared; put back at the end of each case.
    struct s_actions_scope {
        test::s_saved_value<bool> orders_enabled{orders::enabled};
        test::s_saved_value<bool> network{espionage::network};
        test::s_saved_value<bool> counterintelligence{espionage::counterintelligence};
        test::s_saved_value<int32_t> operations{spy_ops::operations};
        test::s_saved_value<bool> secrets_enabled{secrets::enabled};
        test::s_saved_value<bool> smear{secrets::smear};
        test::s_saved_value<bool> rivalry_enabled{rivalry::enabled};
        test::s_saved_value<bool> pacts_enabled{pacts::enabled};
        test::s_saved_value<bool> embargo_enabled{embargo::enabled};
        test::s_saved_value<bool> vassals_enabled{vassals::enabled};
        test::s_saved_value<bool> marriages{covenants::marriages};
        test::s_saved_value<bool> pirates{world_events::hired_pirates};
        test::s_saved_value<int32_t> guarantees{pacts::guarantees_max};
        test::s_saved_value<bool> clauses{covenants::secret_clauses};

        s_actions_scope() {
            Clear_();
            orders::enabled = true;
            espionage::network = true;
            espionage::counterintelligence = true;
            spy_ops::operations = 0x3FFF;
            secrets::enabled = true;
            secrets::smear = true;
            rivalry::enabled = true;
            pacts::enabled = true;
            embargo::enabled = true;
            vassals::enabled = true;
            covenants::marriages = true;
            world_events::hired_pirates = true;
            pacts::guarantees_max = 2;
            covenants::secret_clauses = true;
        }
        ~s_actions_scope() { Clear_(); }
        static void Clear_() {
            orders::Clear();
            espionage::Clear();
            spy_ops::Clear();
            secrets::Clear();
            rivalry::Clear();
            pacts::Clear();
            embargo::Clear();
            vassals::Clear();
            covenants::Clear();
            world_events::Clear();
        }
    };

    bool Has_Kind_(const std::vector<mentat::s_advice>& advice, mentat::e_advice kind) {
        return Find_(advice, kind) != nullptr;
    }

    // How many lines of the tabs' kinds (M2b) the advice holds.
    int Tab_Lines_(const std::vector<mentat::s_advice>& advice) {
        int n = 0;
        for (const mentat::s_advice& line : advice) n += line.kind >= mentat::ADVICE_NET_SABOTAGE ? 1 : 0;
        return n;
    }

    void Both_Contact_(test::s_game_state* state, int a, int b) {
        state->players[a].contact[b] = 1;
        state->players[b].contact[a] = 1;
    }

    // `count` armed ships of `owner` in sight of the colony, from ship slot `first`.
    void Fleet_(test::s_game_state* state, int first, int count, int owner) {
        for (int i = 0; i < count; ++i) Armed_Ship_(state, first + i, owner, -1, 105, 100);
        state->stars[0].visited = 1;
    }

    // Player 0 at war with 1, two spies there and 48 of the 50 network points: spent on sabotage soon.
    void Net_Setup_(test::s_game_state* state) {
        War_(state, 0, 1);
        state->players[0].spies[1] = 2;
        espionage::State()->points[0][1] = 48;
    }

    std::string Text_Of_(const std::vector<mentat::s_advice>& advice, mentat::e_advice kind) {
        const mentat::s_advice* line = Find_(advice, kind);
        return line == nullptr ? std::string() : mentat::Utf8(line->text) + " | " + mentat::Utf8(line->why);
    }
} // namespace

DOCTEST_TEST_SUITE("mentat action advice") {

DOCTEST_TEST_CASE("tab advice: nothing with human_actions off or in a network game, spy network points near their cap otherwise") {
    s_scope scope;
    s_actions_scope actions;
    test::s_game_state state;
    Setup_(&state);
    Net_Setup_(&state);
    orders::enabled = false;
    for (const uint8_t level : {mentat::DETAIL_BRIEF, mentat::DETAIL_MEDIUM, mentat::DETAIL_DETAILED}) {
        DOCTEST_CHECK(Tab_Lines_(Advice_(level)) == 0);
    }
    orders::enabled = true;
    const std::vector<mentat::s_advice> advice = Advice_();
    const mentat::s_advice* net = Find_(advice, mentat::ADVICE_NET_SABOTAGE);
    DOCTEST_REQUIRE(net != nullptr);
    DOCTEST_CHECK_FALSE(net->estimate);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(net->text), "Espionage tab"));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(net->text), "Bbbb"));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(net->why), "48 of 50"));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(net->why), "at war"));
    DOCTEST_CHECK_FALSE(Has_Text_(Advice_Texts_(advice), "{"));
    DOCTEST_CHECK_FALSE(Has_Text_(Advice_Texts_(advice), "mentat."));
    // The same at every level (it rests on the human's own state).
    DOCTEST_CHECK(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_NET_SABOTAGE));
    MOX::game_type = 2;
    DOCTEST_CHECK(Tab_Lines_(Advice_()) == 0);
    MOX::game_type = 0;
    DOCTEST_CHECK(Has_Kind_(Advice_(), mentat::ADVICE_NET_SABOTAGE));
}

DOCTEST_TEST_CASE("tab advice: no network advice where the tab refuses, or far from the cap") {
    s_scope scope;
    s_actions_scope actions;
    test::s_game_state state;
    Setup_(&state);
    Net_Setup_(&state);
    DOCTEST_REQUIRE(Has_Kind_(Advice_(), mentat::ADVICE_NET_SABOTAGE));
    espionage::State()->points[0][1] = 20;  // far from the cap
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_NET_SABOTAGE));
    espionage::State()->points[0][1] = 48;
    state.players[0].spies[1] = 0;  // no spies there: Why_Not says so
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_NET_SABOTAGE));
    state.players[0].spies[1] = 2;
    espionage::network_cap = 50;
    spy_ops::operations = 0;  // no operation enabled
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_NET_SABOTAGE));
    spy_ops::operations = 0x3FFF;
    // Two orders already given keep the points: nothing left for another.
    orders::State()->count = 2;
    for (int i = 0; i < 2; ++i) {
        orders::State()->order[i].kind = orders::KIND_SPY_OP;
        orders::State()->order[i].player = 0;
        orders::State()->order[i].target = 1;
        orders::State()->order[i].op = spy_ops::OP_SABOTAGE_SHIPYARD;
    }
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_NET_SABOTAGE));
    orders::Clear();
    // At peace with no rival and no war to plan: no operation to advise.
    state.players[0].treaty[1] = 3;
    state.players[1].treaty[0] = 3;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_NET_SABOTAGE));
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_NET_UNREST));
    // Unrest in the rival you declared.
    rivalry::Declare(0, 1);
    const std::vector<mentat::s_advice> advice = Advice_();
    DOCTEST_REQUIRE(Has_Kind_(advice, mentat::ADVICE_NET_UNREST));
    DOCTEST_CHECK(Has_Text_(Text_Of_(advice, mentat::ADVICE_NET_UNREST), "rival"));
}

DOCTEST_TEST_CASE("tab advice: data on the empire the advisor would fight") {
    s_scope scope;
    s_actions_scope actions;
    s_weapon_scope weapons;
    test::s_saved_value<bool> phases{advisor::rules_phases};
    test::s_saved_value<int32_t> parts{advisor::phase_parts};
    test::s_game_state state;
    Setup_(&state);
    advisor::rules_phases = true;
    advisor::phase_parts = advisor::PHASE_PART_LEADER;
    MOX::stardate = 35200;
    for (int i = 1; i < 3; ++i) {
        state.planets[i].star_index = 0;
        state.planets[i].colony_index = static_cast<int16_t>(i);
        state.colonies[i].owner = 0;
        state.colonies[i].planet = static_cast<int16_t>(i);
        state.colonies[i].n_pops = 1;
    }
    MOX::planet_count = 3;
    MOX::NUM_COLONIES = 3;
    for (int i = 0; i < 4; ++i) state.players[i].total_pop = 100;
    Armed_Ship_(&state, 0, 0, 0, 100, 100);
    Armed_Ship_(&state, 1, 0, 0, 100, 100);
    Armed_Ship_(&state, 2, 1, -1, 105, 100);
    state.players[0].spies[1] = 1;
    state.players[0].spies[3] = 1;
    state.players[0].within_range[1] = 1;
    state.players[0].within_range[3] = 1;
    state.stars[0].visited = 1;
    espionage::State()->points[0][3] = 49;
    const std::vector<mentat::s_advice> advice = Advice_();
    DOCTEST_REQUIRE(Find_(advice, mentat::ADVICE_WAR) != nullptr);  // the leader's war on Dddd, as in the M2 case
    const mentat::s_advice* data = Find_(advice, mentat::ADVICE_NET_DATA);
    DOCTEST_REQUIRE(data != nullptr);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(data->text), "Dddd"));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(data->why), "coming war"));
}

DOCTEST_TEST_CASE("tab advice: counterintelligence up when spies are caught or an operation hit you, down when it only costs") {
    s_scope scope;
    s_actions_scope actions;
    test::s_game_state state;
    Setup_(&state);
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_COUNTER_HEIGHTEN));
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_COUNTER_NORMAL));
    espionage::s_state* spy = espionage::State();
    for (int i = 0; i < 3; ++i) spy->catch_ring[0][i] = MOX::stardate - 3 - i;
    std::vector<mentat::s_advice> advice = Advice_();
    DOCTEST_REQUIRE(Has_Kind_(advice, mentat::ADVICE_COUNTER_HEIGHTEN));
    DOCTEST_CHECK(Has_Text_(Text_Of_(advice, mentat::ADVICE_COUNTER_HEIGHTEN), "Spies of others caught in your empire: 3"));
    DOCTEST_CHECK(Has_Text_(Text_Of_(advice, mentat::ADVICE_COUNTER_HEIGHTEN), "Espionage tab"));
    // Two catches are not enough; an operation that hit you is.
    spy->catch_ring[0][2] = 0;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_COUNTER_HEIGHTEN));
    spy->last_harm[0] = MOX::stardate - 5;
    DOCTEST_CHECK(Has_Text_(Text_Of_(Advice_(), mentat::ADVICE_COUNTER_HEIGHTEN), "operation of foreign spies hit"));
    // In the heightened mode with nothing happening it only costs: back to normal.
    espionage::Set_Mode(0, espionage::MODE_HEIGHTENED);
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_COUNTER_HEIGHTEN));  // already up
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_COUNTER_NORMAL));    // an operation hit you lately
    spy->last_harm[0] = 0;
    spy->catch_ring[0][0] = 0;
    spy->catch_ring[0][1] = 0;
    advice = Advice_();
    DOCTEST_REQUIRE(Has_Kind_(advice, mentat::ADVICE_COUNTER_NORMAL));
    DOCTEST_CHECK(Has_Text_(Text_Of_(advice, mentat::ADVICE_COUNTER_NORMAL), "2%"));
    // Catches older than the window do not count.
    espionage::Set_Mode(0, espionage::MODE_NORMAL);
    for (int i = 0; i < 3; ++i) spy->catch_ring[0][i] = MOX::stardate - espionage::CATCH_WINDOW - 1 - i;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_COUNTER_HEIGHTEN));
    // The setting off: no mode to set.
    espionage::counterintelligence = false;
    for (int i = 0; i < 3; ++i) spy->catch_ring[0][i] = MOX::stardate - 3;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_COUNTER_HEIGHTEN));
}

DOCTEST_TEST_CASE("tab advice: a smear campaign on an enemy or a rival when the council session is near") {
    s_scope scope;
    s_actions_scope actions;
    test::s_game_state state;
    Setup_(&state);
    Council_(&state);
    War_(&state, 0, 1);
    state.players[0].spies[1] = 2;
    espionage::State()->points[0][1] = 30;  // far from the cap: no operation advice, enough for a campaign (20)
    std::vector<mentat::s_advice> advice = Advice_();
    const mentat::s_advice* smear = Find_(advice, mentat::ADVICE_SMEAR);
    DOCTEST_REQUIRE(smear != nullptr);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(smear->text), "Bbbb"));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(smear->why), "council session"));
    // No session near, a campaign ordered already, too few points, no spies: none.
    diplodef::next_council_meeting_turn = 260;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_SMEAR));
    diplodef::next_council_meeting_turn = 203;
    espionage::State()->points[0][1] = 10;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_SMEAR));
    espionage::State()->points[0][1] = 30;
    orders::State()->count = 1;
    orders::State()->order[0].kind = orders::KIND_SMEAR;
    orders::State()->order[0].player = 0;
    orders::State()->order[0].target = 1;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_SMEAR));
    orders::Clear();
    state.players[0].spies[1] = 0;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_SMEAR));
    // A friend is not smeared.
    state.players[0].spies[1] = 2;
    state.players[0].treaty[1] = 3;
    state.players[1].treaty[0] = 3;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_SMEAR));
    secrets::smear = false;
    War_(&state, 0, 1);
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_SMEAR));
}

DOCTEST_TEST_CASE("tab advice: a secret you hold that is about to go stale: public against a rival, blackmail an enemy, else a reminder") {
    s_scope scope;
    s_actions_scope actions;
    test::s_game_state state;
    Setup_(&state);
    Both_Contact_(&state, 0, 2);
    state.players[1].sneak_attack_planet = 0;  // Bbbb plans to attack Dddd
    state.players[1].sneak_attack_player = 3;
    DOCTEST_REQUIRE(secrets::Learn(0, secrets::KIND_PLAN, 1, 3, -1));
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_SECRET_STALE));  // fresh: it can wait
    MOX::stardate += 20;  // 10 turns left
    std::vector<mentat::s_advice> advice = Advice_();
    DOCTEST_REQUIRE(Has_Kind_(advice, mentat::ADVICE_SECRET_STALE));
    DOCTEST_CHECK(Has_Text_(Text_Of_(advice, mentat::ADVICE_SECRET_STALE), "10 turns"));
    DOCTEST_CHECK_FALSE(Has_Kind_(advice, mentat::ADVICE_SECRET_PUBLIC));
    DOCTEST_CHECK_FALSE(Has_Kind_(advice, mentat::ADVICE_SECRET_BLACKMAIL));
    War_(&state, 0, 1);
    advice = Advice_();
    DOCTEST_CHECK(Has_Kind_(advice, mentat::ADVICE_SECRET_BLACKMAIL));
    DOCTEST_CHECK_FALSE(Has_Kind_(advice, mentat::ADVICE_SECRET_STALE));
    state.players[0].treaty[1] = 3;
    state.players[1].treaty[0] = 3;
    rivalry::Declare(0, 1);
    advice = Advice_();
    DOCTEST_CHECK(Has_Kind_(advice, mentat::ADVICE_SECRET_PUBLIC));
    DOCTEST_CHECK_FALSE(Has_Kind_(advice, mentat::ADVICE_SECRET_STALE));
    DOCTEST_CHECK(Has_Text_(Text_Of_(advice, mentat::ADVICE_SECRET_PUBLIC), "Espionage tab"));
    // An order already given for it: the tab refuses another, so no advice.
    orders::State()->count = 1;
    orders::State()->order[0].kind = orders::KIND_SECRET;
    orders::State()->order[0].player = 0;
    orders::State()->order[0].target = 0;
    orders::State()->order[0].op = orders::SECRET_PUBLIC;
    orders::State()->order[0].value = secrets::Slots()[0].learned;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_SECRET_PUBLIC));
    orders::Clear();
    // Gone stale: no advice.
    MOX::stardate += 20;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_SECRET_PUBLIC));
    // Not a secret of the human's: none.
    MOX::stardate -= 20;
    secrets::Slots()[0].holder = 2;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_SECRET_PUBLIC));
}

DOCTEST_TEST_CASE("tab advice: declare the advisor's main rival your rival") {
    s_scope scope;
    s_actions_scope actions;
    s_weapon_scope weapons;
    test::s_game_state state;
    Setup_(&state);
    Armed_Ship_(&state, 0, 0, 0, 100, 100);
    Fleet_(&state, 1, 3, 1);
    War_(&state, 0, 1);
    state.players[0].within_range[1] = 1;
    std::vector<mentat::s_advice> advice = Advice_();
    DOCTEST_REQUIRE(Has_Kind_(advice, mentat::ADVICE_PEACE));  // the war is lost: the advisor names Bbbb its main rival
    DOCTEST_CHECK_FALSE(Has_Kind_(advice, mentat::ADVICE_RIVAL));  // asked for peace, not provoked (the author's game)
    // Just after the declaration its ambassador turns yours away: the line says for how long.
    state.players[0].peace_modifier[1] = -130;
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Find_(Advice_(), mentat::ADVICE_PEACE)->text), "receives no ambassadors yet: propose peace in 4 turns."));
    state.players[0].peace_modifier[1] = -90;
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Find_(Advice_(), mentat::ADVICE_PEACE)->text), "propose peace to Bbbb."));
    Armed_Ship_(&state, 4, 0, 0, 100, 100);  // an even war: no peace to ask for, the rival is named
    Armed_Ship_(&state, 5, 0, 0, 100, 100);
    advice = Advice_();
    DOCTEST_CHECK_FALSE(Has_Kind_(advice, mentat::ADVICE_PEACE));
    const mentat::s_advice* rival = Find_(advice, mentat::ADVICE_RIVAL);
    DOCTEST_REQUIRE(rival != nullptr);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(rival->text), "Diplomacy tab: declare the empire of Bbbb your rival"));
    // Out of range, already the rival, the mechanic off: the tab refuses, so none.
    state.players[0].within_range[1] = 0;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_RIVAL));
    state.players[0].within_range[1] = 1;
    rivalry::Declare(0, 1);
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_RIVAL));
    rivalry::Drop(0);
    rivalry::enabled = false;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_RIVAL));
}

DOCTEST_TEST_CASE("tab advice: a defence pact, the answer predicted only at the detailed level") {
    s_scope scope;
    s_actions_scope actions;
    s_weapon_scope weapons;
    test::s_game_state state;
    Setup_(&state);
    Both_Contact_(&state, 1, 3);
    Fleet_(&state, 0, 2, 3);  // Dddd is strong
    state.players[0].relations[1] = 15;
    state.players[1].relations[0] = 50;
    state.players[1].relations[3] = -30;  // Bbbb thinks ill of Dddd too
    for (const uint8_t level : {mentat::DETAIL_BRIEF, mentat::DETAIL_MEDIUM}) {
        DOCTEST_CAPTURE(static_cast<int>(level));
        const std::vector<mentat::s_advice> advice = Advice_(level);
        const mentat::s_advice* pact = Find_(advice, mentat::ADVICE_DEFENCE_PACT);
        DOCTEST_REQUIRE(pact != nullptr);
        DOCTEST_CHECK_FALSE(pact->estimate);
        DOCTEST_CHECK(Has_Text_(mentat::Utf8(pact->text), "Diplomacy tab: propose a defence pact to the empire of Bbbb, against the empire of Dddd."));
        DOCTEST_CHECK_FALSE(Has_Text_(mentat::Utf8(pact->text), "estimate"));
        DOCTEST_CHECK_FALSE(Has_Text_(mentat::Utf8(pact->why), "estimate"));
    }
    std::vector<mentat::s_advice> detailed = Advice_(mentat::DETAIL_DETAILED);
    const mentat::s_advice* pact = Find_(detailed, mentat::ADVICE_DEFENCE_PACT);
    DOCTEST_REQUIRE(pact != nullptr);
    DOCTEST_CHECK(pact->estimate);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(pact->text), "estimate"));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(pact->why), "will accept"));
    // Bbbb would refuse (it thinks ill of you): the lower levels still say "propose", the detailed one says nothing.
    state.players[1].relations[0] = 0;
    DOCTEST_CHECK(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_DEFENCE_PACT));
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_DETAILED), mentat::ADVICE_DEFENCE_PACT));
    // No threat of Bbbb's own either: no advice at the detailed level.
    state.players[1].relations[0] = 50;
    state.players[1].relations[3] = 0;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_DETAILED), mentat::ADVICE_DEFENCE_PACT));
    state.players[1].relations[3] = -30;
    // The tab refuses a war with Bbbb, a pact already made, and the mechanic off.
    War_(&state, 0, 1);
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_DEFENCE_PACT));
    state.players[0].treaty[1] = 3;
    state.players[1].treaty[0] = 3;
    DOCTEST_CHECK(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_DEFENCE_PACT));
    pacts::enabled = false;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_DEFENCE_PACT));
}

DOCTEST_TEST_CASE("tab advice: a guarantee for a weak neighbour of a threat, an embargo to join") {
    s_scope scope;
    s_actions_scope actions;
    s_weapon_scope weapons;
    test::s_game_state state;
    Setup_(&state);
    Both_Contact_(&state, 1, 3);
    Fleet_(&state, 0, 1, 1);  // a warship each seen, and two of yours
    Fleet_(&state, 1, 1, 3);
    Fleet_(&state, 2, 2, 0);
    state.players[0].within_range[1] = 1;
    state.players[0].total_ship_strength[1] = 10;  // twice Bbbb's strength against you, and Dddd threatens Bbbb
    std::vector<mentat::s_advice> advice = Advice_(mentat::DETAIL_BRIEF);
    const mentat::s_advice* guarantee = Find_(advice, mentat::ADVICE_GUARANTEE);
    DOCTEST_REQUIRE(guarantee != nullptr);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(guarantee->text), "Diplomacy tab: guarantee the weak empire of Bbbb against the empire of Dddd."));
    DOCTEST_CHECK_FALSE(guarantee->estimate);
    // The threat guarantees you, or a strength is not seen (the author's game on turn 198): no.
    pacts::Give_Guarantee(3, 0, 1);
    DOCTEST_REQUIRE(pacts::Guarantees(3, 0));
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_GUARANTEE));
    pacts::End_Guarantee(3, 0, "test");
    DOCTEST_CHECK(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_GUARANTEE));
    for (const int unseen : {0, 1}) {
        DOCTEST_CAPTURE(unseen);
        const s_ship_data ship = state.ships[unseen];
        state.ships[unseen].owner = 0;
        DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_GUARANTEE));
        state.ships[unseen] = ship;
    }
    // The threat much stronger than you: a war you cannot win (one warship of yours against three).
    state.ships[3].owner = 3;
    state.ships[2].owner = 3;
    Fleet_(&state, 4, 1, 0);
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_GUARANTEE));
    state.ships[3].owner = 0;
    state.ships[2].owner = 0;
    DOCTEST_CHECK(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_GUARANTEE));
    pacts::guarantees_max = 0;  // no slot: the tab refuses
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_GUARANTEE));
    pacts::guarantees_max = 2;
    state.players[0].total_ship_strength[1] = 1;  // not twice as strong
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_GUARANTEE));
    state.players[0].total_ship_strength[1] = 10;
    pacts::Give_Guarantee(0, 1, 3);
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_GUARANTEE));

    // An embargo on Dddd that you can join: a bad name, nothing traded.
    embargo::Record(3)->participants = 1 << 2;
    embargo::Record(3)->initiator = 2;
    state.players[0].relations[3] = -20;
    advice = Advice_(mentat::DETAIL_BRIEF);
    const mentat::s_advice* join = Find_(advice, mentat::ADVICE_EMBARGO_JOIN);
    DOCTEST_REQUIRE(join != nullptr);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(join->text), "Diplomacy tab: join the embargo on the empire of Dddd."));
    pacts::Give_Guarantee(3, 0, 2);  // it guards you
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_EMBARGO_JOIN));
    pacts::End_Guarantee(3, 0, "test");
    const int8_t escort = state.ships[2].owner;  // three warships of Dddd against the one left to you: not worth its anger
    state.ships[2].owner = 3;
    state.ships[3].owner = 3;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_EMBARGO_JOIN));
    state.ships[2].owner = escort;
    state.ships[3].owner = escort;
    DOCTEST_CHECK(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_EMBARGO_JOIN));
    state.players[0].trade_treaty[3] = 1;  // something to lose
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_EMBARGO_JOIN));
    state.players[0].trade_treaty[3] = 0;
    state.players[0].treaty[3] = 2;  // allied: the tab refuses
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_EMBARGO_JOIN));
    state.players[0].treaty[3] = 3;
    embargo::Record(3)->participants = (1 << 2) | 1;  // you hold it already
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_EMBARGO_JOIN));
    embargo::Record(3)->participants = 0;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_EMBARGO_JOIN));
}

DOCTEST_TEST_CASE("tab advice: ask for protection when much weaker than a threat, the answer predicted only at the detailed level") {
    s_scope scope;
    s_actions_scope actions;
    s_weapon_scope weapons;
    test::s_game_state state;
    Setup_(&state);
    Fleet_(&state, 0, 3, 3);  // Dddd is much stronger than your (no) fleet
    state.players[0].relations[3] = -20;
    state.players[3].within_range[0] = 1;
    for (const uint8_t level : {mentat::DETAIL_BRIEF, mentat::DETAIL_MEDIUM}) {
        const std::vector<mentat::s_advice> advice = Advice_(level);
        const mentat::s_advice* ask = Find_(advice, mentat::ADVICE_PROTECTION);
        DOCTEST_REQUIRE(ask != nullptr);
        DOCTEST_CHECK_FALSE(ask->estimate);
        DOCTEST_CHECK(Has_Text_(mentat::Utf8(ask->text), "Diplomacy tab: ask the empire of Dddd for protection."));
        DOCTEST_CHECK_FALSE(Has_Text_(mentat::Utf8(ask->why), "estimate"));
        // The protector is the threat itself: one empire in the reason, and the price of its protection.
        DOCTEST_CHECK(Has_Text_(mentat::Utf8(ask->why), "goes to war with anyone who attacks its vassal; the price is 10% of your income"));
    }
    const std::vector<mentat::s_advice> detailed = Advice_(mentat::DETAIL_DETAILED);
    const mentat::s_advice* ask = Find_(detailed, mentat::ADVICE_PROTECTION);
    DOCTEST_REQUIRE(ask != nullptr);
    DOCTEST_CHECK(ask->estimate);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(ask->why), "estimate"));
    // Dddd thinks ill of you: it would refuse; the lower levels do not know it.
    state.players[3].relations[0] = -10;
    DOCTEST_CHECK(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_PROTECTION));
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_DETAILED), mentat::ADVICE_PROTECTION));
    state.players[3].relations[0] = 0;
    // Out of its range or the mechanic off: the tab refuses.
    state.players[3].within_range[0] = 0;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_PROTECTION));
    state.players[3].within_range[0] = 1;
    vassals::enabled = false;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_PROTECTION));
    vassals::enabled = true;
    // Not weaker than the neighbour: no advice.
    Armed_Ship_(&state, 3, 0, 0, 100, 100);
    Armed_Ship_(&state, 4, 0, 0, 100, 100);
    Armed_Ship_(&state, 5, 0, 0, 100, 100);
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_PROTECTION));
}

DOCTEST_TEST_CASE("tab advice: hire pirates against an enemy, the target's treasury only at the detailed level") {
    s_scope scope;
    s_actions_scope actions;
    test::s_game_state state;
    Setup_(&state);
    War_(&state, 0, 1);
    state.players[0].spies[1] = 1;
    state.players[1].bc = 500;
    std::vector<mentat::s_advice> advice = Advice_(mentat::DETAIL_BRIEF);
    const mentat::s_advice* hire = Find_(advice, mentat::ADVICE_PIRATES);
    DOCTEST_REQUIRE(hire != nullptr);
    DOCTEST_CHECK_FALSE(hire->estimate);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(hire->text), "Diplomacy tab: hire pirates against the empire of Bbbb (50 BC)."));
    advice = Advice_(mentat::DETAIL_DETAILED);
    DOCTEST_REQUIRE(Has_Kind_(advice, mentat::ADVICE_PIRATES));
    DOCTEST_CHECK(Find_(advice, mentat::ADVICE_PIRATES)->estimate);
    DOCTEST_CHECK(Has_Text_(Text_Of_(advice, mentat::ADVICE_PIRATES), "something to take"));
    // Bbbb is poor: the lower levels do not know, the detailed one stays silent.
    state.players[1].bc = 10;
    DOCTEST_CHECK(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_PIRATES));
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_DETAILED), mentat::ADVICE_PIRATES));
    state.players[1].bc = 500;
    // Too little money, no spies there, an order given already, not at war, the mechanic off: the tab refuses.
    state.players[0].bc = 20;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_PIRATES));
    state.players[0].bc = 500;
    state.players[0].spies[1] = 0;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_PIRATES));
    state.players[0].spies[1] = 1;
    orders::s_order order;
    order.kind = orders::KIND_HIRE;
    order.player = 0;
    order.target = 1;
    order.op = world_events::HIRE_RAID;
    DOCTEST_REQUIRE(orders::Add(order));
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_PIRATES));
    orders::Clear();
    DOCTEST_CHECK(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_PIRATES));
    world_events::hired_pirates = false;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_PIRATES));
    world_events::hired_pirates = true;
    state.players[0].treaty[1] = 3;
    state.players[1].treaty[0] = 3;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_PIRATES));
}

DOCTEST_TEST_CASE("tab advice: a marriage to a friendly empire at peace, its opinion only at the detailed level") {
    s_scope scope;
    s_actions_scope actions;
    test::s_game_state state;
    Setup_(&state);
    state.players[0].relations[1] = 70;
    state.players[1].relations[0] = 70;
    std::vector<mentat::s_advice> advice = Advice_(mentat::DETAIL_BRIEF);
    const mentat::s_advice* marry = Find_(advice, mentat::ADVICE_MARRY);
    DOCTEST_REQUIRE(marry != nullptr);
    DOCTEST_CHECK_FALSE(marry->estimate);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(marry->text), "Diplomacy tab: propose a marriage to the empire of Bbbb."));
    advice = Advice_(mentat::DETAIL_DETAILED);
    DOCTEST_REQUIRE(Has_Kind_(advice, mentat::ADVICE_MARRY));
    DOCTEST_CHECK(Find_(advice, mentat::ADVICE_MARRY)->estimate);
    // Bbbb thinks too little of you: the lower levels do not know it, the detailed one says nothing.
    state.players[1].relations[0] = 5;
    DOCTEST_CHECK(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_MARRY));
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_DETAILED), mentat::ADVICE_MARRY));
    state.players[1].relations[0] = 70;
    // Your own relations too cool, not at peace, married already, an order given, the mechanic off: none.
    state.players[0].relations[1] = 30;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_MARRY));
    state.players[0].relations[1] = 70;
    state.players[0].treaty[1] = 2;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_MARRY));
    state.players[0].treaty[1] = 3;
    covenants::State()->spouse[3] = 2;  // Dddd is married to Cccc; Bbbb is free
    DOCTEST_CHECK(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_MARRY));
    covenants::State()->spouse[1] = 3;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_MARRY));
    covenants::State()->spouse[1] = -1;
    orders::s_order order;
    order.kind = orders::KIND_MARRY;
    order.player = 0;
    order.target = 1;
    DOCTEST_REQUIRE(orders::Add(order));
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_MARRY));
    orders::Clear();
    covenants::marriages = false;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_MARRY));
}

// ---- M2d: the acts the first advice left out ----

namespace {
    // A second star, Vega at (x, 100), with a colony of `owner` (planet and colony 1).
    void Vega_(test::s_game_state* state, int owner, int x = 120) {
        strcpy(state->stars[1].name, "Vega");
        state->stars[1].x = static_cast<decltype(state->stars[1].x)>(x);
        state->stars[1].y = 100;
        MOX::NUM_STARS = 2;
        state->planets[1].star_index = 1;
        state->planets[1].colony_index = 1;
        MOX::planet_count = 2;
        state->colonies[1].owner = static_cast<decltype(state->colonies[1].owner)>(owner);
        state->colonies[1].planet = 1;
        state->colonies[1].n_pops = 2;
        state->colonies[1].outpost_flag = 0;
        MOX::NUM_COLONIES = 2;
    }

    // `count` armed ships of the human at its colony, from ship slot `first`.
    void Ours_(test::s_game_state* state, int first, int count) {
        for (int i = 0; i < count; ++i) Armed_Ship_(state, first + i, 0, 0, 100, 100);
    }
} // namespace

DOCTEST_TEST_CASE("m2d advice: a secret clause with a friend against a strong threat, the computer's opinion only at the detailed level") {
    s_scope scope;
    s_actions_scope actions;
    s_weapon_scope weapons;
    test::s_game_state state;
    Setup_(&state);
    Both_Contact_(&state, 1, 3);
    Fleet_(&state, 0, 3, 3);  // Dddd is stronger than your (no) fleet and in reach
    state.players[0].within_range[3] = 1;
    state.players[0].relations[3] = -20;
    state.players[0].relations[1] = 40;
    state.players[1].relations[0] = 70;
    state.players[1].relations[3] = -60;
    War_(&state, 1, 3);  // Bbbb fights Dddd already: public
    std::vector<mentat::s_advice> advice = Advice_(mentat::DETAIL_MEDIUM);
    const mentat::s_advice* clause = Find_(advice, mentat::ADVICE_CLAUSE);
    DOCTEST_REQUIRE(clause != nullptr);
    DOCTEST_CHECK_FALSE(clause->estimate);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(clause->text), "Diplomacy tab: sign a secret clause with the empire of Bbbb against the empire of Dddd."));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(clause->why), "at war with it too"));
    DOCTEST_CHECK_FALSE(Has_Text_(Advice_Texts_(advice), "{"));
    DOCTEST_CHECK(Has_Kind_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_CLAUSE));
    advice = Advice_(mentat::DETAIL_DETAILED);
    DOCTEST_REQUIRE(Has_Kind_(advice, mentat::ADVICE_CLAUSE));
    DOCTEST_CHECK(Find_(advice, mentat::ADVICE_CLAUSE)->estimate);
    DOCTEST_CHECK(Has_Text_(Text_Of_(advice, mentat::ADVICE_CLAUSE), "estimate"));
    // Bbbb thinks too little of you, or well of Dddd: it would refuse; the lower levels do not know it.
    state.players[1].relations[0] = 5;
    DOCTEST_CHECK(Has_Kind_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_CLAUSE));
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_DETAILED), mentat::ADVICE_CLAUSE));
    state.players[1].relations[0] = 70;
    state.players[1].relations[3] = 10;
    DOCTEST_CHECK(Has_Kind_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_CLAUSE));
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_DETAILED), mentat::ADVICE_CLAUSE));
    state.players[1].relations[3] = -60;
    // Bbbb is not known to fight Dddd: the lower levels say nothing, the detailed one asks the whole check.
    state.players[1].treaty[3] = 3;
    state.players[3].treaty[1] = 3;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_CLAUSE));
    DOCTEST_CHECK(Has_Kind_(Advice_(mentat::DETAIL_DETAILED), mentat::ADVICE_CLAUSE));
    War_(&state, 1, 3);
    // The tab refuses: no contact between them, the clause exists already, the mechanic off, no human actions.
    state.players[1].contact[3] = 0;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_CLAUSE));
    state.players[1].contact[3] = 1;
    state.players[0].relations[1] = 10;  // not a friend of yours
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_CLAUSE));
    state.players[0].relations[1] = 40;
    state.players[0].within_range[3] = 0;  // no threat in reach
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_CLAUSE));
    state.players[0].within_range[3] = 1;
    DOCTEST_REQUIRE(Has_Kind_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_CLAUSE));
    orders::enabled = false;
    for (const uint8_t level : {mentat::DETAIL_MEDIUM, mentat::DETAIL_MEDIUM, mentat::DETAIL_DETAILED}) {
        DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(level), mentat::ADVICE_CLAUSE));
    }
    orders::enabled = true;
    covenants::secret_clauses = false;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_CLAUSE));
    covenants::secret_clauses = true;
    DOCTEST_REQUIRE(covenants::Propose_Clause(0, 1, 3) == covenants::CHECK_OK);
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_CLAUSE));
}

DOCTEST_TEST_CASE("m2d advice: end a pact or a guarantee that would drag you into a war you cannot win, or whose partner turned hostile") {
    s_scope scope;
    s_actions_scope actions;
    s_weapon_scope weapons;
    test::s_game_state state;
    Setup_(&state);
    Both_Contact_(&state, 1, 3);
    Fleet_(&state, 0, 3, 3);  // Dddd is much stronger than you
    War_(&state, 1, 3);       // and Bbbb fights it
    pacts::Sign_Pact(0, 1, 3);
    DOCTEST_REQUIRE(pacts::Has_Pact(0, 1));
    for (const uint8_t level : {mentat::DETAIL_BRIEF, mentat::DETAIL_MEDIUM, mentat::DETAIL_DETAILED}) {
        const std::vector<mentat::s_advice> advice = Advice_(level);
        const mentat::s_advice* end = Find_(advice, mentat::ADVICE_PACT_END);
        DOCTEST_REQUIRE(end != nullptr);
        DOCTEST_CHECK_FALSE(end->estimate);
        DOCTEST_CHECK(Has_Text_(mentat::Utf8(end->text), "Diplomacy tab: end the defence pact with the empire of Bbbb."));
        DOCTEST_CHECK(Has_Text_(mentat::Utf8(end->why), "war you cannot win"));
    }
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_GUARANTEE_END));
    // Not much stronger than you (the same fleet), or Bbbb not at war with it: no word.
    Ours_(&state, 3, 3);
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_PACT_END));
    for (int i = 3; i < 6; ++i) state.ships[i].owner = 2;
    DOCTEST_REQUIRE(Has_Kind_(Advice_(), mentat::ADVICE_PACT_END));
    state.players[1].treaty[3] = 3;
    state.players[3].treaty[1] = 3;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_PACT_END));
    // The partner is now your enemy or your rival.
    rivalry::Declare(0, 1);
    std::vector<mentat::s_advice> advice = Advice_(mentat::DETAIL_BRIEF);
    DOCTEST_REQUIRE(Has_Kind_(advice, mentat::ADVICE_PACT_END));
    DOCTEST_CHECK(Has_Text_(Text_Of_(advice, mentat::ADVICE_PACT_END), "enemy or your rival"));
    rivalry::Drop(0);
    War_(&state, 0, 1);
    DOCTEST_CHECK(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_PACT_END));
    // The tab refuses without the mechanic.
    pacts::enabled = false;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_PACT_END));
    pacts::enabled = true;
    orders::enabled = false;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_PACT_END));
    orders::enabled = true;
    pacts::End_Pact(0, 1, "test");
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_PACT_END));

    // The guarantee, on the same grounds.
    state.players[0].treaty[1] = 3;
    state.players[1].treaty[0] = 3;
    War_(&state, 1, 3);
    pacts::Give_Guarantee(0, 1, 3);
    DOCTEST_REQUIRE(pacts::Guarantees(0, 1));
    advice = Advice_(mentat::DETAIL_BRIEF);
    const mentat::s_advice* guarantee = Find_(advice, mentat::ADVICE_GUARANTEE_END);
    DOCTEST_REQUIRE(guarantee != nullptr);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(guarantee->text), "Diplomacy tab: end your guarantee of the empire of Bbbb."));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(guarantee->why), "war you cannot win"));
    DOCTEST_CHECK_FALSE(Has_Kind_(advice, mentat::ADVICE_PACT_END));
    DOCTEST_CHECK_FALSE(Has_Text_(Advice_Texts_(advice), "{"));
    state.players[1].treaty[3] = 3;
    state.players[3].treaty[1] = 3;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_GUARANTEE_END));
    War_(&state, 0, 1);
    DOCTEST_CHECK(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_GUARANTEE_END));
}

DOCTEST_TEST_CASE("m2d advice: declare an embargo on a hated rival or enemy with no treaty to lose; leave one that bars a strong friend") {
    s_scope scope;
    s_actions_scope actions;
    s_weapon_scope weapons;
    test::s_game_state state;
    Setup_(&state);
    // Declare: a rival with a bad name (a treaty it broke with you), no treaty to lose.
    rivalry::Declare(0, 1);
    state.players[0].broken_treaties_modifier[1] = -1;
    std::vector<mentat::s_advice> advice = Advice_(mentat::DETAIL_MEDIUM);
    const mentat::s_advice* declare = Find_(advice, mentat::ADVICE_EMBARGO);
    DOCTEST_REQUIRE(declare != nullptr);
    DOCTEST_CHECK_FALSE(declare->estimate);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(declare->text), "Diplomacy tab: declare an embargo on the empire of Bbbb."));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(declare->why), "your rival"));
    DOCTEST_CHECK(Has_Kind_(Advice_(mentat::DETAIL_DETAILED), mentat::ADVICE_EMBARGO));
    state.players[0].trade_treaty[1] = 1;  // something to lose
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_EMBARGO));
    state.players[0].trade_treaty[1] = 0;
    state.players[0].broken_treaties_modifier[1] = 0;  // no bad name: the tab refuses
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_EMBARGO));
    state.players[0].broken_treaties_modifier[1] = -1;
    rivalry::Drop(0);  // neither rival nor enemy
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_EMBARGO));
    War_(&state, 0, 1);
    advice = Advice_(mentat::DETAIL_MEDIUM);
    DOCTEST_REQUIRE(Has_Kind_(advice, mentat::ADVICE_EMBARGO));
    DOCTEST_CHECK(Has_Text_(Text_Of_(advice, mentat::ADVICE_EMBARGO), "at war"));
    embargo::Record(1)->participants = 1 << 2;  // under an embargo already
    embargo::Record(1)->initiator = 2;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_EMBARGO));
    embargo::Record(1)->participants = 0;
    embargo::enabled = false;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_EMBARGO));
    embargo::enabled = true;
    orders::enabled = false;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_EMBARGO));
    orders::enabled = true;
    War_(&state, 0, 1);
    state.players[0].treaty[1] = 3;
    state.players[1].treaty[0] = 3;

    // Leave: you hold an embargo on Dddd, which is stronger than you and your friend, and you hold no treaty with it.
    Fleet_(&state, 0, 3, 3);
    state.players[0].relations[3] = 40;
    embargo::Record(3)->participants = 1;
    embargo::Record(3)->initiator = 0;
    embargo::Record(3)->start = 0;
    advice = Advice_(mentat::DETAIL_MEDIUM);
    const mentat::s_advice* leave = Find_(advice, mentat::ADVICE_EMBARGO_LEAVE);
    DOCTEST_REQUIRE(leave != nullptr);
    DOCTEST_CHECK_FALSE(leave->estimate);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(leave->text), "Diplomacy tab: leave the embargo on the empire of Dddd."));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(leave->why), "bars a trade or research treaty"));
    DOCTEST_CHECK_FALSE(Has_Text_(Advice_Texts_(advice), "{"));
    DOCTEST_CHECK(Has_Kind_(Advice_(mentat::DETAIL_DETAILED), mentat::ADVICE_EMBARGO_LEAVE));
    // Still a threat (war, rival), not a friend, not stronger, a treaty already held, a council embargo, too soon: none.
    War_(&state, 0, 3);
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_EMBARGO_LEAVE));
    state.players[0].treaty[3] = 3;
    state.players[3].treaty[0] = 3;
    rivalry::Declare(0, 3);
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_EMBARGO_LEAVE));
    rivalry::Drop(0);
    state.players[0].relations[3] = 10;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_EMBARGO_LEAVE));
    state.players[0].relations[3] = 40;
    state.players[0].trade_treaty[3] = 1;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_EMBARGO_LEAVE));
    state.players[0].trade_treaty[3] = 0;
    embargo::Record(3)->by_council = 1;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_EMBARGO_LEAVE));
    embargo::Record(3)->by_council = 0;
    embargo::Record(3)->start = MOX::stardate;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_EMBARGO_LEAVE));
    embargo::Record(3)->start = 0;
    DOCTEST_REQUIRE(Has_Kind_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_EMBARGO_LEAVE));
    Ours_(&state, 3, 3);  // as strong as Dddd: no strong friend any more
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_EMBARGO_LEAVE));
    for (int i = 3; i < 6; ++i) state.ships[i].owner = 2;
    embargo::Record(3)->participants = 0;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_EMBARGO_LEAVE));
}

DOCTEST_TEST_CASE("m2d advice: break away once you match the overlord; never when the module's threshold is not met") {
    s_scope scope;
    s_actions_scope actions;
    s_weapon_scope weapons;
    test::s_game_state state;
    Setup_(&state);
    Fleet_(&state, 0, 3, 3);
    Ours_(&state, 3, 3);
    DOCTEST_REQUIRE(vassals::Bind(0, 3));
    for (const uint8_t level : {mentat::DETAIL_BRIEF, mentat::DETAIL_MEDIUM, mentat::DETAIL_DETAILED}) {
        const std::vector<mentat::s_advice> advice = Advice_(level);
        const mentat::s_advice* release = Find_(advice, mentat::ADVICE_VASSAL_FREE);
        DOCTEST_REQUIRE(release != nullptr);
        DOCTEST_CHECK_FALSE(release->estimate);
        DOCTEST_CHECK(Has_Text_(mentat::Utf8(release->text), "Diplomacy tab: break away from your overlord, the empire of Dddd."));
        DOCTEST_CHECK(Has_Text_(mentat::Utf8(release->why), "67%"));
    }
    // Two of three ships is under two thirds of the overlord's strength.
    state.ships[5].owner = 2;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_VASSAL_FREE));
    state.ships[5].owner = 0;
    DOCTEST_REQUIRE(Has_Kind_(Advice_(), mentat::ADVICE_VASSAL_FREE));
    vassals::enabled = false;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_VASSAL_FREE));
    vassals::enabled = true;
    orders::enabled = false;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_VASSAL_FREE));
    orders::enabled = true;
    vassals::Free(0, "test");
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_VASSAL_FREE));
}

DOCTEST_TEST_CASE("m2d advice: a divorce only when the spouse is at war with you or broke its word") {
    s_scope scope;
    s_actions_scope actions;
    test::s_game_state state;
    Setup_(&state);
    DOCTEST_REQUIRE(covenants::Marry(0, 1));
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_DIVORCE));  // never as a routine
    War_(&state, 0, 1);
    std::vector<mentat::s_advice> advice = Advice_(mentat::DETAIL_BRIEF);
    const mentat::s_advice* divorce = Find_(advice, mentat::ADVICE_DIVORCE);
    DOCTEST_REQUIRE(divorce != nullptr);
    DOCTEST_CHECK_FALSE(divorce->estimate);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(divorce->text), "Diplomacy tab: end your marriage with the empire of Bbbb."));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(divorce->why), "at war"));
    DOCTEST_CHECK(Has_Kind_(Advice_(mentat::DETAIL_DETAILED), mentat::ADVICE_DIVORCE));
    state.players[0].treaty[1] = 3;
    state.players[1].treaty[0] = 3;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_DIVORCE));
    state.players[0].broken_treaties_modifier[1] = -1;  // it broke a treaty with you
    advice = Advice_(mentat::DETAIL_BRIEF);
    DOCTEST_REQUIRE(Has_Kind_(advice, mentat::ADVICE_DIVORCE));
    DOCTEST_CHECK(Has_Text_(Text_Of_(advice, mentat::ADVICE_DIVORCE), "broke its word"));
    DOCTEST_CHECK_FALSE(Has_Text_(Advice_Texts_(advice), "{"));
    covenants::marriages = false;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_DIVORCE));
    covenants::marriages = true;
    orders::enabled = false;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_DIVORCE));
    orders::enabled = true;
    covenants::Divorce(0, 1, -1, "test");  // not married any more
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_DIVORCE));
}

DOCTEST_TEST_CASE("m2d advice: drop a rival that is much weaker, or that you are at peace and treaties with") {
    s_scope scope;
    s_actions_scope actions;
    s_weapon_scope weapons;
    test::s_game_state state;
    Setup_(&state);
    rivalry::Declare(0, 1);
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_RIVAL_DROP));  // no fleet seen on either side
    Ours_(&state, 3, 3);
    std::vector<mentat::s_advice> advice = Advice_(mentat::DETAIL_BRIEF);
    const mentat::s_advice* drop = Find_(advice, mentat::ADVICE_RIVAL_DROP);
    DOCTEST_REQUIRE(drop != nullptr);
    DOCTEST_CHECK_FALSE(drop->estimate);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(drop->text), "Diplomacy tab: drop your rivalry with the empire of Bbbb."));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(drop->why), "no longer a threat"));
    DOCTEST_CHECK(Has_Kind_(Advice_(mentat::DETAIL_DETAILED), mentat::ADVICE_RIVAL_DROP));
    // At war it is not weak yet in the mentat's reckoning of a threat; and the rival's fleet is as strong as yours.
    War_(&state, 0, 1);
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_RIVAL_DROP));
    state.players[0].treaty[1] = 3;
    state.players[1].treaty[0] = 3;
    Fleet_(&state, 0, 3, 1);
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_RIVAL_DROP));
    // At peace with a treaty of trade: the rivalry only sours it.
    state.players[0].trade_treaty[1] = 1;
    advice = Advice_(mentat::DETAIL_BRIEF);
    DOCTEST_REQUIRE(Has_Kind_(advice, mentat::ADVICE_RIVAL_DROP));
    DOCTEST_CHECK(Has_Text_(Text_Of_(advice, mentat::ADVICE_RIVAL_DROP), "hold treaties"));
    DOCTEST_CHECK_FALSE(Has_Text_(Advice_Texts_(advice), "{"));
    state.players[0].treaty[1] = 4;  // war: no peace treaties
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_RIVAL_DROP));
    state.players[0].treaty[1] = 3;
    rivalry::Drop(0);  // no rival: nothing to drop
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_RIVAL_DROP));
    rivalry::Declare(0, 1);
    orders::enabled = false;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_RIVAL_DROP));
}

DOCTEST_TEST_CASE("m2d advice: arm pirates at an enemy's colony near yours") {
    s_scope scope;
    s_actions_scope actions;
    test::s_game_state state;
    Setup_(&state);
    Vega_(&state, 1);
    War_(&state, 0, 1);
    state.players[0].spies[1] = 1;
    std::vector<mentat::s_advice> advice = Advice_(mentat::DETAIL_BRIEF);
    const mentat::s_advice* arm = Find_(advice, mentat::ADVICE_PIRATES_ARM);
    DOCTEST_REQUIRE(arm != nullptr);
    DOCTEST_CHECK_FALSE(arm->estimate);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(arm->text), "Diplomacy tab: arm pirates at Vega, a star of the empire of Bbbb ("));
    DOCTEST_CHECK(Has_Text_(Text_Of_(advice, mentat::ADVICE_PIRATES_ARM), "lies near yours"));
    DOCTEST_CHECK_FALSE(Has_Text_(Advice_Texts_(advice), "{"));
    DOCTEST_CHECK(Has_Kind_(Advice_(mentat::DETAIL_DETAILED), mentat::ADVICE_PIRATES_ARM));
    state.stars[1].x = 400;  // far from your colony
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_PIRATES_ARM));
    state.stars[1].x = 120;
    state.players[0].spies[1] = 0;  // no spies there: the tab refuses
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_PIRATES_ARM));
    state.players[0].spies[1] = 1;
    state.players[0].bc = 5;  // no money
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_PIRATES_ARM));
    state.players[0].bc = 500;
    state.stars[1].has_colony = 1;  // you have a colony there too: the pirates would hit you
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_PIRATES_ARM));
    state.stars[1].has_colony = 0;
    DOCTEST_REQUIRE(Has_Kind_(Advice_(), mentat::ADVICE_PIRATES_ARM));
    orders::s_order order;
    order.kind = orders::KIND_HIRE;
    order.player = 0;
    order.target = 1;
    order.op = world_events::HIRE_ARM;
    DOCTEST_REQUIRE(orders::Add(order));
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_PIRATES_ARM));
    orders::Clear();
    state.players[0].treaty[1] = 3;
    state.players[1].treaty[0] = 3;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_PIRATES_ARM));
    War_(&state, 0, 1);
    world_events::hired_pirates = false;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_PIRATES_ARM));
}

DOCTEST_TEST_CASE("m2d advice: sell a held secret to the victim, a friend; whether it can pay only at the detailed level") {
    s_scope scope;
    s_actions_scope actions;
    test::s_game_state state;
    Setup_(&state);
    state.players[1].sneak_attack_planet = 0;  // Bbbb plans to attack Dddd
    state.players[1].sneak_attack_player = 3;
    DOCTEST_REQUIRE(secrets::Learn(0, secrets::KIND_PLAN, 1, 3, -1));
    Both_Contact_(&state, 0, 2);
    state.players[0].relations[3] = 10;
    state.players[3].bc = 500;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_SECRET_SELL));  // Dddd is no friend
    state.players[0].relations[3] = 60;
    std::vector<mentat::s_advice> advice = Advice_(mentat::DETAIL_BRIEF);
    const mentat::s_advice* sell = Find_(advice, mentat::ADVICE_SECRET_SELL);
    DOCTEST_REQUIRE(sell != nullptr);
    DOCTEST_CHECK_FALSE(sell->estimate);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(sell->text), "Espionage tab: sell the secret of the empire of Bbbb to the empire of Dddd."));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(sell->why), "your friend"));
    DOCTEST_CHECK_FALSE(Has_Text_(Advice_Texts_(advice), "{"));
    advice = Advice_(mentat::DETAIL_DETAILED);
    DOCTEST_REQUIRE(Has_Kind_(advice, mentat::ADVICE_SECRET_SELL));
    DOCTEST_CHECK(Find_(advice, mentat::ADVICE_SECRET_SELL)->estimate);
    DOCTEST_CHECK(Has_Text_(Text_Of_(advice, mentat::ADVICE_SECRET_SELL), "estimate"));
    // Dddd is poor: the lower levels do not know it, the detailed one stays silent.
    state.players[3].bc = 10;
    DOCTEST_CHECK(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_SECRET_SELL));
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_DETAILED), mentat::ADVICE_SECRET_SELL));
    state.players[3].bc = 500;
    // At war with the victim, an order given, the secret held by another, the mechanic off: none.
    War_(&state, 0, 3);
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_SECRET_SELL));
    state.players[0].treaty[3] = 3;
    state.players[3].treaty[0] = 3;
    orders::State()->count = 1;
    orders::State()->order[0].kind = orders::KIND_SECRET;
    orders::State()->order[0].player = 0;
    orders::State()->order[0].target = 0;
    orders::State()->order[0].op = orders::SECRET_SELL;
    orders::State()->order[0].value = secrets::Slots()[0].learned;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_SECRET_SELL));
    orders::Clear();
    DOCTEST_REQUIRE(Has_Kind_(Advice_(), mentat::ADVICE_SECRET_SELL));
    orders::enabled = false;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_SECRET_SELL));
    orders::enabled = true;
    secrets::Slots()[0].holder = 2;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_SECRET_SELL));
}

// The scenario of the read-only proof: every tab's advice kind has its chance.
namespace {
    void Rich_Scenario_(test::s_game_state* state) {
        Setup_(state);
        MOX::stardate = 35180;
        state->players[1].sneak_attack_planet = 0;  // Bbbb plans to attack Dddd (the secret below)
        state->players[1].sneak_attack_player = 3;
        Both_Contact_(state, 0, 2);
        Both_Contact_(state, 1, 3);
        Both_Contact_(state, 1, 2);
        Both_Contact_(state, 2, 3);
        Council_(state);  // stardate 35200, a session in three turns
        secrets::Learn(0, secrets::KIND_PLAN, 1, 3, -1);
        secrets::Slots()[0].learned = 35180;  // 10 turns left
        War_(state, 0, 1);
        state->players[0].within_range[1] = 1;
        state->players[0].within_range[2] = 1;
        state->players[0].within_range[3] = 1;
        state->players[3].within_range[0] = 1;
        state->players[0].spies[1] = 2;
        state->players[0].bc = 500;
        state->players[1].bc = 500;
        espionage::State()->points[0][1] = 48;
        for (int i = 0; i < 3; ++i) espionage::State()->catch_ring[0][i] = MOX::stardate - 3 - i;
        Armed_Ship_(state, 0, 0, 0, 100, 100);
        Fleet_(state, 1, 3, 1);
        Fleet_(state, 4, 2, 3);
        Fleet_(state, 6, 1, 2);  // Cccc, weak and seen: a guarantee against a threat not twice your two warships
        Armed_Ship_(state, 7, 0, 0, 100, 100);
        state->players[0].relations[3] = 70;
        state->players[3].relations[0] = 70;
        state->players[3].relations[1] = -30;
        state->players[0].relations[2] = -20;
        state->players[0].total_ship_strength[2] = 10;
        embargo::Record(2)->participants = 1 << 3;
        embargo::Record(2)->initiator = 3;
    }

    // The bytes of the tables the tabs' advice reads, to prove it leaves them alone.
    std::vector<uint8_t> Tab_Tables_() {
        std::vector<uint8_t> bytes;
        const auto add = [&bytes](const void* p, size_t n) {
            const uint8_t* raw = static_cast<const uint8_t*>(p);
            bytes.insert(bytes.end(), raw, raw + n);
        };
        add(orders::State(), sizeof(orders::s_state));
        add(espionage::State(), sizeof(espionage::s_state));
        add(secrets::Slots(), sizeof(secrets::s_secret) * secrets::MAX_SECRETS);
        add(covenants::State(), sizeof(covenants::s_state));
        for (int16_t p = 0; p < 4; ++p) {
            add(embargo::Record(p), sizeof(embargo::s_embargo));
            const int16_t rival = rivalry::Rival_Of(p);
            const int16_t overlord = vassals::Overlord(p);
            add(&rival, sizeof(rival));
            add(&overlord, sizeof(overlord));
            for (int16_t q = 0; q < 4; ++q) {
                const uint8_t flags[3] = {static_cast<uint8_t>(pacts::Has_Pact(p, q)), static_cast<uint8_t>(pacts::Guarantees(p, q)),
                    static_cast<uint8_t>(opinion::Relations(p, q) & 0xFF)};
                add(flags, 3);
            }
        }
        return bytes;
    }
} // namespace

DOCTEST_TEST_CASE("tab advice reads only: no draw, no game state, no module table changes, at every level") {
    s_scope scope;
    s_actions_scope actions;
    s_weapon_scope weapons;
    test::s_saved_value<bool> phases{advisor::rules_phases};
    test::s_saved_value<int32_t> parts{advisor::phase_parts};
    test::s_saved_value<uint8_t> combat_flag{MOX::settings.strategic_combat_flag};
    test::s_game_state state;
    Rich_Scenario_(&state);
    advisor::rules_phases = true;
    advisor::phase_parts = advisor::PHASE_PART_ALL;
    MOX::settings.strategic_combat_flag = 1;
    // The proof means something only if the advice really reaches the calls: the kinds it must show at the detailed level.
    const std::vector<mentat::s_advice> detailed = Advice_(mentat::DETAIL_DETAILED);
    for (const mentat::e_advice kind : {mentat::ADVICE_NET_SABOTAGE, mentat::ADVICE_COUNTER_HEIGHTEN, mentat::ADVICE_SMEAR,
             mentat::ADVICE_SECRET_BLACKMAIL, mentat::ADVICE_DEFENCE_PACT, mentat::ADVICE_GUARANTEE,
             mentat::ADVICE_EMBARGO_JOIN, mentat::ADVICE_PIRATES, mentat::ADVICE_MARRY}) {
        DOCTEST_CAPTURE(static_cast<int>(kind));
        DOCTEST_CHECK(Has_Kind_(detailed, kind));
    }
    DOCTEST_CHECK_FALSE(Has_Text_(Advice_Texts_(detailed), "{"));
    DOCTEST_CHECK_FALSE(Has_Text_(Advice_Texts_(detailed), "mentat."));

    const std::vector<s_player> players = state.players;
    const std::vector<s_ship_data> ships = state.ships;
    const std::vector<s_colony> colonies = state.colonies;
    const std::vector<s_star_data> stars = state.stars;
    const std::vector<uint8_t> tables = Tab_Tables_();
    game_random::Set_Random_Seed(777);
    const int32_t stardate = MOX::stardate;
    for (const uint8_t level : {mentat::DETAIL_BRIEF, mentat::DETAIL_MEDIUM, mentat::DETAIL_DETAILED}) {
        DOCTEST_CAPTURE(static_cast<int>(level));
        DOCTEST_CHECK_FALSE(Advice_(level).empty());
        mentat::s_summary summary;
        mentat::mode = mentat::MODE_ADVICE;
        mentat::Build_Summary(0, level, &summary);
        DOCTEST_CHECK_FALSE(summary.advice.empty());
    }
    DOCTEST_CHECK(game_random::Get_Random_Seed() == 777);
    DOCTEST_CHECK(MOX::stardate == stardate);
    DOCTEST_CHECK(memcmp(players.data(), state.players.data(), players.size() * sizeof(s_player)) == 0);
    DOCTEST_CHECK(memcmp(ships.data(), state.ships.data(), ships.size() * sizeof(s_ship_data)) == 0);
    DOCTEST_CHECK(memcmp(colonies.data(), state.colonies.data(), colonies.size() * sizeof(s_colony)) == 0);
    DOCTEST_CHECK(memcmp(stars.data(), state.stars.data(), stars.size() * sizeof(s_star_data)) == 0);
    DOCTEST_CHECK(Tab_Tables_() == tables);
    DOCTEST_CHECK(orders::Empty());
}


// ---- M2d: the new kinds read only ----

namespace {
    // Every new kind has its chance in two scenarios (the roles do not fit together in one).
    void M2d_Scenario_A_(test::s_game_state* state) {
        Setup_(state);
        Both_Contact_(state, 0, 2);
        Both_Contact_(state, 1, 3);
        Both_Contact_(state, 2, 3);
        Vega_(state, 1);
        Fleet_(state, 0, 5, 3);   // Dddd: much stronger, a threat in reach
        Fleet_(state, 5, 2, 2);   // Cccc: as strong as you
        Ours_(state, 7, 2);
        state->players[0].within_range[3] = 1;
        state->players[0].relations[3] = -20;
        state->players[0].relations[2] = 60;
        state->players[2].relations[0] = 70;
        state->players[2].relations[3] = -60;
        War_(state, 2, 3);        // Cccc fights Dddd: clause, pact and guarantee grounds
        War_(state, 0, 1);        // Bbbb: pirates, embargo
        state->players[0].spies[1] = 1;
        state->players[0].broken_treaties_modifier[1] = -1;
        pacts::Sign_Pact(0, 2, 3);
        pacts::Give_Guarantee(0, 2, 3);
        vassals::Bind(0, 2);      // Cccc is your overlord and as strong as you
    }

    void M2d_Scenario_B_(test::s_game_state* state) {
        vassals::Free(0, "test");
        pacts::End_Pact(0, 2, "test");
        state->players[0].treaty[1] = 3;
        state->players[1].treaty[0] = 3;
        Fleet_(state, 9, 2, 2);   // Cccc is now stronger than you
        embargo::Record(2)->participants = 1;
        embargo::Record(2)->initiator = 0;
        embargo::Record(2)->start = 0;
        state->players[0].treaty[2] = 3;
        state->players[2].treaty[0] = 3;
        state->players[2].treaty[3] = 3;
        state->players[3].treaty[2] = 3;
        covenants::Marry(0, 1);
        War_(state, 0, 1);        // the spouse is at war with you
        state->players[0].treaty[1] = 4;
        rivalry::Declare(0, 3);
        state->players[0].trade_treaty[3] = 1;
        state->players[0].relations[3] = 60;
        state->players[3].bc = 500;
        state->players[1].sneak_attack_planet = 0;
        state->players[1].sneak_attack_player = 3;
        secrets::Learn(0, secrets::KIND_PLAN, 1, 3, -1);
    }
} // namespace

DOCTEST_TEST_CASE("m2d advice reads only: no draw, no game state, no module table changes, at every level") {
    s_scope scope;
    s_actions_scope actions;
    s_weapon_scope weapons;
    test::s_saved_value<uint8_t> combat_flag{MOX::settings.strategic_combat_flag};
    test::s_game_state state;
    MOX::settings.strategic_combat_flag = 1;
    M2d_Scenario_A_(&state);
    const auto prove = [&](const std::vector<mentat::e_advice>& kinds) {
        const std::vector<mentat::s_advice> detailed = Advice_(mentat::DETAIL_DETAILED);
        for (const mentat::e_advice kind : kinds) {
            DOCTEST_CAPTURE(static_cast<int>(kind));
            DOCTEST_CHECK(Has_Kind_(detailed, kind));
        }
        DOCTEST_CHECK_FALSE(Has_Text_(Advice_Texts_(detailed), "{"));
        DOCTEST_CHECK_FALSE(Has_Text_(Advice_Texts_(detailed), "mentat."));
        const std::vector<s_player> players = state.players;
        const std::vector<s_ship_data> ships = state.ships;
        const std::vector<s_colony> colonies = state.colonies;
        const std::vector<s_star_data> stars = state.stars;
        const std::vector<uint8_t> tables = Tab_Tables_();
        game_random::Set_Random_Seed(777);
        const int32_t stardate = MOX::stardate;
        for (const uint8_t level : {mentat::DETAIL_BRIEF, mentat::DETAIL_MEDIUM, mentat::DETAIL_DETAILED}) {
            DOCTEST_CAPTURE(static_cast<int>(level));
            DOCTEST_CHECK_FALSE(Advice_(level).empty());
        }
        DOCTEST_CHECK(game_random::Get_Random_Seed() == 777);
        DOCTEST_CHECK(MOX::stardate == stardate);
        DOCTEST_CHECK(memcmp(players.data(), state.players.data(), players.size() * sizeof(s_player)) == 0);
        DOCTEST_CHECK(memcmp(ships.data(), state.ships.data(), ships.size() * sizeof(s_ship_data)) == 0);
        DOCTEST_CHECK(memcmp(colonies.data(), state.colonies.data(), colonies.size() * sizeof(s_colony)) == 0);
        DOCTEST_CHECK(memcmp(stars.data(), state.stars.data(), stars.size() * sizeof(s_star_data)) == 0);
        DOCTEST_CHECK(Tab_Tables_() == tables);
        DOCTEST_CHECK(orders::Empty());
    };
    prove({mentat::ADVICE_CLAUSE, mentat::ADVICE_PACT_END, mentat::ADVICE_GUARANTEE_END, mentat::ADVICE_EMBARGO,
        mentat::ADVICE_VASSAL_FREE, mentat::ADVICE_PIRATES_ARM});
    M2d_Scenario_B_(&state);
    prove({mentat::ADVICE_EMBARGO_LEAVE, mentat::ADVICE_DIVORCE, mentat::ADVICE_RIVAL_DROP, mentat::ADVICE_SECRET_SELL});
}

}

// ---- M2c: the Help tab ----

DOCTEST_TEST_SUITE("mentat help") {

DOCTEST_TEST_CASE("the list of enabled mechanics follows the settings: on is listed, off is not") {
    s_scope scope;
    test::s_saved_value<bool> vassals_enabled{vassals::enabled};
    const std::vector<std::string> all = mentat::All_Mechanics();
    DOCTEST_CHECK(all.size() > 60);
    // The mechanics a test can switch without a game: bound globals read through the config runtime by name.
    vassals::enabled = false;
    opinion::enabled = false;
    news::enabled = false;
    DOCTEST_CHECK_FALSE(mentat::Mechanic_Enabled("diplomacy.vassals"));
    DOCTEST_CHECK_FALSE(mentat::Mechanic_Enabled("diplomacy.opinion"));
    DOCTEST_CHECK_FALSE(mentat::Mechanic_Enabled("no.such_mechanic"));
    const int32_t before = mentat::Enabled_Mechanic_Count();
    vassals::enabled = true;
    DOCTEST_CHECK(mentat::Mechanic_Enabled("diplomacy.vassals"));
    DOCTEST_CHECK(mentat::Enabled_Mechanic_Count() == before + 1);
    opinion::enabled = true;
    news::enabled = true;
    DOCTEST_CHECK(mentat::Enabled_Mechanic_Count() == before + 3);
    // The groups: by the launcher's categories, only those with a mechanic on, in the launcher's order.
    int32_t listed = 0;
    bool saw_diplomacy = false, saw_galaxy = false;
    for (const mentat::s_help_group& group : mentat::Enabled_Mechanics()) {
        DOCTEST_CHECK_FALSE(group.mechanics.empty());
        for (const std::string& mechanic : group.mechanics) {
            DOCTEST_CHECK(mentat::Mechanic_Enabled(mechanic));
            DOCTEST_CHECK(mentat::Mechanic_Category(mechanic) == group.category);
            ++listed;
        }
        if (group.category == "ai_and_diplomacy") {
            saw_diplomacy = true;
            DOCTEST_CHECK(group.mechanics.front() == "diplomacy.opinion");
        }
        if (group.category == "galaxy_and_events") saw_galaxy = true;
    }
    DOCTEST_CHECK(listed == before + 3);
    DOCTEST_CHECK(saw_diplomacy);
    DOCTEST_CHECK(saw_galaxy);
    vassals::enabled = false;
    opinion::enabled = false;
    news::enabled = false;
    DOCTEST_CHECK(mentat::Enabled_Mechanic_Count() == before);
}

DOCTEST_TEST_CASE("the \"?\" keys of lines resolve to mechanics that have texts; the search folds the case") {
    s_scope scope;
    const std::vector<std::string> all = mentat::All_Mechanics();
    const std::vector<std::string> keys = {"mentat.alert.secession", "mentat.alert.unrest", "mentat.alert.rebels", "mentat.alert.spy",
        "mentat.alert.ultimatum", "mentat.alert.prisoner", "mentat.alert.weariness", "mentat.alert.crisis", "mentat.alert.antarans",
        "mentat.pending", "mentat.espionage.network", "mentat.espionage.caught", "mentat.ranking_line", "mentat.event.war",
        "mentat.event.peace", "mentat.event.alliance", "mentat.event.pact", "mentat.event.peace_ended", "mentat.event.eliminated"};
    std::vector<std::string> names = {"unrest", "choices", "spy_send", "spy_steal", "spy_sabotage", "net_sabotage", "net_unrest",
        "net_data", "counter_agent", "resident", "counter_heighten", "counter_normal", "smear", "secret_public", "secret_blackmail",
        "secret_stale", "opinion", "rival", "defence_pact", "guarantee", "protection", "protection_threat", "embargo_join", "pirates", "marry",
        "clause", "pact_end", "pact_end_war", "pact_end_enemy", "guarantee_end", "guarantee_end_war", "guarantee_end_enemy", "embargo",
        "embargo_war", "embargo_leave", "vassal_free", "divorce", "divorce_war", "divorce_betrayed", "rival_drop", "rival_drop_weak",
        "rival_drop_peace", "pirates_arm", "secret_sell", "secret_sell_est", "clause_est"};
    std::vector<std::string> all_keys = keys;
    for (const std::string& name : names) {
        all_keys.push_back("mentat.advice." + name);
        all_keys.push_back("mentat.advice_why." + name);
    }
    for (const std::string& key : all_keys) {
        DOCTEST_CAPTURE(key);
        const std::string mechanic = mentat::Mechanic_For_Key(key);
        DOCTEST_REQUIRE_FALSE(mechanic.empty());
        DOCTEST_CHECK(std::find(all.begin(), all.end(), mechanic) != all.end());
        for (const uint8_t language : {text_language::LANGUAGE_EN, text_language::LANGUAGE_RU}) {
            text_language::language = language;
            const std::string title = std::string("mechanics.") + mechanic + ".title";
            DOCTEST_CHECK(std::string(texts::Get_Utf8(title.c_str())) != title);
        }
    }
    // Lines no mechanic owns carry no key; an unknown key is none.
    DOCTEST_CHECK(mentat::Mechanic_For_Key("mentat.alert.war").empty());
    DOCTEST_CHECK(mentat::Mechanic_For_Key("mentat.advice.pact").empty());
    DOCTEST_CHECK(mentat::Mechanic_For_Key("").empty());
    // Whatever key a built summary carries is a known mechanic.
    mentat::mode = mentat::MODE_ADVICE;
    mentat::s_summary summary;
    mentat::Build_Summary(0, mentat::DETAIL_DETAILED, &summary);
    for (const mentat::s_section& section : summary.sections) {
        for (const mentat::s_text& line : section.lines) {
            if (!line.mechanic.empty()) DOCTEST_CHECK(std::find(all.begin(), all.end(), line.mechanic) != all.end());
        }
    }
    for (const mentat::s_advice& advice : summary.advice) {
        DOCTEST_CHECK((advice.text.mechanic.empty() || std::find(all.begin(), all.end(), advice.text.mechanic) != all.end()));
    }
    // The search box: Latin and Cyrillic, any case; empty matches all.
    DOCTEST_CHECK(mentat::Title_Matches("Colony stability", "STAB"));
    DOCTEST_CHECK(mentat::Title_Matches("Стабильность колоний", "стаб"));
    DOCTEST_CHECK(mentat::Title_Matches("стабильность колоний", "КОЛОН"));
    DOCTEST_CHECK_FALSE(mentat::Title_Matches("Стабильность колоний", "вассал"));
    DOCTEST_CHECK(mentat::Title_Matches("anything", ""));
}

}

// ---- M4: the economy advice (mentat_economy.cpp) ----

namespace {
    // The technology tables the economy advice reads, and the lander costs, put back at the end of each case.
    struct s_economy_scope {
        std::vector<s_tech_building_data> buildings{TECHDATA::buildings, TECHDATA::buildings + BUILDING_COUNT};
        std::vector<s_tech_app_data> apps{TECHDATA::technology_applications, TECHDATA::technology_applications + TECH_APP_COUNT};
        std::vector<s_tech_field_data> fields{TECHDATA::technology_fields, TECHDATA::technology_fields + TECH_FIELD_COUNT};
        COLCALC::s_lander_ship_cost lander = COLCALC::lander_ship_cost;
        ~s_economy_scope() {
            std::copy(buildings.begin(), buildings.end(), TECHDATA::buildings);
            std::copy(apps.begin(), apps.end(), TECHDATA::technology_applications);
            std::copy(fields.begin(), fields.end(), TECHDATA::technology_fields);
            COLCALC::lander_ship_cost = lander;
        }
    };

    // A building of the tech tables: its cost and name; `researched` puts its technology among the human's (else available).
    void Building_(test::s_game_state* state, int building, int cost, const char* name, bool researched, int field = 7) {
        const int app = 100 + building;
        TECHDATA::buildings[building].tech_app = static_cast<uint16_t>(app);
        TECHDATA::buildings[building].cost = static_cast<uint16_t>(cost);
        TECHDATA::buildings[building].name = const_cast<char*>(name);
        TECHDATA::technology_applications[app].tech_field_id = static_cast<int16_t>(field);
        state->players[0].tech_applications[app] = researched ? TECH_RESEARCH_STATUS_RESEARCHED : TECH_RESEARCH_STATUS_AVAILABLE;
    }

    // The science screen offers `field` now: in progress for the human (status 2) and in a group's chain (here put
    // after field 22, the first of its group; the tables are put back by s_economy_scope).
    void Offered_(test::s_game_state* state, int field) {
        state->players[0].tech_fields[field] = 2;
        TECHDATA::technology_fields[22].next_field_id = static_cast<int16_t>(field);
        TECHDATA::technology_fields[field].next_field_id = 0;
    }

    // Food: the colony makes `made`, eats `eats`, is fed `imports` from outside.
    void Food_(test::s_game_state* state, int made, int eats, int imports = 0) {
        state->colonies[0].production[ECON_FOOD] = static_cast<int16_t>(made);
        state->colonies[0].maintenance[ECON_FOOD] = static_cast<uint8_t>(eats);
        state->colonies[0].imports[ECON_FOOD] = static_cast<int16_t>(imports);
    }

    // `farmers` farmers and `workers` workers live in `colony`; a farmer there grows `food` halves of a unit.
    void Hands_(test::s_game_state* state, int colony, int farmers, int workers, int food) {
        s_colony& at = state->colonies[colony];
        state->planets[at.planet].food_per_farmer = static_cast<decltype(state->planets[at.planet].food_per_farmer)>(food);
        at.food2_per_farmer = static_cast<uint8_t>(food);
        state->planets[at.planet].gravity_class = PLANET_GRAVITY_NORMAL_G;  // no gravity cut
        at.n_pops = static_cast<decltype(at.n_pops)>(farmers + workers);
        for (int i = 0; i < farmers + workers; ++i) {
            POP::Set_Race(&at.pop[i], 0);
            POP::Set_Assigned(&at.pop[i], true);
            POP::Set_Prof(&at.pop[i], i < farmers ? POP::PROF_FARMER : POP::PROF_WORKER);
        }
    }

    // The text of the first line of `kind` (the reason excluded); empty when there is none.
    std::string Line_Of_(const std::vector<mentat::s_advice>& advice, mentat::e_advice kind) {
        const mentat::s_advice* line = Find_(advice, kind);
        return line == nullptr ? std::string() : mentat::Utf8(line->text);
    }

    std::vector<mentat::s_advice> Economy_(int32_t planets = 0, int32_t sites = 0, int32_t focus = -1) {
        std::vector<mentat::s_advice> advice;
        mentat::Economy_Advice(0, planets, sites, focus, &advice);
        return advice;
    }
} // namespace

DOCTEST_TEST_SUITE("mentat economy") {

DOCTEST_TEST_CASE("bankruptcy: the measure that is enough, and a building waits when the treasury needs the trade") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    s_colony& sol = state.colonies[0];
    s_player& me = state.players[0];
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_NONE;
    sol.production[ECON_INDUSTRY] = 10;
    DOCTEST_CHECK(mentat::Trade_Income(sol) == 5);
    // The author's game on turn 139: 69 BC and 5 BC a turn of trade lost for the 6 turns of the factory is fine, 40 BC is not.
    Building_(&state, BUILDING_AUTOMATED_FACTORY, 60, "Automated Factory", true);
    sol.producing[0] = COLONY_PRODUCTION_TRADE_GOODS;
    me.surplus_bc = 0;
    me.bc = 69;
    DOCTEST_CHECK(mentat::Colony_Plans(0).size() == 1);
    me.bc = 40;
    DOCTEST_CHECK(mentat::Colony_Plans(0).empty());  // it trades on
    sol.producing[0] = COLONY_PRODUCTION_NONE;
    const std::vector<mentat::s_colony_plan> plans = mentat::Colony_Plans(0);
    DOCTEST_REQUIRE(plans.size() == 1);
    DOCTEST_CHECK(plans[0].poor);
    DOCTEST_CHECK(plans[0].product == COLONY_PRODUCTION_TRADE_GOODS);
    // Before the treasury runs out: trade goods; a warship over the command points when that is not enough; the tax.
    sol.producing[0] = BUILDING_AUTOMATED_FACTORY;
    me.surplus_bc = -4;
    me.bc = 5;
    DOCTEST_CHECK(Has_Text_(Line_Of_(Advice_(), mentat::ADVICE_BANKRUPT), "Sol I: move Trade Goods to the head of the queue: about 5 BC a turn"));
    me.surplus_bc = -9;
    me.command_points = 5;
    me.command_points_used = 6;
    DOCTEST_CHECK(Has_Text_(Line_Of_(Advice_(), mentat::ADVICE_BANKRUPT), "scrap a warship: the fleet uses 6 of 5 command points"));
    me.command_points = 20;
    sol.producing[0] = COLONY_PRODUCTION_TRADE_GOODS;
    me.tax_rate = 10;
    DOCTEST_CHECK(Has_Text_(Line_Of_(Advice_(), mentat::ADVICE_BANKRUPT), "raise the tax (10% now)"));
    me.tax_rate = 50;
    DOCTEST_CHECK(Has_Text_(Line_Of_(Advice_(), mentat::ADVICE_BANKRUPT), "cut expenses or raise income"));
}

DOCTEST_TEST_CASE("economy: a colony whose farmers grow nothing is fed from the farms elsewhere, by freighters") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    // Sol I is barren (its farmers grow nothing) and 1 food short; Sol II grows 2 a farmer and eats all it grows.
    state.stars[0].planet_index[0] = 0;
    state.stars[0].planet_index[1] = 1;
    for (int i = 2; i < 5; ++i) state.stars[0].planet_index[i] = -1;
    state.planets[1].star_index = 0;
    state.planets[1].colony_index = 1;
    state.planets[1].food_per_farmer = 2;
    state.colonies[1].owner = 0;
    state.colonies[1].planet = 1;
    state.colonies[1].n_pops = 1;
    state.colonies[1].production[ECON_FOOD] = 2;
    state.colonies[1].maintenance[ECON_FOOD] = 2;
    MOX::planet_count = 2;
    MOX::NUM_COLONIES = 2;
    Food_(&state, 0, 1);
    state.players[0].surplus_food = -1;
    // The author's game on turn 3: no freighter at all.
    DOCTEST_CHECK(Line_Of_(Advice_(), mentat::ADVICE_ECON_FOOD) ==
                  "Colony: the colony Sol I is 1 food short, and its farmers grow nothing: put 1 more colonist on farms at Sol II "
                  "and build freighters to carry the food (0 free now).");
    // Freighters to spare: the farms alone.
    state.players[0].n_freighters = 5;
    DOCTEST_CHECK(Line_Of_(Advice_(), mentat::ADVICE_ECON_FOOD) ==
                  "Colony: the colony Sol I is 1 food short, and its farmers grow nothing: put 1 more colonist on farms at Sol II.");
    // Good land, but its one colonist farms already (the first automatic games: told turn after turn to put one more there): the
    // farms elsewhere, and why.
    state.planets[0].food_per_farmer = 2;
    DOCTEST_CHECK(Line_Of_(Advice_(), mentat::ADVICE_ECON_FOOD) ==
                  "Colony: the colony Sol I is 1 food short, and everyone there who can farm is on the farms already: put 1 more colonist "
                  "on farms at Sol II.");
    state.planets[0].food_per_farmer = 0;
    // Two hungry colonies, a unit each, and one free freighter (the Darlok game on turn 241): the farmers grow for both, and the
    // freighters are short though one is enough for Sol I alone.
    state.planets[2].star_index = 0;
    state.planets[2].colony_index = 2;
    state.colonies[2] = state.colonies[0];
    state.colonies[2].planet = 2;
    MOX::planet_count = 3;
    MOX::NUM_COLONIES = 3;
    Hands_(&state, 1, 1, 3, 2);
    state.players[0].surplus_food = -2;
    state.players[0].n_freighters = 1;
    DOCTEST_CHECK(Has_Text_(Line_Of_(Advice_(), mentat::ADVICE_ECON_FOOD), "put 2 more colonists on farms at Sol II and build freighters to carry the food (1 free now)"));
    {
        // Said once: the second hungry colony points to the line above.
        mentat::s_recommendations lines;
        mentat::Build_Recommendations(0, mentat::DETAIL_DETAILED, &lines);
        int32_t moved = 0, same = 0;
        for (const mentat::s_recommendation& line : lines.lines) {
            moved += Has_Text_(mentat::Utf8(line.text), "put 2 more colonists on farms at Sol II") ? 1 : 0;
            if (Has_Text_(mentat::Utf8(line.text), "is 1 food short: the advice above feeds it too.")) {
                ++same;
                DOCTEST_CHECK(moved == 1);
            }
        }
        DOCTEST_CHECK(moved == 1);
        DOCTEST_CHECK(same == 1);
    }
    state.players[0].n_freighters = 2;
    DOCTEST_CHECK(Has_Text_(Line_Of_(Advice_(), mentat::ADVICE_ECON_FOOD), "put 2 more colonists on farms at Sol II."));
    MOX::planet_count = 2;
    MOX::NUM_COLONIES = 2;
    Hands_(&state, 1, 1, 0, 2);
    state.players[0].surplus_food = -1;
    state.players[0].n_freighters = 5;
    // Hydroponic Farms known (a new game of 24.12.2026: 15 turns of building, and five freighters idle): the farm only while
    // no one at Sol II can take up farming; a worker there feeds Sol I from the next turn on.
    Building_(&state, BUILDING_HYDROPONIC_FARM, 60, "Hydroponic Farm", true);
    state.colonies[0].production[ECON_INDUSTRY] = 4;
    state.colonies[0].producing[0] = COLONY_PRODUCTION_TRADE_GOODS;
    DOCTEST_CHECK(Has_Text_(Line_Of_(Advice_(), mentat::ADVICE_ECON_FOOD), "build Hydroponic Farm there"));
    std::vector<mentat::s_colony_plan> plans = mentat::Colony_Plans(0);
    DOCTEST_REQUIRE_FALSE(plans.empty());
    DOCTEST_CHECK(plans[0].product == BUILDING_HYDROPONIC_FARM);
    POP::Set_Prof(&state.colonies[1].pop[0], POP::PROF_WORKER);
    DOCTEST_CHECK(Has_Text_(Line_Of_(Advice_(), mentat::ADVICE_ECON_FOOD), "put 1 more colonist on farms at Sol II."));
    plans = mentat::Colony_Plans(0);
    DOCTEST_REQUIRE_FALSE(plans.empty());
    DOCTEST_CHECK(plans[0].colony == 0);
    DOCTEST_CHECK(plans[0].need == mentat::NEED_FOOD);
    DOCTEST_CHECK(plans[0].product < 0);
    state.players[0].n_freighters = 0;  // nothing to carry the food: the farm
    DOCTEST_CHECK(Has_Text_(Line_Of_(Advice_(), mentat::ADVICE_ECON_FOOD), "build Hydroponic Farm there"));
    state.players[0].n_freighters = 5;
    POP::Set_Prof(&state.colonies[1].pop[0], POP::PROF_FARMER);
    state.players[0].tech_applications[100 + BUILDING_HYDROPONIC_FARM] = TECH_RESEARCH_STATUS_AVAILABLE;
    state.colonies[0].production[ECON_INDUSTRY] = 0;
    // Food enough in the empire, every freighter busy: the freighters alone.
    state.players[0].surplus_food = 0;
    state.players[0].food_freighted = 5;
    DOCTEST_CHECK(Line_Of_(Advice_(), mentat::ADVICE_ECON_FOOD) ==
                  "Colony: the colony Sol I is 1 food short: build freighters to carry food there (0 free now).");
    // Freighters at the head of Sol II's queue (3 industry a turn, 3 spent): when they come, not a second order
    // (the author's game on turn 5 asked for freighters already ordered).
    s_colony& builder = state.colonies[1];
    builder.producing[0] = COLONY_PRODUCTION_FREIGHTERS;
    builder.production[ECON_INDUSTRY] = 3;
    builder.production_spent = 3;
    const int32_t cost = COLCALC::Colony_Product_Cost(&builder, COLONY_PRODUCTION_FREIGHTERS);
    DOCTEST_REQUIRE(cost > 3);
    const std::string turns = std::to_string((cost - 3 + 2) / 3);
    const std::string price = std::to_string(COLCALC::Colony_Cost_To_Buy_Given_Product(&builder, COLONY_PRODUCTION_FREIGHTERS, 3));
    DOCTEST_CHECK(Line_Of_(Advice_(), mentat::ADVICE_ECON_FOOD) ==
                  "Colony: the colony Sol I is 1 food short: the freighters ordered in the colony Sol II are ready in " + turns +
                      " turns (buying them now: " + price + " BC).");
    state.players[0].surplus_food = -1;
    DOCTEST_CHECK(Has_Text_(Line_Of_(Advice_(), mentat::ADVICE_ECON_FOOD), "put 1 more colonist on farms at Sol II; the freighters ordered"));
    // Bought this turn (the author's game on turn 9): they come at the turn's end, nothing more to pay.
    builder.bought_outright = static_cast<int16_t>(cost - 3);
    DOCTEST_CHECK(Has_Text_(Line_Of_(Advice_(), mentat::ADVICE_ECON_FOOD),
                            "put 1 more colonist on farms at Sol II; the freighters bought in the colony Sol II are ready next turn."));
    state.players[0].surplus_food = 0;
    DOCTEST_CHECK(Line_Of_(Advice_(), mentat::ADVICE_ECON_FOOD) ==
                  "Colony: the colony Sol I is 1 food short: the freighters bought in the colony Sol II are ready next turn.");
    builder.production[ECON_INDUSTRY] = 0;  // bought: they come even with no industry
    DOCTEST_CHECK(Has_Text_(Line_Of_(Advice_(), mentat::ADVICE_ECON_FOOD), "bought in the colony Sol II"));
    builder.production[ECON_INDUSTRY] = 3;
    // A spy bought at the head: the freighters go behind it, by the spy's name (an automatic game of 24.12.2026 crashed here: the
    // item is no building, and its number was looked up among the buildings).
    const uint8_t freighters = state.players[0].tech_applications[TECH_APP_FREIGHTERS];
    state.players[0].tech_applications[TECH_APP_FREIGHTERS] = TECH_RESEARCH_STATUS_RESEARCHED;
    builder.producing[0] = COLONY_PRODUCTION_SPY;
    DOCTEST_CHECK(Has_Text_(Line_Of_(Advice_(), mentat::ADVICE_ECON_FOOD), "right after the purchase (spy)"));
    state.players[0].tech_applications[TECH_APP_FREIGHTERS] = freighters;
    builder.producing[0] = COLONY_PRODUCTION_FREIGHTERS;
    builder.bought_outright = 0;
    state.players[0].surplus_food = -1;
    // Not at the head: nothing is built there now, so they are asked for.
    builder.producing[1] = COLONY_PRODUCTION_FREIGHTERS;
    builder.producing[0] = COLONY_PRODUCTION_TRADE_GOODS;
    // The technology known: also where, the colony that brings them out first from the head of its queue.
    DOCTEST_CHECK_FALSE(Has_Text_(Line_Of_(Advice_(), mentat::ADVICE_ECON_FOOD), "head of the queue"));
    state.players[0].tech_applications[TECH_APP_FREIGHTERS] = TECH_RESEARCH_STATUS_RESEARCHED;
    const std::string whole = std::to_string((cost + 2) / 3);
    DOCTEST_CHECK(Has_Text_(Line_Of_(Advice_(), mentat::ADVICE_ECON_FOOD), ("build freighters to carry the food (0 free now): in the colony Sol II "
                                                                            "put them at the head of the queue, about " + whole + " turns.").c_str()));
    // Food enough: the freighters alone, and where (the author's game on turn 190).
    state.players[0].surplus_food = 0;
    DOCTEST_CHECK(Line_Of_(Advice_(), mentat::ADVICE_ECON_FOOD) ==
                  "Colony: the colony Sol I is 1 food short: build freighters to carry food there (0 free now): in the colony Sol II put them at "
                  "the head of the queue, about " + whole + " turns.");
    {
        // The yard's empty queue is not a second line: "nothing is lacking there" would be false (the Darlok game, turn 240).
        builder.producing[0] = COLONY_PRODUCTION_NONE;
        const auto behind = builder.producing[1];
        builder.producing[1] = COLONY_PRODUCTION_NONE;
        DOCTEST_CHECK(Has_Text_(Line_Of_(Advice_(), mentat::ADVICE_ECON_FOOD), "in the colony Sol II put them at the head"));
        DOCTEST_CHECK_FALSE(Has_Text_(Line_Of_(Advice_(), mentat::ADVICE_ECON_IDLE), "in 1 colony, the first is Sol II"));
        mentat::s_recommendations lines;
        mentat::Build_Recommendations(0, mentat::DETAIL_DETAILED, &lines);
        int32_t food = 0;
        for (const mentat::s_recommendation& line : lines.lines) {
            food += Has_Text_(mentat::Utf8(line.text), "in the colony Sol II put them at the head") ? 1 : 0;
            DOCTEST_CHECK_FALSE(Has_Text_(mentat::Utf8(line.text), "Sol II: the queue is empty"));
        }
        DOCTEST_CHECK(food == 1);
        builder.producing[1] = behind;
        builder.producing[0] = COLONY_PRODUCTION_TRADE_GOODS;
    }
    {
        // A purchase advised in that colony: the freighters go right after it, not in its place (the Darlok game on turn 237).
        const int32_t bc = state.players[0].bc;
        const auto spent = builder.production_spent;
        state.players[0].bc = 1000;
        Building_(&state, BUILDING_AUTOMATED_FACTORY, 60, "Automated Factory", true);
        builder.producing[0] = BUILDING_AUTOMATED_FACTORY;
        builder.production_spent = 40;
        DOCTEST_REQUIRE(mentat::Best_Buy(0).colony == 1);
        DOCTEST_CHECK(Has_Text_(Line_Of_(Advice_(), mentat::ADVICE_ECON_FOOD),
            ("in the colony Sol II queue them right after the purchase (Automated Factory), about " + std::to_string((cost + 2) / 3 + 1) + " turns.").c_str()));
        state.players[0].tech_applications[100 + BUILDING_AUTOMATED_FACTORY] = TECH_RESEARCH_STATUS_AVAILABLE;
        builder.producing[0] = COLONY_PRODUCTION_TRADE_GOODS;
        builder.production_spent = spent;
        state.players[0].bc = bc;
    }
    // Its own farm at the head of its queue (a new game of 24.12.2026): its turns and price, no freighters in its place.
    s_colony& hungry = state.colonies[0];
    const std::vector<int16_t> items(std::begin(hungry.producing), std::end(hungry.producing));
    const int16_t industry = hungry.production[ECON_INDUSTRY];
    Building_(&state, BUILDING_HYDROPONIC_FARM, 60, "Hydroponic Farm", true);
    hungry.producing[0] = BUILDING_HYDROPONIC_FARM;
    hungry.production[ECON_INDUSTRY] = static_cast<int16_t>(hungry.maintenance[ECON_INDUSTRY] + 6);
    hungry.production_spent = 30;
    const std::string farm_price = std::to_string(COLCALC::Colony_Cost_To_Buy_Given_Product(&hungry, BUILDING_HYDROPONIC_FARM, 30));
    DOCTEST_CHECK(Line_Of_(Advice_(), mentat::ADVICE_ECON_FOOD) ==
                  "Colony: the colony Sol I is 1 food short: Hydroponic Farm, in production there, is ready in 5 turns (buying it now: " + farm_price + " BC).");
    // The farm there is bought before one of the same price in a fed colony, listed first or not.
    Food_(&state, 2, 2);
    state.colonies[1].production[ECON_FOOD] = 1;
    builder.producing[0] = BUILDING_HYDROPONIC_FARM;
    builder.production[ECON_INDUSTRY] = static_cast<int16_t>(builder.maintenance[ECON_INDUSTRY] + 6);
    builder.production_spent = 30;
    state.players[0].bc = 1000;
    state.players[0].surplus_bc = 10;
    DOCTEST_CHECK(mentat::Best_Buy(0).colony == 1);
    Food_(&state, 0, 1);
    state.colonies[1].production[ECON_FOOD] = 2;
    DOCTEST_CHECK(mentat::Best_Buy(0).colony == 0);
    // Bought: ready next turn.
    hungry.bought_outright = 30;
    DOCTEST_CHECK(Line_Of_(Advice_(), mentat::ADVICE_ECON_FOOD) ==
                  "Colony: the colony Sol I is 1 food short: Hydroponic Farm, bought there, is ready next turn.");
    hungry.bought_outright = 0;
    // It covers 2 food: more is short, or freighters far sooner, and the freighters stand.
    Food_(&state, 0, 3);
    DOCTEST_CHECK(Has_Text_(Line_Of_(Advice_(), mentat::ADVICE_ECON_FOOD), "freighters"));
    Food_(&state, 0, 1);
    hungry.production[ECON_INDUSTRY] = static_cast<int16_t>(hungry.maintenance[ECON_INDUSTRY] + 1);
    builder.production[ECON_INDUSTRY] = static_cast<int16_t>(builder.maintenance[ECON_INDUSTRY] + 60);
    DOCTEST_CHECK(Has_Text_(Line_Of_(Advice_(), mentat::ADVICE_ECON_FOOD), "freighters"));
    std::copy(items.begin(), items.end(), std::begin(hungry.producing));
    hungry.production[ECON_INDUSTRY] = industry;
}

DOCTEST_TEST_CASE("economy: a starving colony gets a food building if one is known, else farmers") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    state.planets[0].food_per_farmer = 2;  // its own farmers grow food
    POP::Set_Prof(&state.colonies[0].pop[0], POP::PROF_WORKER);
    Food_(&state, 2, 7);
    std::vector<mentat::s_advice> advice = Advice_();
    DOCTEST_REQUIRE(Has_Kind_(advice, mentat::ADVICE_ECON_FOOD));
    DOCTEST_CHECK(Line_Of_(advice, mentat::ADVICE_ECON_FOOD) == "Colony: the colony Sol I is 5 food short: put 1 more colonist on farms.");
    POP::Set_Prof(&state.colonies[0].pop[0], POP::PROF_FARMER);  // everyone farms: the building
    Building_(&state, BUILDING_HYDROPONIC_FARM, 80, "Hydroponic Farm", true);
    advice = Advice_();
    DOCTEST_CHECK(Line_Of_(advice, mentat::ADVICE_ECON_FOOD) == "Colony: the colony Sol I is 5 food short: build Hydroponic Farm there.");
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Find_(advice, mentat::ADVICE_ECON_FOOD)->why), "makes 2 food and needs 7"));
    // The line counts the hands (the Darlok game of 24.12.2026 left the number to the player): two units a farmer, three for
    // five units. The colony itself is only read.
    Hands_(&state, 0, 1, 6, 4);
    const s_colony before = state.colonies[0];
    advice = Advice_();
    DOCTEST_CHECK(Has_Text_(Line_Of_(advice, mentat::ADVICE_ECON_FOOD), "put 3 more colonists on farms"));
    DOCTEST_CHECK(std::memcmp(&before, &state.colonies[0], sizeof(before)) == 0);
    // Already queued: the building is not asked for again. Already built: not offered.
    state.colonies[0].producing[1] = BUILDING_HYDROPONIC_FARM;
    DOCTEST_CHECK(Has_Text_(Line_Of_(Advice_(), mentat::ADVICE_ECON_FOOD), "farms"));
    state.colonies[0].producing[1] = 0;
    state.colonies[0].buildings[BUILDING_HYDROPONIC_FARM] = 1;
    DOCTEST_CHECK(Has_Text_(Line_Of_(Advice_(), mentat::ADVICE_ECON_FOOD), "farms"));
    // Fed from outside, or feeding others: no shortage.
    Food_(&state, 2, 7, 5);
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_FOOD));
    Food_(&state, 10, 3, -7);
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_FOOD));
    Food_(&state, 2, 7, 3);  // fed in part: the rest is still missing
    DOCTEST_CHECK(Has_Text_(Line_Of_(Advice_(), mentat::ADVICE_ECON_FOOD), "2 food short"));
    // An outpost has no people to feed.
    state.colonies[0].outpost_flag = 1;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_FOOD));
}

DOCTEST_TEST_CASE("economy: a more urgent building goes right after an advised purchase, not in its place") {
    // A new game of 24.12.2026, turn 86: "the Pollution Processor at the head of the queue at Sol I (now Biospheres)", and "buy
    // the Biospheres at Sol I".
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    s_colony& colony = state.colonies[0];
    colony.pollution = 12;
    colony.production[ECON_INDUSTRY] = 12;
    colony.maintenance[ECON_INDUSTRY] = 2;
    colony.producing[0] = BUILDING_BIOSPHERES;
    colony.production_spent = 50;
    state.players[0].surplus_bc = 10;
    Building_(&state, BUILDING_BIOSPHERES, 80, "Biospheres", true);
    Building_(&state, BUILDING_POLLUTION_PROCESSOR, 100, "Pollution Processor", true);
    const auto said = [](const char* text) {
        mentat::s_recommendations lines;
        mentat::Build_Recommendations(0, mentat::DETAIL_DETAILED, &lines);
        return std::any_of(lines.lines.begin(), lines.lines.end(),
            [text](const mentat::s_recommendation& line) { return Has_Text_(mentat::Utf8(line.text), text); });
    };
    state.players[0].bc = 0;
    DOCTEST_REQUIRE(mentat::Best_Buy(0).colony < 0);
    DOCTEST_CHECK(said("Sol I: move Pollution Processor to the head of the queue (now Biospheres); about 10 turns."));
    state.players[0].bc = 500;
    DOCTEST_REQUIRE(mentat::Best_Buy(0).colony == 0);
    DOCTEST_CHECK(said("Sol I: right after the purchase (Biospheres), put Pollution Processor in the queue; about 11 turns."));
    colony.production_spent = 60;
    DOCTEST_CHECK_FALSE(said("to the head of the queue"));
    // Bought, or done in two turns: behind it, and nothing is pushed out. Three turns from done: the head gives way.
    colony.bought_outright = 1;
    DOCTEST_CHECK(said("Sol I: add Pollution Processor to the queue; about 11 turns."));
    colony.bought_outright = 0;
    state.players[0].bc = 0;
    DOCTEST_CHECK(said("Sol I: add Pollution Processor to the queue; about 12 turns."));
    colony.production_spent = 59;
    DOCTEST_CHECK(said("Sol I: move Pollution Processor to the head of the queue (now Biospheres); about 10 turns."));
}

DOCTEST_TEST_CASE("economy: spare food and little industry means move farmers") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    Food_(&state, 12, 3);
    Hands_(&state, 0, 6, 0, 4);
    state.colonies[0].production[ECON_INDUSTRY] = 2;
    state.players[0].surplus_food = 9;
    std::vector<mentat::s_advice> advice = Advice_();
    DOCTEST_REQUIRE(Has_Kind_(advice, mentat::ADVICE_ECON_FOOD_SURPLUS));
    DOCTEST_CHECK(Has_Text_(Line_Of_(advice, mentat::ADVICE_ECON_FOOD_SURPLUS), "9 food to spare"));
    // As many farmers as leave the empire two units: nine spare, two units a farmer. With five spare, one; and none where a
    // farmer grows more than can be missed.
    DOCTEST_CHECK(Has_Text_(Line_Of_(advice, mentat::ADVICE_ECON_FOOD_SURPLUS), "move 3 farmers to the workers"));
    state.players[0].surplus_food = 5;
    DOCTEST_CHECK(Has_Text_(Line_Of_(Advice_(), mentat::ADVICE_ECON_FOOD_SURPLUS), "move 1 farmer to the workers"));
    Hands_(&state, 0, 2, 0, 12);
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_FOOD_SURPLUS));
    Hands_(&state, 0, 6, 0, 4);
    state.players[0].surplus_food = 9;
    state.colonies[0].production[ECON_INDUSTRY] = 20;  // industry does not lag
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_FOOD_SURPLUS));
    state.colonies[0].production[ECON_INDUSTRY] = 2;
    state.players[0].surplus_food = 2;  // the empire has no spare food as a whole
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_FOOD_SURPLUS));
}

DOCTEST_TEST_CASE("economy: an empty build queue, and a production building paid in a few turns") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    state.colonies[0].production[ECON_INDUSTRY] = 10;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_IDLE));  // the queue says "nothing yet" as 0 in a bare state
    state.colonies[0].producing[0] = COLONY_PRODUCTION_NONE;
    DOCTEST_CHECK(Line_Of_(Advice_(), mentat::ADVICE_ECON_IDLE) ==
        "Colony: the build queue is empty in 1 colony, the first is Sol I: give it a project.");
    state.colonies[0].producing[0] = COLONY_PRODUCTION_TRADE_GOODS;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_IDLE));
    state.colonies[0].producing[0] = COLONY_PRODUCTION_NONE;
    state.colonies[0].production[ECON_INDUSTRY] = 0;  // no industry, nothing lost
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_IDLE));
    state.colonies[0].producing[0] = COLONY_PRODUCTION_TRADE_GOODS;

    state.colonies[0].production[ECON_INDUSTRY] = 12;
    state.colonies[0].maintenance[ECON_INDUSTRY] = 2;  // net 10
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_BUILD));  // no building known
    Building_(&state, BUILDING_ROBOTIC_FACTORY, 60, "Robotic Factory", true);
    std::vector<mentat::s_advice> advice = Advice_();
    DOCTEST_REQUIRE(Has_Kind_(advice, mentat::ADVICE_ECON_BUILD));
    DOCTEST_CHECK(Line_Of_(advice, mentat::ADVICE_ECON_BUILD) ==
        "Colony: the colony Sol I can build Robotic Factory in 6 turns: more industry for good.");
    TECHDATA::buildings[BUILDING_ROBOTIC_FACTORY].cost = 200;  // twenty turns: too far
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_BUILD));
    TECHDATA::buildings[BUILDING_ROBOTIC_FACTORY].cost = 60;
    state.colonies[0].producing[2] = BUILDING_ROBOTIC_FACTORY;  // already queued
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_BUILD));
    state.colonies[0].producing[2] = 0;
    state.colonies[0].buildings[BUILDING_ROBOTIC_FACTORY] = 1;  // already built
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_BUILD));
}

DOCTEST_TEST_CASE("economy: pollution and low morale name the building that helps, only when it is known") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    state.colonies[0].pollution = 12;
    state.colonies[0].morale = -4;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_POLLUTION));
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_MORALE));
    Building_(&state, BUILDING_POLLUTION_PROCESSOR, 100, "Pollution Processor", true);
    Building_(&state, BUILDING_HOLO_SIMULATOR, 120, "Holo Simulator", true);
    std::vector<mentat::s_advice> advice = Advice_();
    DOCTEST_CHECK(Line_Of_(advice, mentat::ADVICE_ECON_POLLUTION) == "Colony: the colony Sol I is polluted (12): build Pollution Processor.");
    DOCTEST_CHECK(Line_Of_(advice, mentat::ADVICE_ECON_MORALE) == "Colony: morale is low in the colony Sol I (-20%): build Holo Simulator.");
    state.colonies[0].pollution = 5;  // not above the threshold
    state.colonies[0].morale = -1;    // not low enough
    advice = Advice_();
    DOCTEST_CHECK_FALSE(Has_Kind_(advice, mentat::ADVICE_ECON_POLLUTION));
    DOCTEST_CHECK_FALSE(Has_Kind_(advice, mentat::ADVICE_ECON_MORALE));
    // A core waste dump takes the pollution buildings out of the list.
    state.colonies[0].pollution = 12;
    state.colonies[0].buildings[BUILDING_CORE_WASTE_DUMP] = 1;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_POLLUTION));
}

DOCTEST_TEST_CASE("economy: buy a cheap key item, never into debt") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    Building_(&state, BUILDING_ROBOTIC_FACTORY, 100, "Robotic Factory", true);
    s_colony& colony = state.colonies[0];
    colony.producing[0] = BUILDING_ROBOTIC_FACTORY;
    colony.production_spent = 80;  // the rest costs (100 - 80) * 2 = 40
    state.players[0].bc = 500;
    state.players[0].surplus_bc = 10;
    std::vector<mentat::s_advice> advice = Advice_();
    DOCTEST_REQUIRE(Has_Kind_(advice, mentat::ADVICE_ECON_BUY));
    DOCTEST_CHECK(Line_Of_(advice, mentat::ADVICE_ECON_BUY) ==
        "Colony: buy Robotic Factory in the colony Sol I for 40 BC: it is finished this turn.");
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Find_(advice, mentat::ADVICE_ECON_BUY)->why), "You have 500 BC: 460 BC stay in the treasury, no less than the reserve of 100 BC."));
    // The reason says what the purchase gains: the turns of the colony's own industry, or that it would never finish.
    const auto industry = colony.production[ECON_INDUSTRY];
    const auto upkeep = colony.maintenance[ECON_INDUSTRY];
    colony.production[ECON_INDUSTRY] = 7;
    colony.maintenance[ECON_INDUSTRY] = 2;  // 20 production left at 5 a turn
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Find_(Advice_(), mentat::ADVICE_ECON_BUY)->why), "the colony would need 4 turns. The price is 40 BC."));
    colony.maintenance[ECON_INDUSTRY] = 7;
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Find_(Advice_(), mentat::ADVICE_ECON_BUY)->why), "would never finish it. The price is 40 BC."));
    colony.production[ECON_INDUSTRY] = industry;
    colony.maintenance[ECON_INDUSTRY] = upkeep;
    // The treasury must stay above the reserve after the purchase: 130 - 40 < 100, 140 - 40 = 100.
    state.players[0].bc = 130;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_BUY));
    state.players[0].bc = 140;
    DOCTEST_CHECK(Has_Kind_(Advice_(), mentat::ADVICE_ECON_BUY));
    // In peace (no contact with another empire, no foreign warship near a colony, no deficit) the reserve is 50 BC: the
    // author's decision of 17.12.2026 (their game piled up 154 BC by turn 21 with an outpost ship half built).
    DOCTEST_CHECK(mentat::Treasury_Reserve(0) == 100);
    for (const int other : {1, 3}) state.players[0].contact[other] = 0;
    DOCTEST_CHECK(mentat::Treasury_Reserve(0) == 50);
    state.players[0].bc = 90;  // 90 - 40 = 50
    const std::vector<mentat::s_advice> peace = Advice_();
    DOCTEST_REQUIRE(Has_Kind_(peace, mentat::ADVICE_ECON_BUY));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Find_(peace, mentat::ADVICE_ECON_BUY)->why), "You have 90 BC: 50 BC stay in the treasury, no less than the reserve of 50 BC."));
    state.players[0].bc = 89;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_BUY));
    // A foreign warship at the colony's star: the full reserve again.
    Ship_(&state, 1, 1, -1, 100, 100);
    DOCTEST_CHECK(mentat::Warships_Near_Colonies(0));
    DOCTEST_CHECK(mentat::Treasury_Reserve(0) == 100);
    state.ships[1].status = 5;
    DOCTEST_CHECK(mentat::Treasury_Reserve(0) == 50);
    state.players[0].surplus_bc = -30;  // a deficit: 100 and five turns of it
    DOCTEST_CHECK(mentat::Treasury_Reserve(0) == 250);
    state.players[0].surplus_bc = 10;
    for (const int other : {1, 3}) state.players[0].contact[other] = 1;
    // A loss each turn widens the reserve (five turns of it): never advise buying into debt.
    state.players[0].bc = 200;
    state.players[0].surplus_bc = -30;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_BUY));
    state.players[0].surplus_bc = 10;
    state.players[0].bc = 30;  // cannot pay at all
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_BUY));
    state.players[0].bc = 500;
    // Not cheap; already bought; not a key item.
    colony.production_spent = 0;
    TECHDATA::buildings[BUILDING_ROBOTIC_FACTORY].cost = 1000;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_BUY));
    TECHDATA::buildings[BUILDING_ROBOTIC_FACTORY].cost = 100;
    colony.production_spent = 80;
    colony.bought_outright = 20;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_BUY));
    colony.bought_outright = 0;
    colony.producing[0] = BUILDING_SPACEPORT;
    Building_(&state, BUILDING_SPACEPORT, 100, "Spaceport", true);
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_BUY));
    // The turn's industry finishes it: nothing to buy (the author's game on turn 121).
    colony.producing[0] = BUILDING_ROBOTIC_FACTORY;
    colony.production[ECON_INDUSTRY] = static_cast<int16_t>(colony.maintenance[ECON_INDUSTRY] + 19);
    DOCTEST_CHECK(Has_Kind_(Advice_(), mentat::ADVICE_ECON_BUY));
    colony.production[ECON_INDUSTRY] = static_cast<int16_t>(colony.maintenance[ECON_INDUSTRY] + 20);
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_BUY));
    colony.production[ECON_INDUSTRY] = colony.maintenance[ECON_INDUSTRY];
    // Costs besides the shown income count in the reserve (the author's game on turns 122-128: income 2, the treasury -3).
    world_events::s_entry protection;
    protection.kind = world_events::KIND_PROTECTION;
    protection.player = 0;
    protection.started = MOX::stardate;
    protection.ends = MOX::stardate + 10;
    protection.value = 13;
    DOCTEST_CHECK(mentat::Running_Costs(0) == 0);
    const bool events_before = world_events::enabled;
    world_events::enabled = true;
    DOCTEST_REQUIRE(world_events::Add(protection));
    DOCTEST_CHECK(mentat::Running_Costs(0) == 13);
    DOCTEST_CHECK(mentat::True_Income(0) == -3);
    DOCTEST_CHECK(mentat::Treasury_Reserve(0) == 115);
    world_events::Clear();
    world_events::enabled = events_before;
    // The author's game on turns 116-122: a laboratory, and freighters once none is free, are key items.
    Building_(&state, BUILDING_RESEARCH_LAB, 100, "Research Laboratory", true);
    colony.producing[0] = BUILDING_RESEARCH_LAB;
    DOCTEST_CHECK(Has_Text_(Line_Of_(Advice_(), mentat::ADVICE_ECON_BUY), "buy Research Laboratory"));
    colony.producing[0] = COLONY_PRODUCTION_FREIGHTERS;
    colony.production_spent = 20;
    state.players[0].n_freighters = 5;
    state.players[0].food_freighted = 4;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_BUY));
    state.players[0].food_freighted = 5;
    DOCTEST_CHECK(Has_Text_(Line_Of_(Advice_(), mentat::ADVICE_ECON_BUY), "buy a freighter fleet in the colony Sol I"));
    state.players[0].food_freighted = 0;
    // A colony ship is a key item too.
    colony.producing[0] = COLONY_PRODUCTION_COLONY_SHIP;
    COLCALC::lander_ship_cost.colony_ship = 40;  // the government's cost cut is not under test: only that a price shows
    colony.production_spent = 10;
    advice = Advice_();
    DOCTEST_REQUIRE(Has_Kind_(advice, mentat::ADVICE_ECON_BUY));
    DOCTEST_CHECK(Has_Text_(Line_Of_(advice, mentat::ADVICE_ECON_BUY), "a colony ship"));
    // As the game queues it: the ship made at queueing (status 6), its index in the slot (the author's game, turn 12).
    Ship_(&state, 0, 0, 0, 100, 100);
    state.ships[0].status = 6;
    state.ships[0].d.ship_type = SHIP_TYPE_OUTPOST;
    state.ships[0].d.cost = 40;
    colony.producing[0] = COLBLDG::Colony_Production_From_Ship_Index(0);
    advice = Advice_();
    DOCTEST_REQUIRE(Has_Kind_(advice, mentat::ADVICE_ECON_BUY));
    DOCTEST_CHECK(Has_Text_(Line_Of_(advice, mentat::ADVICE_ECON_BUY), "an outpost ship"));
    state.ships[0].d.ship_type = SHIP_TYPE_COMBAT;  // a warship is no key item
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_BUY));
}

DOCTEST_TEST_CASE("economy: research not set, and a field that opens a building the empire needs") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    s_player& me = state.players[0];
    me.research_produced = 12;
    me.current_research_field = 0;
    DOCTEST_CHECK(Line_Of_(Advice_(), mentat::ADVICE_ECON_NO_RESEARCH) == "Science: no research field is set: choose one.");
    me.research_produced = 0;  // nothing to spend
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_NO_RESEARCH));
    me.research_produced = 12;
    me.current_research_field = 3;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_NO_RESEARCH));
    // The empire starves and knows no food building: the field that opens one.
    Food_(&state, 2, 7);
    Building_(&state, BUILDING_HYDROPONIC_FARM, 80, "Hydroponic Farm", false, 9);
    Offered_(&state, 9);
    TECHDATA::technology_fields[9].name = const_cast<char*>("Advanced Metallurgy");
    std::vector<mentat::s_advice> advice = Advice_();
    DOCTEST_REQUIRE(Has_Kind_(advice, mentat::ADVICE_ECON_RESEARCH));
    DOCTEST_CHECK(Line_Of_(advice, mentat::ADVICE_ECON_RESEARCH) == "Science: set research to Advanced Metallurgy: it opens Hydroponic Farm.");
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Find_(advice, mentat::ADVICE_ECON_RESEARCH)->why), "short of food"));
    me.current_research_field = 9;  // already heading for it
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_RESEARCH));
    me.current_research_field = 3;
    state.players[0].tech_applications[100 + BUILDING_HYDROPONIC_FARM] = TECH_RESEARCH_STATUS_UNAVAILABLE;  // not reachable yet
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_RESEARCH));
    state.players[0].tech_applications[100 + BUILDING_HYDROPONIC_FARM] = TECH_RESEARCH_STATUS_AVAILABLE;
    Food_(&state, 7, 7);  // fed: no need
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_RESEARCH));
    // Low morale: the same for the morale buildings.
    state.colonies[0].morale = -4;
    Building_(&state, BUILDING_PLEASURE_DOME, 150, "Pleasure Dome", false, 9);
    advice = Advice_();
    DOCTEST_REQUIRE(Has_Kind_(advice, mentat::ADVICE_ECON_RESEARCH));
    DOCTEST_CHECK(Has_Text_(Line_Of_(advice, mentat::ADVICE_ECON_RESEARCH), "Pleasure Dome"));
    // Under a dictatorship a colony without barracks loses 20%: known barracks answer it, no research (the author's game).
    state.players[0].traits[TRAIT_CURRENT_GOVERNMENT] = GOVERNMENT_DICTATORSHIP;
    Building_(&state, BUILDING_MARINE_BARRACKS, 60, "Marine Barracks", true, 9);
    advice = Advice_();
    DOCTEST_CHECK_FALSE(Has_Kind_(advice, mentat::ADVICE_ECON_RESEARCH));
    DOCTEST_CHECK(Line_Of_(advice, mentat::ADVICE_ECON_MORALE) == "Colony: morale is low in the colony Sol I (-20%): build Marine Barracks.");
    state.colonies[0].buildings[BUILDING_MARINE_BARRACKS] = 1;  // built, and still low: the Pleasure Dome again
    DOCTEST_CHECK(Has_Text_(Line_Of_(Advice_(), mentat::ADVICE_ECON_RESEARCH), "Pleasure Dome"));
    state.colonies[0].buildings[BUILDING_MARINE_BARRACKS] = 0;
    state.players[0].traits[TRAIT_CURRENT_GOVERNMENT] = GOVERNMENT_DEMOCRACY;  // no such loss: barracks do not help
    DOCTEST_CHECK(Has_Text_(Line_Of_(Advice_(), mentat::ADVICE_ECON_RESEARCH), "Pleasure Dome"));
    // A morale building the empire already knows: nothing to research.
    state.players[0].tech_applications[100 + BUILDING_PLEASURE_DOME] = TECH_RESEARCH_STATUS_RESEARCHED;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_RESEARCH));
}

DOCTEST_TEST_CASE("economy: the advisor's focus in words, settling ships idle in orbit") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    std::vector<mentat::s_advice> advice = Economy_(0, 0, advisor::RESEARCH_ECONOMY);
    DOCTEST_REQUIRE(Has_Kind_(advice, mentat::ADVICE_ECON_FOCUS));
    DOCTEST_CHECK(Line_Of_(advice, mentat::ADVICE_ECON_FOCUS) == "Science: the advisor's research focus: economy.");
    for (const int32_t focus : {-1, static_cast<int32_t>(advisor::RESEARCH_KEEP), static_cast<int32_t>(advisor::RESEARCH_BALANCED),
             static_cast<int32_t>(advisor::RESEARCH_PROPULSION)}) {
        DOCTEST_CHECK_FALSE(Has_Kind_(Economy_(0, 0, focus), mentat::ADVICE_ECON_FOCUS));  // propulsion has its own advice (M2)
    }
    // A colony ship in orbit and a planet to settle; an outpost ship needs an outpost site; one on its way is not idle.
    Ship_(&state, 0, 0, 0, 100, 100);
    state.ships[0].d.ship_type = SHIP_TYPE_COLONY;
    DOCTEST_CHECK_FALSE(Has_Kind_(Economy_(0, 0), mentat::ADVICE_ECON_EXPAND));
    advice = Economy_(2, 0);
    DOCTEST_CHECK(Line_Of_(advice, mentat::ADVICE_ECON_EXPAND) ==
        "Fleet: 1 settling ship waits in orbit: send the settlers to the free worlds in reach.");
    // A free planet at Sol, visited and in reach: the line names it (the author's game on turn 22: no star was named).
    state.planets[1].star_index = 0;
    state.planets[1].colony_index = -1;
    state.planets[1].planet_type = PLANET_TYPE_PLANET;
    MOX::planet_count = 2;
    state.stars[0].visited = 1;
    // The ship stands in that system: the fleet window settles it (the author's game on turn 47: the dialog at Galos was
    // closed, the game does not ask again, and the line said "send").
    DOCTEST_CHECK(Line_Of_(Economy_(2, 0), mentat::ADVICE_ECON_EXPAND) == "Fleet: 1 settling ship waits in orbit, and the free world " +
        mentat::Planet_Name(1) + " lies in the same system: select the fleet at Sol and press the colonize button.");
    state.ships[0].location = 1;  // elsewhere
    DOCTEST_CHECK(Has_Text_(Line_Of_(Economy_(2, 0), mentat::ADVICE_ECON_EXPAND),
        ("to the free worlds in reach; the nearest is " + mentat::Planet_Name(1) + ".").c_str()));
    state.ships[0].location = 0;
    state.planets[1].planet_type = PLANET_TYPE_ASTEROID;  // an asteroid belt is no world for a colony ship
    DOCTEST_CHECK_FALSE(Has_Text_(Line_Of_(Economy_(2, 0), mentat::ADVICE_ECON_EXPAND), "nearest"));
    DOCTEST_CHECK_FALSE(Has_Text_(Line_Of_(Economy_(2, 0), mentat::ADVICE_ECON_EXPAND), "same system"));
    state.ships[0].d.ship_type = SHIP_TYPE_OUTPOST;  // an outpost ship at Sol and the asteroid belt there
    MOX::planet_count = 2;
    DOCTEST_CHECK(Has_Text_(Line_Of_(Economy_(0, 1), mentat::ADVICE_ECON_EXPAND), "select the fleet at Sol and press BUILD OUTPOST."));
    state.ships[0].d.ship_type = SHIP_TYPE_COLONY;
    MOX::planet_count = 1;
    DOCTEST_CHECK_FALSE(Has_Kind_(Economy_(0, 3), mentat::ADVICE_ECON_EXPAND));  // a colony ship wants a planet, not a site
    Ship_(&state, 1, 0, 0, 100, 100);
    state.ships[1].d.ship_type = SHIP_TYPE_OUTPOST;
    DOCTEST_CHECK(Has_Text_(Line_Of_(Economy_(2, 3), mentat::ADVICE_ECON_EXPAND), "2 settling ships wait"));
    DOCTEST_CHECK(Has_Text_(Line_Of_(Economy_(0, 3), mentat::ADVICE_ECON_EXPAND), "1 settling ship waits"));
    state.ships[0].status = 1;  // moving
    state.ships[1].status = 1;
    DOCTEST_CHECK_FALSE(Has_Kind_(Economy_(2, 3), mentat::ADVICE_ECON_EXPAND));
    state.ships[0].status = 0;
    state.ships[0].owner = 1;  // not ours
    DOCTEST_CHECK_FALSE(Has_Kind_(Economy_(2, 0), mentat::ADVICE_ECON_EXPAND));
}

DOCTEST_TEST_CASE("economy: ranking - threats first, then the economy, then the rest; the level cuts the list") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    state.colonies[0].pop[0] = 0x400 | 1;  // a rebel: a threat
    Food_(&state, 2, 7);
    state.players[0].research_produced = 5;
    state.colonies[0].producing[0] = COLONY_PRODUCTION_NONE;
    state.colonies[0].production[ECON_INDUSTRY] = 4;
    state.players[0].relations[1] = 70;  // diplomacy comes after the economy
    const std::vector<mentat::s_advice> advice = Advice_();
    DOCTEST_REQUIRE(advice.size() >= 5);
    DOCTEST_CHECK(advice[0].kind == mentat::ADVICE_UNREST);
    for (size_t i = 1; i < advice.size(); ++i) DOCTEST_CHECK(advice[i - 1].urgency <= advice[i].urgency);
    size_t first_economy = advice.size(), first_diplomacy = advice.size();
    for (size_t i = 0; i < advice.size(); ++i) {
        if (advice[i].kind >= mentat::ADVICE_ECON_FOOD && first_economy == advice.size()) first_economy = i;
        if (advice[i].kind == mentat::ADVICE_ALLIANCE) first_diplomacy = i;
    }
    DOCTEST_CHECK(first_economy == 1);
    DOCTEST_CHECK(first_economy < first_diplomacy);
    DOCTEST_CHECK(Advice_(mentat::DETAIL_BRIEF).size() == 3);
    DOCTEST_CHECK(Advice_(mentat::DETAIL_BRIEF)[0].kind == mentat::ADVICE_UNREST);
    DOCTEST_CHECK(Advice_(mentat::DETAIL_MEDIUM).size() <= 6);
}

DOCTEST_TEST_CASE("economy: the Russian lines have no key, placeholder or forbidden character") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    text_language::language = text_language::LANGUAGE_RU;
    s_colony& colony = state.colonies[0];
    colony.pollution = 12;
    colony.morale = -4;
    colony.producing[0] = BUILDING_ROBOTIC_FACTORY;
    colony.production_spent = 80;
    colony.production[ECON_INDUSTRY] = 12;
    colony.maintenance[ECON_INDUSTRY] = 2;
    Food_(&state, 12, 3);
    state.players[0].surplus_food = 9;
    state.players[0].bc = 500;
    state.players[0].research_produced = 12;
    state.players[0].current_research_field = 0;
    Building_(&state, BUILDING_ROBOTIC_FACTORY, 100, "Robotic Factory", true);
    Building_(&state, BUILDING_POLLUTION_PROCESSOR, 100, "Pollution Processor", true);
    Building_(&state, BUILDING_HOLO_SIMULATOR, 120, "Holo Simulator", true);
    Ship_(&state, 0, 0, 0, 100, 100);
    state.ships[0].d.ship_type = SHIP_TYPE_OUTPOST;
    std::vector<mentat::s_advice> all = Economy_(1, 1, advisor::RESEARCH_BIOLOGY);
    Food_(&state, 2, 7);
    colony.producing[0] = COLONY_PRODUCTION_NONE;
    const std::vector<mentat::s_advice> more = Economy_(1, 1, advisor::RESEARCH_WEAPONS);
    all.insert(all.end(), more.begin(), more.end());
    state.players[0].current_research_field = 3;
    Building_(&state, BUILDING_HYDROPONIC_FARM, 80, "Hydroponic Farm", false, 9);
    Offered_(&state, 9);
    const std::vector<mentat::s_advice> research = Economy_(1, 1);
    all.insert(all.end(), research.begin(), research.end());
    DOCTEST_CHECK(all.size() >= 9);
    const std::string ru = Advice_Texts_(all);
    DOCTEST_CHECK_FALSE(Has_Text_(ru, "{"));
    DOCTEST_CHECK_FALSE(Has_Text_(ru, "mentat."));
    DOCTEST_CHECK_FALSE(Has_Text_(ru, "\xD1\x91"));      // no yo
    DOCTEST_CHECK_FALSE(Has_Text_(ru, "\xD0\x81"));
    DOCTEST_CHECK_FALSE(Has_Text_(ru, "\xC2\xAB"));      // no guillemets
    DOCTEST_CHECK_FALSE(Has_Text_(ru, "\xC2\xBB"));
    DOCTEST_CHECK_FALSE(Has_Text_(ru, "\xE2\x80\x94"));  // no em dash
    DOCTEST_CHECK(Has_Text_(ru, "Колония: "));
    DOCTEST_CHECK(Has_Text_(ru, "Наука: "));
    DOCTEST_CHECK(Has_Text_(ru, "Флот: "));
    // The plural forms: one, two to four, five and more.
    for (const int32_t count : {1, 2, 5}) {
        for (int i = 0; i < count; ++i) {
            Ship_(&state, i, 0, 0, 100, 100);
            state.ships[i].d.ship_type = SHIP_TYPE_OUTPOST;
        }
        const std::string line = Line_Of_(Economy_(0, 1), mentat::ADVICE_ECON_EXPAND);
        const char* want = count == 1 ? "1 корабль поселенцев" : count == 2 ? "2 корабля поселенцев" : "5 кораблей поселенцев";
        DOCTEST_CHECK(Has_Text_(line, want));
    }
}

DOCTEST_TEST_CASE("economy advice reads only: colonies, queues, research, bought items, tables and draws stay as they were") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    // Every economy line stands at once.
    state.stars[1].x = 400;
    state.stars[0].visited = 1;
    state.planets[1].star_index = 0;
    state.planets[1].colony_index = -1;
    state.planets[1].planet_type = PLANET_TYPE_PLANET;
    MOX::planet_count = 2;
    MOX::NUM_STARS = 2;
    state.players[0].ship_range = 3;
    s_colony& colony = state.colonies[0];
    colony.pollution = 12;
    colony.morale = -4;
    colony.production[ECON_INDUSTRY] = 12;
    colony.maintenance[ECON_INDUSTRY] = 2;
    colony.producing[0] = BUILDING_ROBOTIC_FACTORY;
    colony.production_spent = 80;
    Food_(&state, 2, 7);
    state.players[0].bc = 500;
    state.players[0].surplus_bc = 10;
    state.players[0].research_produced = 12;
    state.players[0].current_research_field = 3;
    Building_(&state, BUILDING_ROBOTIC_FACTORY, 100, "Robotic Factory", true);
    Building_(&state, BUILDING_POLLUTION_PROCESSOR, 100, "Pollution Processor", true);
    Building_(&state, BUILDING_HOLO_SIMULATOR, 120, "Holo Simulator", true);
    Building_(&state, BUILDING_HYDROPONIC_FARM, 80, "Hydroponic Farm", false, 9);
    Offered_(&state, 9);
    Building_(&state, BUILDING_AUTOMATED_FACTORY, 50, "Automated Factory", true);
    Ship_(&state, 0, 0, 0, 100, 100);
    state.ships[0].d.ship_type = SHIP_TYPE_COLONY;
    // A second colony with spare food, and an empty queue.
    state.planets[2].star_index = 0;
    state.planets[2].colony_index = 1;
    state.colonies[1].owner = 0;
    state.colonies[1].planet = 2;
    Hands_(&state, 1, 6, 0, 4);
    state.colonies[1].producing[0] = COLONY_PRODUCTION_NONE;
    state.colonies[1].production[ECON_FOOD] = 12;
    state.colonies[1].maintenance[ECON_FOOD] = 3;
    state.colonies[1].production[ECON_INDUSTRY] = 2;
    state.players[0].surplus_food = 9;
    MOX::planet_count = 3;
    MOX::NUM_COLONIES = 2;

    const std::vector<mentat::s_advice> check = Advice_();
    for (const mentat::e_advice kind : {mentat::ADVICE_ECON_FOOD, mentat::ADVICE_ECON_FOOD_SURPLUS, mentat::ADVICE_ECON_IDLE,
             mentat::ADVICE_ECON_BUILD, mentat::ADVICE_ECON_POLLUTION, mentat::ADVICE_ECON_MORALE, mentat::ADVICE_ECON_BUY,
             mentat::ADVICE_ECON_RESEARCH}) {
        DOCTEST_CAPTURE(static_cast<int>(kind));
        DOCTEST_CHECK(Has_Kind_(check, kind));
    }

    const std::vector<s_player> players = state.players;
    const std::vector<s_ship_data> ships = state.ships;
    const std::vector<s_colony> colonies = state.colonies;
    const std::vector<s_planet_data> planets = state.planets;
    const std::vector<s_star_data> stars = state.stars;
    const std::vector<s_tech_building_data> buildings(TECHDATA::buildings, TECHDATA::buildings + BUILDING_COUNT);
    const std::vector<s_tech_app_data> apps(TECHDATA::technology_applications, TECHDATA::technology_applications + TECH_APP_COUNT);
    const std::vector<s_tech_field_data> fields(TECHDATA::technology_fields, TECHDATA::technology_fields + TECH_FIELD_COUNT);
    const COLCALC::s_lander_ship_cost lander = COLCALC::lander_ship_cost;
    const std::vector<int16_t> screen_list(COLBLDG::building_indexes, COLBLDG::building_indexes + 54);
    const int16_t screen_count = COLBLDG::n_building_indexes;
    s_directive_table_ directives_before;
    directives_before.Take();
    game_random::Set_Random_Seed(4242);
    const int32_t stardate = MOX::stardate;
    for (const uint8_t detail : {mentat::DETAIL_BRIEF, mentat::DETAIL_MEDIUM, mentat::DETAIL_DETAILED}) {
        DOCTEST_CAPTURE(static_cast<int>(detail));
        DOCTEST_CHECK_FALSE(Advice_(detail).empty());
        mentat::s_summary summary;
        mentat::mode = mentat::MODE_ADVICE;
        mentat::Build_Summary(0, detail, &summary);
        DOCTEST_CHECK_FALSE(summary.advice.empty());
    }
    (void)Economy_(1, 1, advisor::RESEARCH_BIOLOGY);
    DOCTEST_CHECK(game_random::Get_Random_Seed() == 4242);
    DOCTEST_CHECK(MOX::stardate == stardate);
    DOCTEST_CHECK(memcmp(players.data(), state.players.data(), players.size() * sizeof(s_player)) == 0);
    DOCTEST_CHECK(memcmp(ships.data(), state.ships.data(), ships.size() * sizeof(s_ship_data)) == 0);
    DOCTEST_CHECK(memcmp(colonies.data(), state.colonies.data(), colonies.size() * sizeof(s_colony)) == 0);
    DOCTEST_CHECK(memcmp(planets.data(), state.planets.data(), planets.size() * sizeof(s_planet_data)) == 0);
    DOCTEST_CHECK(memcmp(stars.data(), state.stars.data(), stars.size() * sizeof(s_star_data)) == 0);
    DOCTEST_CHECK(memcmp(buildings.data(), TECHDATA::buildings, buildings.size() * sizeof(s_tech_building_data)) == 0);
    DOCTEST_CHECK(memcmp(apps.data(), TECHDATA::technology_applications, apps.size() * sizeof(s_tech_app_data)) == 0);
    DOCTEST_CHECK(memcmp(fields.data(), TECHDATA::technology_fields, fields.size() * sizeof(s_tech_field_data)) == 0);
    DOCTEST_CHECK(memcmp(&lander, &COLCALC::lander_ship_cost, sizeof(lander)) == 0);
    DOCTEST_CHECK(memcmp(screen_list.data(), COLBLDG::building_indexes, 54 * sizeof(int16_t)) == 0);  // the colony screen's list
    DOCTEST_CHECK(screen_count == COLBLDG::n_building_indexes);
    s_directive_table_ directives_after;
    directives_after.Take();
    DOCTEST_CHECK(directives_before.Same(directives_after));
}

}

// ---- "Recommend" (mentat_recommend.cpp, docs/LocalLLM/mentat.md section 10) ----

namespace {
    // The tables the research ranker reads (the technology tables of s_economy_scope too); the embargo table.
    struct s_recommend_scope {
        s_economy_scope tables;
        std::vector<s_tech_weapon_data> weapons{TECHDATA::weapons, TECHDATA::weapons + WEAPON_COUNT};
        ~s_recommend_scope() {
            std::copy(weapons.begin(), weapons.end(), TECHDATA::weapons);
            embargo::Clear();
        }
    };

    mentat::s_recommendations Recommend_(uint8_t detail = mentat::DETAIL_DETAILED) {
        mentat::s_recommendations out;
        mentat::Build_Recommendations(0, detail, &out);
        for (const mentat::s_recommendation& line : out.lines) {
            if (!line.none) Explained_(line.text, line.why);
        }
        return out;
    }

    constexpr int8_t LEADER_POSTED_ = 1;  // s_leader_data::status: posted to a system or a ship

    std::vector<const mentat::s_recommendation*> Area_(const mentat::s_recommendations& r, mentat::e_area area) {
        std::vector<const mentat::s_recommendation*> lines;
        for (const mentat::s_recommendation& line : r.lines) {
            if (line.area == area) lines.push_back(&line);
        }
        return lines;
    }

    // The text of the first line of `area` (the reason excluded); empty when there is none.
    std::string First_(const mentat::s_recommendations& r, mentat::e_area area) {
        const std::vector<const mentat::s_recommendation*> lines = Area_(r, area);
        return lines.empty() ? std::string() : mentat::Utf8(lines[0]->text);
    }

    std::string First_Why_(const mentat::s_recommendations& r, mentat::e_area area) {
        const std::vector<const mentat::s_recommendation*> lines = Area_(r, area);
        return lines.empty() ? std::string() : mentat::Utf8(lines[0]->why);
    }

    // A field the science screen offers the human (status 2), its cost and its first application, not yet known.
    void Field_(test::s_game_state* state, int field, const char* name, int cost, int app, const char* app_name) {
        TECHDATA::technology_fields[field].name = const_cast<char*>(name);
        TECHDATA::technology_fields[field].cost = static_cast<uint32_t>(cost);
        TECHDATA::technology_fields[field].tech[0] = static_cast<int16_t>(app);
        TECHDATA::technology_fields[field].next_field_id = 0;
        TECHDATA::technology_applications[app].name = const_cast<char*>(app_name);
        TECHDATA::technology_applications[app].tech_field_id = static_cast<int16_t>(field);
        state->players[0].tech_fields[field] = 2;
        state->players[0].tech_applications[app] = TECH_RESEARCH_STATUS_AVAILABLE;
    }

    // The first application of a table of the game that is not 0 (the tables of drives and weapons are filled in a test).
    template <typename T, size_t N>
    int16_t First_App_(const T (&table)[N]) {
        for (const T& row : table) {
            if (row.tech_app_id > 0) return static_cast<int16_t>(row.tech_app_id);
        }
        return 0;
    }

    std::string All_Recommend_Texts_(const mentat::s_recommendations& r) {
        std::string all;
        for (const mentat::s_recommendation& line : r.lines) {
            all += mentat::Utf8(line.text) + "\n";
            if (!line.why.key.empty()) all += mentat::Utf8(line.why) + "\n";
        }
        return all;
    }
} // namespace

DOCTEST_TEST_SUITE("mentat recommend") {

DOCTEST_TEST_CASE("recommend: every area has a line; nothing urgent says how the area stands; one line an area below detailed") {
    s_scope scope;
    s_recommend_scope tables;
    test::s_game_state state;
    Setup_(&state);
    for (const uint8_t detail : {mentat::DETAIL_BRIEF, mentat::DETAIL_MEDIUM, mentat::DETAIL_DETAILED}) {
        DOCTEST_CAPTURE(static_cast<int>(detail));
        const mentat::s_recommendations r = Recommend_(detail);
        DOCTEST_CHECK(r.player == 0);
        DOCTEST_CHECK(r.stardate == MOX::stardate);
        for (const mentat::e_area area : {mentat::AREA_THREATS, mentat::AREA_BUILD, mentat::AREA_SHIPS, mentat::AREA_RESEARCH,
                 mentat::AREA_TREATIES, mentat::AREA_SPIES, mentat::AREA_LEADERS}) {
            DOCTEST_CAPTURE(static_cast<int>(area));
            const std::vector<const mentat::s_recommendation*> lines = Area_(r, area);
            DOCTEST_REQUIRE_FALSE(lines.empty());
            if (detail < mentat::DETAIL_DETAILED) DOCTEST_CHECK(lines.size() == 1);
            DOCTEST_CHECK(lines.size() <= static_cast<size_t>(mentat::RECOMMEND_LINES));
        }
        // The areas come in their order.
        for (size_t i = 1; i < r.lines.size(); ++i) DOCTEST_CHECK(r.lines[i - 1].area <= r.lines[i].area);
    }
    const mentat::s_recommendations r = Recommend_(mentat::DETAIL_BRIEF);
    DOCTEST_CHECK(Area_(r, mentat::AREA_THREATS)[0]->none);
    DOCTEST_CHECK(First_(r, mentat::AREA_THREATS) ==
        "Nothing threatens you now: no enemy fleet near your colonies, the treasury and the colonies hold.");
    // At war with no fleet of the enemy seen: the line says so (the author's game on turn 103).
    state.players[0].treaty[1] = 4;
    state.players[1].treaty[0] = 4;
    DOCTEST_CHECK(Has_Text_(First_(Recommend_(), mentat::AREA_THREATS), "You are at war with Bbbb, but no enemy fleet is seen"));
    state.players[0].treaty[1] = 3;
    state.players[1].treaty[0] = 3;
    DOCTEST_CHECK(First_(r, mentat::AREA_BUILD) == "The build queues are in order: each colony builds what it needs, or first something as urgent (a ship counts as urgent).");
    DOCTEST_CHECK(First_(r, mentat::AREA_SHIPS) == "No new ships are needed now.");
    DOCTEST_CHECK(First_(r, mentat::AREA_RESEARCH) == "Science: there is nothing to choose from yet.");
    DOCTEST_CHECK(First_(r, mentat::AREA_TREATIES) ==
        "No new treaty in view: the best relations are with Bbbb (0), a trade treaty needs 20.");
    DOCTEST_CHECK(First_(r, mentat::AREA_LEADERS) == "No leader waits for hire: new ones offer their services at the start of a turn.");
    // The advice's threats come into their area.
    state.colonies[0].pop[0] = 0x400 | 1;  // a rebel
    const mentat::s_recommendations unrest = Recommend_(mentat::DETAIL_BRIEF);
    DOCTEST_CHECK_FALSE(Area_(unrest, mentat::AREA_THREATS)[0]->none);
    DOCTEST_CHECK(Has_Text_(First_(unrest, mentat::AREA_THREATS), "Sol"));
    // Nobody met: the treaties say so.
    state.players[0].contact[1] = 0;
    state.players[0].contact[3] = 0;
    DOCTEST_CHECK(First_(Recommend_(), mentat::AREA_TREATIES) == "You have met no other empire yet.");
}

DOCTEST_TEST_CASE("recommend: research - a needed building first, then war, then range, then the cheapest field; the current field's turns") {
    s_scope scope;
    s_recommend_scope tables;
    test::s_game_state state;
    Setup_(&state);
    s_player& me = state.players[0];
    me.research_produced = 10;
    me.current_research_field = 0;
    me.tech_applications[TECHDATA::buildings[BUILDING_RESEARCH_LAB].tech_app] = TECH_RESEARCH_STATUS_RESEARCHED;  // science is no need: Autolab is any application
    // Group 1 (first field 18): the field of a food building; group 2 (55): a cheap field of something else.
    Building_(&state, BUILDING_HYDROPONIC_FARM, 80, "Hydroponic Farm", false, 18);
    Field_(&state, 18, "Field Farm", 300, 100 + BUILDING_HYDROPONIC_FARM, "Hydroponic Farm");
    Field_(&state, 55, "Field Cheap", 50, TECH_APP_AUTOLAB, "Autolab");
    Food_(&state, 2, 7);
    mentat::s_recommendations r = Recommend_();
    DOCTEST_CHECK(First_(r, mentat::AREA_RESEARCH) == "Science: choose Hydroponic Farm (Field Farm).");
    DOCTEST_CHECK(Has_Text_(First_Why_(r, mentat::AREA_RESEARCH), "short of food"));
    DOCTEST_CHECK(Area_(r, mentat::AREA_RESEARCH)[0]->urgent);  // no field set: choose now
    DOCTEST_REQUIRE(Area_(r, mentat::AREA_RESEARCH).size() == 2);
    DOCTEST_CHECK(mentat::Utf8(Area_(r, mentat::AREA_RESEARCH)[1]->text) == "Science: also fitting: Autolab (Field Cheap).");
    DOCTEST_CHECK(Area_(Recommend_(mentat::DETAIL_BRIEF), mentat::AREA_RESEARCH).size() == 1);
    // Fed: the cheapest field. (The farm's field is closed here: its test application number, 100 + the building, is a real
    // weapon's in the game's tables, and the war below would rank it.)
    Food_(&state, 7, 7);
    me.tech_fields[18] = 3;
    r = Recommend_();
    DOCTEST_CHECK(First_(r, mentat::AREA_RESEARCH) == "Science: choose Autolab (Field Cheap).");
    DOCTEST_CHECK(Has_Text_(First_Why_(r, mentat::AREA_RESEARCH), "cheapest field (50 points)"));
    // Unexplored stars: a range application before the cheapest.
    const int16_t range_app = TECH_APP_DEUTERIUM_FUEL_CELLS;
    Field_(&state, 57, "Field Range", 400, range_app, "Range Drive");
    state.stars[0].visited = 1;
    state.stars[1].x = 400;
    state.stars[2].x = 800;
    MOX::NUM_STARS = 3;
    r = Recommend_();
    DOCTEST_CHECK(First_(r, mentat::AREA_RESEARCH) == "Science: choose Range Drive (Field Range).");
    DOCTEST_CHECK(Has_Text_(First_Why_(r, mentat::AREA_RESEARCH), "1 of 3 stars explored"));
    // A cheapest field below another line is the cheapest of the rest, not of all.
    DOCTEST_REQUIRE(Area_(r, mentat::AREA_RESEARCH).size() >= 2);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Area_(r, mentat::AREA_RESEARCH)[1]->why), "of the remaining fields this one is the cheapest (50 points)"));
    {
        // Range further on in the group (field 58): the way there, unless it takes more than 80 turns at this research.
        const s_tech_field_data field = TECHDATA::technology_fields[57];
        const s_tech_field_data next = TECHDATA::technology_fields[58];
        const auto apps = me.tech_applications[range_app];
        Field_(&state, 57, "Field Way", 400, TECH_APP_SPACE_ACADEMY, "Way");
        TECHDATA::technology_fields[57].next_field_id = 58;
        TECHDATA::technology_fields[58] = {};
        TECHDATA::technology_fields[58].name = const_cast<char*>("Field Far");
        TECHDATA::technology_fields[58].cost = 350;
        TECHDATA::technology_fields[58].tech[0] = range_app;
        TECHDATA::technology_applications[range_app].tech_field_id = 58;
        me.tech_applications[range_app] = TECH_RESEARCH_STATUS_AVAILABLE;
        DOCTEST_CHECK(Has_Text_(First_(Recommend_(), mentat::AREA_RESEARCH), "(Field Way)"));
        me.research_produced = 9;  // 750 points: 84 turns
        r = Recommend_();
        DOCTEST_CHECK(First_(r, mentat::AREA_RESEARCH) == "Science: choose Autolab (Field Cheap).");
        me.research_produced = 10;
        me.tech_applications[TECH_APP_SPACE_ACADEMY] = 0;
        me.tech_applications[range_app] = apps;
        TECHDATA::technology_applications[range_app].tech_field_id = 57;
        TECHDATA::technology_fields[57] = field;
        TECHDATA::technology_fields[58] = next;
        // Fields of one cost: the one that makes food first while there is none to spare.
        me.tech_fields[57] = 3;
        Building_(&state, BUILDING_SOIL_ENRICHMENT, 120, "Soil Enrichment", false, 29);
        Field_(&state, 29, "Field Soil", 50, 100 + BUILDING_SOIL_ENRICHMENT, "Soil Enrichment");
        me.surplus_food = 0;
        r = Recommend_();
        DOCTEST_CHECK(First_(r, mentat::AREA_RESEARCH) == "Science: choose Soil Enrichment (Field Soil).");
        DOCTEST_CHECK(First_Why_(r, mentat::AREA_RESEARCH) == "The empire has no food to spare: Soil Enrichment adds some, and the field is a cheap one (50 points).");
        me.surplus_food = 5;
        DOCTEST_CHECK_FALSE(Has_Text_(First_Why_(Recommend_(), mentat::AREA_RESEARCH), "no food to spare"));
        me.surplus_food = 0;
        me.tech_applications[100 + BUILDING_SOIL_ENRICHMENT] = 0;
        me.tech_fields[57] = 2;
    }
    // A war: a weapon before range.
    const int16_t weapon_app = First_App_(TECHDATA::weapons);
    DOCTEST_REQUIRE(weapon_app > 0);
    Field_(&state, 29, "Field Guns", 500, weapon_app, "Big Gun");
    War_(&state, 0, 1);
    r = Recommend_();
    DOCTEST_CHECK(First_(r, mentat::AREA_RESEARCH) == "Science: choose Big Gun (Field Guns).");
    DOCTEST_CHECK(First_Why_(r, mentat::AREA_RESEARCH) == "You are at war with Bbbb: better weapons decide the battles.");
    // A field in progress: its turns (the science screen's estimate), and the next one to take.
    Field_(&state, 22, "Field Now", 100, TECH_APP_AUTOMATED_FACTORIES, "Factories");
    me.current_research_field = 22;
    me.current_research_application = TECH_APP_AUTOMATED_FACTORIES;
    me.research_accumulated = 0;
    r = Recommend_();
    DOCTEST_CHECK(First_(r, mentat::AREA_RESEARCH) == "Science: Field Now is in progress, 14 turns left; next take Big Gun (Field Guns).");
    DOCTEST_CHECK_FALSE(Area_(r, mentat::AREA_RESEARCH)[0]->urgent);
    for (const mentat::s_recommendation* line : Area_(r, mentat::AREA_RESEARCH)) {
        DOCTEST_CHECK_FALSE(Has_Text_(mentat::Utf8(line->text), "Factories"));  // the current field is not offered again
    }
    me.research_accumulated = 190;  // done next turn
    r = Recommend_();
    DOCTEST_CHECK(Has_Text_(First_(r, mentat::AREA_RESEARCH), "1 turn left"));
    DOCTEST_CHECK(Area_(r, mentat::AREA_RESEARCH)[0]->urgent);
    me.research_produced = 0;  // no points: no estimate
    me.research_accumulated = 0;
    DOCTEST_CHECK(First_(Recommend_(), mentat::AREA_RESEARCH) == "Science: Field Now gets no research points; next take Big Gun (Field Guns).");
    // The field in work takes far longer than the one you would choose now (the author's save of turn 0: 325 turns of Ion
    // Fission at 3 points): the change, with the reason and the turns of both.
    me.research_produced = 10;
    me.research_accumulated = 40;  // kept by the change: both estimates count them
    const auto turns_of = [&me](int field, int cost) {
        TECHDATA::technology_fields[field].cost = static_cast<uint16_t>(cost);
        me.current_research_field = static_cast<decltype(me.current_research_field)>(field);
        const int32_t turns = COLCALC::Player_N_Turns_Until_Research_Complete(&me);
        me.current_research_field = 22;
        return turns;
    };
    const int32_t guns = turns_of(29, 500);
    const int32_t now = turns_of(22, 2000);
    DOCTEST_REQUIRE(now >= 2 * guns);
    r = Recommend_();
    DOCTEST_CHECK(First_(r, mentat::AREA_RESEARCH) ==
                  "Science: change the research: Big Gun (Field Guns, " + std::to_string(guns) + " turns) in place of Field Now (" +
                      std::to_string(now) + " turns); click the microscope on the right of the main screen.");
    DOCTEST_CHECK(First_Why_(r, mentat::AREA_RESEARCH) ==
                  "Field Now takes " + std::to_string(now - guns) +
                      " turns more. You are at war with Bbbb: better weapons decide the battles. The research points gathered so far are "
                      "kept, and you can come back to Field Now once your science has grown.");
    for (size_t i = 1; i < Area_(r, mentat::AREA_RESEARCH).size(); ++i) {
        DOCTEST_CHECK(Has_Text_(mentat::Utf8(Area_(r, mentat::AREA_RESEARCH)[i]->text), "also fitting"));
        DOCTEST_CHECK_FALSE(Has_Text_(mentat::Utf8(Area_(r, mentat::AREA_RESEARCH)[i]->text), "Field Guns"));
    }
    DOCTEST_CHECK(static_cast<uint8_t>(me.current_research_field) == 22);  // read only
    DOCTEST_CHECK(me.research_accumulated == 40);
    // Not twice as long, or no more than 40 turns: on with it.
    DOCTEST_REQUIRE(turns_of(22, 900) < 2 * guns);
    DOCTEST_CHECK(Has_Text_(First_(Recommend_(), mentat::AREA_RESEARCH), "Field Now is in progress"));
    turns_of(29, 50);
    DOCTEST_REQUIRE(turns_of(22, 300) <= 40);
    DOCTEST_CHECK(Has_Text_(First_(Recommend_(), mentat::AREA_RESEARCH), "Field Now is in progress"));
    // The long field is the one you would choose (it opens the farm a hungry empire needs): on with it.
    turns_of(22, 2000);
    DOCTEST_CHECK(Has_Text_(First_(Recommend_(), mentat::AREA_RESEARCH), "change the research"));
    Building_(&state, BUILDING_HYDROPONIC_FARM, 80, "Hydroponic Farm", false, 22);
    TECHDATA::technology_fields[22].tech[0] = 100 + BUILDING_HYDROPONIC_FARM;
    me.current_research_application = static_cast<decltype(me.current_research_application)>(100 + BUILDING_HYDROPONIC_FARM);
    me.surplus_food = -5;
    Food_(&state, 2, 7);
    DOCTEST_CHECK(Has_Text_(First_(Recommend_(), mentat::AREA_RESEARCH), "Field Now is in progress"));
    Food_(&state, 7, 7);
    me.surplus_food = 0;
    Field_(&state, 22, "Field Now", 100, TECH_APP_AUTOMATED_FACTORIES, "Factories");
    me.current_research_field = 22;
    me.current_research_application = TECH_APP_AUTOMATED_FACTORIES;
    me.research_accumulated = 0;
    // Nothing else on the screen: the current field alone.
    for (const int field : {55, 57, 29}) me.tech_fields[field] = 3;
    r = Recommend_();
    DOCTEST_CHECK(Area_(r, mentat::AREA_RESEARCH)[0]->none);
    DOCTEST_CHECK(First_(r, mentat::AREA_RESEARCH) == "Science: Field Now is in progress, 14 turns left; there is nothing else to choose from yet.");
}

DOCTEST_TEST_CASE("recommend: research - a field that opens a needed building itself offers that building, not another on the way") {
    s_scope scope;
    s_recommend_scope tables;
    test::s_game_state state;
    Setup_(&state);
    s_player& me = state.players[0];
    me.research_produced = 9;
    me.current_research_field = 0;
    // The author's game on turn 6: Astrobiology (group 1, first field 18) offers Biospheres before the Hydroponic Farm,
    // and the Subterranean Farms come after it (field 19). Short of food, no food building known.
    Building_(&state, BUILDING_HYDROPONIC_FARM, 60, "Hydroponic Farm", false, 18);
    Building_(&state, BUILDING_SUBTERRANEAN_FARMS, 150, "Subterranean Farms", false, 19);
    Field_(&state, 18, "Astrobiology", 35, 100 + BUILDING_BIOSPHERES, "Biospheres");
    TECHDATA::technology_fields[18].tech[1] = static_cast<int16_t>(100 + BUILDING_HYDROPONIC_FARM);
    TECHDATA::technology_applications[100 + BUILDING_HYDROPONIC_FARM].name = const_cast<char*>("Hydroponic Farm");
    TECHDATA::technology_fields[18].next_field_id = 19;
    TECHDATA::technology_fields[19].name = const_cast<char*>("Macrogenetics");
    TECHDATA::technology_fields[19].next_field_id = 0;
    DOCTEST_REQUIRE(mentat::Research_Path_Field(me, 19) == 18);
    Food_(&state, 0, 1);
    const mentat::s_recommendations r = Recommend_();
    DOCTEST_CHECK(First_(r, mentat::AREA_RESEARCH) == "Science: choose Hydroponic Farm (Astrobiology).");
    DOCTEST_CHECK(Has_Text_(First_Why_(r, mentat::AREA_RESEARCH), "Astrobiology opens Hydroponic Farm"));
    for (const mentat::s_recommendation* line : Area_(r, mentat::AREA_RESEARCH)) {
        DOCTEST_CHECK_FALSE(Has_Text_(mentat::Utf8(line->text), "Biospheres"));  // one line a field
    }
    // Under research, the Hydroponic Farm answers the food: the next field of the group is no longer taken for it (the
    // author's game on turn 115). With the Biospheres chosen in that field the food still waits for the Subterranean Farms;
    // a creative race gets the whole field.
    TECHDATA::technology_fields[19].tech[0] = static_cast<int16_t>(100 + BUILDING_SUBTERRANEAN_FARMS);
    TECHDATA::technology_applications[100 + BUILDING_SUBTERRANEAN_FARMS].name = const_cast<char*>("Subterranean Farms");
    me.current_research_field = 18;
    me.current_research_application = static_cast<uint8_t>(100 + BUILDING_HYDROPONIC_FARM);
    const mentat::s_recommendations farm = Recommend_();
    DOCTEST_CHECK(Has_Text_(First_(farm, mentat::AREA_RESEARCH), "next take Subterranean Farms (Macrogenetics)"));
    DOCTEST_CHECK_FALSE(Has_Text_(First_Why_(farm, mentat::AREA_RESEARCH), "short of food"));
    me.current_research_application = static_cast<uint8_t>(100 + BUILDING_BIOSPHERES);
    DOCTEST_CHECK(Has_Text_(First_Why_(Recommend_(), mentat::AREA_RESEARCH), "Macrogenetics opens Subterranean Farms"));
    me.traits[TRAIT_CREATIVE] = 1;
    DOCTEST_CHECK_FALSE(Has_Text_(First_Why_(Recommend_(), mentat::AREA_RESEARCH), "short of food"));
}

DOCTEST_TEST_CASE("recommend: treaties - a repulsive race makes none, and the area says so") {
    s_scope scope;
    s_recommend_scope tables;
    test::s_game_state state;
    Setup_(&state);
    state.players[0].relations[1] = 70;
    state.players[0].relations[3] = 45;
    state.players[1].traits[TRAIT_REPULSIVE] = 1;
    DOCTEST_CHECK(First_(Recommend_(), mentat::AREA_TREATIES) == "Diplomacy: propose a trade treaty to Dddd and a research treaty to Dddd.");
    // Dddd turns your ambassador away for now: no treaty to propose, and when to try.
    state.players[0].trade_modifier[3] = -100;
    DOCTEST_CHECK(Has_Text_(First_(Recommend_(), mentat::AREA_TREATIES), "receives no ambassadors yet, try in 1 turn."));
    state.players[0].trade_modifier[3] = 0;
    state.players[3].traits[TRAIT_REPULSIVE] = 1;
    DOCTEST_CHECK(Has_Text_(First_(Recommend_(), mentat::AREA_TREATIES), "No one to make a treaty with"));
    state.players[0].traits[TRAIT_REPULSIVE] = 1;
    DOCTEST_CHECK(Has_Text_(First_(Recommend_(), mentat::AREA_TREATIES), "Your race makes no treaties"));
}

DOCTEST_TEST_CASE("recommend: treaties - the best partner for trade and for research, never at war, a rival or under an embargo") {
    s_scope scope;
    s_recommend_scope tables;
    test::s_game_state state;
    Setup_(&state);
    state.players[0].relations[1] = 70;
    state.players[0].relations[3] = 45;
    state.players[0].trade_treaty[1] = 1;  // trade with Bbbb already
    mentat::s_recommendations r = Recommend_();
    DOCTEST_CHECK(First_(r, mentat::AREA_TREATIES) == "Diplomacy: propose a trade treaty to Dddd and a research treaty to Bbbb.");
    DOCTEST_CHECK(Has_Text_(First_Why_(r, mentat::AREA_TREATIES), "Dddd 45, Bbbb 70"));
    // Detailed: the alliance after the treaties; brief: the treaties' line only.
    const std::vector<const mentat::s_recommendation*> lines = Area_(r, mentat::AREA_TREATIES);
    DOCTEST_REQUIRE(lines.size() >= 2);
    DOCTEST_CHECK(mentat::Utf8(lines[1]->text) == "Diplomacy: propose an alliance to Bbbb.");
    DOCTEST_CHECK(Area_(Recommend_(mentat::DETAIL_BRIEF), mentat::AREA_TREATIES).size() == 1);
    // Only one of the two: its own line.
    state.players[0].research_treaty[1] = 1;
    state.players[0].research_treaty[3] = 1;
    DOCTEST_CHECK(First_(Recommend_(), mentat::AREA_TREATIES) == "Diplomacy: propose a trade treaty to Dddd.");
    state.players[0].research_treaty[3] = 0;
    // At war with Dddd: nothing to it; the research treaty with Bbbb is made already.
    War_(&state, 0, 3);
    r = Recommend_();
    for (const mentat::s_recommendation* line : Area_(r, mentat::AREA_TREATIES)) {
        DOCTEST_CHECK_FALSE(Has_Text_(mentat::Utf8(line->text), "Dddd"));
    }
    state.players[0].treaty[3] = 3;
    state.players[3].treaty[0] = 3;
    // An embargo between you: no trade or research treaty with it (the module on: off, there is no embargo at all).
    test::s_saved_value<bool> embargo_flag{embargo::enabled};
    embargo::enabled = true;
    embargo::Record(3)->participants = 1;  // you hold one on Dddd
    r = Recommend_();
    DOCTEST_CHECK_FALSE(Has_Text_(First_(r, mentat::AREA_TREATIES), "trade treaty to Dddd"));
    DOCTEST_CHECK_FALSE(Has_Text_(First_(r, mentat::AREA_TREATIES), "research treaty to Dddd"));
    embargo::Clear();
    DOCTEST_CHECK(Has_Text_(First_(Recommend_(), mentat::AREA_TREATIES), "Dddd"));
}

DOCTEST_TEST_CASE("recommend: spies - a counter-spy at home when at war or with a rival, the counts otherwise") {
    s_scope scope;
    s_recommend_scope tables;
    test::s_game_state state;
    Setup_(&state);
    state.players[0].spies[1] = 3;  // abroad, no mission bits
    state.players[0].spies[0] = 2;  // at home
    mentat::s_recommendations r = Recommend_();
    const std::vector<const mentat::s_recommendation*> calm = Area_(r, mentat::AREA_SPIES);
    DOCTEST_REQUIRE_FALSE(calm.empty());
    bool counts = false;
    for (const mentat::s_recommendation* line : calm) {
        counts = counts || (line->none && mentat::Utf8(line->text) == "Nothing urgent: spies abroad 3, counter-spies at home 2.");
        DOCTEST_CHECK_FALSE(Has_Text_(mentat::Utf8(line->text), "train a spy"));
    }
    if (calm.size() == 1 && calm[0]->none) {
        DOCTEST_CHECK(counts);
        DOCTEST_CHECK(Has_Text_(mentat::Utf8(calm[0]->why), "You are at war with no one and have no declared rival"));
    }
    // Nobody met: nobody to spy on.
    const auto met_1 = state.players[0].contact[1];
    const auto met_3 = state.players[0].contact[3];
    state.players[0].contact[1] = 0;
    state.players[0].contact[3] = 0;
    DOCTEST_CHECK(First_(Recommend_(), mentat::AREA_SPIES) == "You have met no other empire yet: there is no one to spy on.");
    state.players[0].contact[1] = met_1;
    state.players[0].contact[3] = met_3;
    // At war with nobody at home: train one in the colony with the most industry.
    state.players[0].spies[0] = 0;
    War_(&state, 0, 1);
    r = Recommend_();
    const mentat::s_recommendation* counter = nullptr;
    for (const mentat::s_recommendation* line : Area_(r, mentat::AREA_SPIES)) {
        if (Has_Text_(mentat::Utf8(line->text), "train a spy")) counter = line;
    }
    DOCTEST_REQUIRE(counter != nullptr);
    DOCTEST_CHECK(mentat::Utf8(counter->text) == "Colony: train a spy in the colony Sol I: at home it catches the spies of others.");
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(counter->why), "Bbbb"));
    // One at home already: no such line.
    state.players[0].spies[0] = 1;
    r = Recommend_();
    for (const mentat::s_recommendation* line : Area_(r, mentat::AREA_SPIES)) {
        DOCTEST_CHECK_FALSE(Has_Text_(mentat::Utf8(line->text), "train a spy"));
    }
}

DOCTEST_TEST_CASE("recommend: the Russian lines have no key, placeholder or forbidden character") {
    s_scope scope;
    s_recommend_scope tables;
    test::s_game_state state;
    Setup_(&state);
    text_language::language = text_language::LANGUAGE_RU;
    state.players[0].relations[1] = 70;
    state.players[0].relations[3] = 45;
    state.players[0].trade_treaty[1] = 1;
    state.players[0].research_produced = 10;
    Field_(&state, 55, "Field Cheap", 50, TECH_APP_AUTOLAB, "Autolab");
    Field_(&state, 22, "Field Now", 100, TECH_APP_AUTOMATED_FACTORIES, "Factories");
    state.players[0].current_research_field = 22;
    std::string ru = All_Recommend_Texts_(Recommend_());
    War_(&state, 0, 3);
    state.players[0].current_research_field = 0;
    ru += All_Recommend_Texts_(Recommend_());
    state.players[0].tech_fields[55] = 3;
    state.players[0].current_research_field = 22;
    state.players[0].contact[1] = 0;
    ru += All_Recommend_Texts_(Recommend_());
    DOCTEST_CHECK_FALSE(Has_Text_(ru, "{"));
    DOCTEST_CHECK_FALSE(Has_Text_(ru, "mentat."));
    DOCTEST_CHECK_FALSE(Has_Text_(ru, "\xD1\x91"));      // no yo
    DOCTEST_CHECK_FALSE(Has_Text_(ru, "\xD0\x81"));
    DOCTEST_CHECK_FALSE(Has_Text_(ru, "\xC2\xAB"));      // no guillemets
    DOCTEST_CHECK_FALSE(Has_Text_(ru, "\xC2\xBB"));
    DOCTEST_CHECK_FALSE(Has_Text_(ru, "\xE2\x80\x94"));  // no em dash
    DOCTEST_CHECK(Has_Text_(ru, "Наука: в работе Field Now, еще 14 ходов"));
    DOCTEST_CHECK(Has_Text_(ru, "Наука: выберите область Field Cheap, в ней: Autolab."));
    DOCTEST_CHECK(Has_Text_(ru, "Колония: обучите шпиона в колонии Sol"));
    DOCTEST_CHECK(Has_Text_(ru, "Дипломатия: предложите торговый договор: Dddd, научный: Bbbb."));
}

DOCTEST_TEST_CASE("recommend reads only: no draw, no game state, no ship design, no advisor table, at every level") {
    s_scope scope;
    s_recommend_scope tables;
    s_weapon_scope weapons;
    test::s_saved_value<bool> phases{advisor::rules_phases};
    test::s_saved_value<int32_t> parts{advisor::phase_parts};
    test::s_saved_value<uint8_t> combat_flag{MOX::settings.strategic_combat_flag};
    test::s_game_state state;
    Setup_(&state);
    Council_(&state);
    advisor::rules_phases = true;
    advisor::phase_parts = advisor::PHASE_PART_ALL;
    opinion::enabled = true;
    opinion::Add(1, 0, opinion::REASON_EMBARGO, -20);
    news::enabled = true;
    MOX::settings.strategic_combat_flag = 1;  // the case where the classic strength measure refreshes ship designs
    War_(&state, 0, 1);
    state.players[0].relations[3] = 45;
    state.players[0].spies[1] = 2;
    state.players[0].research_produced = 10;
    state.players[0].current_research_field = 22;
    Field_(&state, 22, "Field Now", 100, TECH_APP_AUTOMATED_FACTORIES, "Factories");
    Field_(&state, 55, "Field Cheap", 50, TECH_APP_AUTOLAB, "Autolab");
    Field_(&state, 29, "Field Guns", 500, First_App_(TECHDATA::weapons), "Big Gun");
    Armed_Ship_(&state, 0, 0, 0, 100, 100);
    Armed_Ship_(&state, 1, 1, -1, 105, 100);
    for (const int index : {0, 1}) {
        state.ships[index].d.armor_type = 7;  // not the best the owner could have: a refresh would rewrite it
        state.ships[index].d.shield_type = 7;
        state.ships[index].d.computer_type = 7;
    }
    state.colonies[0].pop[0] = 0x400 | 1;
    Food_(&state, 2, 7);
    // R2: a combat design and an unarmed one, industry, the colony ship technology (the ship and colony evaluators run).
    state.players[0].ship_range = 3;
    state.players[0].ship_speed = 1;
    state.players[0].tech_applications[TECH_APP_COLONY_SHIP] = TECH_RESEARCH_STATUS_RESEARCHED;
    for (const int slot : {0, 1}) {
        s_ship_design& d = state.players[0].ship_designs[slot];
        strcpy(d.name, slot == 0 ? "Frigate" : "Scout");
        d.cost = 40;
        d.ship_type = SHIP_TYPE_COMBAT;
        d.ship_weapon[0].type = static_cast<int16_t>(slot == 0 ? 2 : 0);
        d.ship_weapon[0].count = static_cast<int8_t>(slot == 0 ? 2 : 0);
    }
    state.colonies[0].production[ECON_INDUSTRY] = 20;
    for (int16_t& item : state.colonies[0].producing) item = COLONY_PRODUCTION_NONE;
    // R3: a colony leader waits in the human's pool for hire.
    strcpy(state.leaders[3].name, "Ottar");
    state.leaders[3].type = LEADER_TYPE_COLONY;
    state.leaders[3].skill_value = 20;
    state.leaders[3].status = 4;
    state.leaders[3].player_index = 0;

    Beasts_Records_(&state);
    const std::vector<s_player> players = state.players;
    const std::vector<s_leader_data> leaders = state.leaders;
    const std::vector<s_ship_data> ships = state.ships;
    const std::vector<s_colony> colonies = state.colonies;
    const std::vector<s_planet_data> planets = state.planets;
    const std::vector<s_star_data> stars = state.stars;
    const s_current_design design = state.design;
    s_directive_table_ directives_before;
    directives_before.Take();
    const std::vector<uint8_t> beasts_before = Beasts_Bytes_();
    game_random::Set_Random_Seed(4242);
    const int32_t stardate = MOX::stardate;
    for (const uint8_t detail : {mentat::DETAIL_BRIEF, mentat::DETAIL_MEDIUM, mentat::DETAIL_DETAILED}) {
        DOCTEST_CAPTURE(static_cast<int>(detail));
        const mentat::s_recommendations r = Recommend_(detail);
        DOCTEST_CHECK(r.lines.size() >= 6);
        DOCTEST_CHECK_FALSE(AIPOWER::read_only_strength);  // the switch is back
    }
    DOCTEST_CHECK(Beasts_Bytes_() == beasts_before);
    DOCTEST_CHECK(game_random::Get_Random_Seed() == 4242);
    DOCTEST_CHECK(MOX::stardate == stardate);
    DOCTEST_CHECK(memcmp(players.data(), state.players.data(), players.size() * sizeof(s_player)) == 0);
    DOCTEST_CHECK(memcmp(ships.data(), state.ships.data(), ships.size() * sizeof(s_ship_data)) == 0);
    DOCTEST_CHECK(memcmp(colonies.data(), state.colonies.data(), colonies.size() * sizeof(s_colony)) == 0);
    DOCTEST_CHECK(memcmp(planets.data(), state.planets.data(), planets.size() * sizeof(s_planet_data)) == 0);
    DOCTEST_CHECK(memcmp(stars.data(), state.stars.data(), stars.size() * sizeof(s_star_data)) == 0);
    DOCTEST_CHECK(memcmp(leaders.data(), state.leaders.data(), leaders.size() * sizeof(s_leader_data)) == 0);
    DOCTEST_CHECK(memcmp(&design, &state.design, sizeof(s_current_design)) == 0);
    s_directive_table_ directives_after;
    directives_after.Take();
    DOCTEST_CHECK(directives_before.Same(directives_after));
}

}

DOCTEST_TEST_SUITE("mentat research path") {

DOCTEST_TEST_CASE("research path: a needed building's field not offered yet - the advice and Recommend name the field on the way") {
    s_scope scope;
    s_recommend_scope tables;
    test::s_game_state state;
    Setup_(&state);
    s_player& me = state.players[0];
    me.research_produced = 10;
    me.current_research_field = 3;  // the advice speaks of research only with a field set
    me.tech_applications[TECHDATA::buildings[BUILDING_RESEARCH_LAB].tech_app] = TECH_RESEARCH_STATUS_RESEARCHED;  // science is no need: Autolab is any application
    state.colonies[0].morale = -4;  // low morale, and no morale building known
    // Group 6: field 22 is offered now, field 9 after it opens the Pleasure Dome (the game's own chain: 22, 9, ...).
    Building_(&state, BUILDING_PLEASURE_DOME, 150, "Pleasure Dome", false, 9);
    TECHDATA::technology_fields[9].name = const_cast<char*>("Positronics");
    Field_(&state, 22, "Chemistry", 80, TECH_APP_AUTOLAB, "Autolab");
    TECHDATA::technology_fields[22].next_field_id = 9;
    TECHDATA::technology_fields[9].next_field_id = 0;
    DOCTEST_CHECK(mentat::Research_Path_Field(me, 9) == 22);
    DOCTEST_CHECK(mentat::Research_Path_Field(me, 22) == 22);
    DOCTEST_CHECK(Line_Of_(Advice_(), mentat::ADVICE_ECON_RESEARCH) ==
        "Science: set research to Chemistry: the way to Positronics, which opens Pleasure Dome.");
    // Recommend: the field on the way first, the reason names the way.
    me.current_research_field = 0;
    const mentat::s_recommendations r = Recommend_();
    DOCTEST_CHECK(First_(r, mentat::AREA_RESEARCH) == "Science: choose Autolab (Chemistry).");
    DOCTEST_CHECK(Has_Text_(First_Why_(r, mentat::AREA_RESEARCH), "Positronics opens Pleasure Dome, and the way there goes through Chemistry"));
    // The reason names the gloomiest colony (the author's game on turn 10: "a colony's morale is low", which one?).
    DOCTEST_CHECK(Has_Text_(First_Why_(r, mentat::AREA_RESEARCH), "The morale of the colony Sol I is low"));
    // No unexplored star within the ships' range, at peace (the author's game on turn 13: the scout at Galos reached none):
    // range is the need right after food, before the way to the morale building (the author's decision of 09.12.2026).
    // Range comes from the fuel cells (SHIPMOVE); a drive is speed, checked below.
    const int16_t range_app = TECH_APP_DEUTERIUM_FUEL_CELLS;
    Field_(&state, 57, "Field Range", 400, range_app, "Range Drive");
    state.stars[0].visited = 1;
    state.stars[0].has_colony = 1;  // player 0's bit: the range is measured from Sol
    for (const int star : {1, 2}) state.stars[star].wormhole_star_id = -1;
    state.stars[1].x = 400;  // 300 map units from Sol
    state.stars[2].x = 800;
    MOX::NUM_STARS = 3;
    me.ship_range = 4;  // 4 parsecs = 120 map units (SHIPMOVE: 30 a parsec): neither star
    mentat::s_recommendations boxed = Recommend_();
    DOCTEST_CHECK(First_(boxed, mentat::AREA_RESEARCH) == "Science: choose Range Drive (Field Range).");
    DOCTEST_CHECK(First_Why_(boxed, mentat::AREA_RESEARCH) ==
                  "1 of 3 stars explored, and no unexplored star lies within your ships' range: until the range grows they can "
                  "explore nothing more. More range comes with Range Drive.");
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Area_(boxed, mentat::AREA_RESEARCH)[1]->text), "Autolab (Chemistry)"));
    // A star within range: the way to the building first again (range, with stars unexplored, after the needs).
    me.ship_range = 12;  // 360 map units: star 1
    boxed = Recommend_();
    DOCTEST_CHECK(First_(boxed, mentat::AREA_RESEARCH) == "Science: choose Autolab (Chemistry).");
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Area_(boxed, mentat::AREA_RESEARCH)[1]->why), "1 of 3 stars explored. Range Drive gives your ships more range"));
    // Every star visited: nothing to reach, no boxed rank.
    me.ship_range = 4;
    state.stars[1].visited = state.stars[2].visited = 1;
    DOCTEST_CHECK(First_(Recommend_(), mentat::AREA_RESEARCH) == "Science: choose Autolab (Chemistry).");
    state.stars[1].visited = state.stars[2].visited = 0;
    // Boxed in, the advice list puts range before the way to the building; with the range research under way, the way
    // waits for it (the author's game on turns 59-61: Deuterium Fuel Cells under way, the list said to set research to
    // Optronics).
    me.current_research_field = 3;
    me.current_research_application = 0;
    DOCTEST_CHECK(Has_Kind_(Advice_(), mentat::ADVICE_ECON_RESEARCH));
    me.current_research_field = 57;
    me.current_research_application = static_cast<decltype(me.current_research_application)>(range_app);
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_RESEARCH));
    DOCTEST_CHECK(Has_Text_(All_Recommend_Texts_(Recommend_()), "Autolab (Chemistry)"));
    me.current_research_field = 0;
    me.current_research_application = 0;
    // A drive is speed, not range (the author's game on turns 59-61 and 156 was told to take Ion Drive next): no word of
    // range for it.
    const int16_t drive_app = First_App_(TECHDATA::drives);
    DOCTEST_REQUIRE(drive_app > 0);
    Field_(&state, 57, "Field Range", 400, drive_app, "Range Drive");
    boxed = Recommend_();
    DOCTEST_CHECK(First_(boxed, mentat::AREA_RESEARCH) == "Science: choose Autolab (Chemistry).");
    DOCTEST_CHECK_FALSE(Has_Text_(All_Recommend_Texts_(boxed), "until the range grows"));
    DOCTEST_CHECK(Has_Text_(All_Recommend_Texts_(boxed), "Range Drive (Field Range)"));
    for (const mentat::s_recommendation* line : Area_(boxed, mentat::AREA_RESEARCH)) {
        DOCTEST_CHECK_FALSE(Has_Text_(mentat::Utf8(line->why), "range"));
    }
    // The fuel cells further on in its group: the field is the way to them.
    TECHDATA::technology_fields[57].next_field_id = 58;
    TECHDATA::technology_fields[58] = {};
    TECHDATA::technology_fields[58].name = const_cast<char*>("Field Cells");
    TECHDATA::technology_fields[58].tech[0] = range_app;
    TECHDATA::technology_applications[range_app].name = const_cast<char*>("Deuterium Cells");
    TECHDATA::technology_applications[range_app].tech_field_id = 58;
    me.tech_applications[range_app] = TECH_RESEARCH_STATUS_AVAILABLE;
    boxed = Recommend_();
    DOCTEST_CHECK(First_(boxed, mentat::AREA_RESEARCH) == "Science: choose Autolab (Chemistry).");
    DOCTEST_CHECK(mentat::Utf8(Area_(boxed, mentat::AREA_RESEARCH)[1]->why) ==
                  "1 of 3 stars explored. More range comes from Deuterium Cells in the field Field Cells, and the way there goes "
                  "through Field Range.");
    TECHDATA::technology_fields[57].next_field_id = 0;
    // At war: the needs first, as before.
    War_(&state, 0, 1);
    DOCTEST_CHECK(First_(Recommend_(), mentat::AREA_RESEARCH) == "Science: choose Autolab (Chemistry).");
    // No way on the screen (22 researched, 9 not yet offered): neither names a field.
    me.current_research_field = 3;
    me.tech_fields[22] = 3;
    DOCTEST_CHECK(mentat::Research_Path_Field(me, 9) == -1);
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_RESEARCH));
    // The field itself offered: the plain line.
    me.tech_fields[9] = 2;
    DOCTEST_CHECK(Line_Of_(Advice_(), mentat::ADVICE_ECON_RESEARCH) == "Science: set research to Positronics: it opens Pleasure Dome.");
}

DOCTEST_TEST_CASE("research needs: a research building is one, the nearest need first, and a field's building before its other application") {
    s_scope scope;
    s_recommend_scope tables;
    test::s_game_state state;
    Setup_(&state);
    s_player& me = state.players[0];
    me.research_produced = 6;
    me.current_research_field = 3;
    state.colonies[0].morale = -4;
    state.colonies[0].production[ECON_INDUSTRY] = 6;
    state.colonies[0].maintenance[ECON_INDUSTRY] = 0;
    Food_(&state, 7, 7);
    // The author's game on turn 76: Optronics offers Optronic Computer or Research Laboratory, and Positronics after it
    // the Holo Simulator; the Automated Factory is 230 points away. The mentat named the computer.
    Building_(&state, BUILDING_RESEARCH_LAB, 60, "Research Laboratory", false, 22);
    Building_(&state, BUILDING_HOLO_SIMULATOR, 120, "Holo Simulator", false, 9);
    Building_(&state, BUILDING_AUTOMATED_FACTORY, 60, "Automated Factory", false, 18);
    Field_(&state, 22, "Optronics", 150, TECH_APP_OPTRONIC_COMPUTER, "Optronic Computer");
    TECHDATA::technology_fields[22].tech[1] = 100 + BUILDING_RESEARCH_LAB;
    TECHDATA::technology_applications[100 + BUILDING_RESEARCH_LAB].name = const_cast<char*>("Research Laboratory");
    TECHDATA::technology_fields[22].next_field_id = 9;
    TECHDATA::technology_fields[9].name = const_cast<char*>("Positronics");
    TECHDATA::technology_fields[9].cost = 900;
    TECHDATA::technology_fields[9].next_field_id = 0;
    Field_(&state, 18, "Construction", 230, 100 + BUILDING_AUTOMATED_FACTORY, "Automated Factory");
    const std::vector<mentat::s_building_need> needs = mentat::Building_Needs(0);
    DOCTEST_REQUIRE(needs.size() == 3);
    DOCTEST_CHECK(std::string(needs[0].why) == "research_need_science");
    DOCTEST_CHECK(needs[0].cost == 150);
    DOCTEST_CHECK(std::string(needs[1].why) == "research_need_production");
    DOCTEST_CHECK(needs[1].cost == 230);
    DOCTEST_CHECK(std::string(needs[2].why) == "research_need_morale");
    DOCTEST_CHECK(needs[2].cost == 1050);
    DOCTEST_CHECK(Line_Of_(Advice_(), mentat::ADVICE_ECON_RESEARCH) == "Science: set research to Optronics: it opens Research Laboratory.");
    // Another building of the economy under research is finished first (the author's game on turns 116-120).
    me.current_research_application = static_cast<int8_t>(100 + BUILDING_AUTOMATED_FACTORY);
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_RESEARCH));
    me.current_research_application = 0;
    me.current_research_field = 0;
    mentat::s_recommendations r = Recommend_();
    DOCTEST_CHECK(First_(r, mentat::AREA_RESEARCH) == "Science: choose Research Laboratory (Optronics).");
    DOCTEST_CHECK(First_Why_(r, mentat::AREA_RESEARCH) ==
        "Research is slow without a building for it, and you know none yet: Optronics opens Research Laboratory.");
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Area_(r, mentat::AREA_RESEARCH)[1]->text), "Automated Factory (Construction)"));
    // Short of food, the food building comes first however far it is.
    Food_(&state, 2, 7);
    Building_(&state, BUILDING_HYDROPONIC_FARM, 80, "Hydroponic Farm", false, 55);
    Field_(&state, 55, "Astrobiology", 2000, 100 + BUILDING_HYDROPONIC_FARM, "Hydroponic Farm");
    DOCTEST_CHECK(First_(Recommend_(), mentat::AREA_RESEARCH) == "Science: choose Hydroponic Farm (Astrobiology).");
    Food_(&state, 7, 7);
    me.tech_fields[55] = 3;
    // The laboratory and the factory known: the way to the morale building.
    me.tech_applications[100 + BUILDING_RESEARCH_LAB] = TECH_RESEARCH_STATUS_RESEARCHED;
    me.tech_applications[100 + BUILDING_AUTOMATED_FACTORY] = TECH_RESEARCH_STATUS_RESEARCHED;
    r = Recommend_();
    DOCTEST_CHECK(First_(r, mentat::AREA_RESEARCH) == "Science: choose Optronic Computer (Optronics).");
    DOCTEST_CHECK(Has_Text_(First_Why_(r, mentat::AREA_RESEARCH), "Positronics opens Holo Simulator, and the way there goes through Optronics"));
}

}

// ---- "Recommend" R2: the colony plans and the ships (mentat.md 10.2) ----

namespace {
    // The hull and armour tables a design's power reads: hull 0 has 10 strategic hits, hull 2 has 40; armour 0 adds nothing.
    struct s_hull_scope {
        std::vector<s_tech_hull_data> hulls{TECHDATA::hull_data, TECHDATA::hull_data + HULL_CLASS_COUNT};
        s_tech_armor_data armor = TECHDATA::armor[0];
        s_hull_scope() {
            TECHDATA::hull_data[0].strat_hits = 10;
            TECHDATA::hull_data[2].strat_hits = 40;
            TECHDATA::armor[0].ships_bonus = 0;
        }
        ~s_hull_scope() {
            std::copy(hulls.begin(), hulls.end(), TECHDATA::hull_data);
            TECHDATA::armor[0] = armor;
        }
    };

    // A design of the human in `slot`: `beams` mounts of weapon 2 (s_weapon_scope: a beam of damage 10) on hull `size`.
    void Design_(test::s_game_state* state, int slot, const char* name, int size, int beams, int cost) {
        s_ship_design& d = state->players[0].ship_designs[slot];
        d = s_ship_design{};
        strncpy(d.name, name, sizeof(d.name) - 1);
        d.size = static_cast<int8_t>(size);
        d.ship_type = SHIP_TYPE_COMBAT;
        d.cost = static_cast<int16_t>(cost);
        if (beams > 0) {
            d.ship_weapon[0].type = 2;
            d.ship_weapon[0].count = static_cast<int8_t>(beams);
        }
    }

    // A second colony of the human at the star Vega.
    void Second_Colony_(test::s_game_state* state) {
        strcpy(state->stars[1].name, "Vega");
        state->stars[1].x = 200;
        MOX::NUM_STARS = std::max<int16_t>(MOX::NUM_STARS, 2);
        state->planets[1].star_index = 1;
        state->planets[1].colony_index = 1;
        MOX::planet_count = std::max<int16_t>(MOX::planet_count, 2);
        state->colonies[1].owner = 0;
        state->colonies[1].planet = 1;
        state->colonies[1].n_pops = 2;
        state->planets[1].size = 0;      // 5 at most
        state->colonies[1].climate = 6;  // 40%: a limit of 2 (COLCALC::Size_And_Climate_Max_Population)
        for (int16_t& item : state->colonies[1].producing) item = COLONY_PRODUCTION_HOUSING;
        MOX::NUM_COLONIES = 2;
    }
} // namespace

DOCTEST_TEST_CASE("Refresh: the summary and the advice of now, still compared with the last turn") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    mentat::mode = mentat::MODE_ADVICE;
    mentat::detail = mentat::DETAIL_MEDIUM;
    Field_(&state, 22, "Field Now", 100, TECH_APP_AUTOMATED_FACTORIES, "Factories");
    s_player& me = state.players[0];
    me.research_produced = 9;
    me.current_research_field = 0;
    me.current_research_application = TECH_APP_NO_TECH;
    me.bc = 500;
    me.surplus_bc = 20;
    mentat::Turn_Start(0);  // the last turn: the memory keeps 500 BC
    MOX::stardate = 35101;
    me.bc = 600;
    mentat::Turn_Start(0);
    DOCTEST_REQUIRE(mentat::Current() != nullptr);
    DOCTEST_CHECK(Has_Text_(All_Lines_(*mentat::Current()), "Treasury 600 BC, income 20 per turn (last turn 500 BC, income 20)."));
    // No field picked: the game's empty application is not shown as studied.
    DOCTEST_CHECK(Has_Text_(All_Lines_(*mentat::Current()), "Research 9 points per turn."));
    DOCTEST_CHECK_FALSE(Has_Text_(All_Lines_(*mentat::Current()), "studying"));
    DOCTEST_CHECK(Find_(mentat::Current()->advice, mentat::ADVICE_ECON_NO_RESEARCH) != nullptr);
    // The human picks a research and spends 100 BC; the window opens again.
    me.current_research_field = 22;
    me.current_research_application = TECH_APP_AUTOMATED_FACTORIES;
    me.bc = 500;
    mentat::Refresh();
    DOCTEST_REQUIRE(mentat::Current() != nullptr);
    DOCTEST_CHECK(Has_Text_(All_Lines_(*mentat::Current()), "Research 9 points per turn; studying: Factories."));
    DOCTEST_CHECK(Find_(mentat::Current()->advice, mentat::ADVICE_ECON_NO_RESEARCH) == nullptr);
    // Still compared with the last turn, not with the start of this one (600).
    DOCTEST_CHECK(Has_Text_(All_Lines_(*mentat::Current()), "Treasury 500 BC, income 20 per turn (last turn 500 BC, income 20)."));
    // A summary of an earlier turn is left as it is.
    MOX::stardate = 35102;
    me.bc = 1;
    mentat::Refresh();
    DOCTEST_CHECK(mentat::Current()->stardate == 35101);
    DOCTEST_CHECK(Has_Text_(All_Lines_(*mentat::Current()), "Treasury 500 BC"));
}

DOCTEST_TEST_CASE("the waiting choices: the panel shows the count of now; none left, no line") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    choices::enabled = true;
    choices::s_choice pending;
    pending.module = choices::MODULE_INCIDENTS;
    pending.player = 0;
    DOCTEST_REQUIRE(choices::Add(pending));
    DOCTEST_REQUIRE(choices::Add(pending));
    mentat::s_summary summary;
    mentat::Build_Summary(0, mentat::DETAIL_BRIEF, &summary);
    const mentat::s_text* line = nullptr;
    for (const mentat::s_section& section : summary.sections) {
        for (const mentat::s_text& l : section.lines) {
            if (l.key == "mentat.pending") line = &l;
        }
    }
    DOCTEST_REQUIRE(line != nullptr);
    mentat::s_text live;
    DOCTEST_REQUIRE(mentat::Live_Text(0, *line, &live));
    DOCTEST_CHECK(mentat::Utf8(live) == "Waiting for your decision: 2.");
    // The advice and its reason count the same way.
    const mentat::s_text advice{"mentat.advice.choices", {{"count", "2"}, {"screen", "Main"}}, {}};
    const mentat::s_text why{"mentat.advice_why.choices", {{"count", "2"}}, {}};
    // A third comes within the turn: the count of now, the line built at the start unchanged.
    DOCTEST_REQUIRE(choices::Add(pending));
    DOCTEST_REQUIRE(mentat::Live_Text(0, *line, &live));
    DOCTEST_CHECK(mentat::Utf8(live) == "Waiting for your decision: 3.");
    DOCTEST_CHECK(mentat::Utf8(*line) == "Waiting for your decision: 2.");
    DOCTEST_REQUIRE(mentat::Live_Text(0, advice, &live));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(live), "(3)"));
    DOCTEST_REQUIRE(mentat::Live_Text(0, why, &live));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(live), "3 decisions"));
    // Another empire's choices are not counted; other lines come back as they are.
    DOCTEST_CHECK_FALSE(mentat::Live_Text(1, *line, &live));
    const mentat::s_text other{"mentat.none_threats", {}, {}};
    DOCTEST_REQUIRE(mentat::Live_Text(1, other, &live));
    DOCTEST_CHECK(live.key == "mentat.none_threats");
    // All answered: none of the three lines is shown.
    choices::Clear();
    DOCTEST_CHECK_FALSE(mentat::Live_Text(0, *line, &live));
    DOCTEST_CHECK_FALSE(mentat::Live_Text(0, advice, &live));
    DOCTEST_CHECK_FALSE(mentat::Live_Text(0, why, &live));
}

DOCTEST_TEST_CASE("the research line: the application studied; none once it is researched (the pick still to come)") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    Field_(&state, 22, "Field Now", 100, TECH_APP_AUTOMATED_FACTORIES, "Factories");
    s_player& me = state.players[0];
    me.current_research_field = 22;
    me.current_research_application = TECH_APP_AUTOMATED_FACTORIES;
    me.research_produced = 10;
    mentat::s_summary summary;
    mentat::Build_Summary(0, mentat::DETAIL_MEDIUM, &summary);
    DOCTEST_CHECK(Has_Text_(All_Lines_(summary), "Research 10 points per turn; studying: Factories."));
    // Done this turn, the next pick not made yet: the game still points at it.
    me.tech_applications[TECH_APP_AUTOMATED_FACTORIES] = TECH_RESEARCH_STATUS_RESEARCHED;
    mentat::s_summary done;
    mentat::Build_Summary(0, mentat::DETAIL_MEDIUM, &done);
    DOCTEST_CHECK_FALSE(Has_Text_(All_Lines_(done), "studying"));
    DOCTEST_CHECK(Has_Text_(All_Lines_(done), "Research 10 points per turn."));
}

DOCTEST_TEST_SUITE("mentat recommend R2") {

DOCTEST_TEST_CASE("recommend build: a colony's first need, judged against the head of its queue; the farmers; an idle queue") {
    s_scope scope;
    s_recommend_scope tables;
    test::s_game_state state;
    Setup_(&state);
    Second_Colony_(&state);
    s_colony& sol = state.colonies[0];
    sol.n_pops = 4;
    state.planets[0].size = 1;  // 10 at most
    sol.climate = 9;            // 100%: a limit of 10
    DOCTEST_REQUIRE(mentat::Colony_Max_Population(sol) == 10);
    sol.production[ECON_INDUSTRY] = 12;
    sol.maintenance[ECON_INDUSTRY] = 2;  // 10 a turn after upkeep
    Food_(&state, 7, 7);
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_NONE;
    sol.producing[0] = COLONY_PRODUCTION_HOUSING;
    Building_(&state, BUILDING_AUTOMATED_FACTORY, 60, "Automated Factory", true);
    // Production, paid in 6 turns; housing at the head is the least urgent.
    DOCTEST_CHECK(First_(Recommend_(), mentat::AREA_BUILD) ==
        "Colony: Sol I: move Automated Factory to the head of the queue (now Housing); about 6 turns.");
    DOCTEST_CHECK(First_Why_(Recommend_(), mentat::AREA_BUILD) == "Automated Factory costs 60 production; the colony makes 10 industry a turn after upkeep. Once it stands, everything else there is built faster.");
    sol.producing[0] = COLONY_PRODUCTION_NONE;
    DOCTEST_CHECK(First_(Recommend_(), mentat::AREA_BUILD) == "Colony: Sol I: add Automated Factory to the queue; about 6 turns.");
    // In the queue already, or a ship at its head: in order.
    sol.producing[1] = BUILDING_AUTOMATED_FACTORY;
    DOCTEST_CHECK(First_(Recommend_(), mentat::AREA_BUILD) == "The build queues are in order: each colony builds what it needs, or first something as urgent (a ship counts as urgent).");
    sol.producing[1] = COLONY_PRODUCTION_NONE;
    Design_(&state, 0, "Frigate", 0, 1, 40);
    sol.producing[0] = COLBLDG::Colony_Production_From_Ship_Design_Index(0);
    DOCTEST_CHECK(First_(Recommend_(), mentat::AREA_BUILD) == "The build queues are in order: each colony builds what it needs, or first something as urgent (a ship counts as urgent).");
    // Food goes before the ship; urgent.
    Food_(&state, 2, 7);
    Building_(&state, BUILDING_HYDROPONIC_FARM, 80, "Hydroponic Farm", true);
    mentat::s_recommendations r = Recommend_();
    DOCTEST_CHECK(First_(r, mentat::AREA_BUILD) == "Colony: Sol I: move Hydroponic Farm to the head of the queue (now Frigate); about 8 turns.");
    DOCTEST_CHECK(Has_Text_(First_Why_(r, mentat::AREA_BUILD), "imports do not cover the 5 missing"));
    DOCTEST_CHECK(Area_(r, mentat::AREA_BUILD)[0]->urgent);
    // Nobody hungry, but no food to spare and Sol I still grows: an idle colony builds the farm before the hunger (the author's
    // game on turn 130); a ship under way is not pushed aside for it.
    Food_(&state, 7, 7);
    state.players[0].surplus_food = 0;
    DOCTEST_CHECK_FALSE(Has_Text_(All_Recommend_Texts_(Recommend_()), "Hydroponic Farm"));
    const int16_t ship_item = sol.producing[0];
    sol.producing[0] = COLONY_PRODUCTION_TRADE_GOODS;
    r = Recommend_();
    DOCTEST_CHECK(First_(r, mentat::AREA_BUILD) == "Colony: Sol I: move Hydroponic Farm to the head of the queue (now Trade Goods); about 8 turns.");
    DOCTEST_CHECK(Has_Text_(First_Why_(r, mentat::AREA_BUILD), "no food to spare, and its colonies grow"));
    DOCTEST_CHECK_FALSE(Area_(r, mentat::AREA_BUILD)[0]->urgent);
    state.players[0].surplus_food = 1;
    DOCTEST_CHECK_FALSE(Has_Text_(All_Recommend_Texts_(Recommend_()), "Hydroponic Farm"));
    sol.producing[0] = ship_item;
    Food_(&state, 2, 7);
    // No food building left to build: the farmers (Sol I's grow food).
    sol.buildings[BUILDING_HYDROPONIC_FARM] = 1;
    state.planets[0].food_per_farmer = 2;
    POP::Set_Prof(&sol.pop[0], POP::PROF_WORKER);
    DOCTEST_CHECK(First_(Recommend_(), mentat::AREA_BUILD) == "Colony: the colony Sol I is 5 food short: put 1 more colonist on farms.");
    // The farm waits in the queue: the hungry do not (the author's save at turn 0). Fed, the queue is in order.
    sol.buildings[BUILDING_HYDROPONIC_FARM] = 0;
    sol.producing[1] = BUILDING_HYDROPONIC_FARM;
    DOCTEST_CHECK(First_(Recommend_(), mentat::AREA_BUILD) == "Colony: the colony Sol I is 5 food short: put 1 more colonist on farms.");
    Food_(&state, 7, 7);
    DOCTEST_CHECK_FALSE(Has_Text_(All_Recommend_Texts_(Recommend_()), "food short"));
    sol.producing[1] = COLONY_PRODUCTION_NONE;
    sol.buildings[BUILDING_HYDROPONIC_FARM] = 1;
    // Fed, the factory built: a research building where the research is at or above the colonies' average (6 and 2: 4).
    Food_(&state, 7, 7);
    sol.buildings[BUILDING_AUTOMATED_FACTORY] = 1;
    sol.producing[0] = COLONY_PRODUCTION_NONE;
    sol.production[ECON_RESEARCH] = 6;
    state.colonies[1].production[ECON_RESEARCH] = 2;
    Building_(&state, BUILDING_RESEARCH_LAB, 60, "Research Laboratory", true);
    r = Recommend_();
    DOCTEST_CHECK(First_(r, mentat::AREA_BUILD) == "Colony: Sol I: add Research Laboratory to the queue; about 6 turns.");
    DOCTEST_CHECK(First_Why_(r, mentat::AREA_BUILD) ==
        "Sol I makes 6 research against the colonies' average of 4: Research Laboratory (60 production) adds most where scientists already work.");
    // At 3 industry it takes 20 turns: worth it over Trade Goods (the author's game on turn 108), not over a building.
    const auto saved_industry = sol.production[ECON_INDUSTRY];
    sol.production[ECON_INDUSTRY] = static_cast<int16_t>(sol.maintenance[ECON_INDUSTRY] + 3);
    sol.producing[0] = COLONY_PRODUCTION_TRADE_GOODS;
    DOCTEST_CHECK(Has_Text_(First_(Recommend_(), mentat::AREA_BUILD), "Research Laboratory to the head of the queue (now Trade Goods); about 20 turns."));
    Building_(&state, BUILDING_SPACEPORT, 80, "Spaceport", true);
    sol.producing[0] = BUILDING_SPACEPORT;
    DOCTEST_CHECK_FALSE(Has_Text_(All_Recommend_Texts_(Recommend_()), "Research Laboratory"));
    TECHDATA::buildings[BUILDING_SPACEPORT].tech_app = 0;
    sol.producing[0] = COLONY_PRODUCTION_NONE;
    sol.production[ECON_INDUSTRY] = saved_industry;
    // Below the average (1 and 6: 3): none while the colony builds or houses, and for its own 5 points when it only trades
    // (the author's game on turn 161).
    sol.production[ECON_RESEARCH] = 1;
    state.colonies[1].production[ECON_RESEARCH] = 6;
    sol.producing[0] = COLONY_PRODUCTION_HOUSING;
    DOCTEST_CHECK_FALSE(Has_Text_(All_Recommend_Texts_(Recommend_()), "Research Laboratory"));
    sol.producing[0] = COLONY_PRODUCTION_NONE;
    state.players[0].research_produced = 7;
    r = Recommend_();
    DOCTEST_CHECK(First_(r, mentat::AREA_BUILD) == "Colony: Sol I: add Research Laboratory to the queue; about 6 turns.");
    DOCTEST_CHECK(First_Why_(r, mentat::AREA_BUILD) ==
        "Sol I only trades: Research Laboratory (60 production) makes 5 points of research a turn even without scientists; the empire makes 7 now.");
    sol.buildings[BUILDING_RESEARCH_LAB] = 1;
    // Growth: room for 6 more, then full.
    Building_(&state, BUILDING_CLONING_CENTER, 90, "Cloning Center", true);
    Building_(&state, BUILDING_BIOSPHERES, 70, "Biospheres", true);
    r = Recommend_();
    DOCTEST_CHECK(First_(r, mentat::AREA_BUILD) == "Colony: Sol I: add Cloning Center to the queue; about 9 turns.");
    DOCTEST_CHECK(First_Why_(r, mentat::AREA_BUILD) == "Sol I has room for 6 more colonists: Cloning Center (90 production) speeds up its growth.");
    sol.n_pops = 10;
    r = Recommend_();
    DOCTEST_CHECK(First_(r, mentat::AREA_BUILD) == "Colony: Sol I: add Biospheres to the queue; about 7 turns.");
    DOCTEST_CHECK(First_Why_(r, mentat::AREA_BUILD) == "Sol I is full (10 of 10 colonists): Biospheres (70 production) makes room for more.");
    // Income (a new game of 24.12.2026: the Armor Barracks were named and the Spaceport beside them was not): half of the 10 BC
    // of taxes less the upkeep; under 3 BC a turn it is not worth it. The science line takes it for a building of the economy.
    sol.buildings[BUILDING_BIOSPHERES] = 1;
    const auto spaceport = TECHDATA::buildings[BUILDING_SPACEPORT];
    TECHDATA::buildings[BUILDING_STOCK_EXCHANGE].tech_app = 0;  // its real application is one of the test's numbers
    Building_(&state, BUILDING_SPACEPORT, 80, "Spaceport", true);
    TECHDATA::buildings[BUILDING_SPACEPORT].maintenance = 1;
    DOCTEST_CHECK(mentat::Economy_Application(100 + BUILDING_SPACEPORT));
    r = Recommend_();
    DOCTEST_CHECK(First_(r, mentat::AREA_BUILD) == "Colony: Sol I: add Spaceport to the queue; about 8 turns.");
    DOCTEST_CHECK(First_Why_(r, mentat::AREA_BUILD) == "Spaceport (80 production) adds 4 BC a turn to the income of Sol I after its upkeep.");
    TECHDATA::buildings[BUILDING_SPACEPORT].maintenance = 3;
    DOCTEST_CHECK_FALSE(Has_Text_(All_Recommend_Texts_(Recommend_()), "Spaceport"));
    TECHDATA::buildings[BUILDING_SPACEPORT] = spaceport;
    // Nothing short and the queue empty: trade goods or a ship.
    r = Recommend_();
    DOCTEST_CHECK(First_(r, mentat::AREA_BUILD) ==
        "Colony: Sol I: the queue is empty and nothing is short there: build Trade Goods or a ship from the Ships line.");
    DOCTEST_CHECK(First_Why_(r, mentat::AREA_BUILD) == "A colony with an empty queue only trades: its 12 industry a turn builds nothing (Sol I).");
    // No industry after upkeep: nothing to build there.
    sol.maintenance[ECON_INDUSTRY] = 12;
    sol.producing[0] = COLONY_PRODUCTION_HOUSING;  // not empty
    DOCTEST_CHECK(First_(Recommend_(), mentat::AREA_BUILD) == "The build queues are in order: each colony builds what it needs, or first something as urgent (a ship counts as urgent).");
}

DOCTEST_TEST_CASE("recommend build: up to five colonies below detailed, all at detailed; food first") {
    s_scope scope;
    s_recommend_scope tables;
    test::s_game_state state;
    Setup_(&state);
    const char* names[7] = {"S0", "S1", "S2", "S3", "S4", "S5", "S6"};
    for (int c = 0; c < 7; ++c) {
        strcpy(state.stars[c].name, names[c]);
        state.stars[c].x = static_cast<int16_t>(100 + 50 * c);
        state.planets[c].star_index = static_cast<int16_t>(c);
        state.planets[c].colony_index = static_cast<int16_t>(c);
        state.planets[c].food_per_farmer = 2;
        state.stars[c].planet_index[0] = static_cast<int16_t>(c);
        for (int k = 1; k < 5; ++k) state.stars[c].planet_index[k] = -1;
        s_colony& colony = state.colonies[c];
        colony.owner = 0;
        colony.planet = static_cast<int16_t>(c);
        colony.n_pops = 1;
        POP::Set_Prof(&colony.pop[0], POP::PROF_WORKER);
        state.planets[c].size = 0;  // with climate 0 (25%): a limit of 1
        colony.production[ECON_INDUSTRY] = 5;
        for (int16_t& item : colony.producing) item = COLONY_PRODUCTION_NONE;
    }
    MOX::NUM_STARS = 7;
    MOX::planet_count = 7;
    MOX::NUM_COLONIES = 7;
    state.colonies[6].production[ECON_FOOD] = 0;
    state.colonies[6].maintenance[ECON_FOOD] = 3;  // the last colony starves
    const mentat::s_recommendations brief = Recommend_(mentat::DETAIL_BRIEF);
    DOCTEST_CHECK(Area_(brief, mentat::AREA_BUILD).size() == static_cast<size_t>(mentat::RECOMMEND_BUILD_LINES));
    DOCTEST_CHECK(First_(brief, mentat::AREA_BUILD) == "Colony: the colony S6 I is 3 food short: put 1 more colonist on farms.");
    DOCTEST_CHECK(Area_(Recommend_(mentat::DETAIL_MEDIUM), mentat::AREA_BUILD).size() == static_cast<size_t>(mentat::RECOMMEND_BUILD_LINES));
    DOCTEST_CHECK(Area_(Recommend_(mentat::DETAIL_DETAILED), mentat::AREA_BUILD).size() == 7);
    DOCTEST_CHECK(Area_(brief, mentat::AREA_SHIPS).size() == 1);  // the other areas keep one line
}

DOCTEST_TEST_CASE("recommend ships: the best design for its price at war, settling ships for free worlds, a scout") {
    s_scope scope;
    s_recommend_scope tables;
    s_weapon_scope weapons;
    s_hull_scope hulls;
    test::s_game_state state;
    Setup_(&state);
    s_player& me = state.players[0];
    me.ship_range = 3;
    me.ship_speed = 1;
    s_colony& sol = state.colonies[0];
    sol.production[ECON_INDUSTRY] = 20;
    sol.buildings[BUILDING_STAR_BASE] = 1;  // large hulls
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_HOUSING;
    // A frigate: attack 10, hits 10, 40 production; a cruiser: attack 40, hits 40, 200 production (more power for its price).
    Design_(&state, 0, "Frigate", 0, 1, 40);
    Design_(&state, 1, "Cruiser", 2, 4, 200);
    DOCTEST_CHECK(First_(Recommend_(), mentat::AREA_SHIPS) == "No new ships are needed now.");
    War_(&state, 0, 1);
    mentat::s_recommendations r = Recommend_();
    DOCTEST_CHECK(First_(r, mentat::AREA_SHIPS) == "Colony: build Cruiser in the colony Sol I (200 production).");
    DOCTEST_CHECK(First_Why_(r, mentat::AREA_SHIPS) ==
        "You are at war with Bbbb. Of your designs Cruiser gives the most fighting power for its price: attack 40, hits 40, 200 production.");
    // Over the command points each one costs 10 BC a turn (the author's game on turns 122-130): no warship the treasury cannot
    // carry, unless the enemy is at the colonies; a Star Base when a colony brings one out soon.
    me.command_points = 5;
    me.command_points_used = 6;
    me.surplus_bc = 9;
    DOCTEST_CHECK_FALSE(mentat::Fleet_Affordable(0, 0, false));
    DOCTEST_CHECK(Has_Text_(All_Recommend_Texts_(Recommend_()), "The fleet uses 6 of 5 command points; each one over costs 10 BC a turn, and the treasury changes by 9 a turn"));
    DOCTEST_CHECK_FALSE(Has_Text_(All_Recommend_Texts_(Recommend_()), "build Frigate"));
    me.surplus_bc = 10;  // the frigate's one point, not the cruiser's
    DOCTEST_CHECK(mentat::Fleet_Affordable(0, 0, false));
    {
        // Trade goods are part of that income, and the colony would build the ship instead (the author's game on turn 212).
        const int16_t housing = sol.producing[0];
        sol.producing[0] = COLONY_PRODUCTION_TRADE_GOODS;
        const int32_t trade = mentat::Builder_Trade(0);
        DOCTEST_CHECK(trade > 0);
        DOCTEST_CHECK_FALSE(mentat::Fleet_Affordable(0, 0, false));
        DOCTEST_CHECK(mentat::Fleet_Affordable(0, 0, true));  // in a queue already: the trade is gone from the income
        const std::string all = All_Recommend_Texts_(Recommend_());
        DOCTEST_CHECK_FALSE(Has_Text_(all, "build Frigate"));
        DOCTEST_CHECK(Has_Text_(all, "is Trade Goods of a colony that would have to build the ship"));
        me.surplus_bc = static_cast<int16_t>(10 + trade);
        DOCTEST_CHECK(mentat::Fleet_Affordable(0, 0, false));
        me.surplus_bc = 10;
        sol.producing[0] = housing;
    }
    DOCTEST_CHECK(First_(Recommend_(), mentat::AREA_SHIPS) == "Colony: build Frigate in the colony Sol I (40 production).");
    me.surplus_bc = 0;
    Building_(&state, BUILDING_STAR_BASE, 100, "Star Base", true);
    sol.buildings[BUILDING_STAR_BASE] = 0;
    r = Recommend_();
    DOCTEST_CHECK(First_(r, mentat::AREA_SHIPS) == "Colony: the colony Sol I: build Star Base (100 production), it adds 1 command point.");
    DOCTEST_CHECK(First_Why_(r, mentat::AREA_SHIPS) == "The fleet uses 6 of 5 command points; each one over costs 10 BC a turn, 10 BC now. The new points cut that payment.");
    // Not in place of the trade the treasury lives on (turn 146).
    const int16_t head_before = sol.producing[0];
    sol.producing[0] = COLONY_PRODUCTION_TRADE_GOODS;
    me.bc = 10;
    DOCTEST_CHECK_FALSE(Has_Text_(All_Recommend_Texts_(Recommend_()), "build Star Base"));
    me.bc = 500;
    DOCTEST_CHECK(Has_Text_(All_Recommend_Texts_(Recommend_()), "build Star Base"));
    // On its way already, and it covers the points: nothing more (the first automatic games advised it again every turn).
    sol.producing[0] = BUILDING_STAR_BASE;
    DOCTEST_CHECK_FALSE(Has_Text_(All_Recommend_Texts_(Recommend_()), "build Star Base"));
    sol.producing[0] = head_before;
    sol.buildings[BUILDING_STAR_BASE] = 1;
    me.command_points = 20;
    me.command_points_used = 0;
    me.surplus_bc = 20;
    // The cruiser would take 50 turns: the frigate in 10 goes first (the author's game on turn 101), and the reason says so.
    sol.production[ECON_INDUSTRY] = static_cast<int16_t>(sol.maintenance[ECON_INDUSTRY] + 4);
    r = Recommend_();
    DOCTEST_CHECK(First_(r, mentat::AREA_SHIPS) == "Colony: build Frigate in the colony Sol I (40 production).");
    DOCTEST_CHECK(Has_Text_(First_Why_(r, mentat::AREA_SHIPS), "Of your designs that come out within 40 turns Frigate gives the most"));
    sol.production[ECON_INDUSTRY] = 20;
    // A warship made for the queue: the advice is being followed, and at war its last part is worth buying.
    const auto ships_before = MOX::NUM_SHIPS;
    const int lancer = ships_before;
    Armed_Ship_(&state, lancer, 0, 0, 100, 100);
    state.ships[lancer].status = 6;
    state.ships[lancer].d.cost = 60;
    strcpy(state.ships[lancer].d.name, "Lancer");
    const int16_t first_item = sol.producing[0];
    sol.producing[0] = COLBLDG::Colony_Production_From_Ship_Index(static_cast<int16_t>(lancer));
    DOCTEST_CHECK(First_(Recommend_(), mentat::AREA_SHIPS) == "A warship is being built already: Lancer in the colony Sol I.");
    const auto saved_bc = me.bc;
    me.bc = 1000;
    sol.production_spent = 30;
    DOCTEST_CHECK(mentat::Best_Buy(0).colony == 0);
    state.players[0].treaty[1] = 3;  // no war: a warship is no key item
    DOCTEST_CHECK(mentat::Best_Buy(0).colony == -1);
    state.players[0].treaty[1] = 4;
    sol.production_spent = 0;
    me.bc = saved_bc;
    sol.producing[0] = first_item;
    MOX::NUM_SHIPS = ships_before;
    sol.buildings[BUILDING_STAR_BASE] = 0;  // the cruiser cannot be built here: the frigate
    DOCTEST_CHECK(First_(Recommend_(), mentat::AREA_SHIPS) == "Colony: build Frigate in the colony Sol I (40 production).");
    state.players[0].treaty[1] = 3;
    state.players[1].treaty[0] = 3;
    // A free planet and an outpost site in reach (visited star, range): a colony ship, an outpost ship.
    state.stars[0].visited = 1;
    state.planets[1].star_index = 0;
    state.planets[1].colony_index = -1;
    state.planets[1].planet_type = PLANET_TYPE_PLANET;
    state.planets[2].star_index = 0;
    state.planets[2].colony_index = -1;
    state.planets[2].planet_type = PLANET_TYPE_ASTEROID;
    MOX::planet_count = 3;
    me.tech_applications[TECH_APP_COLONY_SHIP] = TECH_RESEARCH_STATUS_RESEARCHED;
    me.tech_applications[TECH_APP_OUTPOST_SHIP] = TECH_RESEARCH_STATUS_RESEARCHED;
    const std::string colony_cost = std::to_string(COLCALC::Colony_Product_Cost(&sol, COLONY_PRODUCTION_COLONY_SHIP));
    const std::string outpost_cost = std::to_string(COLCALC::Colony_Product_Cost(&sol, COLONY_PRODUCTION_OUTPOST_SHIP));
    r = Recommend_();
    DOCTEST_REQUIRE(Area_(r, mentat::AREA_SHIPS).size() == 2);
    DOCTEST_CHECK(First_(r, mentat::AREA_SHIPS) == "Colony: build a colony ship in the colony Sol I (" + colony_cost + " production).");
    DOCTEST_CHECK(First_Why_(r, mentat::AREA_SHIPS) == "Free planets in reach: 1; colony ships of yours out or in a queue: 0. Every colony adds production and votes.");
    DOCTEST_CHECK(mentat::Utf8(Area_(r, mentat::AREA_SHIPS)[1]->text) == "Colony: build an outpost ship in the colony Sol I (" + outpost_cost + " production).");
    // A builder that needs more than 40 turns (the author's game on turn 10: 500 production at 1 a turn): how long, and
    // industry first; the reason stays. The cheap outpost ship is still a step.
    const int32_t colony_ship_cost = COLCALC::Colony_Product_Cost(&sol, COLONY_PRODUCTION_COLONY_SHIP);
    const int32_t outpost_ship_cost = COLCALC::Colony_Product_Cost(&sol, COLONY_PRODUCTION_OUTPOST_SHIP);
    DOCTEST_REQUIRE(colony_ship_cost > 2 * outpost_ship_cost);
    sol.production[ECON_INDUSTRY] = static_cast<int16_t>((outpost_ship_cost + 39) / 40);  // the outpost ship in 40 turns at most
    const int32_t slow_turns = (colony_ship_cost + sol.production[ECON_INDUSTRY] - 1) / sol.production[ECON_INDUSTRY];
    DOCTEST_REQUIRE(slow_turns > 40);
    r = Recommend_();
    // The ship that can be built first: the brief list shows one line an area (the author's game on turn 11).
    DOCTEST_REQUIRE(Area_(r, mentat::AREA_SHIPS).size() == 2);
    DOCTEST_CHECK(First_(r, mentat::AREA_SHIPS) == "Colony: build an outpost ship in the colony Sol I (" + outpost_cost + " production).");
    DOCTEST_CHECK(mentat::Utf8(Area_(r, mentat::AREA_SHIPS)[1]->text) == "Colony: building a colony ship in the colony Sol I would take " +
                                                                          std::to_string(slow_turns) + " turns (" + colony_cost +
                                                                          " production): raise the colonies' industry first.");
    DOCTEST_CHECK(mentat::Utf8(Area_(r, mentat::AREA_SHIPS)[1]->why) == "Free planets in reach: 1; colony ships of yours out or in a queue: 0. Every colony adds production and votes.");
    DOCTEST_CHECK(Has_Text_(First_(Recommend_(mentat::DETAIL_BRIEF), mentat::AREA_SHIPS), "build an outpost ship"));
    // The builder's queue counts: behind a Spaceport of its own cost the outpost ship comes out after about twice the turns
    // (the author's game on turn 13: a second outpost ship advised at a colony 33 turns into the first).
    {
        int16_t saved_queue[sizeof(sol.producing) / sizeof(sol.producing[0])];
        std::memcpy(saved_queue, sol.producing, sizeof(saved_queue));
        const auto saved_spent = sol.production_spent;
        for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_NONE;
        Building_(&state, BUILDING_SPACEPORT, outpost_ship_cost, "Spaceport", true);
        sol.producing[0] = BUILDING_SPACEPORT;
        sol.production_spent = 10;
        const int32_t net = sol.production[ECON_INDUSTRY] - sol.maintenance[ECON_INDUSTRY];
        const int32_t ready = (2 * outpost_ship_cost - 10 + net - 1) / net;
        DOCTEST_REQUIRE(ready > mentat::SHIP_TURNS);
        r = Recommend_();
        DOCTEST_CHECK(Has_Text_(All_Recommend_Texts_(r), ("Colony: an outpost ship in the colony Sol I would be ready only in " +
                                                          std::to_string(ready) + " turns: its queue holds " +
                                                          std::to_string(outpost_ship_cost - 10) +
                                                          " production before it. Raise the colonies' industry first.").c_str()));
        DOCTEST_CHECK_FALSE(Has_Text_(All_Recommend_Texts_(r), "build an outpost ship"));
        std::memcpy(sol.producing, saved_queue, sizeof(saved_queue));
        sol.production_spent = saved_spent;
    }
    sol.production[ECON_INDUSTRY] = 20;
    // A colony ship queued, an outpost ship in orbit: neither again (the waiting ship has its own line).
    sol.producing[2] = COLONY_PRODUCTION_COLONY_SHIP;
    Ship_(&state, 0, 0, 0, 100, 100);
    state.ships[0].d.ship_type = SHIP_TYPE_OUTPOST;
    r = Recommend_();
    DOCTEST_CHECK_FALSE(Has_Text_(All_Recommend_Texts_(r), "build a colony ship"));
    DOCTEST_CHECK_FALSE(Has_Text_(All_Recommend_Texts_(r), "build an outpost ship"));
    DOCTEST_CHECK(Has_Text_(First_(r, mentat::AREA_SHIPS), "1 settling ship waits in orbit"));
    // A second free planet: one colony ship queued no longer covers both (the playtest of 07.12.2026); a second queued does.
    state.planets[3].star_index = 0;
    state.planets[3].colony_index = -1;
    state.planets[3].planet_type = PLANET_TYPE_PLANET;
    MOX::planet_count = 4;
    r = Recommend_();
    DOCTEST_CHECK(Has_Text_(All_Recommend_Texts_(r), ("Colony: build a colony ship in the colony Sol I (" + colony_cost + " production).").c_str()));
    DOCTEST_CHECK(Has_Text_(All_Recommend_Texts_(r), "Free planets in reach: 2; colony ships of yours out or in a queue: 1."));
    DOCTEST_CHECK_FALSE(Has_Text_(All_Recommend_Texts_(r), "build an outpost ship"));
    sol.producing[4] = COLONY_PRODUCTION_COLONY_SHIP;
    DOCTEST_CHECK_FALSE(Has_Text_(All_Recommend_Texts_(Recommend_()), "build a colony ship"));
    // As the game queues it: the ship made at queueing (status 6), its index in the slot (the author's game on turn 12:
    // an outpost ship queued, "in a queue: 0"). It does not wait in orbit, and names itself at a queue's head.
    Ship_(&state, 1, 0, 0, 100, 100);  // slot 1: a higher one would raise NUM_SHIPS over empty slots
    state.ships[1].status = 6;
    state.ships[1].d.ship_type = SHIP_TYPE_COLONY;
    sol.producing[4] = COLBLDG::Colony_Production_From_Ship_Index(1);
    r = Recommend_();
    DOCTEST_CHECK_FALSE(Has_Text_(All_Recommend_Texts_(r), "build a colony ship"));
    DOCTEST_CHECK(Has_Text_(First_(r, mentat::AREA_SHIPS), "1 settling ship waits in orbit"));
    state.ships[1].status = 5;
    sol.producing[4] = COLONY_PRODUCTION_HOUSING;
    MOX::planet_count = 3;
    // Two of three stars not explored, no unarmed ship out: the cheapest unarmed design.
    state.stars[1].x = 400;
    state.stars[2].x = 800;
    MOX::NUM_STARS = 3;
    Design_(&state, 2, "Scout", 0, 0, 15);
    Design_(&state, 3, "Big Scout", 2, 0, 30);
    r = Recommend_();
    DOCTEST_CHECK(Has_Text_(All_Recommend_Texts_(r), "Colony: build Scout in the colony Sol I (15 production) and send it exploring."));
    DOCTEST_CHECK(Has_Text_(All_Recommend_Texts_(r), "1 of 3 stars explored, and no unarmed ship of yours is out scouting."));
    Ship_(&state, 1, 0, 0, 100, 100);  // an unarmed ship out
    DOCTEST_CHECK_FALSE(Has_Text_(All_Recommend_Texts_(Recommend_()), "send it exploring"));
    state.ships[1].owner = 1;
    sol.producing[3] = COLBLDG::Colony_Production_From_Ship_Design_Index(3);  // a scout in a queue
    DOCTEST_CHECK_FALSE(Has_Text_(All_Recommend_Texts_(Recommend_()), "send it exploring"));
    sol.producing[3] = COLONY_PRODUCTION_HOUSING;
    DOCTEST_CHECK(Has_Text_(All_Recommend_Texts_(Recommend_()), "send it exploring"));
    // As the game queues it: an unarmed ship made at queueing (status 6), its index in the slot.
    Ship_(&state, 2, 0, 0, 100, 100);
    state.ships[2].status = 6;
    sol.producing[3] = COLBLDG::Colony_Production_From_Ship_Index(2);
    DOCTEST_CHECK_FALSE(Has_Text_(All_Recommend_Texts_(Recommend_()), "send it exploring"));
}

DOCTEST_TEST_CASE("recommend ships: a colony ship too slow - a Colony Base for a planet of the system, an outpost ship for another") {
    // The author's game on turn 57: both colonies on trade goods since turn 43, the colony ship 500 production in 84 turns,
    // free planets at Nazin, Galos and Zaurak, and nothing advised. The author's decision of 17.12.2026: a Colony Base for
    // the free planet of a settled colony's system, an outpost ship for one of another system, the one that opens
    // unexplored stars first.
    s_scope scope;
    s_recommend_scope tables;
    s_weapon_scope weapons;
    test::s_game_state state;
    Setup_(&state);
    s_player& me = state.players[0];
    me.ship_range = 3;  // 90 map units of normal range (SHIPMOVE: 30 a parsec), 135 of reach
    me.ship_speed = 1;
    me.tech_applications[TECH_APP_COLONY_SHIP] = TECH_RESEARCH_STATUS_RESEARCHED;
    me.tech_applications[TECH_APP_OUTPOST_SHIP] = TECH_RESEARCH_STATUS_RESEARCHED;
    Building_(&state, BUILDING_COLONY_BASE, 200, "Colony Base", true);
    s_colony& sol = state.colonies[0];
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_NONE;
    sol.producing[0] = COLONY_PRODUCTION_TRADE_GOODS;
    sol.production[ECON_INDUSTRY] = 6;
    // Sol: the colony on planet 0 and the free planet 1. Zaurak, 2 parsecs east: the free planet 2. Star 2, 80 map units
    // further east: not explored, out of the ships' range from Sol, in range from Zaurak.
    strcpy(state.stars[1].name, "Zaurak");
    state.stars[0].visited = 1;
    state.stars[0].has_colony = 1;  // player 0's bit: the range is measured from Sol
    state.stars[1].x = 160;
    state.stars[1].y = 100;
    state.stars[1].visited = 1;
    state.stars[2].x = 240;
    state.stars[2].y = 100;
    MOX::NUM_STARS = 3;
    for (int s = 0; s < 3; ++s) {
        for (int i = 0; i < 5; ++i) state.stars[s].planet_index[i] = -1;
        state.stars[s].wormhole_star_id = -1;  // the fixture's 0 would be a wormhole to Sol: every star in range
    }
    state.stars[0].planet_index[0] = 0;
    state.stars[0].planet_index[1] = 1;
    state.stars[1].planet_index[0] = 2;
    state.planets[0].planet_type = PLANET_TYPE_PLANET;
    for (int p = 1; p < 3; ++p) {
        state.planets[p].star_index = static_cast<int16_t>(p == 1 ? 0 : 1);
        state.planets[p].colony_index = -1;
        state.planets[p].planet_type = PLANET_TYPE_PLANET;
    }
    MOX::planet_count = 3;
    const int32_t ship_cost = COLCALC::Colony_Product_Cost(&sol, COLONY_PRODUCTION_COLONY_SHIP);
    const int32_t outpost_cost = COLCALC::Colony_Product_Cost(&sol, COLONY_PRODUCTION_OUTPOST_SHIP);
    const int32_t base_cost = COLCALC::Colony_Product_Cost(&sol, BUILDING_COLONY_BASE);
    const int32_t ship_turns = (ship_cost + 5) / 6;
    const int32_t base_turns = (base_cost + 5) / 6;
    DOCTEST_REQUIRE(ship_turns > mentat::SHIP_TURNS);
    DOCTEST_REQUIRE(base_turns <= mentat::SHIP_TURNS);
    DOCTEST_REQUIRE((outpost_cost + 5) / 6 <= mentat::SHIP_TURNS);
    DOCTEST_REQUIRE((base_cost + outpost_cost + 5) / 6 > mentat::SHIP_TURNS);
    mentat::s_recommendations r = Recommend_();
    std::vector<const mentat::s_recommendation*> ships = Area_(r, mentat::AREA_SHIPS);
    DOCTEST_REQUIRE(ships.size() == 2);
    DOCTEST_CHECK(mentat::Utf8(ships[0]->text) == "Colony: build Colony Base in the colony Sol I (" + std::to_string(base_cost) +
                                                     " production) for the free planet " + mentat::Planet_Name(1) + " of its system.");
    DOCTEST_CHECK(mentat::Utf8(ships[0]->why) == "A colony ship would take " + std::to_string(ship_turns) +
                                                    " turns; Colony Base settles a free planet of its own system in " +
                                                    std::to_string(base_turns) + " turns.");
    DOCTEST_CHECK(mentat::Utf8(ships[1]->text) == "Colony: build an outpost ship in the colony Sol I (" + std::to_string(outpost_cost) +
                                                     " production) for the free planet " + mentat::Planet_Name(2) +
                                                     ": an outpost there brings 1 unexplored star within your ships' range.");
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(ships[1]->why), "a colony ship can bring colonists to your own outpost later."));
    DOCTEST_CHECK_FALSE(Has_Text_(All_Recommend_Texts_(r), "build a colony ship"));
    DOCTEST_CHECK_FALSE(Has_Text_(All_Recommend_Texts_(r), "raise the colonies' industry first"));
    // An outpost ship already queued takes the best planet: the line names the next one (the author's game on turns 59-61:
    // with the outpost ship queued at Nazin III the line named Galos I again). Zaurak II as good as Zaurak I.
    {
        state.planets[4].star_index = 1;
        state.planets[4].colony_index = -1;
        state.planets[4].planet_type = PLANET_TYPE_PLANET;
        state.stars[1].planet_index[1] = 4;
        MOX::planet_count = 5;
        sol.producing[1] = COLONY_PRODUCTION_OUTPOST_SHIP;
        r = Recommend_();
        DOCTEST_CHECK(Has_Text_(All_Recommend_Texts_(r), ("for the free planet " + mentat::Planet_Name(4) + ":").c_str()));
        DOCTEST_CHECK_FALSE(Has_Text_(All_Recommend_Texts_(r), ("for the free planet " + mentat::Planet_Name(2) + ":").c_str()));
        sol.producing[1] = COLONY_PRODUCTION_NONE;
        state.stars[1].planet_index[1] = -1;
        MOX::planet_count = 3;
    }
    // The base queued takes the planet of Sol: no second base; the outpost ship now waits behind the base in the queue.
    sol.producing[0] = BUILDING_COLONY_BASE;
    r = Recommend_();
    DOCTEST_CHECK_FALSE(Has_Text_(All_Recommend_Texts_(r), "build Colony Base"));
    DOCTEST_CHECK(Has_Text_(All_Recommend_Texts_(r), ("Colony: an outpost ship in the colony Sol I would be ready only in " +
                                                      std::to_string((base_cost + outpost_cost + 5) / 6) + " turns").c_str()));
    DOCTEST_CHECK_FALSE(Has_Text_(All_Recommend_Texts_(r), "build a colony ship"));
    // A second colony with an empty queue brings the outpost ship out first and builds it, though Sol I has more industry
    // (the author's game on turn 58: Nazin I had the base ahead, Nazin III only trade goods).
    {
        s_colony& second = state.colonies[1];
        second.owner = 0;
        second.planet = 3;
        second.n_pops = 1;
        second.production[ECON_INDUSTRY] = 5;
        for (int16_t& item : second.producing) item = COLONY_PRODUCTION_NONE;
        state.planets[3].star_index = 0;
        state.planets[3].colony_index = 1;
        state.planets[3].planet_type = PLANET_TYPE_PLANET;
        state.stars[0].planet_index[2] = 3;
        MOX::planet_count = 4;
        MOX::NUM_COLONIES = 2;
        DOCTEST_REQUIRE((COLCALC::Colony_Product_Cost(&second, COLONY_PRODUCTION_OUTPOST_SHIP) + 4) / 5 < (base_cost + outpost_cost + 5) / 6);
        r = Recommend_();
        DOCTEST_CHECK(Has_Text_(All_Recommend_Texts_(r), ("Colony: build an outpost ship in the colony " + mentat::Planet_Name(3) + " (").c_str()));
        DOCTEST_CHECK_FALSE(Has_Text_(All_Recommend_Texts_(r), "would be ready only in"));
        MOX::NUM_COLONIES = 1;
        MOX::planet_count = 3;
        state.stars[0].planet_index[2] = -1;
        state.planets[3].colony_index = -1;
    }
    // Queued behind trade goods (the build list adds after them; the author's game on turn 57): the base is never built
    // until they go, and the build line says so first.
    sol.producing[0] = COLONY_PRODUCTION_TRADE_GOODS;
    sol.producing[1] = BUILDING_COLONY_BASE;
    r = Recommend_();
    DOCTEST_CHECK(First_(r, mentat::AREA_BUILD) == "Colony: the queue of the colony Sol I starts with Trade Goods, which takes all "
                                                   "production, and Colony Base waits behind it: press CHANGE and, on leaving "
                                                   "the build list, answer YES to the question about removing it.");
    DOCTEST_CHECK(First_Why_(r, mentat::AREA_BUILD) == "Trade Goods never finishes: while it heads the queue, nothing behind it is built.");
    {
        // The treasury lives on them: they stay (the first automatic games: "trade goods to the head" and "take them out" in one
        // list, turn after turn).
        s_player& me = state.players[0];
        const int16_t income = me.surplus_bc;
        const int32_t bc = me.bc;
        me.surplus_bc = -5;
        me.bc = 20;
        DOCTEST_CHECK_FALSE(Has_Text_(All_Recommend_Texts_(Recommend_()), "press CHANGE"));
        me.surplus_bc = income;
        me.bc = bc;
    }
    sol.producing[0] = BUILDING_COLONY_BASE;
    sol.producing[1] = COLONY_PRODUCTION_NONE;
    DOCTEST_CHECK_FALSE(Has_Text_(All_Recommend_Texts_(Recommend_()), "press CHANGE"));
    // Nearly paid, the base is worth buying (a key item), the reserve kept.
    sol.production_spent = static_cast<int16_t>(base_cost - 10);
    const int32_t price = COLCALC::Colony_Cost_To_Buy_Given_Product(&sol, BUILDING_COLONY_BASE, sol.production_spent);
    DOCTEST_REQUIRE(price > 0);
    DOCTEST_REQUIRE(price <= 150);
    DOCTEST_CHECK(mentat::Best_Buy(0).colony == 0);
    state.stars[0].blockaded = 1;  // under a blockade nothing can be bought
    DOCTEST_CHECK(mentat::Best_Buy(0).colony < 0);
    state.stars[0].blockaded = 0;
    sol.production_spent = 0;
    // The base built and waiting still takes the planet.
    sol.producing[0] = COLONY_PRODUCTION_TRADE_GOODS;
    sol.buildings[BUILDING_COLONY_BASE] = 1;
    DOCTEST_CHECK(mentat::Planets_Covered(0, 0) == 1);
    sol.buildings[BUILDING_COLONY_BASE] = 0;
    // Star 2 explored: nothing to open, the nearest free planet out of the base's system.
    state.stars[2].visited = 1;
    r = Recommend_();
    DOCTEST_CHECK(Has_Text_(All_Recommend_Texts_(r), ("(" + std::to_string(outpost_cost) + " production) for the free planet " +
                                                      mentat::Planet_Name(2) + ".").c_str()));
    // A colony ship it builds within SHIP_TURNS: the base first, it comes out sooner (the author's game on turn 166), the
    // colony ship for the other planet; no outpost ship for a planet. The advice list names the base too.
    sol.production[ECON_INDUSTRY] = 60;
    r = Recommend_();
    ships = Area_(r, mentat::AREA_SHIPS);
    DOCTEST_REQUIRE(ships.size() == 2);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(ships[0]->text), "build Colony Base in the colony Sol I"));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(ships[1]->text), "build a colony ship in the colony Sol I"));
    {
        const mentat::s_base_site site = mentat::Colony_Base_Site(0);
        DOCTEST_CHECK(site.colony == 0);
        DOCTEST_CHECK(site.planet == 1);
        DOCTEST_CHECK(site.turns == (base_cost + 59) / 60);
    }
    // Over the command points at peace: the Star Base after the settling.
    {
        test::s_saved_value<uint16_t> star_base_app{TECHDATA::buildings[BUILDING_STAR_BASE].tech_app};
        Building_(&state, BUILDING_STAR_BASE, 100, "Star Base", true);
        me.command_points = 5;
        me.command_points_used = 6;
        r = Recommend_();
        ships = Area_(r, mentat::AREA_SHIPS);
        DOCTEST_CHECK(Has_Text_(mentat::Utf8(ships[0]->text), "build Colony Base in the colony Sol I"));
        DOCTEST_CHECK(Has_Text_(All_Recommend_Texts_(r), "build Star Base"));
        me.command_points_used = 0;
    }
    // No base left to build (one waits): the colony ship alone.
    sol.buildings[BUILDING_COLONY_BASE] = 1;
    r = Recommend_();
    DOCTEST_CHECK(Has_Text_(All_Recommend_Texts_(r), "build a colony ship in the colony Sol I"));
    DOCTEST_CHECK_FALSE(Has_Text_(All_Recommend_Texts_(r), "build Colony Base"));
    sol.buildings[BUILDING_COLONY_BASE] = 0;
    sol.production[ECON_INDUSTRY] = 6;
    state.stars[2].visited = 0;
    // An outpost ship idle at Sol with no outpost site in reach: it takes the free planet that opens a star.
    Ship_(&state, 0, 0, 0, 100, 100);
    state.ships[0].d.ship_type = SHIP_TYPE_OUTPOST;
    DOCTEST_CHECK(Line_Of_(Economy_(2, 0), mentat::ADVICE_ECON_EXPAND) ==
        "Fleet: 1 settling ship waits in orbit: send the settlers to the free worlds in reach; an outpost on " + mentat::Planet_Name(2) +
        " brings 1 unexplored star within your ships' range.");
    // Nothing to open: the nearest free planet out of the systems where a Colony Base can be built (the base takes its own
    // system's planet; the author's game on turn 67: the outpost ship bought for Galos I was sent to the base's planet).
    state.stars[2].visited = 1;
    DOCTEST_CHECK(Has_Text_(Line_Of_(Economy_(2, 0), mentat::ADVICE_ECON_EXPAND), mentat::Planet_Name(2).c_str()));
    DOCTEST_CHECK_FALSE(Has_Text_(Line_Of_(Economy_(2, 0), mentat::ADVICE_ECON_EXPAND), "BUILD OUTPOST"));
    // No base possible at Sol (one built): the free planet of its own system, settled from the fleet window.
    sol.buildings[BUILDING_COLONY_BASE] = 1;
    DOCTEST_CHECK(Has_Text_(Line_Of_(Economy_(2, 0), mentat::ADVICE_ECON_EXPAND), "select the fleet at Sol and press BUILD OUTPOST."));
    sol.buildings[BUILDING_COLONY_BASE] = 0;
    // The outpost ship counts as taking a planet beyond the outpost sites.
    DOCTEST_CHECK(mentat::Planets_Covered(0, 0) == 1);
    DOCTEST_CHECK(mentat::Planets_Covered(0, 1) == 0);
}

DOCTEST_TEST_CASE("beasts: harvesters at a colony star - the advice with the numbers, the base, the estimate only at the detailed level") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    Empty_Ship_Slots_(&state);
    strcpy(state.stars[1].name, "Zeta");
    MOX::NUM_STARS = 2;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_HARVESTERS));  // no records: nothing
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_RESCUE));
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_SWARM_BACK));
    Put_Beast_(beasts::KIND_HARVESTERS, -1, 1, -1, 0, 6, MOX::stardate, 0);  // at a star without a colony of the human
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_HARVESTERS));
    beasts::Clear();
    Put_Beast_(beasts::KIND_HARVESTERS, -1, 0, -1, 0, 6, MOX::stardate - 4, 0);
    std::vector<mentat::s_advice> advice = Advice_();
    const mentat::s_advice* line = Find_(advice, mentat::ADVICE_HARVESTERS);
    DOCTEST_REQUIRE(line != nullptr);
    DOCTEST_CHECK(line->urgency == 0);
    DOCTEST_CHECK_FALSE(line->estimate);
    DOCTEST_CHECK(mentat::Utf8(line->text) == "Fleet: bring ships to Sol: harvesters take 25 BC there every 3 turns.");
    // No ship there: no estimate of turns; none of the human's points; no base.
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(line->why), "yours there: 0"));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(line->why), "gets 80 BC"));
    DOCTEST_CHECK_FALSE(Has_Text_(mentat::Utf8(line->why), "base"));
    DOCTEST_CHECK_FALSE(Has_Text_(mentat::Utf8(line->why), "estimate"));
    // With events beasts off the records say nothing (mentat.md 11.3).
    beasts::enabled = false;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_HARVESTERS));
    beasts::enabled = true;
    // A base: the why names it, with the delay and its price.
    Put_Beast_(beasts::KIND_BASE, -1, 1, -1, 0, 10, MOX::stardate, 0);
    advice = Advice_();
    DOCTEST_REQUIRE(Find_(advice, mentat::ADVICE_HARVESTERS) != nullptr);
    const std::string base_why = mentat::Utf8(Find_(advice, mentat::ADVICE_HARVESTERS)->why);
    DOCTEST_CHECK(Has_Text_(base_why, "While their base at Zeta stands, a stronger swarm appears 5 turns after each one destroyed"));
    DOCTEST_CHECK(Has_Text_(base_why, "worth 120 BC"));
    // Ships there (the human's size 1, another empire's size 4: the rule counts every ship): the estimate, detailed only.
    Ship_(&state, 0, 0, 0, 100, 100);
    Ship_(&state, 1, 1, 0, 100, 100);
    state.ships[1].d.size = 3;
    const std::string why = mentat::Utf8(Find_(Advice_(), mentat::ADVICE_HARVESTERS)->why);
    DOCTEST_CHECK(Has_Text_(why, "yours there: 1"));
    DOCTEST_CHECK(Has_Text_(why, "The mentat's estimate: ship points at the star 5, the harvesters last 2 turns; the next raid is in 3 turns."));
    DOCTEST_CHECK_FALSE(Has_Text_(mentat::Utf8(Find_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_HARVESTERS)->why), "estimate"));
    // The next raid: a record that has just started waits a whole period; age 3 strips in this turn's processing.
    beasts::State()->record[0].started = MOX::stardate;
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Find_(Advice_(), mentat::ADVICE_HARVESTERS)->why), "the next raid is in 4 turns"));
    beasts::State()->record[0].started = MOX::stardate - 3;
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Find_(Advice_(), mentat::ADVICE_HARVESTERS)->why), "the next raid is in 1 turn."));
    const std::string all = Advice_Texts_(Advice_());
    DOCTEST_CHECK_FALSE(Has_Text_(all, "{"));
    DOCTEST_CHECK_FALSE(Has_Text_(all, "mentat."));
}

DOCTEST_TEST_CASE("beasts: a swallowed ship - the alert every turn, the advice with the turns left") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    strcpy(state.stars[1].name, "Zeta");
    MOX::NUM_STARS = 2;
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_BEASTS));
    Put_Beast_(beasts::KIND_AMBUSH, 2, 1, 0, 1, 3, MOX::stardate, MOX::stardate + 30);    // another empire's ship
    Put_Beast_(beasts::KIND_AMBUSH, -1, 1, -1, 0, 0, MOX::stardate, MOX::stardate + 30);  // a predator that holds nothing
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_BEASTS));
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_RESCUE));
    beasts::Clear();
    Put_Beast_(beasts::KIND_AMBUSH, 0, 1, 0, 1, 2, MOX::stardate, MOX::stardate + 30);
    mentat::s_alert alert;
    DOCTEST_REQUIRE(Stands_(mentat::ALERT_BEASTS, &alert));
    DOCTEST_CHECK(mentat::Utf8(alert.text) == "A predator at Zeta has swallowed a ship of yours: 2 turns left to save it.");
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(alert.why), "Time to save it: 3 turns, left: 2."));
    const std::vector<mentat::s_advice> advice = Advice_();
    const mentat::s_advice* rescue = Find_(advice, mentat::ADVICE_RESCUE);
    DOCTEST_REQUIRE(rescue != nullptr);
    DOCTEST_CHECK(rescue->urgency == 0);
    DOCTEST_CHECK(mentat::Utf8(rescue->text) ==
        "Fleet: move the swallowed ship away from Zeta or bring a second ship of yours there, or the predator devours it in 2 turns.");
    // It stands every turn while it lasts (no memory needed), and goes when the ship is freed.
    ++MOX::stardate;
    beasts::State()->record[0].value = 1;
    DOCTEST_CHECK(Stands_(mentat::ALERT_BEASTS));
    beasts::State()->record[0].option = 0;
    beasts::State()->record[0].player = -1;
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_BEASTS));
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_RESCUE));
}

DOCTEST_TEST_CASE("beasts: the base's counter-strike due at a colony star of yours") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    strcpy(state.stars[1].name, "Zeta");
    MOX::NUM_STARS = 2;
    Put_Beast_(beasts::KIND_BASE, -1, 1, 0, 0, 10, MOX::stardate, 0);  // no strike on its way
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_SWARM_BACK));
    beasts::State()->record[0].ends = MOX::stardate + 3;
    std::vector<mentat::s_advice> advice = Advice_();
    const mentat::s_advice* line = Find_(advice, mentat::ADVICE_SWARM_BACK);
    DOCTEST_REQUIRE(line != nullptr);
    DOCTEST_CHECK(line->urgency == 0);
    DOCTEST_CHECK(mentat::Utf8(line->text) ==
        "Fleet: keep ships at Sol or destroy the base of the harvesters at Zeta: in 4 turns a stronger swarm appears there.");
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(line->why), "5 turns later"));
    beasts::State()->record[0].ends = MOX::stardate - 2;  // overdue (the swarm could not be placed): at least one turn
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Find_(Advice_(), mentat::ADVICE_SWARM_BACK)->text), "in 1 turn a stronger swarm"));
    // MAX_HARVESTERS swarms alive elsewhere: the strike is held until one of them falls (the screen check of 07.12.2026).
    for (int32_t i = 0; i < beasts::MAX_HARVESTERS; ++i) Put_Beast_(beasts::KIND_HARVESTERS, -1, 1, -1, 0, 6, MOX::stardate, 0);
    line = Find_(advice = Advice_(), mentat::ADVICE_SWARM_BACK);
    DOCTEST_REQUIRE(line != nullptr);
    DOCTEST_CHECK(mentat::Utf8(line->text) ==
        "Fleet: keep ships at Sol or destroy the base of the harvesters at Zeta: a stronger swarm appears there as soon as one of the 3 swarms alive falls.");
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(line->why), "never more than 3 swarms at once"));
    beasts::State()->count = 1;  // the base alone again
    beasts::State()->record[0].ends = MOX::stardate + 3;
    beasts::State()->record[0].other = 1;  // the star of the loss is not a colony of the human
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_SWARM_BACK));
    beasts::State()->record[0].other = 0;
    Put_Beast_(beasts::KIND_HARVESTERS, -1, 0, -1, 0, 8, MOX::stardate, 0);  // the swarm is already there
    advice = Advice_();
    DOCTEST_CHECK_FALSE(Has_Kind_(advice, mentat::ADVICE_SWARM_BACK));
    DOCTEST_CHECK(Has_Kind_(advice, mentat::ADVICE_HARVESTERS));
}

DOCTEST_TEST_CASE("beasts: the arrival alert only when the star was not in the memory of the previous turn") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    strcpy(state.stars[1].name, "Zeta");
    MOX::NUM_STARS = 2;
    // The first turn: no memory, so no alert about a change (the advice is there anyway).
    Put_Beast_(beasts::KIND_HARVESTERS, -1, 0, -1, 0, 6, MOX::stardate, 0);
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_BEASTS));
    mentat::Turn_Start(0);
    DOCTEST_REQUIRE(mentat::Current() != nullptr);
    DOCTEST_CHECK(mentat::Current()->alerts.empty());
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_BEASTS));
    // They are gone at the next turn start; at a star without a colony of the human they never count.
    beasts::Clear();
    ++MOX::stardate;
    mentat::Turn_Start(0);
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_BEASTS));
    Put_Beast_(beasts::KIND_HARVESTERS, -1, 1, -1, 0, 6, MOX::stardate, 0);
    ++MOX::stardate;
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_BEASTS));
    beasts::Clear();
    // New at the colony star: the memory is of the turn before, with no harvesters there.
    Put_Beast_(beasts::KIND_HARVESTERS, -1, 0, -1, 0, 6, MOX::stardate, 0);
    mentat::s_alert alert;
    DOCTEST_REQUIRE(Stands_(mentat::ALERT_BEASTS, &alert));
    DOCTEST_CHECK(mentat::Utf8(alert.text) == "Harvesters at Sol, where you have a colony: every 3 turns they take 25 BC.");
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(alert.why), "whoever destroys them gets 80 BC"));
    mentat::Turn_Start(0);
    DOCTEST_REQUIRE(mentat::Current() != nullptr);
    DOCTEST_REQUIRE(mentat::Current()->alerts.size() == 1);
    DOCTEST_CHECK(mentat::Current()->alerts[0].kind == mentat::ALERT_BEASTS);
    DOCTEST_CHECK(mentat::Current()->alerts[0].text.mechanic == "events.beasts");
    // A check made later in the same turn still compares with the previous turn.
    DOCTEST_CHECK(Stands_(mentat::ALERT_BEASTS));
    // The next turn they are in the memory: no alert, the advice goes on.
    ++MOX::stardate;
    mentat::Turn_Start(0);
    DOCTEST_CHECK(mentat::Current()->alerts.empty());
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_BEASTS));
    DOCTEST_CHECK(Has_Kind_(Advice_(), mentat::ADVICE_HARVESTERS));
    // After a load the memory is empty again.
    mentat::Clear();
    DOCTEST_CHECK_FALSE(Stands_(mentat::ALERT_BEASTS));
    // The "?" of the lines leads to the mechanic of the beasts.
    DOCTEST_CHECK(mentat::Mechanic_For_Key("mentat.advice.harvesters") == "events.beasts");
    DOCTEST_CHECK(mentat::Mechanic_For_Key("mentat.advice_why.harvesters_base_estimate") == "events.beasts");
    DOCTEST_CHECK(mentat::Mechanic_For_Key("mentat.advice.rescue") == "events.beasts");
    DOCTEST_CHECK(mentat::Mechanic_For_Key("mentat.advice.swarm_back") == "events.beasts");
    DOCTEST_CHECK(mentat::Mechanic_For_Key("mentat.alert.beasts_swallowed") == "events.beasts");
}

DOCTEST_TEST_CASE("recommend ships: a ship in the colony the harvesters strip, first in the area, none when a ship of yours is there") {
    s_scope scope;
    s_recommend_scope tables;
    s_weapon_scope weapons;
    s_hull_scope hulls;
    test::s_game_state state;
    Setup_(&state);
    s_player& me = state.players[0];
    me.ship_range = 3;
    me.ship_speed = 1;
    s_colony& sol = state.colonies[0];
    sol.production[ECON_INDUSTRY] = 20;
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_HOUSING;
    Design_(&state, 0, "Frigate", 0, 1, 40);
    DOCTEST_CHECK(First_(Recommend_(), mentat::AREA_SHIPS) == "No new ships are needed now.");
    DOCTEST_CHECK(Has_Text_(First_Why_(Recommend_(), mentat::AREA_SHIPS), "You are at war with no one. Free planets in reach: "));
    Put_Beast_(beasts::KIND_HARVESTERS, -1, 0, -1, 0, 6, MOX::stardate, 0);
    mentat::s_recommendations r = Recommend_();
    // Built at the raided star itself: the ship appears among the harvesters (mentat.md 11.2).
    DOCTEST_CHECK(First_(r, mentat::AREA_SHIPS) == "Colony: build Frigate in the colony Sol I: the ship appears right among the harvesters at Sol.");
    DOCTEST_CHECK(Has_Text_(First_Why_(r, mentat::AREA_SHIPS), "Frigate gives the most size points for its price: 1 for 40 production"));
    DOCTEST_CHECK(Area_(r, mentat::AREA_SHIPS)[0]->urgent);
    // At war the harvester line stays first, the combat design follows.
    War_(&state, 0, 1);
    r = Recommend_();
    DOCTEST_REQUIRE(Area_(r, mentat::AREA_SHIPS).size() == 2);
    DOCTEST_CHECK(Has_Text_(First_(r, mentat::AREA_SHIPS), "among the harvesters at Sol"));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Area_(r, mentat::AREA_SHIPS)[1]->text), "(40 production)"));
    state.players[0].treaty[1] = 3;
    state.players[1].treaty[0] = 3;
    // The advice itself sits in the threats.
    DOCTEST_CHECK(Has_Text_(First_(Recommend_(), mentat::AREA_THREATS), "bring ships to Sol"));
    // A ship of the human at the star: no line (a ship of another empire does not count).
    Ship_(&state, 0, 1, 0, 100, 100);
    DOCTEST_CHECK(Has_Text_(First_(Recommend_(), mentat::AREA_SHIPS), "among the harvesters at Sol"));
    Ship_(&state, 1, 0, 0, 100, 100);
    DOCTEST_CHECK(First_(Recommend_(), mentat::AREA_SHIPS) == "No new ships are needed now.");
    // No design, or no colony that can build it: no line.
    state.ships[1].owner = 2;
    me.ship_designs[0].name[0] = 0;
    DOCTEST_CHECK(First_(Recommend_(), mentat::AREA_SHIPS) == "No new ships are needed now.");
    // At war that would be false: the line says what is missing.
    War_(&state, 0, 1);
    DOCTEST_CHECK(First_(Recommend_(), mentat::AREA_SHIPS) ==
                  "You are at war, but none of your colonies can build an armed ship of your designs now.");
    state.players[0].treaty[1] = 3;
    state.players[1].treaty[0] = 3;
    me.ship_designs[0].name[0] = 'F';
    sol.production[ECON_INDUSTRY] = 0;
    DOCTEST_CHECK(First_(Recommend_(), mentat::AREA_SHIPS) == "No new ships are needed now.");
    sol.production[ECON_INDUSTRY] = 20;
    // The design with the most size points for its price (a size-1 design at 40 against a size-0 design at 40).
    Design_(&state, 1, "Destroyer", 1, 1, 40);
    DOCTEST_CHECK(Has_Text_(First_(Recommend_(), mentat::AREA_SHIPS), "build Destroyer"));
    DOCTEST_CHECK_FALSE(Has_Text_(All_Recommend_Texts_(Recommend_()), "{"));
}

DOCTEST_TEST_CASE("recommend leaders: the most skilled leader of the pool that is of use and affordable; else why not") {
    s_scope scope;
    s_recommend_scope tables;
    s_weapon_scope weapons;
    test::s_game_state state;
    Setup_(&state);
    s_player& me = state.players[0];
    me.bc = 1000;
    me.surplus_bc = 20;
    const auto leader = [&state](int index, const char* name, uint8_t type, int16_t skill, int8_t owner) {
        s_leader_data& l = state.leaders[index];
        strncpy(l.name, name, sizeof(l.name) - 1);
        l.type = type;
        l.skill_value = skill;
        l.status = 4;  // waits in its player's pool
        l.player_index = owner;
    };
    leader(3, "Ottar", LEADER_TYPE_COLONY, 20, 0);
    leader(4, "Sirius", LEADER_TYPE_SHIP, 30, 0);
    leader(5, "Foreign", LEADER_TYPE_COLONY, 50, 1);  // another empire's pool
    const std::string cost = std::to_string(OFFICER::Officer_Cost(0, 3));
    const std::string upkeep = std::to_string(OFFICER::Officer_Maintenance(0, 3));
    // No warship: the colony leader.
    mentat::s_recommendations r = Recommend_();
    DOCTEST_CHECK(First_(r, mentat::AREA_LEADERS) == "Leaders: hire Ottar, a colony leader, for " + cost + " BC (" + upkeep +
        " BC a turn); the Colony Leaders tab, POOL, HIRE, then the leader's portrait.");
    DOCTEST_CHECK(Has_Text_(First_Why_(r, mentat::AREA_LEADERS), "no less than the reserve of 100 BC"));
    // What a leader brings by themselves, posted or not (colcalc_main.cpp): Megawealth is in the income named (a new game on
    // turn 82: Slag was advised with 30 a turn, and it became 40), Researcher adds research at the leader's level.
    const int32_t ottar_level = OFFICER::Owned_Officer_Level(3);
    state.leaders[3].general_skills = LEADER_GENERAL_SKILL_MEGAWEALTH;
    DOCTEST_CHECK(Has_Text_(First_Why_(Recommend_(), mentat::AREA_LEADERS),
        ("the income is " + std::to_string(30 - OFFICER::Officer_Maintenance(0, 3)) + " a turn after the upkeep").c_str()));
    DOCTEST_CHECK(Has_Text_(First_Why_(Recommend_(), mentat::AREA_LEADERS), "The leader also brings in 10 BC a turn, already counted in that income."));
    me.surplus_bc = 0;  // the leader pays the upkeep out of their own money
    DOCTEST_CHECK(Has_Text_(First_(Recommend_(), mentat::AREA_LEADERS), "hire Ottar"));
    me.surplus_bc = 20;
    state.leaders[3].general_skills = LEADER_GENERAL_SKILL_RESEARCHER;
    DOCTEST_CHECK(Has_Text_(First_Why_(Recommend_(), mentat::AREA_LEADERS),
        ("The leader also adds " + std::to_string(5 * ottar_level + 5) + " research points a turn, wherever they serve.").c_str()));
    state.leaders[3].general_skills = 0;
    // A warship to command: the more skilled ship leader.
    Armed_Ship_(&state, 0, 0, 0, 100, 100);
    r = Recommend_();
    DOCTEST_CHECK(Has_Text_(First_(r, mentat::AREA_LEADERS), "hire Sirius, a ship leader"));
    DOCTEST_CHECK(Has_Text_(First_(r, mentat::AREA_LEADERS), "; the Ship Officers tab, POOL, HIRE, then the leader's portrait."));
    DOCTEST_CHECK(Has_Text_(First_Why_(r, mentat::AREA_LEADERS), "you have 1 warship."));
    // A purchase advised under Buildings is spent first (the author's game on turn 21: the outpost ship for 98 BC and a
    // leader for 100 BC out of 154): an outpost ship queued at Sol, 60 of 100 paid, costs 80 BC.
    const int32_t hire_cost = OFFICER::Officer_Cost(0, 3);
    s_colony& sol = state.colonies[0];
    const int16_t sol_head = sol.producing[0];
    Ship_(&state, 1, 0, 0, 100, 100);
    state.ships[1].status = 6;
    state.ships[1].d.ship_type = SHIP_TYPE_OUTPOST;
    state.ships[1].d.cost = 100;
    sol.producing[0] = COLBLDG::Colony_Production_From_Ship_Index(1);
    sol.production_spent = 60;
    me.bc = hire_cost + 100 + 40;  // the hire alone keeps the reserve of 100, the purchase too, not both
    DOCTEST_REQUIRE(mentat::Best_Buy(0).price == 80);
    r = Recommend_();
    DOCTEST_CHECK(Area_(r, mentat::AREA_LEADERS)[0]->none);
    DOCTEST_CHECK(Has_Text_(First_(r, mentat::AREA_LEADERS), "80 BC of them go to the purchase advised above"));
    me.bc = hire_cost + 100 + 80;
    DOCTEST_CHECK_FALSE(Area_(Recommend_(), mentat::AREA_LEADERS)[0]->none);
    state.ships[1].status = 5;
    sol.producing[0] = sol_head;
    sol.production_spent = 0;
    // The treasury would fall below its reserve: wait, the cheapest named.
    me.bc = 150;
    r = Recommend_();
    DOCTEST_CHECK(Area_(r, mentat::AREA_LEADERS)[0]->none);
    DOCTEST_CHECK(Has_Text_(First_(r, mentat::AREA_LEADERS), ("Ottar waits for hire for " + cost + " BC").c_str()));
    // A pool leader leaves after 30 turns (OFFICER::Decrement_Officer_ETA; the author's game: Garron left on turn 38 while
    // the line said "wait"): the line says when.
    DOCTEST_CHECK(Has_Text_(First_(r, mentat::AREA_LEADERS), "BC a turn (leaves in 30 turns); the treasury"));
    // Whether waiting helps: the turns to the price above the reserve, against the turns the leader stays.
    const auto income_was = me.surplus_bc;
    me.surplus_bc = 100;
    me.bc = hire_cost + 100 - 150;  // 150 BC short of the price and the reserve of 100
    const int32_t outlook_turns = (150 + mentat::True_Income(0) - 1) / mentat::True_Income(0);
    DOCTEST_CHECK(First_Why_(Recommend_(), mentat::AREA_LEADERS) ==
                  "At the present income there is enough money in " + std::to_string(outlook_turns) + " turns, and the leader is still there then.");
    state.leaders[3].eta = 29;
    DOCTEST_CHECK(Has_Text_(First_Why_(Recommend_(), mentat::AREA_LEADERS), "after the leader has left. The reserve matters more"));
    me.surplus_bc = 0;
    DOCTEST_CHECK(Has_Text_(First_Why_(Recommend_(), mentat::AREA_LEADERS), "does not cover the price and the upkeep"));
    me.surplus_bc = income_was;
    me.bc = 150;
    DOCTEST_CHECK(Has_Text_(First_(Recommend_(), mentat::AREA_LEADERS), "(leaves in 1 turn)"));
    // The author's rule (17.12.2026): a leader leaving within 3 turns may be hired below the reserve, in peace only,
    // with the price in the treasury and a positive income after the upkeep that refills the reserve within 10 turns.
    state.leaders[4].status = LEADER_POSTED_;  // Sirius hired and posted: Ottar alone waits
    const int32_t ottar_upkeep = OFFICER::Officer_Maintenance(0, 3);
    state.leaders[3].eta = 28;
    me.bc = hire_cost + 20;
    DOCTEST_CHECK(Area_(Recommend_(), mentat::AREA_LEADERS)[0]->none);  // contacts: the reserve of 100 stays whole
    me.contact[1] = 0;
    me.contact[3] = 0;  // peace: the reserve is 50
    r = Recommend_();
    DOCTEST_CHECK(First_(r, mentat::AREA_LEADERS) == "Leaders: hire Ottar, a colony leader, for " + cost + " BC (" + upkeep +
        " BC a turn) now: the leader leaves the pool in 2 turns; the Colony Leaders tab, POOL, HIRE, then the leader's portrait.");
    const int32_t income = 20 - ottar_upkeep;
    DOCTEST_CHECK(First_Why_(r, mentat::AREA_LEADERS) == "20 BC stay in the treasury, below the reserve of 50 BC, but there is peace, and "
        "the income of " + std::to_string(income) + " a turn after the upkeep brings the treasury back to the reserve in " +
        std::to_string((30 + income - 1) / income) + ((30 + income - 1) / income == 1 ? " turn" : " turns") + "; ships and buildings stay paid for.");
    state.leaders[3].eta = 20;  // leaves in 10 turns: the treasury grows first
    DOCTEST_CHECK(Area_(Recommend_(), mentat::AREA_LEADERS)[0]->none);
    state.leaders[3].eta = 28;
    me.bc = hire_cost - 1;  // the price is not in the treasury
    DOCTEST_CHECK(Area_(Recommend_(), mentat::AREA_LEADERS)[0]->none);
    me.bc = hire_cost;
    me.surplus_bc = ottar_upkeep + 4;  // 50 BC to refill at 4 a turn: 13 turns
    DOCTEST_CHECK(Area_(Recommend_(), mentat::AREA_LEADERS)[0]->none);
    me.surplus_bc = 20;
    me.contact[1] = 1;
    me.contact[3] = 1;
    me.bc = 150;
    state.leaders[4].status = 4;
    state.leaders[3].eta = 0;
    // The upkeep would sink the income.
    me.bc = 1000;
    me.surplus_bc = 0;
    DOCTEST_CHECK(Area_(Recommend_(), mentat::AREA_LEADERS)[0]->none);
    // Only a ship leader waits, and there is no warship.
    me.surplus_bc = 20;
    state.leaders[3].status = LEADER_POSTED_;  // hired and posted
    state.ships[0].owner = 1;
    DOCTEST_CHECK(First_(Recommend_(), mentat::AREA_LEADERS) == "1 leader waits for hire, all ship leaders, and you have no warship for them.");
    // A leader offers service in the window at the start of the turn (the author's game on turn 35: Gelis for 30 BC, and
    // the line spoke only of the pool): the line answers the window first.
    leader(6, "Gelis", LEADER_TYPE_COLONY, 10, 0);
    state.leaders[6].status = 0;  // offered, not yet in the pool
    me.officer_for_hire = 6;
    const std::string offer = "Gelis, a colony leader, offers service for " + std::to_string(OFFICER::Officer_Cost(0, 6)) + " BC (" +
        std::to_string(OFFICER::Officer_Maintenance(0, 6)) + " BC a turn): ";
    r = Recommend_();
    DOCTEST_CHECK(First_(r, mentat::AREA_LEADERS) == offer + "press HIRE in the offer window.");
    DOCTEST_CHECK(Has_Text_(First_Why_(r, mentat::AREA_LEADERS), "no less than the reserve of 100 BC"));
    me.bc = 50;  // the price would break into the reserve: turn it down, the leader waits in the pool
    r = Recommend_();
    DOCTEST_CHECK(First_(r, mentat::AREA_LEADERS) == offer + "press REJECT; the leader then waits for hire on the Leaders screen for 30 turns.");
    DOCTEST_CHECK(Has_Text_(First_Why_(r, mentat::AREA_LEADERS), "The treasury holds 50 BC, 100 BC are kept in reserve"));
    me.bc = 1000;
    state.leaders[6].type = LEADER_TYPE_SHIP;  // a ship leader with no warship to command
    DOCTEST_CHECK(Has_Text_(First_Why_(Recommend_(), mentat::AREA_LEADERS), "A ship leader commands a warship, and you have none."));
}

DOCTEST_TEST_CASE("recommend leaders: a colony leader goes where their skills add the most") {
    // A new game on turn 90: Filaina, a farming leader, was told to govern Ptolemy, a barren world without farms; the farms were
    // at Sol, under a weaker farming leader.
    s_scope scope;
    s_recommend_scope tables;
    test::s_game_state state;
    Setup_(&state);
    state.players[0].bc = 1000;
    state.players[0].surplus_bc = 20;
    state.players[0].traits[TRAIT_CURRENT_GOVERNMENT] = GOVERNMENT_UNIFICATION;  // no morale
    const auto leader = [&state](int index, const char* name, uint32_t skills, int8_t status) {
        s_leader_data& l = state.leaders[index];
        strncpy(l.name, name, sizeof(l.name) - 1);
        l.type = LEADER_TYPE_COLONY;
        l.player_index = 0;
        l.status = status;
        l.special_skills = skills;
        l.location = -1;
    };
    // Sol I: six farmers, twelve food. A world at another star: more people, no farms, twenty of pollution.
    Hands_(&state, 0, 6, 0, 4);
    std::snprintf(state.stars[1].name, sizeof(state.stars[1].name), "%s", "Ptolemy");
    state.stars[0].officer_index[0] = -1;
    state.stars[1].officer_index[0] = -1;
    state.planets[1].star_index = 1;
    state.planets[1].colony_index = 1;
    state.colonies[1].owner = 0;
    state.colonies[1].planet = 1;
    Hands_(&state, 1, 0, 8, 0);
    state.colonies[1].pollution = 20;
    MOX::planet_count = 2;
    MOX::NUM_COLONIES = 2;
    MOX::NUM_STARS = 2;
    leader(3, "Filaina", LEADER_COLONY_SKILL_FARMING_LEADER2, 0);
    const int32_t food = COLCALC::Colony_Job_Production(&state.colonies[0], ECON_FOOD, nullptr);
    DOCTEST_REQUIRE(food >= 10);
    const auto whole = [](int32_t hundredths) { return std::to_string((hundredths + 50) / 100); };
    mentat::s_recommendations r = Recommend_();
    DOCTEST_CHECK(Has_Text_(First_(r, mentat::AREA_LEADERS), "post them to Sol; the Colony Leaders tab"));
    DOCTEST_CHECK(Has_Text_(First_Why_(r, mentat::AREA_LEADERS), ("In the system Sol they bring about this much a turn: food +" + whole(food * 15) + ".").c_str()));
    // A weaker farming leader governs Sol: in their place, and the gain is the difference.
    leader(4, "Kimbazzi", LEADER_COLONY_SKILL_FARMING_LEADER, LEADER_POSTED_);
    state.stars[0].officer_index[0] = 4;
    leader(3, "Filaina", LEADER_COLONY_SKILL_FARMING_LEADER2 | LEADER_COLONY_SKILL_FARMING_LEADER, 0);
    state.leaders[3].xp = 500;
    const int32_t level = 1 + OFFICER::Owned_Officer_Level(3);
    DOCTEST_REQUIRE(level > 1);
    r = Recommend_();
    DOCTEST_CHECK(Has_Text_(First_(r, mentat::AREA_LEADERS), "post them to Sol in place of Kimbazzi; the Colony Leaders tab"));
    DOCTEST_CHECK(Has_Text_(First_(r, mentat::AREA_LEADERS), "YES twice."));
    DOCTEST_CHECK(Has_Text_(First_Why_(r, mentat::AREA_LEADERS),
        ("In the system Sol the gain over Kimbazzi is about this much a turn: food +" + whole(food * (15 * level - 10)) + ".").c_str()));
    // No better than the leader there: the system without one.
    state.leaders[3].xp = 0;
    state.leaders[3].special_skills = LEADER_COLONY_SKILL_FARMING_LEADER;
    r = Recommend_();
    DOCTEST_CHECK(Has_Text_(First_(r, mentat::AREA_LEADERS), "post them to Ptolemy; the Colony Leaders tab"));
    DOCTEST_CHECK(Has_Text_(First_Why_(r, mentat::AREA_LEADERS), "Ptolemy is your most populous system without a leader."));
    // A better one for industry would take the food of a farming leader away: only while the empire has that food to spare.
    state.stars[1].officer_index[0] = 5;
    leader(5, "Gelis", 0, LEADER_POSTED_);
    Hands_(&state, 0, 6, 8, 4);
    Hands_(&state, 1, 0, 2, 0);
    state.leaders[3].special_skills = LEADER_COLONY_SKILL_LABOR_LEADER2;
    state.leaders[3].xp = 500;
    state.players[0].surplus_food = 5;
    DOCTEST_REQUIRE(COLCALC::Colony_Job_Production(&state.colonies[0], ECON_INDUSTRY, nullptr) >= 8);
    r = Recommend_();
    DOCTEST_CHECK(Has_Text_(First_(r, mentat::AREA_LEADERS), "post them to Sol in place of Kimbazzi;"));
    DOCTEST_CHECK(Has_Text_(First_Why_(r, mentat::AREA_LEADERS), "the gain over Kimbazzi is about this much a turn: food -2, industry +9."));
    state.players[0].surplus_food = 0;
    DOCTEST_CHECK_FALSE(Has_Text_(First_(Recommend_(), mentat::AREA_LEADERS), "in place of Kimbazzi"));
    state.leaders[5].player_index = -1;
    state.stars[1].officer_index[0] = -1;
    state.leaders[3].xp = 0;
    // An environmentalist goes to the pollution.
    state.stars[0].officer_index[0] = -1;
    state.leaders[4].player_index = -1;
    state.leaders[3].special_skills = LEADER_COLONY_SKILL_ENVIRONMENTALIST;
    r = Recommend_();
    DOCTEST_CHECK(Has_Text_(First_(r, mentat::AREA_LEADERS), "post them to Ptolemy;"));
    DOCTEST_CHECK(Has_Text_(First_Why_(r, mentat::AREA_LEADERS), "pollution -2."));
    // Two idle leaders and one post: the one of use there first, though the other comes first in the list.
    state.stars[0].officer_index[0] = 5;
    state.leaders[5].player_index = 0;
    leader(2, "Kimbazzi", 0, 0);
    r = Recommend_();
    DOCTEST_CHECK(Has_Text_(First_(r, mentat::AREA_LEADERS), "Filaina, a colony leader, idles in the Officers HQ: post them to Ptolemy;"));
    DOCTEST_CHECK(Area_(r, mentat::AREA_LEADERS).size() == 1);
    state.leaders[2].player_index = -1;
    state.leaders[5].player_index = -1;
    state.stars[0].officer_index[0] = -1;
    // In the pool: the reason to hire names it too.
    state.leaders[3].special_skills = LEADER_COLONY_SKILL_FARMING_LEADER2;
    state.leaders[3].status = 4;
    r = Recommend_();
    DOCTEST_CHECK(Has_Text_(First_(r, mentat::AREA_LEADERS), "hire Filaina, a colony leader"));
    DOCTEST_CHECK(Has_Text_(First_Why_(r, mentat::AREA_LEADERS), "governs. In the system Sol they bring about this much a turn: food +"));
}

DOCTEST_TEST_CASE("recommend leaders: a hired leader idle in the Officers HQ is told where to go") {
    // The author's game: Gelis, hired on turn 35, sat in the HQ to turn 52 (no bonus: COLCALC::Colony_Officer reads the
    // star's officer_index) while the line spoke only of the pool.
    s_scope scope;
    s_recommend_scope tables;
    s_weapon_scope weapons;
    test::s_game_state state;
    Setup_(&state);
    s_player& me = state.players[0];
    me.bc = 1000;
    me.surplus_bc = 20;
    state.stars[0].officer_index[0] = -1;
    const auto hired = [&state](int index, const char* name, uint8_t type) {
        s_leader_data& l = state.leaders[index];
        strncpy(l.name, name, sizeof(l.name) - 1);
        l.type = type;
        l.player_index = 0;
        l.status = 0;  // in the HQ (OFFICER::Set_Officer_To_Player)
        l.location = -1;
    };
    hired(3, "Gelis", LEADER_TYPE_COLONY);
    const std::string upkeep = std::to_string(OFFICER::Officer_Maintenance(0, 3));
    mentat::s_recommendations r = Recommend_();
    DOCTEST_CHECK(First_(r, mentat::AREA_LEADERS) == "Leaders: Gelis, a colony leader, idles in the Officers HQ: post them to Sol; the Colony "
        "Leaders tab, the arrows above the system map to Sol, then the leader's portrait and YES.");
    DOCTEST_CHECK(First_Why_(r, mentat::AREA_LEADERS) == "A colony leader's skills count only in the system they govern, and in the HQ they "
        "draw " + upkeep + " BC a turn for nothing. Sol is your most populous system without a leader.");
    DOCTEST_CHECK(Area_(r, mentat::AREA_LEADERS).size() == 1);  // the pool's "no leader waits for hire" stays out
    // Sol has a leader: nowhere to post, the pool's line.
    state.stars[0].officer_index[0] = 7;
    DOCTEST_CHECK(Area_(Recommend_(), mentat::AREA_LEADERS)[0]->none);
    state.stars[0].officer_index[0] = -1;
    // An idle ship leader waits for a warship; with one, the Ship Officers tab. A pool leader's hire line follows.
    hired(4, "Altos", LEADER_TYPE_SHIP);
    s_leader_data& ottar = state.leaders[5];
    strncpy(ottar.name, "Ottar", sizeof(ottar.name) - 1);
    ottar.type = LEADER_TYPE_COLONY;
    ottar.player_index = 0;
    ottar.status = 4;  // in the pool
    r = Recommend_();
    DOCTEST_REQUIRE(Area_(r, mentat::AREA_LEADERS).size() == 2);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Area_(r, mentat::AREA_LEADERS)[1]->text), "hire Ottar, a colony leader"));
    Armed_Ship_(&state, 0, 0, 0, 100, 100);
    strncpy(state.ships[0].d.name, "Frigate 2", sizeof(state.ships[0].d.name) - 1);
    r = Recommend_();
    const std::vector<const mentat::s_recommendation*> lines = Area_(r, mentat::AREA_LEADERS);
    DOCTEST_REQUIRE(lines.size() == 3);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(lines[0]->text), "Gelis, a colony leader, idles in the Officers HQ"));
    DOCTEST_CHECK(mentat::Utf8(lines[1]->text) == "Leaders: Altos, a ship leader, idles in the Officers HQ: give them the warship Frigate 2; the Ship "
        "Officers tab, that ship in the grid, then the leader's portrait and YES (the leader takes a few turns to get there).");
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(lines[1]->why), "Warships without a leader: 1."));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(lines[2]->text), "hire Ottar"));
    // The warship has a leader already: Altos waits.
    s_leader_data& posted = state.leaders[6];
    posted.type = LEADER_TYPE_SHIP;
    posted.player_index = 0;
    posted.status = LEADER_POSTED_;
    state.ships[0].officer_index = 6;
    r = Recommend_();
    DOCTEST_CHECK(Area_(r, mentat::AREA_LEADERS).size() == 2);
    DOCTEST_CHECK(!Has_Text_(First_(r, mentat::AREA_LEADERS) + mentat::Utf8(Area_(r, mentat::AREA_LEADERS)[1]->text), "Altos"));
}

DOCTEST_TEST_CASE("economy: in peace, ships idle in orbit explore the nearest unexplored star in reach") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    s_player& me = state.players[0];
    state.stars[0].visited = 1;
    state.stars[0].has_colony = 1;  // player 0's bit: the range is measured from Sol
    for (const int star : {1, 2}) {
        state.stars[star].wormhole_star_id = -1;
        state.stars[star].y = 100;
    }
    strcpy(state.stars[1].name, "Far");
    strcpy(state.stars[2].name, "Near");
    state.stars[1].x = 400;  // 300 map units from Sol
    state.stars[2].x = 250;  // 150
    MOX::NUM_STARS = 3;
    me.ship_range = 12;  // 360 map units: both
    Ship_(&state, 0, 0, 0, 100, 100);  // a warship in orbit at Sol
    // The fixture has met two empires: the warship may be needed at home.
    DOCTEST_CHECK_FALSE(Has_Kind_(Economy_(0, 0), mentat::ADVICE_ECON_EXPLORE));
    me.contact[1] = 0;
    me.contact[3] = 0;
    DOCTEST_CHECK(mentat::In_Peace(0));
    std::vector<mentat::s_advice> advice = Economy_(0, 0);
    // The map shows an unexplored star with no name: the line says where it lies from the ship's star.
    DOCTEST_CHECK(Line_Of_(advice, mentat::ADVICE_ECON_EXPLORE) ==
        "Fleet: 1 ship waits in orbit while 2 unexplored stars lie in reach: explore the nearest, 5 parsecs east of Sol.");
    DOCTEST_CHECK_FALSE(Has_Text_(Line_Of_(advice, mentat::ADVICE_ECON_EXPLORE), "Near"));
    state.stars[2].x = 200;  // up and to the right on the map: north-east
    state.stars[2].y = 0;
    DOCTEST_CHECK(Has_Text_(Line_Of_(Economy_(0, 0), mentat::ADVICE_ECON_EXPLORE), "parsecs north-east of Sol."));
    state.stars[2].x = 100;  // straight down: south
    state.stars[2].y = 250;
    DOCTEST_CHECK(Has_Text_(Line_Of_(Economy_(0, 0), mentat::ADVICE_ECON_EXPLORE), "5 parsecs south of Sol."));
    state.stars[2].x = 250;
    state.stars[2].y = 100;
    DOCTEST_REQUIRE(Find_(advice, mentat::ADVICE_ECON_EXPLORE) != nullptr);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Find_(advice, mentat::ADVICE_ECON_EXPLORE)->why), "1 of 3 stars explored."));
    // A second ship already flies to Near: the line names the other star.
    Ship_(&state, 1, 0, 0, 150, 100);
    state.ships[1].status = 1;
    state.ships[1].location = static_cast<int16_t>(2 + SHIP_LOCATION_MOVING_OFFSET);
    DOCTEST_CHECK(Line_Of_(Economy_(0, 0), mentat::ADVICE_ECON_EXPLORE) ==
        "Fleet: 1 ship waits in orbit while 1 unexplored star lies in reach: explore the nearest, 10 parsecs east of Sol.");
    me.ship_range = 4;  // 120 map units: no star left in reach
    DOCTEST_CHECK_FALSE(Has_Kind_(Economy_(0, 0), mentat::ADVICE_ECON_EXPLORE));
    me.ship_range = 12;
    state.stars[1].visited = 1;  // both explored or targeted
    DOCTEST_CHECK_FALSE(Has_Kind_(Economy_(0, 0), mentat::ADVICE_ECON_EXPLORE));
    state.stars[1].visited = 0;
    // Recommend puts it in the Ships area.
    DOCTEST_CHECK(Has_Text_(First_(Recommend_(), mentat::AREA_SHIPS), "explore the nearest, 10 parsecs east of Sol"));
}

}
