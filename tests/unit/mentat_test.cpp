#include "pch.h"

#include "doctest/doctest.h"
#include "../fixtures/game_state.h"
#include "../fixtures/texts_fixture.h"
#include "game/arms_worth.h"
#include "game/aidudes.h"
#include "game/battle_lessons.h"
#include "game/battle_log.h"
#include "game/battle_plan.h"
#include "game/decision_log.h"
#include "game/game_journal.h"
#include "game/mentat_battle.h"
#include "game/bomb.h"
#include "game/building_worth.h"
#include "game/colony_worth.h"
#include "game/defence_worth.h"
#include "game/fleet_worth.h"
#include "game/purchase_worth.h"
#include "game/research_worth.h"
#include "game/war_odds.h"
#include "game/aidata.h"
#include "game/aimove.h"
#include "game/shipstak.h"
#include "game/advisor.h"
#include "game/advisor_apply.h"
#include "game/ambition.h"
#include "game/advisor_directive.h"
#include "game/advisor_intel.h"
#include "game/beasts.h"
#include "game/aibuild.h"
#include "game/aipower.h"
#include "game/ai_prudence.h"
#include "game/choices.h"
#include "game/council.h"
#include "game/covenants.h"
#include "game/diplomac.h"
#include "game/events.h"
#include "game/embargo.h"
#include "game/espionage.h"
#include "game/frame_trail.h"
#include "game/orders.h"
#include "game/pacts.h"
#include "game/race_taste.h"
#include "game/rivalry.h"
#include "game/secrets.h"
#include "game/spy_ops.h"
#include "game/invasion.h"
#include "game/allocate.h"
#include "game/combat.h"
#include "game/raid_worth.h"
#include "game/steady_hands.h"
#include "game/tax_worth.h"
#include "game/troops_worth.h"
#include "game/vassals.h"
#include "game/world_events.h"
#include "game/crises.h"
#include "game/diplodef.h"
#include "game/hostages.h"
#include "game/mentat.h"
#include "game/mentat_economy.h"
#include "game/leader_rules.h"
#include "game/mentat_turn.h"
#include "game/colbldg.h"
#include "game/colcalc.h"
#include "game/officer.h"
#include "game/refit_rules.h"
#include "game/techdata.h"
#include "game/texts.h"
#include "game/trade.h"
#include "game/msg.h"
#include "game/news.h"
#include "game/opinion.h"
#include "game/legacy_world.h"
#include "game/newtech.h"
#include "game/random.h"
#include "game/spy_ranks.h"
#include "game/stability.h"
#include "game/ultimatums.h"

#include <algorithm>
#include <cstring>
#include <random>
#include <sstream>
#include <fstream>
#include <filesystem>
#include <set>
#include <string>

namespace {
    // Every ship has hits, as in the game: its hull's (the table is empty in a test), with no armour too (-100% there; no ship of the
    // game goes without). The computer's turn divides by them.
    struct s_whole_hulls {
        std::vector<s_tech_hull_data> saved{TECHDATA::hull_data, TECHDATA::hull_data + HULL_CLASS_COUNT};
        s_tech_armor_data armor = TECHDATA::armor[0];
        s_whole_hulls() {
            TECHDATA::armor[0].ships_bonus = 0;
            for (auto& hull : TECHDATA::hull_data) {
                hull.strat_hits = std::max<uint16_t>(hull.strat_hits, 10);
                hull.structure_hp = std::max<uint16_t>(hull.structure_hp, 10);
                hull.armor_hp = std::max<decltype(hull.armor_hp)>(hull.armor_hp, 10);
            }
        }
        ~s_whole_hulls() {
            std::copy(saved.begin(), saved.end(), TECHDATA::hull_data);
            TECHDATA::armor[0] = armor;
        }
    };

    // The mentat's settings, the game's globals it reads and its memory, put back at the end of each case.
    struct s_scope {
        s_whole_hulls hulls;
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

    // The turns since the last battle between two empires.
    void Quiet_(test::s_game_state* state, int a, int b, int turns) {
        state->players[a].time_since_last_attack[b] = static_cast<decltype(state->players[a].time_since_last_attack[b] + 0)>(turns);
        state->players[b].time_since_last_attack[a] = static_cast<decltype(state->players[b].time_since_last_attack[a] + 0)>(turns);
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
    // The history graph of an empire: fleet, technology and population at `level` on every turn (war_odds::Graph).
    void Graph_(test::s_game_state* state, int player, int level) {
        s_player& p = state->players[player];
        std::fill_n(p.fleet_history, std::size(p.fleet_history), static_cast<int8_t>(level));
        std::fill_n(p.tech_history, std::size(p.tech_history), static_cast<int8_t>(level));
        std::fill_n(p.population_history, std::size(p.population_history), static_cast<int8_t>(level));
    }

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

    struct s_hull_scope {
        std::vector<s_tech_hull_data> hulls{TECHDATA::hull_data, TECHDATA::hull_data + HULL_CLASS_COUNT};
        s_tech_armor_data armor = TECHDATA::armor[0];
        s_hull_scope() {
            for (const int hull : {0, 2}) {
                const uint16_t hits = hull == 0 ? 10 : 40;
                TECHDATA::hull_data[hull].strat_hits = hits;
                TECHDATA::hull_data[hull].structure_hp = hits / 2;   // a tactical ship's hits: structure and armour
                TECHDATA::hull_data[hull].armor_hp = hits / 2;
            }
            TECHDATA::armor[0].ships_bonus = 0;
        }
        ~s_hull_scope() {
            std::copy(hulls.begin(), hulls.end(), TECHDATA::hull_data);
            TECHDATA::armor[0] = armor;
        }
    };

    void Hulls_(test::s_game_state* state, int first, int count, int owner) {
        for (int i = first; i < first + count; ++i) {
            Armed_Ship_(state, i, owner, 0, 100, 100);
            s_ship_design& d = state->ships[i].d;
            d.size = 2;
            d.cost = 100;
            d.speed = 2;
            d.previous_owner = static_cast<int8_t>(owner);
        }
        state->stars[0].visited = 1;
    }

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
    // A computer empire refuses peace for ten turns after a battle, whatever it is offered: the line says when to ask.
    Quiet_(&state, 0, 1, 4);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Find_(Advice_(), mentat::ADVICE_PEACE)->text),
        "Bbbb will not talk of peace so soon after a battle: propose it in 6 turns without one."));
    Quiet_(&state, 0, 1, 10);
    const std::vector<mentat::s_advice> advice = Advice_();
    const mentat::s_advice* defend = Find_(advice, mentat::ADVICE_DEFEND);
    const mentat::s_advice* peace = Find_(advice, mentat::ADVICE_PEACE);
    const mentat::s_advice* unrest = Find_(advice, mentat::ADVICE_UNREST);
    DOCTEST_REQUIRE(defend != nullptr);
    DOCTEST_REQUIRE(peace != nullptr);
    DOCTEST_REQUIRE(unrest != nullptr);
    // The one warship is there already: nothing is left to send.
    DOCTEST_CHECK(mentat::Utf8(defend->text) == "Fleet: you have no free warships to help Sol.");
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(defend->why), "Near Sol: their strength 2 against your 1 there."));
    // The ships of this fixture carry no weapons: no fleet on either side.
    DOCTEST_CHECK(mentat::Utf8(peace->text) == "Diplomacy: Bbbb will most likely refuse peace while you have no warships: build them first.");
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(peace->why), "you lose more ships than it does; counted in frigates: yours 2, theirs 0"));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(peace->why), "You do not see their fleet now. The stronger it is against yours"));
    DOCTEST_CHECK(mentat::Utf8(unrest->text) ==
        "Colony: unrest in the colony Sol I; causes: no garrison.");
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

DOCTEST_TEST_CASE("advice: rebels of a conquered people are told from a colony in unrest") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    s_colony& colony = state.colonies[0];
    colony.n_pops = 3;
    colony.pop[2] = 1 | 0x400;  // a rebel of Bbbb's race
    colony.occupation_policy = 1;
    colony.buildings[BUILDING_MARINE_BARRACKS] = 1;
    std::vector<mentat::s_advice> advice = Advice_();
    const mentat::s_advice* rebels = Find_(advice, mentat::ADVICE_UNREST);
    DOCTEST_REQUIRE(rebels != nullptr);
    DOCTEST_CHECK(mentat::Utf8(rebels->text) == "Colony: rebels in the colony Sol I; the garrison holds them down.");
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(rebels->why), "Sol I: rebels 1, people of a conquered race. Each turn they rise with a chance of about 1%"));
    // No garrison: the cause is said.
    colony.buildings[BUILDING_MARINE_BARRACKS] = 0;
    colony.occupation_policy = 0;
    advice = Advice_();
    rebels = Find_(advice, mentat::ADVICE_UNREST);
    DOCTEST_REQUIRE(rebels != nullptr);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(rebels->text), "unrest in the colony Sol I; causes: no garrison."));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(rebels->why), "a chance of about 2%"));
}

DOCTEST_TEST_CASE("advice: the war is going badly when their fleet in view is stronger") {
    s_scope scope;
    s_weapon_scope weapons;
    s_hull_scope hulls;
    test::s_game_state state;
    Setup_(&state);
    Hulls_(&state, 0, 1, 0);
    Hulls_(&state, 1, 3, 1);
    War_(&state, 0, 1);
    const std::vector<mentat::s_advice> advice = Advice_();
    const mentat::s_advice* peace = Find_(advice, mentat::ADVICE_PEACE);
    DOCTEST_REQUIRE(peace != nullptr);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(peace->why), "against your"));
}

DOCTEST_TEST_CASE("advice: peace when the computer would make it: a war without battles, out of reach, or one that drains the treasury") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    War_(&state, 0, 1);
    Quiet_(&state, 0, 1, 30);
    DOCTEST_CHECK(Find_(Advice_(), mentat::ADVICE_PEACE) == nullptr);  // sooner than the computer makes peace
    Quiet_(&state, 0, 1, 100);
    const std::vector<mentat::s_advice> lull = Advice_();
    DOCTEST_REQUIRE(Find_(lull, mentat::ADVICE_PEACE) != nullptr);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Find_(lull, mentat::ADVICE_PEACE)->why), "at war with Bbbb for 100 turns without a battle"));
    state.players[0].within_range[1] = 0;
    const std::vector<mentat::s_advice> advice = Advice_();
    const mentat::s_advice* peace = Find_(advice, mentat::ADVICE_PEACE);
    DOCTEST_REQUIRE(peace != nullptr);
    // The chance is the one their answer is drawn by (diplomac::Diplomacy_Test), 101 at a score of 0. Their opinion of the player is
    // not in it: it stands in the bar as well (a secret that would show otherwise).
    // No warship on either side is seen: their unseen ones would decide it, so no chance is named (the Alkari on turn 166: 69 % by the
    // seen fleets, and a refusal by one unseen warship against none).
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(peace->text), "Bbbb will most likely refuse peace while you have no warships"));
    Armed_Ship_(&state, 0, 0, 0, 100, 100);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Find_(Advice_(), mentat::ADVICE_PEACE)->text), "propose peace to Bbbb."));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Find_(Advice_(), mentat::ADVICE_PEACE)->why), "so the chance of a yes cannot be told"));
    Armed_Ship_(&state, 1, 1, 0, 100, 100);  // theirs, in sight
    const mentat::s_neighbour_plan with = mentat::Computer_Turn(0, nullptr).diplomacy.with[1];
    DOCTEST_CHECK_FALSE(with.fleet_unseen);
    const int32_t score = diplomac::Proposal_Score(1, 0, diplomac::Peace_Bar(1, 0), 0);
    DOCTEST_CHECK(with.peace_yes == std::clamp(score + 101, 0, 100));
    DOCTEST_CHECK(with.peace_yes + with.peace_price == std::clamp(score + 176, 0, 100));
    state.players[1].relations[0] = -40;
    DOCTEST_CHECK(mentat::Computer_Turn(0, nullptr).diplomacy.with[1].peace_yes == with.peace_yes);
    state.players[1].relations[0] = 0;
    {
        // Their ship at a colony of the player's takes 100 points from the chance: the line says why (the Alkari on turn 200: 100 %, then 0 %).
        const char* attack = "Their ships are flying to a colony of yours or lie there";
        test::s_saved_value<uint8_t> colony{state.stars[0].has_colony};
        state.stars[0].has_colony = 0;
        const int32_t calm = diplomac::Peace_Bar(1, 0);
        DOCTEST_CHECK_FALSE(Has_Text_(mentat::Utf8(Find_(Advice_(), mentat::ADVICE_PEACE)->why), attack));
        state.stars[0].has_colony = 1;
        DOCTEST_CHECK(diplomac::Peace_Bar(1, 0) == calm + 100);
        DOCTEST_CHECK(Has_Text_(mentat::Utf8(Find_(Advice_(), mentat::ADVICE_PEACE)->why), attack));
    }
    // The Alkari on turn 166 were refused without a warning: with no chance the line says so, and when to come back.
    state.players[1].treaty_modifier[0] = static_cast<int16_t>(-score - 176 - 60);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Find_(Advice_(), mentat::ADVICE_PEACE)->text), "Bbbb would refuse peace now: propose it in about 10 turns."));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Find_(Advice_(), mentat::ADVICE_PEACE)->why), "they gain more from the war than from peace"));
    state.players[1].treaty_modifier[0] = 0;
    // Six warships against one, and no grudge that would pass with the turns.
    for (int i = 2; i < 7; ++i) Armed_Ship_(&state, i, 1, 0, 100, 100);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Find_(Advice_(), mentat::ADVICE_PEACE)->text), "Bbbb would refuse peace now, and waiting does not change that: build warships first."));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Find_(Advice_(), mentat::ADVICE_PEACE)->why), "The stronger their fleet against yours, the less they want peace."));
    {
        // A race that makes no peace while it is not losing: the line names the habit instead (race_habit.h).
        test::s_saved_value<bool> advised{advisor::enabled}, habits{advisor::rules_race_habits}, designs{advisor::rules_battle_lessons};
        advisor::enabled = advisor::rules_race_habits = true;
        advisor::rules_battle_lessons = false;  // no new designs: the scene has no tables for them
        const auto race = state.players[1].race;
        state.players[1].race = STOCK_RACE_SILICOID;
        DOCTEST_CHECK_FALSE(Has_Text_(Advice_Texts_(Advice_()), "until they are losing"));  // nobody holds a war without battles
        state.players[1].time_since_last_attack[0] = 5;
        DOCTEST_CHECK_FALSE(Has_Text_(Advice_Texts_(Advice_()), "until they are losing"));  // nor one with an enemy of a single colony
        for (int i = 1; i < 3; ++i) state.colonies[i] = state.colonies[0];
        test::s_saved_value<int16_t> colonies{MOX::NUM_COLONIES};
        MOX::NUM_COLONIES = 3;
        const std::vector<mentat::s_advice> refused = Advice_();
        DOCTEST_CHECK(Has_Text_(mentat::Utf8(Find_(refused, mentat::ADVICE_PEACE)->text), "Bbbb would refuse peace now, and waiting does not change that: build warships until they are losing."));
        DOCTEST_CHECK(Has_Text_(mentat::Utf8(Find_(refused, mentat::ADVICE_PEACE)->why), "This race makes no peace until it is losing. The losing side is the one whose fleet is less than two thirds of the other's. An enemy with two colonies or fewer gets peace"));
        // The Klackon finish a beaten enemy off: the line promises no peace for the last two colonies.
        state.players[1].race = STOCK_RACE_KLACKON;
        DOCTEST_REQUIRE(war_odds::War_Worth(1, 0) > 0);
        const std::string hunted = mentat::Utf8(Find_(Advice_(), mentat::ADVICE_PEACE)->why);
        DOCTEST_CHECK(Has_Text_(hunted, "down to the enemy's last colony. The losing side is the one"));
        DOCTEST_CHECK_FALSE(Has_Text_(hunted, "two colonies or fewer"));
        state.players[1].race = race;
        state.players[1].time_since_last_attack[0] = 100;
    }
    for (int i = 0; i < 7; ++i) state.ships[i].status = 5;  // gone
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(peace->why), "your ships do not reach that empire's colonies"));
    // Within reach, but the war's weariness costs BC every turn and the treasury shrinks (the author's game on turn 132).
    state.players[0].within_range[1] = 1;
    crises::situations = true;
    crises::Extra()->scale[0].kind = crises::SCALE_WAR_WEARINESS;
    crises::Extra()->scale[0].player = 0;
    crises::Extra()->scale[0].value = 30;
    crises::Extra()->war_since[0] = static_cast<int32_t>(MOX::stardate - 100);
    DOCTEST_REQUIRE(crises::Weariness_Cost(0) == 5);
    DOCTEST_CHECK_FALSE(Has_Text_(Advice_Texts_(Advice_()), "peace is cheaper"));  // 20 BC a turn come in
    state.players[0].surplus_bc = 4;
    const std::vector<mentat::s_advice> drained = Advice_();
    peace = Find_(drained, mentat::ADVICE_PEACE);
    DOCTEST_REQUIRE(peace != nullptr);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(peace->why), "The war with Bbbb costs you 5 BC a turn, and the treasury loses 1 BC a turn: peace is cheaper."));
    state.players[0].treaty[1] = 3;
    state.players[1].treaty[0] = 3;
    DOCTEST_CHECK(Find_(Advice_(), mentat::ADVICE_PEACE) == nullptr);
}

DOCTEST_TEST_CASE("advice: the agents the computer would buy") {
    s_scope scope;
    test::s_game_state state;
    test::s_saved_value<bool> counter_flag{spy_ranks::counter_agents};
    test::s_saved_value<bool> ranks_flag{spy_ranks::ranks};
    Setup_(&state);
    state.players[0].spies[1] = 2;
    // The agents a computer empire would buy (spy_ranks::Turn) and a player can build: the products need the flags and the tech, and
    // the treasury what they cost the computer.
    DOCTEST_CHECK(Find_(Advice_(), mentat::ADVICE_COUNTER_AGENT) == nullptr);
    DOCTEST_CHECK(Find_(Advice_(), mentat::ADVICE_RESIDENT) == nullptr);
    spy_ranks::counter_agents = true;
    spy_ranks::ranks = true;
    state.players[0].tech_applications[TECH_APP_SPY_NETWORK] = TECH_RESEARCH_STATUS_RESEARCHED;
    s_colony& home_colony = state.colonies[0];
    home_colony.production[ECON_INDUSTRY] = 20;
    home_colony.maintenance[ECON_INDUSTRY] = 0;
    state.players[0].surplus_bc = 100;
    state.players[0].bc = spy_ranks::Price(spy_ranks::PRODUCT_COUNTER_AGENT) + spy_ranks::Price(spy_ranks::PRODUCT_RESIDENT) - 1;
    DOCTEST_CHECK(Find_(Advice_(), mentat::ADVICE_COUNTER_AGENT) != nullptr);
    DOCTEST_CHECK(Find_(Advice_(), mentat::ADVICE_RESIDENT) == nullptr);  // one BC short after the counter-agent
    state.players[0].bc += 1;
    const std::vector<mentat::s_advice> products = Advice_();
    const mentat::s_advice* counter = Find_(products, mentat::ADVICE_COUNTER_AGENT);
    const mentat::s_advice* resident = Find_(products, mentat::ADVICE_RESIDENT);
    DOCTEST_REQUIRE(counter != nullptr);
    DOCTEST_REQUIRE(resident != nullptr);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(counter->text), "Colony: queue a counter-agent at Sol I: about 2 turns."));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(counter->why), "Sol I is your most populous colony."));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(resident->text), "Colony: queue a resident at Sol I for the empire of Bbbb: about "));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(resident->why), "Most of your spies abroad work in the empire of Bbbb (2)."));
    DOCTEST_CHECK(Find_(products, mentat::ADVICE_SABOTEUR) == nullptr);  // no war
    // On its way in a queue: enough. Upkeep over 5 % of the income: no counter-agent.
    const int16_t second = home_colony.producing[1];
    home_colony.producing[1] = spy_ranks::PRODUCT_RESIDENT;
    DOCTEST_CHECK(Find_(Advice_(), mentat::ADVICE_RESIDENT) == nullptr);
    home_colony.producing[1] = second;
    state.players[0].surplus_bc = 5;
    spy_ranks::State()->counter_agents[0] = 1;
    DOCTEST_CHECK(Find_(Advice_(), mentat::ADVICE_COUNTER_AGENT) == nullptr);
    // At war: a saboteur, and no resident at the enemy.
    War_(&state, 0, 1);
    state.players[0].bc = 3000;
    const std::vector<mentat::s_advice> war = Advice_();
    DOCTEST_REQUIRE(Find_(war, mentat::ADVICE_SABOTEUR) != nullptr);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Find_(war, mentat::ADVICE_SABOTEUR)->text), "Colony: queue a saboteur at Sol I: about "));
    DOCTEST_CHECK(Find_(war, mentat::ADVICE_RESIDENT) == nullptr);
    spy_ranks::Clear();
}

DOCTEST_TEST_CASE("advice: the diplomacy screen's chances, one proposal per neighbour") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    state.players[0].personality = PLAYER_PERSONALITY_ERRATIC;
    state.players[1].personality = PLAYER_PERSONALITY_ERRATIC;  // nothing added to its answers
    state.players[3].personality = PLAYER_PERSONALITY_ERRATIC;
    state.players[0].relations[1] = 80;
    state.players[0].relations[3] = 25;
    state.players[0].treaty[1] = state.players[1].treaty[0] = 1;  // the computers' own alliances grow out of a pact only
    std::vector<mentat::s_advice> advice = Advice_();
    const mentat::s_advice* alliance = Find_(advice, mentat::ADVICE_ALLIANCE);
    const mentat::s_advice* research = Find_(advice, mentat::ADVICE_RESEARCH_TREATY);
    DOCTEST_REQUIRE(alliance != nullptr);
    DOCTEST_REQUIRE(research != nullptr);
    DOCTEST_CHECK(mentat::Utf8(alliance->text) == "Diplomacy: propose an alliance to Bbbb.");
    // The computers' own rule of answering: relations less the bar of 125, and a roll of 1 to 100, from 0 on a yes.
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(alliance->why), "The chance of a yes is about 56%."));
    DOCTEST_CHECK(mentat::Utf8(research->text) == "Diplomacy: propose a research treaty to Dddd.");
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(research->why), "The chance of a yes is about 86%."));
    // Its secret opinion of you is not told: the chance stays that of the relations you see.
    state.players[3].relations[0] = -80;
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Find_(Advice_(), mentat::ADVICE_RESEARCH_TREATY)->why), "The chance of a yes is about 86%."));
    // More likely a no than a yes: nothing is proposed; a xenophobe answers worse.
    state.players[3].personality = PLAYER_PERSONALITY_XENOPHOBIC;
    DOCTEST_CHECK(Find_(Advice_(), mentat::ADVICE_RESEARCH_TREATY) == nullptr);
    state.players[3].personality = PLAYER_PERSONALITY_ERRATIC;
    state.players[0].research_treaty[3] = 1;
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Find_(Advice_(), mentat::ADVICE_TRADE)->why), "The chance of a yes is about 66%."));
    // Too cool for a pact, but not for trade: it asks for the trade.
    state.players[0].treaty[3] = 0;
    state.players[0].relations[3] = 10;
    DOCTEST_CHECK(Find_(Advice_(), mentat::ADVICE_PACT) == nullptr);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Find_(Advice_(), mentat::ADVICE_TRADE)->why), "trade costs a few BC a turn at first and brings income from about the 6th turn on."));
    // With people to trade: what it costs and brings at the most, by your own people alone (the other's are not told).
    state.players[0].n_trade_pops = 20;
    state.players[3].n_trade_pops = 4;
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Find_(Advice_(), mentat::ADVICE_TRADE)->why),
        "trade costs up to 10 BC a turn at first, less every turn, and in about 6 turns it begins to pay: up to 10 BC a turn in time."));
    state.players[0].n_research_pops = 20;
    state.players[0].traits[TRAIT_CURRENT_GOVERNMENT] = GOVERNMENT_DEMOCRACY;  // half as much again, so sooner
    const TRADE::s_terms knowledge = TRADE::Own_Terms(&state.players[0], true);
    DOCTEST_CHECK(knowledge.first == 10);
    DOCTEST_CHECK(knowledge.turns == 4);
    DOCTEST_CHECK(knowledge.goal == 15);
    state.players[0].traits[TRAIT_CURRENT_GOVERNMENT] = GOVERNMENT_DICTATORSHIP;
    state.players[0].relations[3] = 25;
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

DOCTEST_TEST_CASE("advice: famine, the treasury, waiting choices") {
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
    MOX::stardate = 35050;
    const std::vector<mentat::s_advice> advice = Advice_();
    DOCTEST_CHECK(Find_(advice, mentat::ADVICE_FAMINE) != nullptr);
    DOCTEST_CHECK(Find_(advice, mentat::ADVICE_BANKRUPT) != nullptr);
    DOCTEST_CHECK(Find_(advice, mentat::ADVICE_CHOICES) != nullptr);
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
    // Even forces: a computer in the player's seat would not start the war (war_odds::Holds_Back), so it is not advised.
    DOCTEST_CHECK(Find_(Advice_(mentat::DETAIL_DETAILED), mentat::ADVICE_WAR) == nullptr);
    Graph_(&state, 0, 120);
    Graph_(&state, 3, 20);
    const std::vector<mentat::s_advice> detailed = Advice_(mentat::DETAIL_DETAILED);
    const mentat::s_advice* war = Find_(detailed, mentat::ADVICE_WAR);
    DOCTEST_REQUIRE(war != nullptr);
    DOCTEST_CHECK(war->estimate);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(war->text), "Dddd"));
    // The odds go by the history graph alone.
    const war_odds::s_war odds = war_odds::War_Percent(war_odds::Graph(0), war_odds::Graph(3), false);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(war->why), ("chance of " + std::to_string(odds.gain) + "%").c_str()));
    DOCTEST_CHECK_FALSE(Has_Text_(mentat::Utf8(war->why), "{"));
    DOCTEST_CHECK(Find_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_WAR) == nullptr);
    DOCTEST_CHECK(Find_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_WAR) == nullptr);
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

    // `count` colonies of `owner` in the player's sight, from the slot 1 on: the strategy sees who leads the galaxy.
    void Colonies_Of_(test::s_game_state* state, int owner, int count) {
        for (int i = 1; i <= count; ++i) {
            state->planets[i].star_index = 0;
            state->planets[i].colony_index = static_cast<int16_t>(i);
            state->colonies[i].owner = static_cast<int8_t>(owner);
            state->colonies[i].planet = static_cast<int16_t>(i);
            state->colonies[i].n_pops = 1;
        }
        MOX::planet_count = static_cast<int16_t>(count + 1);
        MOX::NUM_COLONIES = static_cast<int16_t>(count + 1);
        state->stars[0].visited = 1;
    }

    // Warships in orbit of Sol that the computer gives a strength (Armed_Ship_ alone has no hull): two of `owner`'s beams a ship.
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
    const mentat::s_advice* net = Find_(advice, mentat::ADVICE_NET_DATA);
    DOCTEST_REQUIRE(net != nullptr);
    DOCTEST_CHECK_FALSE(net->estimate);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(net->text), "Espionage tab"));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(net->text), "Bbbb"));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(net->why), "48 of 50"));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(net->why), "at war"));
    DOCTEST_CHECK_FALSE(Has_Text_(Advice_Texts_(advice), "{"));
    DOCTEST_CHECK_FALSE(Has_Text_(Advice_Texts_(advice), "mentat."));
    // The same at every level (it rests on the human's own state).
    DOCTEST_CHECK(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_NET_DATA));
    MOX::game_type = 2;
    DOCTEST_CHECK(Tab_Lines_(Advice_()) == 0);
    MOX::game_type = 0;
    DOCTEST_CHECK(Has_Kind_(Advice_(), mentat::ADVICE_NET_DATA));
}

DOCTEST_TEST_CASE("tab advice: no network advice where the tab refuses, or far from the cap") {
    s_scope scope;
    s_actions_scope actions;
    test::s_game_state state;
    Setup_(&state);
    Net_Setup_(&state);
    DOCTEST_REQUIRE(Has_Kind_(Advice_(), mentat::ADVICE_NET_DATA));
    espionage::State()->points[0][1] = 3;  // too few for any operation
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_NET_DATA));
    espionage::State()->points[0][1] = 48;
    state.players[0].spies[1] = 0;  // no spies there: Why_Not says so
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_NET_DATA));
    state.players[0].spies[1] = 2;
    espionage::network_cap = 50;
    spy_ops::operations = 0;  // no operation enabled
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_NET_DATA));
    spy_ops::operations = 0x3FFF;
    // The orders already given keep the points: nothing left for another.
    orders::State()->count = 3;
    for (int i = 0; i < 3; ++i) {
        orders::State()->order[i].kind = orders::KIND_SPY_OP;
        orders::State()->order[i].player = 0;
        orders::State()->order[i].target = 1;
        orders::State()->order[i].op = spy_ops::OP_SABOTAGE_SHIPYARD;
    }
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_NET_DATA));
    orders::Clear();
    // At peace the computer goes on collecting data.
    state.players[0].treaty[1] = 3;
    state.players[1].treaty[0] = 3;
    DOCTEST_CHECK(Has_Kind_(Advice_(), mentat::ADVICE_NET_DATA));
    // A rival you have a treaty with: the rivalry is to be dropped, and nothing hostile is said beside that.
    rivalry::Declare(0, 1);
    DOCTEST_CHECK(Has_Kind_(Advice_(), mentat::ADVICE_RIVAL_DROP));
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_NET_DATA));
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_SMEAR));
    // An operation against the rival you declared.
    state.players[0].treaty[1] = 0;
    state.players[1].treaty[0] = 0;
    state.players[0].relations[1] = -60;
    state.players[1].relations[0] = -60;
    const std::vector<mentat::s_advice> advice = Advice_();
    DOCTEST_REQUIRE(Has_Kind_(advice, mentat::ADVICE_NET_DATA));
    DOCTEST_CHECK(Has_Text_(Text_Of_(advice, mentat::ADVICE_NET_DATA), "rival"));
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
    Graph_(&state, 0, 120);
    Graph_(&state, 3, 20);
    const std::vector<mentat::s_advice> advice = Advice_();
    DOCTEST_REQUIRE(Find_(advice, mentat::ADVICE_WAR) != nullptr);  // the leader's war on Dddd, as in the M2 case
    const mentat::s_advice* data = Find_(advice, mentat::ADVICE_NET_DATA);
    DOCTEST_REQUIRE(data != nullptr);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(data->text), "Dddd"));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(data->why), "Learn the designs"));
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
    // The computer answers an operation, or six catches, with a witch hunt.
    spy->last_harm[0] = MOX::stardate - 5;
    advice = Advice_();
    DOCTEST_CHECK(Has_Text_(Text_Of_(advice, mentat::ADVICE_COUNTER_HEIGHTEN), "set your counterintelligence to a witch hunt."));
    DOCTEST_CHECK(Has_Text_(Text_Of_(advice, mentat::ADVICE_COUNTER_HEIGHTEN), "operation of foreign spies hit"));
    espionage::Set_Mode(0, espionage::MODE_WITCH_HUNT);
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_COUNTER_HEIGHTEN));  // already up
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_COUNTER_NORMAL));    // an operation hit you lately
    spy->last_harm[0] = 0;
    spy->catch_ring[0][2] = MOX::stardate - 5;
    DOCTEST_CHECK(Has_Text_(Text_Of_(Advice_(), mentat::ADVICE_COUNTER_HEIGHTEN), "a witch hunt is no longer needed"));
    spy->catch_ring[0][2] = 0;
    // In the heightened mode with fewer catches than call for it: back to normal.
    espionage::Set_Mode(0, espionage::MODE_HEIGHTENED);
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

DOCTEST_TEST_CASE("tab advice: the smear campaign the computer would run, on the council nominee you oppose or on a foe") {
    s_scope scope;
    s_actions_scope actions;
    test::s_saved_value<bool> kompromat{secrets::council_kompromat};
    secrets::council_kompromat = true;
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
    // The computer does not wait for a session: against an enemy, or an empire it dislikes.
    diplodef::next_council_meeting_turn = 260;
    DOCTEST_CHECK(Has_Text_(Text_Of_(Advice_(), mentat::ADVICE_SMEAR), "You are at war with the empire of Bbbb"));
    state.players[0].treaty[1] = 0;
    state.players[1].treaty[0] = 0;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_SMEAR));
    state.players[0].relations[1] = -30;
    state.players[1].relations[0] = -30;
    DOCTEST_CHECK(Has_Text_(Text_Of_(Advice_(), mentat::ADVICE_SMEAR), "Relations with the empire of Bbbb are bad (-30)"));
    state.players[0].relations[1] = 0;
    state.players[1].relations[0] = 0;
    War_(&state, 0, 1);
    // A campaign ordered already, too few points, no spies: none.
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
    // The other nominee is smeared at peace too, before the session only; an ally never.
    state.players[0].spies[1] = 2;
    state.players[0].treaty[1] = 3;
    state.players[1].treaty[0] = 3;
    DOCTEST_CHECK(Has_Text_(Text_Of_(Advice_(), mentat::ADVICE_SMEAR), "council session"));
    diplodef::next_council_meeting_turn = 260;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_SMEAR));
    diplodef::next_council_meeting_turn = 203;
    state.players[0].treaty[1] = 2;
    state.players[1].treaty[0] = 2;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_SMEAR));
    secrets::smear = false;
    War_(&state, 0, 1);
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_SMEAR));
}

DOCTEST_TEST_CASE("tab advice: a secret you hold is used as the computer uses its own, by the ruler's character") {
    s_scope scope;
    s_actions_scope actions;
    test::s_saved_value<bool> kompromat{secrets::council_kompromat};
    test::s_saved_value<bool> bribery{ambition::council_bribery};
    secrets::council_kompromat = false;
    ambition::council_bribery = true;
    test::s_game_state state;
    Setup_(&state);
    Both_Contact_(&state, 0, 2);
    Both_Contact_(&state, 1, 2);
    state.players[1].sneak_attack_planet = 0;  // Bbbb plans to attack Dddd
    state.players[1].sneak_attack_player = 3;
    state.players[2].bc = 500;
    state.players[3].bc = 500;
    DOCTEST_REQUIRE(secrets::Learn(0, secrets::KIND_PLAN, 1, 3, -1));
    // The honorable sell it to the victim, fresh as it is.
    state.players[0].personality = PLAYER_PERSONALITY_HONORABLE;
    std::vector<mentat::s_advice> advice = Advice_(mentat::DETAIL_BRIEF);
    const mentat::s_advice* sell = Find_(advice, mentat::ADVICE_SECRET_SELL);
    DOCTEST_REQUIRE(sell != nullptr);
    DOCTEST_CHECK_FALSE(sell->estimate);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(sell->text), "Espionage tab: sell the secret of the empire of Bbbb to the empire of Dddd."));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(sell->why), "earns you 50 BC"));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(sell->why), "stale in 30 turns"));
    DOCTEST_CHECK_FALSE(Has_Text_(Advice_Texts_(advice), "{"));
    advice = Advice_(mentat::DETAIL_DETAILED);
    DOCTEST_REQUIRE(Has_Kind_(advice, mentat::ADVICE_SECRET_SELL));
    DOCTEST_CHECK(Find_(advice, mentat::ADVICE_SECRET_SELL)->estimate);
    // Dddd is poor: the lower levels do not know it, the detailed one makes the secret public, as the computer does.
    state.players[3].bc = 10;
    DOCTEST_CHECK(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_SECRET_SELL));
    advice = Advice_(mentat::DETAIL_DETAILED);
    DOCTEST_REQUIRE(Has_Kind_(advice, mentat::ADVICE_SECRET_PUBLIC));
    DOCTEST_CHECK(Has_Text_(Text_Of_(advice, mentat::ADVICE_SECRET_PUBLIC), "cannot pay"));
    // Blackmail: the ruthless for tribute, the aggressive for a technology, the xenophobic for the vote where you are a nominee.
    state.players[0].personality = PLAYER_PERSONALITY_RUTHLESS;
    DOCTEST_CHECK(Has_Text_(Text_Of_(Advice_(), mentat::ADVICE_SECRET_BLACKMAIL), "(Blackmail: tribute)"));
    state.players[0].personality = PLAYER_PERSONALITY_AGGRESSIVE;
    DOCTEST_CHECK(Has_Text_(Text_Of_(Advice_(), mentat::ADVICE_SECRET_BLACKMAIL), "(Blackmail: technology)"));
    state.players[0].personality = PLAYER_PERSONALITY_XENOPHOBIC;
    DOCTEST_CHECK(Has_Text_(Text_Of_(Advice_(), mentat::ADVICE_SECRET_BLACKMAIL), "(Blackmail: tribute)"));
    // The erratic sell it to a third empire that thinks ill of the owner, or make it public.
    state.players[0].personality = PLAYER_PERSONALITY_ERRATIC;
    advice = Advice_();
    DOCTEST_REQUIRE(Has_Kind_(advice, mentat::ADVICE_SECRET_PUBLIC));
    DOCTEST_CHECK(Has_Text_(Text_Of_(advice, mentat::ADVICE_SECRET_PUBLIC), "no buyer"));
    state.players[2].relations[1] = -40;
    advice = Advice_();
    DOCTEST_REQUIRE(Has_Kind_(advice, mentat::ADVICE_SECRET_SELL_THIRD));
    DOCTEST_CHECK(Has_Text_(Text_Of_(advice, mentat::ADVICE_SECRET_SELL_THIRD), "buyer: the empire of Cccc"));
    DOCTEST_CHECK_FALSE(Has_Text_(Advice_Texts_(advice), "{"));
    // An empire bound to defend you is not blackmailed.
    state.players[0].personality = PLAYER_PERSONALITY_RUTHLESS;
    pacts::Sign_Pact(0, 1, 3);
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_SECRET_BLACKMAIL));
    pacts::End_Pact(0, 1, "test");
    DOCTEST_REQUIRE(Has_Kind_(Advice_(), mentat::ADVICE_SECRET_BLACKMAIL));
    // An order given, no human actions, gone stale, another's secret: none.
    orders::State()->count = 1;
    orders::State()->order[0].kind = orders::KIND_SECRET;
    orders::State()->order[0].player = 0;
    orders::State()->order[0].target = 0;
    orders::State()->order[0].op = orders::SECRET_BLACKMAIL_TRIBUTE;
    orders::State()->order[0].value = secrets::Slots()[0].learned;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_SECRET_BLACKMAIL));
    orders::Clear();
    orders::enabled = false;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_SECRET_BLACKMAIL));
    orders::enabled = true;
    MOX::stardate += secrets::SECRET_TURNS;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_SECRET_BLACKMAIL));
    MOX::stardate -= secrets::SECRET_TURNS;
    secrets::Slots()[0].holder = 2;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_SECRET_BLACKMAIL));
    secrets::Slots()[0].holder = 0;
    // A session is near and you are a nominee: the xenophobic want the vote; a secret of the other nominee goes public before it.
    Council_(&state);
    secrets::Slots()[0].learned = MOX::stardate - 5;
    state.players[0].personality = PLAYER_PERSONALITY_XENOPHOBIC;
    DOCTEST_CHECK(Has_Text_(Text_Of_(Advice_(), mentat::ADVICE_SECRET_BLACKMAIL), "(Blackmail: council vote)"));
    secrets::council_kompromat = true;
    advice = Advice_();
    DOCTEST_REQUIRE(Has_Kind_(advice, mentat::ADVICE_SECRET_PUBLIC));
    DOCTEST_CHECK(Has_Text_(Text_Of_(advice, mentat::ADVICE_SECRET_PUBLIC), "council session"));
    DOCTEST_CHECK_FALSE(Has_Text_(Advice_Texts_(advice), "{"));
}

DOCTEST_TEST_CASE("tab advice: declare the rival the computer would, the empire that leads the galaxy") {
    s_scope scope;
    s_actions_scope actions;
    s_weapon_scope weapons;
    s_hull_scope hulls;
    test::s_game_state state;
    Setup_(&state);
    Hulls_(&state, 0, 1, 0);
    Hulls_(&state, 1, 2, 1);
    War_(&state, 0, 1);
    Quiet_(&state, 0, 1, 10);
    state.players[0].within_range[1] = 1;
    std::vector<mentat::s_advice> advice = Advice_();
    DOCTEST_REQUIRE(Has_Kind_(advice, mentat::ADVICE_PEACE));  // the war is lost: the advisor names Bbbb its main rival
    DOCTEST_CHECK_FALSE(Has_Kind_(advice, mentat::ADVICE_RIVAL));  // asked for peace, not provoked (the author's game)
    // Just after the declaration its ambassador turns yours away: the line says for how long.
    state.players[0].peace_modifier[1] = -130;
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Find_(Advice_(), mentat::ADVICE_PEACE)->text), "receives no ambassadors yet: propose peace in 4 turns."));
    state.players[0].peace_modifier[1] = -90;
    DOCTEST_CHECK_FALSE(Has_Text_(mentat::Utf8(Find_(Advice_(), mentat::ADVICE_PEACE)->text), "receives no ambassadors"));
    Hulls_(&state, 4, 1, 0);  // an even war: no peace to ask for
    advice = Advice_();
    DOCTEST_CHECK_FALSE(Has_Kind_(advice, mentat::ADVICE_PEACE));
    DOCTEST_CHECK_FALSE(Has_Kind_(advice, mentat::ADVICE_RIVAL));  // the strategy has nothing more against Bbbb than the war
    Colonies_Of_(&state, 1, 8);  // it leads the galaxy: hostile, and the rival
    advice = Advice_();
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
    state.players[0].relations[1] = 50;
    state.players[0].relations[3] = -30;  // you both think ill of Dddd
    state.players[1].relations[0] = 50;
    state.players[1].relations[3] = -30;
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
    // The computer in your place would not: you are cool towards Bbbb, or have nothing against Dddd.
    state.players[0].relations[1] = 15;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_DEFENCE_PACT));
    state.players[0].relations[1] = 50;
    state.players[0].relations[3] = 0;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_DEFENCE_PACT));
    state.players[0].relations[3] = -30;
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
    s_hull_scope hulls;
    Both_Contact_(&state, 1, 3);
    Hulls_(&state, 0, 1, 1);  // a warship each seen, and two of yours
    Hulls_(&state, 1, 1, 3);
    Hulls_(&state, 2, 2, 0);
    state.players[0].within_range[1] = 1;
    state.players[0].total_ship_strength[1] = 10;  // the turn's own reckoning, for the tab: twice Bbbb's strength against you
    state.players[0].relations[1] = 50;            // on good terms, and Dddd, disliked, threatens Bbbb
    state.players[0].relations[3] = -20;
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
    Hulls_(&state, 4, 1, 0);
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_GUARANTEE));
    state.ships[3].owner = 0;
    state.ships[2].owner = 0;
    DOCTEST_CHECK(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_GUARANTEE));
    pacts::guarantees_max = 0;  // no slot: the tab refuses
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_GUARANTEE));
    pacts::guarantees_max = 2;
    state.players[0].relations[1] = 0;  // no friend: the computer would not
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_GUARANTEE));
    state.players[0].relations[1] = 50;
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
    state.players[3].within_range[0] = 1;
    // Nobody threatens you: the computer asks for no overlord.
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_PROTECTION));
    // Ill disposed itself, Dddd is the danger and no protector.
    state.players[0].relations[3] = -20;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_PROTECTION));
    state.players[0].relations[3] = 0;
    // Any war is a danger, to the computer and to you.
    War_(&state, 0, 1);
    for (const uint8_t level : {mentat::DETAIL_BRIEF, mentat::DETAIL_MEDIUM}) {
        const std::vector<mentat::s_advice> advice = Advice_(level);
        const mentat::s_advice* ask = Find_(advice, mentat::ADVICE_PROTECTION);
        DOCTEST_REQUIRE(ask != nullptr);
        DOCTEST_CHECK_FALSE(ask->estimate);
        DOCTEST_CHECK(Has_Text_(mentat::Utf8(ask->text), "Diplomacy tab: ask the empire of Dddd for protection."));
        DOCTEST_CHECK_FALSE(Has_Text_(mentat::Utf8(ask->why), "estimate"));
        DOCTEST_CHECK(Has_Text_(mentat::Utf8(ask->why), "You are at war with the empire of Bbbb"));
        DOCTEST_CHECK(Has_Text_(mentat::Utf8(ask->why), "goes to war with anyone who attacks its vassal. The price: 10% of your income"));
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
    // Under 200 BC the computer keeps its money. No spies there, an order given already, not at war, the mechanic off: the tab refuses.
    state.players[0].bc = 199;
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
    // The computer hires them against a neighbour it dislikes too; the tab lets a human at war only.
    state.players[0].relations[1] = -30;
    DOCTEST_CHECK(world_events::Hire_Target(0) == 1);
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
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Find_(advice, mentat::ADVICE_MARRY)->why), "while it lasts. The chance of a yes is 50%; a no costs nothing. The answer comes in "));
    // Bbbb thinks too little of you: the lower levels do not know it, the detailed one says nothing.
    state.players[1].relations[0] = 5;
    DOCTEST_CHECK(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_MARRY));
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_DETAILED), mentat::ADVICE_MARRY));
    state.players[1].relations[0] = 70;
    // Your own relations too cool, no treaty, married already, an order given, the mechanic off: none.
    state.players[0].relations[1] = 29;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_MARRY));
    state.players[0].relations[1] = 30;  // as the computers marry each other
    DOCTEST_CHECK(Has_Kind_(Advice_(mentat::DETAIL_BRIEF), mentat::ADVICE_MARRY));
    state.players[0].treaty[1] = 0;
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

DOCTEST_TEST_CASE("m2d advice: a secret clause with a friend against an empire both think ill of, the computer's opinion only at the detailed level") {
    s_scope scope;
    s_actions_scope actions;
    s_weapon_scope weapons;
    test::s_game_state state;
    Setup_(&state);
    Both_Contact_(&state, 1, 3);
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
    state.players[0].relations[3] = -10;  // you do not think ill enough of Dddd
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_CLAUSE));
    state.players[0].relations[3] = -20;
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

DOCTEST_TEST_CASE("m2d advice: declare the embargo the computer would, with no treaty to lose; leave yours where it lifts its own") {
    s_scope scope;
    s_actions_scope actions;
    s_weapon_scope weapons;
    s_hull_scope hulls;
    test::s_game_state state;
    Setup_(&state);
    // Declare: relations are poor and it has a bad name (a treaty it broke with you), no treaty to lose, no stronger than you.
    state.players[0].relations[1] = -60;
    state.players[0].broken_treaties_modifier[1] = -1;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_EMBARGO));  // its fleet is unknown
    Hulls_(&state, 0, 1, 0);
    Hulls_(&state, 1, 1, 1);
    std::vector<mentat::s_advice> advice = Advice_(mentat::DETAIL_MEDIUM);
    const mentat::s_advice* declare = Find_(advice, mentat::ADVICE_EMBARGO);
    DOCTEST_REQUIRE(declare != nullptr);
    DOCTEST_CHECK_FALSE(declare->estimate);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(declare->text), "Diplomacy tab: declare an embargo on the empire of Bbbb."));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(declare->why), "bad name and you are not on good terms (-60)"));
    DOCTEST_CHECK(Has_Kind_(Advice_(mentat::DETAIL_DETAILED), mentat::ADVICE_EMBARGO));
    state.players[0].trade_treaty[1] = 1;  // something to lose
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_EMBARGO));
    state.players[0].trade_treaty[1] = 0;
    state.players[0].broken_treaties_modifier[1] = 0;  // no bad name: the tab refuses
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_EMBARGO));
    state.players[0].broken_treaties_modifier[1] = -1;
    state.players[0].relations[1] = 0;  // the computer names nobody it does not dislike
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_EMBARGO));
    state.players[0].relations[1] = -60;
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

    // Leave: you declared the embargo on Dddd long ago and are on good terms again.
    state.players[0].relations[3] = 1;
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
    // No good terms, another empire declared it, three wars on Dddd, a council embargo, too soon: none.
    state.players[0].relations[3] = 0;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_EMBARGO_LEAVE));
    state.players[0].relations[3] = 1;
    embargo::Record(3)->initiator = 2;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_EMBARGO_LEAVE));
    embargo::Record(3)->initiator = 0;
    DOCTEST_CHECK_FALSE(embargo::Would_Lift(3, 1, 3));
    DOCTEST_CHECK(embargo::Would_Lift(3, 1, 2));
    embargo::Record(3)->by_council = 1;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_EMBARGO_LEAVE));
    embargo::Record(3)->by_council = 0;
    embargo::Record(3)->start = MOX::stardate;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_EMBARGO_LEAVE));
    embargo::Record(3)->start = 0;
    DOCTEST_REQUIRE(Has_Kind_(Advice_(mentat::DETAIL_MEDIUM), mentat::ADVICE_EMBARGO_LEAVE));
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

DOCTEST_TEST_CASE("the proof of a frame-up is advised once the culprit is known, with the answer the engine foretells") {
    s_scope scope;
    s_actions_scope actions;
    s_weapon_scope weapons;
    test::s_game_state state;
    Setup_(&state);
    test::s_saved_value<bool> trail{frame_trail::enabled};
    frame_trail::enabled = true;
    frame_trail::Clear();
    state.players[0].spies[0] = 4;
    state.players[3].relations[0] = state.players[0].relations[3] = 8;
    frame_trail::On_Framed(1, 3, 0, frame_trail::DEED_THEFT, 7, -1, -9, 20);
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_PROOF));  // nobody knows who it was
    const int32_t dice[2] = {10, 10};
    DOCTEST_REQUIRE(frame_trail::Investigate(0, dice));
    const mentat::s_advice* proof = nullptr;
    std::vector<mentat::s_advice> advice = Advice_();
    proof = Find_(advice, mentat::ADVICE_PROOF);
    DOCTEST_REQUIRE(proof != nullptr);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(proof->text), "Diplomacy tab: prove to the empire of Dddd that you were framed by the empire of Bbbb."));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(proof->why), "will rise by 12, and it will blame the empire of Bbbb"));

    // It went to war over the frame: the engine foretells peace or a war that goes on.
    const auto graph = [](s_player& p, int32_t value) {
        for (int8_t* history : {p.fleet_history, p.tech_history, p.population_history}) std::fill_n(history, std::size(p.fleet_history), static_cast<int8_t>(value));
    };
    state.players[3].treaty[0] = state.players[0].treaty[3] = 5;
    state.players[3].last_bad_diplomatic_incident[0] = 2;
    graph(state.players[3], 40);
    graph(state.players[0], 60);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Find_(advice = Advice_(), mentat::ADVICE_PROOF)->why), "it will make peace at once"));
    graph(state.players[3], 120);
    graph(state.players[0], 10);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Find_(advice = Advice_(), mentat::ADVICE_PROOF)->why), "so it will go on"));
    state.players[3].last_bad_diplomatic_incident[0] = 9;  // a war for another cause: the computer keeps the proof
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_PROOF));

    // The act itself, by the button of the tab.
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_PROOF, 0, 3) == orders::DIP_OK);
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_PROOF, 0, 1) == orders::DIP_NO_PROOF);
    DOCTEST_CHECK(orders::Dip_Do(orders::DIP_PROOF, 0, 3, -1) == orders::DIP_OK);
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_PROOF, 0, 3) == orders::DIP_NO_PROOF);
    frame_trail::enabled = false;
    DOCTEST_CHECK(orders::Dip_Why(orders::DIP_PROOF, 0, 3) == orders::DIP_OFF);
    frame_trail::Clear();
}

DOCTEST_TEST_CASE("m2d advice: drop the rival where the computer would: a treaty, good relations again, another rival by the strategy") {
    s_scope scope;
    s_actions_scope actions;
    s_weapon_scope weapons;
    test::s_game_state state;
    Setup_(&state);
    state.players[0].treaty[1] = 0;
    state.players[1].treaty[0] = 0;
    rivalry::Declare(0, 1);
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_RIVAL_DROP));  // no treaty, no friend
    Ours_(&state, 3, 3);  // much stronger than it: no reason of the computer's
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_RIVAL_DROP));
    // Good relations again.
    state.players[0].relations[1] = 20;
    std::vector<mentat::s_advice> advice = Advice_(mentat::DETAIL_BRIEF);
    const mentat::s_advice* drop = Find_(advice, mentat::ADVICE_RIVAL_DROP);
    DOCTEST_REQUIRE(drop != nullptr);
    DOCTEST_CHECK_FALSE(drop->estimate);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(drop->text), "Diplomacy tab: drop your rivalry with the empire of Bbbb."));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(drop->why), "are no longer hostile (20)"));
    DOCTEST_CHECK(Has_Kind_(Advice_(mentat::DETAIL_DETAILED), mentat::ADVICE_RIVAL_DROP));
    state.players[0].relations[1] = 0;
    // At peace: the rivalry only sours it.
    state.players[0].treaty[1] = 3;
    state.players[1].treaty[0] = 3;
    advice = Advice_(mentat::DETAIL_BRIEF);
    DOCTEST_REQUIRE(Has_Kind_(advice, mentat::ADVICE_RIVAL_DROP));
    DOCTEST_CHECK(Has_Text_(Text_Of_(advice, mentat::ADVICE_RIVAL_DROP), "have a treaty"));
    DOCTEST_CHECK_FALSE(Has_Text_(Advice_Texts_(advice), "{"));
    War_(&state, 0, 1);
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_RIVAL_DROP));
    // A lost war with Dddd: the strategy names it the main rival.
    state.players[0].treaty[1] = 0;
    state.players[1].treaty[0] = 0;
    War_(&state, 0, 3);
    Fleet_(&state, 6, 8, 3);
    advice = Advice_();
    DOCTEST_REQUIRE(Has_Kind_(advice, mentat::ADVICE_RIVAL_DROP));
    DOCTEST_CHECK(Has_Text_(Text_Of_(advice, mentat::ADVICE_RIVAL_DROP), "The empire of Dddd threatens you more now than Bbbb"));
    rivalry::Drop(0);  // no rival: nothing to drop
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_RIVAL_DROP));
    rivalry::Declare(0, 1);
    orders::enabled = false;
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_RIVAL_DROP));
}

DOCTEST_TEST_CASE("m2d advice: arm pirates at an enemy's colony where the computer would") {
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
    DOCTEST_CHECK(Has_Text_(Text_Of_(advice, mentat::ADVICE_PIRATES_ARM), "will prey on it"));
    DOCTEST_CHECK_FALSE(Has_Text_(Advice_Texts_(advice), "{"));
    DOCTEST_CHECK(Has_Kind_(Advice_(mentat::DETAIL_DETAILED), mentat::ADVICE_PIRATES_ARM));
    state.players[0].personality = PLAYER_PERSONALITY_PACIFIST;  // only the fierce arm them, the others pay for a raid
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_PIRATES_ARM));
    state.players[0].personality = PLAYER_PERSONALITY_RUTHLESS;
    DOCTEST_REQUIRE(Has_Kind_(Advice_(), mentat::ADVICE_PIRATES_ARM));
    state.players[0].spies[1] = 0;  // no spies there: the tab refuses
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_PIRATES_ARM));
    state.players[0].spies[1] = 1;
    state.players[0].bc = 249;  // the computer keeps 150 BC after paying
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
        Hulls_(state, 0, 1, 0);
        Hulls_(state, 1, 3, 1);
        Hulls_(state, 4, 1, 3);  // a friend half as strong as you, threatened by Bbbb: a guarantee
        Hulls_(state, 5, 1, 2);
        Hulls_(state, 6, 1, 0);
        state->players[0].relations[1] = -60;
        state->players[0].relations[3] = 70;
        state->players[0].total_ship_strength[3] = 10;
        state->players[3].relations[0] = 70;
        state->players[3].relations[1] = -30;
        state->players[0].relations[2] = -20;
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
    for (const mentat::e_advice kind : {mentat::ADVICE_NET_DATA, mentat::ADVICE_COUNTER_HEIGHTEN, mentat::ADVICE_SMEAR,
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
        state->players[0].relations[1] = -60;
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
        state->players[0].personality = PLAYER_PERSONALITY_HONORABLE;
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
    const auto prove = [](test::s_game_state& state, const std::vector<mentat::e_advice>& kinds) {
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
    prove(state, {mentat::ADVICE_CLAUSE, mentat::ADVICE_VASSAL_FREE, mentat::ADVICE_PIRATES_ARM});
    M2d_Scenario_B_(&state);
    prove(state, {mentat::ADVICE_EMBARGO_LEAVE, mentat::ADVICE_RIVAL_DROP, mentat::ADVICE_SECRET_SELL});
    // An embargo: the strategy must not wish to make up with the enemy, as it does above.
    s_actions_scope::Clear_();
    test::s_game_state embargoed;
    Setup_(&embargoed);
    War_(&embargoed, 0, 1);
    Ours_(&embargoed, 0, 1);
    Fleet_(&embargoed, 1, 1, 1);
    embargoed.players[0].relations[1] = -60;
    embargoed.players[0].broken_treaties_modifier[1] = -1;
    prove(embargoed, {mentat::ADVICE_EMBARGO});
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
        "net_data", "counter_agent", "resident", "saboteur", "counter_heighten", "counter_normal", "smear", "secret_public", "secret_blackmail",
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
        TECHDATA::technology_fields[field].next_field_id = TECH_FIELD_COMPUTERS;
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

    std::string Why_Of_(const std::vector<mentat::s_advice>& advice, mentat::e_advice kind) {
        const mentat::s_advice* line = Find_(advice, kind);
        return line == nullptr ? std::string() : mentat::Utf8(line->why);
    }

    std::vector<mentat::s_advice> Economy_(int32_t planets = 0, int32_t sites = 0, const mentat::s_computer_turn& turn = {}) {
        std::vector<mentat::s_advice> advice;
        mentat::Economy_Advice(0, planets, sites, turn, &advice);
        return advice;
    }
} // namespace

DOCTEST_TEST_SUITE("mentat economy") {

DOCTEST_TEST_CASE("bankruptcy: when the treasury runs out and what eats it") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    s_colony& sol = state.colonies[0];
    s_player& me = state.players[0];
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_NONE;
    sol.production[ECON_INDUSTRY] = 10;
    DOCTEST_CHECK(mentat::Trade_Income(sol) == 5);
    Building_(&state, BUILDING_AUTOMATED_FACTORY, 60, "Automated Factory", true);
    // Facts, no order: what is done about it are the computer's own lines on the queues and the colonists.
    sol.producing[0] = BUILDING_AUTOMATED_FACTORY;
    me.surplus_bc = -4;
    me.bc = 5;
    std::vector<mentat::s_advice> advice = Advice_();
    const mentat::s_advice* line = Find_(advice, mentat::ADVICE_BANKRUPT);
    DOCTEST_REQUIRE(line != nullptr);
    DOCTEST_CHECK(mentat::Utf8(line->text) == "Colony: the empire spends more than it earns, the treasury runs out.");
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(line->why), "Treasury 5 BC, income -4 per turn: it runs out in 2 turns."));
    DOCTEST_CHECK_FALSE(Has_Text_(mentat::Utf8(line->why), "command points"));
    DOCTEST_CHECK(line->orders.empty());
    me.surplus_bc = -9;
    me.command_points = 5;
    me.command_points_used = 6;
    DOCTEST_CHECK(Has_Text_(Why_Of_(Advice_(), mentat::ADVICE_BANKRUPT), "The fleet uses 6 of 5 command points"));
}

DOCTEST_TEST_CASE("economy: a settling ship the computer lands or sends, in words") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    state.planets[1].star_index = 0;
    state.planets[1].colony_index = -1;
    state.planets[1].planet_type = PLANET_TYPE_PLANET;
    state.planets[1].mineral_class = 4;
    MOX::planet_count = 2;
    MOX::NUM_STARS = 2;
    strcpy(state.stars[1].name, "Vega");
    const std::string world = mentat::Planet_Name(1);
    DOCTEST_CHECK_FALSE(Has_Kind_(Economy_(2, 1), mentat::ADVICE_ECON_EXPAND));  // the computer lands nothing
    mentat::s_computer_turn turn;
    turn.settlers = {{.ship = 0, .from = 0, .star = 0, .planet = 1}};
    // In the ship's own system the fleet window settles it (the author's game on turn 47: the dialog at Galos was closed, the game does
    // not ask again, and the line said "send").
    std::vector<mentat::s_advice> advice = Economy_(2, 0, turn);
    DOCTEST_CHECK(Line_Of_(advice, mentat::ADVICE_ECON_EXPAND) == "Fleet: 1 settling ship waits in orbit, and the free world " + world +
        " lies in the same system: select the fleet at Sol and press the colonize button.");
    DOCTEST_REQUIRE(Find_(advice, mentat::ADVICE_ECON_EXPAND)->orders.size() == 1);
    DOCTEST_CHECK(Find_(advice, mentat::ADVICE_ECON_EXPAND)->orders[0].target == 0);
    turn.settlers[0].from = 1;
    advice = Economy_(2, 0, turn);
    DOCTEST_CHECK(Has_Text_(Line_Of_(advice, mentat::ADVICE_ECON_EXPAND),
        ("send the colony ship to " + world + ", the most valuable of the free planets in reach for your race.").c_str()));
    DOCTEST_CHECK(Has_Text_(Why_Of_(advice, mentat::ADVICE_ECON_EXPAND), ("a worker makes " + std::to_string(COLCALC::minerals_per_mine[4]) + " production").c_str()));
    DOCTEST_CHECK(Has_Text_(Why_Of_(advice, mentat::ADVICE_ECON_EXPAND), "of the 2 free planets in reach this one comes out best"));
    DOCTEST_CHECK(Has_Text_(Why_Of_(Economy_(1, 0, turn), mentat::ADVICE_ECON_EXPAND), "It is the only free planet in reach."));
    // An outpost: at the ship's star, elsewhere, on a planet that brings new stars within range.
    state.planets[1].planet_type = PLANET_TYPE_ASTEROID;
    turn.settlers = {{.ship = 0, .outpost = true, .from = 0, .star = 0, .planet = 1}};
    DOCTEST_CHECK(Has_Text_(Line_Of_(Economy_(0, 1, turn), mentat::ADVICE_ECON_EXPAND), "select the fleet at Sol and press BUILD OUTPOST."));
    turn.settlers[0].from = 1;
    advice = Economy_(0, 2, turn);
    DOCTEST_CHECK(Has_Text_(Line_Of_(advice, mentat::ADVICE_ECON_EXPAND), ("send the outpost ship to " + mentat::Planet_Name(1) + ".").c_str()));
    DOCTEST_CHECK(Has_Text_(Why_Of_(advice, mentat::ADVICE_ECON_EXPAND), "Of the 2 free outpost sites in reach it lies farthest from your colonies"));
    state.planets[1].planet_type = PLANET_TYPE_PLANET;
    turn.settlers[0].opens = 3;
    DOCTEST_CHECK(Has_Text_(Line_Of_(Economy_(1, 0, turn), mentat::ADVICE_ECON_EXPAND), "3"));
    // One line a ship.
    turn.settlers.push_back(turn.settlers[0]);
    advice = Economy_(1, 0, turn);
    DOCTEST_CHECK(std::count_if(advice.begin(), advice.end(), [](const mentat::s_advice& a) { return a.kind == mentat::ADVICE_ECON_EXPAND; }) == 2);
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
    DOCTEST_REQUIRE(advice.size() >= 4);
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
    state.planets[1].planet_type = PLANET_TYPE_PLANET;
    MOX::planet_count = 2;
    mentat::s_computer_turn turn;
    for (const bool outpost : {false, true}) {
        for (const int32_t from : {0, 1}) turn.settlers.push_back({.ship = 0, .outpost = outpost, .from = from, .star = 0, .planet = 1, .opens = from});
    }
    const std::vector<mentat::s_advice> all = Economy_(2, 2, turn);
    DOCTEST_CHECK(all.size() == 4);
    const std::string ru = Advice_Texts_(all);
    DOCTEST_CHECK_FALSE(Has_Text_(ru, "{"));
    DOCTEST_CHECK_FALSE(Has_Text_(ru, "mentat."));
    DOCTEST_CHECK_FALSE(Has_Text_(ru, "\xD1\x91"));      // no yo
    DOCTEST_CHECK_FALSE(Has_Text_(ru, "\xD0\x81"));
    DOCTEST_CHECK_FALSE(Has_Text_(ru, "\xC2\xAB"));      // no guillemets
    DOCTEST_CHECK_FALSE(Has_Text_(ru, "\xC2\xBB"));
    DOCTEST_CHECK_FALSE(Has_Text_(ru, "\xE2\x80\x94"));  // no em dash
    DOCTEST_CHECK(Has_Text_(ru, "Флот: "));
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
    // The six basic fields known, none in work: the computer's choice runs.
    for (const int field : {TECH_FIELD_NUCLEAR_FISSION, TECH_FIELD_COLD_FUSION, TECH_FIELD_PHYSICS, TECH_FIELD_ENGINEERING, TECH_FIELD_CHEMISTRY,
             TECH_FIELD_ELECTRONICS}) {
        state.players[0].tech_fields[field] = 3;
    }
    state.players[0].current_research_field = 0;

    const std::vector<mentat::s_advice> check = Advice_();
    for (const mentat::e_advice kind : {mentat::ADVICE_ECON_IDLE, mentat::ADVICE_ECON_NO_RESEARCH}) {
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
    (void)Economy_(1, 1);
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

    // The computer's turn in the human's place, as the advice works it out.
    mentat::s_computer_turn Computed_() {
        mentat::s_read_only_scope read_only;
        mentat::s_advice_input in;
        DOCTEST_REQUIRE(mentat::Advice_Input(0, &in));
        return in.turn;
    }

    std::vector<mentat::s_advice> Explore_() {
        std::vector<mentat::s_advice> advice;
        mentat::Economy_Advice(0, 0, 0, Computed_(), &advice);
        return advice;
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
    // The chain ends, as every chain of the game does, in a field researched again and again (COLCALC::Advance_Player_Field).
    void Field_(test::s_game_state* state, int field, const char* name, int cost, int app, const char* app_name) {
        TECHDATA::technology_fields[field].name = const_cast<char*>(name);
        TECHDATA::technology_fields[field].cost = static_cast<uint32_t>(cost);
        TECHDATA::technology_fields[field].tech[0] = static_cast<int16_t>(app);
        TECHDATA::technology_fields[field].next_field_id = TECH_FIELD_COMPUTERS;
        TECHDATA::technology_applications[app].name = const_cast<char*>(app_name);
        TECHDATA::technology_applications[app].tech_field_id = static_cast<int16_t>(field);
        state->players[0].tech_fields[field] = 2;
        state->players[0].tech_applications[app] = TECH_RESEARCH_STATUS_AVAILABLE;
    }

    // The six fields every empire learns first are known (newtech::All_Gray_Boxes_Researched).
    void Basics_(test::s_game_state* state) {
        for (const int field : {TECH_FIELD_NUCLEAR_FISSION, TECH_FIELD_COLD_FUSION, TECH_FIELD_PHYSICS, TECH_FIELD_ENGINEERING, TECH_FIELD_CHEMISTRY,
                 TECH_FIELD_ELECTRONICS}) {
            state->players[0].tech_fields[field] = 3;
        }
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
        "No new treaty in view: with the empire of Bbbb (relations 0) it is too early to ask.");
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

DOCTEST_TEST_CASE("recommend: research - the computer's weights order the fields; one line a field; food and range stand over them") {
    s_scope scope;
    s_recommend_scope tables;
    test::s_game_state state;
    Setup_(&state);
    s_player& me = state.players[0];
    Basics_(&state);
    me.research_produced = 10;
    me.current_research_field = 0;
    MOX::NUM_STARS = 1;
    state.stars[0].visited = 1;
    Building_(&state, BUILDING_RESEARCH_LAB, 60, "Research Laboratory", false, TECH_FIELD_OPTRONICS);
    Field_(&state, TECH_FIELD_OPTRONICS, "Optronics", 10, 100 + BUILDING_RESEARCH_LAB, "Research Laboratory");
    TECHDATA::technology_fields[TECH_FIELD_OPTRONICS].tech[1] = TECH_APP_ROBO_MINERS;
    TECHDATA::technology_applications[TECH_APP_ROBO_MINERS].name = const_cast<char*>("Optronic Computer");
    TECHDATA::technology_applications[TECH_APP_ROBO_MINERS].tech_field_id = TECH_FIELD_OPTRONICS;
    me.tech_applications[TECH_APP_ROBO_MINERS] = TECH_RESEARCH_STATUS_AVAILABLE;
    Field_(&state, TECH_FIELD_GALACTIC_NETWORKING, "Far Field", 150, TECH_APP_SPACE_ACADEMY, "Space Academy");
    Food_(&state, 7, 7);
    // The best first, a field once, the reason names what it gives and its turns.
    const std::vector<newtech::s_tech_choice> choices = newtech::Tech_Choices(0);
    DOCTEST_REQUIRE(choices.size() == 3);
    DOCTEST_CHECK(choices[0].weight >= choices[1].weight);
    DOCTEST_CHECK(choices[1].weight >= choices[2].weight);
    DOCTEST_CHECK(choices[0].field != choices[2].field);
    const mentat::s_computer_turn turn = Computed_();
    DOCTEST_REQUIRE(turn.research.size() == 2);
    DOCTEST_CHECK(turn.research[0].application == choices[0].application);
    DOCTEST_CHECK(turn.research[1].field != turn.research[0].field);
    DOCTEST_CHECK(turn.research_now.size() == 2);  // no field set
    mentat::s_recommendations r = Recommend_();
    const auto named = [&turn](size_t i) {
        return std::string(TECHDATA::technology_applications[turn.research[i].application].name) + " (" +
            TECHDATA::technology_fields[turn.research[i].field].name + ").";
    };
    DOCTEST_CHECK(First_(r, mentat::AREA_RESEARCH) == "Science: choose " + named(0));
    DOCTEST_CHECK_FALSE(turn.research[0].most);  // the dice's own likeliest, not the formula's: the reason does not call it the most useful
    DOCTEST_CHECK(Has_Text_(First_Why_(r, mentat::AREA_RESEARCH),
        ("A computer player of your race would most likely take this now: " + std::to_string(turn.research[0].turns) + " turns of research.").c_str()));
    DOCTEST_CHECK(Area_(r, mentat::AREA_RESEARCH)[0]->urgent);
    DOCTEST_REQUIRE(Area_(r, mentat::AREA_RESEARCH).size() == 2);
    DOCTEST_CHECK(mentat::Utf8(Area_(r, mentat::AREA_RESEARCH)[1]->text) == "Science: also fitting: " + named(1));
    DOCTEST_CHECK(Area_(Recommend_(mentat::DETAIL_BRIEF), mentat::AREA_RESEARCH).size() == 1);
    // The panel says the same, and an order goes with it.
    const std::vector<mentat::s_advice> advice = Advice_();
    const mentat::s_advice* line = Find_(advice, mentat::ADVICE_ECON_NO_RESEARCH);
    DOCTEST_REQUIRE(line != nullptr);
    DOCTEST_CHECK(mentat::Utf8(line->text) == First_(r, mentat::AREA_RESEARCH));
    DOCTEST_CHECK(mentat::Utf8(line->why) == First_Why_(r, mentat::AREA_RESEARCH));
    DOCTEST_REQUIRE(line->orders.size() == 1);
    DOCTEST_CHECK(line->orders[0].target == choices[0].field);
    me.research_produced = 0;  // nothing to spend: no hurry
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_NO_RESEARCH));
    me.research_produced = 10;
    // The empire starves and knows no building for food: the field that opens one, whatever its weight.
    Building_(&state, BUILDING_HYDROPONIC_FARM, 80, "Hydroponic Farm", false, TECH_FIELD_ASTRO_BIOLOGY);
    Field_(&state, TECH_FIELD_ASTRO_BIOLOGY, "Astrobiology", 2000, 100 + BUILDING_HYDROPONIC_FARM, "Hydroponic Farm");
    me.surplus_food = -5;
    Food_(&state, 2, 7);
    r = Recommend_();
    DOCTEST_CHECK(First_(r, mentat::AREA_RESEARCH) == "Science: choose Hydroponic Farm (Astrobiology).");
    DOCTEST_CHECK(First_Why_(r, mentat::AREA_RESEARCH) ==
                  "The colonies are short of food (5), and you know no building for it yet: Hydroponic Farm makes some.");
    me.tech_applications[100 + BUILDING_HYDROPONIC_FARM] = TECH_RESEARCH_STATUS_RESEARCHED;  // known: build it, no research
    DOCTEST_CHECK_FALSE(Has_Text_(First_Why_(Recommend_(), mentat::AREA_RESEARCH), "short of food"));
    me.tech_fields[TECH_FIELD_ASTRO_BIOLOGY] = 3;
    me.surplus_food = 0;
    Food_(&state, 7, 7);
    // At peace, under half the stars explored, none unexplored within range: the fuel cells first (the author, 09.12.2026).
    const int16_t range_app = TECH_APP_DEUTERIUM_FUEL_CELLS;
    Field_(&state, TECH_FIELD_ADVANCED_FUSION, "Field Range", 700, range_app, "Deuterium Cells");
    state.stars[0].has_colony = 1;  // player 0's bit: the range is measured from Sol
    for (const int star : {1, 2}) state.stars[star].wormhole_star_id = -1;
    state.stars[1].x = 400;
    state.stars[2].x = 800;
    MOX::NUM_STARS = 3;
    me.ship_range = 4;  // 120 map units, star 1 is 300 away
    r = Recommend_();
    DOCTEST_CHECK(First_(r, mentat::AREA_RESEARCH) == "Science: choose Deuterium Cells (Field Range).");
    DOCTEST_CHECK(First_Why_(r, mentat::AREA_RESEARCH) ==
                  "1 of 3 stars explored, and no unexplored star lies within your ships' range: until the range grows they can "
                  "explore nothing more. More range comes with Deuterium Cells.");
    // The Russian line has no key or placeholder showing.
    text_language::language = text_language::LANGUAGE_RU;
    r = Recommend_();
    for (const mentat::s_recommendation* shown : Area_(r, mentat::AREA_RESEARCH)) {
        const std::string ru = mentat::Utf8(shown->text) + mentat::Utf8(shown->why);
        DOCTEST_CHECK_FALSE(Has_Text_(ru, "mentat."));
        DOCTEST_CHECK_FALSE(Has_Text_(ru, "{"));
        DOCTEST_CHECK(Has_Text_(ru, "Наука: "));
    }
    text_language::language = text_language::LANGUAGE_EN;
    TECHDATA::technology_fields[TECH_FIELD_ADVANCED_FUSION].cost = 900;  // more than 80 turns: the rest first
    DOCTEST_CHECK_FALSE(Has_Text_(First_Why_(Recommend_(), mentat::AREA_RESEARCH), "no unexplored star"));
    TECHDATA::technology_fields[TECH_FIELD_ADVANCED_FUSION].cost = 700;
    me.ship_range = 12;  // star 1 in reach
    DOCTEST_CHECK_FALSE(Has_Text_(First_Why_(Recommend_(), mentat::AREA_RESEARCH), "no unexplored star"));
    me.ship_range = 4;
    War_(&state, 0, 1);  // at war: the weights alone
    DOCTEST_CHECK_FALSE(Has_Text_(First_Why_(Recommend_(), mentat::AREA_RESEARCH), "no unexplored star"));
}

DOCTEST_TEST_CASE("recommend: research - the field in work, what comes after it, and a change of one that takes far too long") {
    s_scope scope;
    s_recommend_scope tables;
    test::s_game_state state;
    Setup_(&state);
    s_player& me = state.players[0];
    Basics_(&state);
    MOX::NUM_STARS = 1;
    state.stars[0].visited = 1;
    Food_(&state, 7, 7);
    me.research_produced = 10;
    me.research_accumulated = 0;
    // Field Now opens Factories; the field after it in the chain (Later) is offered only once Now is done.
    Field_(&state, TECH_FIELD_OPTRONICS, "Field Now", 100, TECH_APP_AUTOMATED_FACTORIES, "Factories");
    TECHDATA::technology_fields[TECH_FIELD_OPTRONICS].next_field_id = TECH_FIELD_POSITRONICS;
    Field_(&state, TECH_FIELD_POSITRONICS, "Field Later", 60, TECH_APP_ROBO_MINERS, "Robo Mining Plant");
    me.tech_fields[TECH_FIELD_POSITRONICS] = 1;
    me.current_research_field = TECH_FIELD_OPTRONICS;
    me.current_research_application = TECH_APP_AUTOMATED_FACTORIES;
    mentat::s_recommendations r = Recommend_();
    DOCTEST_CHECK(First_(r, mentat::AREA_RESEARCH) ==
                  "Science: Field Now is in progress, 14 turns left; next take Robo Mining Plant (Field Later).");
    DOCTEST_CHECK_FALSE(Area_(r, mentat::AREA_RESEARCH)[0]->urgent);
    for (const mentat::s_recommendation* line : Area_(r, mentat::AREA_RESEARCH)) {
        DOCTEST_CHECK_FALSE(Has_Text_(mentat::Utf8(line->text), "Factories"));  // the current field is not offered again
    }
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_RESEARCH));
    DOCTEST_CHECK_FALSE(Has_Kind_(Advice_(), mentat::ADVICE_ECON_NO_RESEARCH));
    DOCTEST_CHECK(Computed_().research_now.empty());
    DOCTEST_CHECK(me.tech_fields[TECH_FIELD_POSITRONICS] == 1);  // read only
    DOCTEST_CHECK(me.tech_applications[TECH_APP_AUTOMATED_FACTORIES] == TECH_RESEARCH_STATUS_AVAILABLE);
    me.research_accumulated = 190;  // done next turn
    r = Recommend_();
    DOCTEST_CHECK(Has_Text_(First_(r, mentat::AREA_RESEARCH), "1 turn left"));
    DOCTEST_CHECK(Area_(r, mentat::AREA_RESEARCH)[0]->urgent);
    me.research_produced = 0;  // no points: no estimate
    me.research_accumulated = 0;
    DOCTEST_CHECK(Has_Text_(First_(Recommend_(), mentat::AREA_RESEARCH), "Field Now gets no research points; next take"));
    {
        // The last field of a branch leads to no other: the game hung here (a bench game, turn 374).
        test::s_saved_value<s_tech_field_data> last{TECHDATA::technology_fields[TECH_FIELD_BIOLOGY]}, none{TECHDATA::technology_fields[TECH_FIELD_XENON_TECHNOLOGY]};
        Field_(&state, TECH_FIELD_BIOLOGY, "Field Last", 100, TECH_APP_BIOLOGY, "Biology");
        TECHDATA::technology_fields[TECH_FIELD_BIOLOGY].next_field_id = TECH_FIELD_XENON_TECHNOLOGY;
        TECHDATA::technology_fields[TECH_FIELD_XENON_TECHNOLOGY].next_field_id = TECH_FIELD_XENON_TECHNOLOGY;
        me.research_produced = 10;
        me.current_research_field = TECH_FIELD_BIOLOGY;
        me.current_research_application = TECH_APP_BIOLOGY;
        DOCTEST_CHECK(Has_Text_(First_(Recommend_(), mentat::AREA_RESEARCH), "Field Last is in progress"));
        DOCTEST_CHECK(me.hyper_advanced_tech[0] == 0);  // read only
        me.tech_fields[TECH_FIELD_BIOLOGY] = 0;
        me.tech_applications[TECH_APP_BIOLOGY] = 0;
        me.current_research_field = TECH_FIELD_OPTRONICS;
        me.current_research_application = TECH_APP_AUTOMATED_FACTORIES;
    }
    // Far longer than the field the computer would take today (the author's save of turn 0: 325 turns of Ion Fission at 3
    // points): the change, with the reason and the turns of both; the points gathered are kept.
    me.research_produced = 10;
    me.research_accumulated = 40;
    Field_(&state, TECH_FIELD_GALACTIC_NETWORKING, "Field Quick", 200, TECH_APP_RESEARCH_LABORATORY, "Research Laboratory");
    const auto turns_of = [&me](int field, int cost) {
        TECHDATA::technology_fields[field].cost = static_cast<uint16_t>(cost);
        me.current_research_field = static_cast<decltype(me.current_research_field)>(field);
        const int32_t turns = COLCALC::Player_N_Turns_Until_Research_Complete(&me);
        me.current_research_field = TECH_FIELD_OPTRONICS;
        return turns;
    };
    const int32_t quick = turns_of(TECH_FIELD_GALACTIC_NETWORKING, 200);
    const int32_t now = turns_of(TECH_FIELD_OPTRONICS, 4000);
    DOCTEST_REQUIRE(now >= 2 * quick);
    r = Recommend_();
    DOCTEST_CHECK(First_(r, mentat::AREA_RESEARCH) ==
                  "Science: change the research: Research Laboratory (Field Quick, " + std::to_string(quick) + " turns) in place of Field Now (" +
                      std::to_string(now) + " turns); click the microscope on the right of the main screen.");
    DOCTEST_CHECK(Has_Text_(First_Why_(r, mentat::AREA_RESEARCH), ("Field Now takes " + std::to_string(now - quick) + " turns more. ").c_str()));
    DOCTEST_CHECK(Has_Text_(First_Why_(r, mentat::AREA_RESEARCH), "kept, and you can come back to Field Now once your science has grown."));
    for (size_t i = 1; i < Area_(r, mentat::AREA_RESEARCH).size(); ++i) {
        DOCTEST_CHECK_FALSE(Has_Text_(mentat::Utf8(Area_(r, mentat::AREA_RESEARCH)[i]->text), "Field Quick"));
    }
    const std::vector<mentat::s_advice> advice = Advice_();
    const mentat::s_advice* change = Find_(advice, mentat::ADVICE_ECON_RESEARCH);
    DOCTEST_REQUIRE(change != nullptr);
    DOCTEST_CHECK(mentat::Utf8(change->text) == First_(r, mentat::AREA_RESEARCH));
    DOCTEST_CHECK(static_cast<uint8_t>(me.current_research_field) == TECH_FIELD_OPTRONICS);  // read only
    DOCTEST_CHECK(me.research_accumulated == 40);
    // No more than 40 turns left: on with it.
    DOCTEST_REQUIRE(turns_of(TECH_FIELD_OPTRONICS, 300) <= 40);
    DOCTEST_CHECK(Has_Text_(First_(Recommend_(), mentat::AREA_RESEARCH), "Field Now is in progress"));
    // Nothing else on the screen, now or after it: the current field alone.
    me.tech_fields[TECH_FIELD_GALACTIC_NETWORKING] = 3;
    TECHDATA::technology_fields[TECH_FIELD_OPTRONICS].next_field_id = TECH_FIELD_COMPUTERS;
    me.tech_applications[TECH_APP_ROBO_MINERS] = 0;
    r = Recommend_();
    DOCTEST_CHECK(Has_Text_(First_(r, mentat::AREA_RESEARCH), "Field Now is in progress"));
}

DOCTEST_TEST_CASE("research: among equal weights what brings something goes first and defence last; other weights keep their order") {
    s_scope scope;
    s_recommend_scope tables;
    test::s_game_state state;
    Setup_(&state);
    // The author's save: Fighter Garrison, Soil Enrichment and Spaceport of one weight, and the first by number was told.
    Building_(&state, BUILDING_FIGHTER_GARRISON, 60, "Fighter Garrison", false, TECH_FIELD_OPTRONICS);
    Building_(&state, BUILDING_SPACEPORT, 80, "Spaceport", false, TECH_FIELD_OPTRONICS);
    const int16_t garrison = 100 + BUILDING_FIGHTER_GARRISON;
    const int16_t spaceport = 100 + BUILDING_SPACEPORT;
    std::vector<newtech::s_tech_choice> choices = {
        {TECH_APP_ROBO_MINERS, 1, 2000}, {garrison, 2, 1348}, {TECH_APP_SPACE_ACADEMY, 4, 1348}, {spaceport, 2, 1348}, {TECH_APP_RESEARCH_LABORATORY, 3, 500}};
    prudence::Peaceful_First(&choices);
    std::vector<int16_t> order;
    for (const newtech::s_tech_choice& choice : choices) order.push_back(choice.application);
    DOCTEST_CHECK(order == std::vector<int16_t>{TECH_APP_ROBO_MINERS, spaceport, TECH_APP_SPACE_ACADEMY, garrison, TECH_APP_RESEARCH_LABORATORY});
}

DOCTEST_TEST_CASE("research: the levels of empires not met do not count for the player; no draw, nothing left behind") {
    s_scope scope;
    s_recommend_scope tables;
    test::s_game_state state;
    Setup_(&state);
    s_player& me = state.players[0];
    Basics_(&state);
    me.research_produced = 10;
    Field_(&state, TECH_FIELD_OPTRONICS, "Optronics", 150, TECH_APP_RESEARCH_LABORATORY, "Research Laboratory");
    Field_(&state, TECH_FIELD_GALACTIC_NETWORKING, "Field Guns", 150, TECH_APP_SPACE_ACADEMY, "Space Academy");
    const auto weights = [] {
        std::vector<uint32_t> out;
        for (const newtech::s_tech_choice& choice : newtech::Tech_Choices(0)) out.push_back(choice.weight);
        return out;
    };
    // A basic field unknown and none of them on offer: no choice, and an end to the search (the original's loop has none).
    me.tech_fields[TECH_FIELD_CHEMISTRY] = 1;
    DOCTEST_CHECK(newtech::Tech_Choices(0).empty());
    me.tech_fields[TECH_FIELD_CHEMISTRY] = 3;
    const uint32_t seed = game_random::Get_Random_Seed();
    newtech::met_rivals_only = true;
    for (int other = 1; other < MAX_PLAYERS; ++other) me.contact[other] = 0;
    const std::vector<uint32_t> before = weights();
    for (int other = 1; other < MAX_PLAYERS; ++other) {
        for (int app = 1; app < TECH_APP_COUNT; ++app) state.players[other].tech_applications[app] = TECH_RESEARCH_STATUS_RESEARCHED;
    }
    DOCTEST_CHECK(weights() == before);
    newtech::met_rivals_only = false;
    (void)Advice_();
    (void)Recommend_();
    DOCTEST_CHECK_FALSE(newtech::met_rivals_only);
    DOCTEST_CHECK(game_random::Get_Random_Seed() == seed);
}

DOCTEST_TEST_CASE("recommend: treaties - a repulsive race makes none, and the area says so") {
    s_scope scope;
    s_recommend_scope tables;
    test::s_game_state state;
    Setup_(&state);
    state.players[0].relations[1] = 70;
    state.players[0].relations[3] = 45;
    state.players[1].traits[TRAIT_REPULSIVE] = 1;
    state.players[3].personality = PLAYER_PERSONALITY_ERRATIC;
    DOCTEST_CHECK(First_(Recommend_(), mentat::AREA_TREATIES) == "Diplomacy: propose a research treaty to Dddd.");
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
    state.players[1].personality = PLAYER_PERSONALITY_PACIFIST;
    state.players[3].personality = PLAYER_PERSONALITY_ERRATIC;
    state.players[0].relations[1] = 70;
    state.players[0].relations[3] = 45;
    state.players[0].trade_treaty[1] = 1;  // trade with Bbbb already
    mentat::s_recommendations r = Recommend_();
    DOCTEST_CHECK(First_(r, mentat::AREA_TREATIES) == "Diplomacy: propose a research treaty to Bbbb.");
    DOCTEST_CHECK(Has_Text_(First_Why_(r, mentat::AREA_TREATIES), "The chance of a yes is about 100%."));
    // One proposal a neighbour, as the computer makes them; brief: the first only.
    const std::vector<const mentat::s_recommendation*> lines = Area_(r, mentat::AREA_TREATIES);
    DOCTEST_REQUIRE(lines.size() >= 2);
    DOCTEST_CHECK(mentat::Utf8(lines[1]->text) == "Diplomacy: propose a research treaty to Dddd.");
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

DOCTEST_TEST_CASE("recommend: spies - with nothing to do the counts, and why the computer trains no more") {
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
        DOCTEST_CHECK(Has_Text_(mentat::Utf8(calm[0]->why), "a computer in your place would train no more now"));
    }
    // Nobody met: nobody to spy on.
    const auto met_1 = state.players[0].contact[1];
    const auto met_3 = state.players[0].contact[3];
    state.players[0].contact[1] = 0;
    state.players[0].contact[3] = 0;
    DOCTEST_CHECK(First_(Recommend_(), mentat::AREA_SPIES) == "You have met no other empire yet: there is no one to spy on.");
    state.players[0].contact[1] = met_1;
    state.players[0].contact[3] = met_3;
}

DOCTEST_TEST_CASE("recommend: the Russian lines have no key, placeholder or forbidden character") {
    s_scope scope;
    s_recommend_scope tables;
    test::s_game_state state;
    Setup_(&state);
    text_language::language = text_language::LANGUAGE_RU;
    state.players[3].personality = PLAYER_PERSONALITY_ERRATIC;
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
    DOCTEST_CHECK(Has_Text_(ru, "Дипломатия: предложите договор об исследованиях: Bbbb."));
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

// ---- "Recommend" R2: the colony plans and the ships (mentat.md 10.2) ----

namespace {
    // The hull and armour tables a design's power reads: hull 0 has 10 strategic hits, hull 2 has 40; armour 0 adds nothing.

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

DOCTEST_TEST_CASE("the turns of a new item count the production in store, as the game's own screen does") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    s_colony& sol = state.colonies[0];
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_NONE;
    sol.producing[0] = COLONY_PRODUCTION_TRADE_GOODS;
    sol.production[ECON_INDUSTRY] = static_cast<int16_t>(sol.maintenance[ECON_INDUSTRY] + 9);
    sol.production_spent = 0;
    sol.bought_outright = 0;
    DOCTEST_CHECK(mentat::Queue_Turns(sol, 22, true) == 3);
    sol.production_spent = 9;  // the refit seen in the game: 22 production at 9 a turn, 9 in store, out in two turns
    DOCTEST_CHECK(mentat::Queue_Turns(sol, 22, true) == 2);
    DOCTEST_CHECK(mentat::Queue_Turns(sol, 22, false) == 2);
    sol.production_spent = 50;
    DOCTEST_CHECK(mentat::Queue_Turns(sol, 22, true) == 1);
    sol.production[ECON_INDUSTRY] = sol.maintenance[ECON_INDUSTRY];
    DOCTEST_CHECK(mentat::Queue_Turns(sol, 22, true) == 0);
}

DOCTEST_TEST_CASE("orbital bases: a base the computer orders is one line, with no second one about the command points") {
    s_scope scope;
    s_recommend_scope tables;
    test::s_game_state state;
    Setup_(&state);
    Basics_(&state);
    // The turn works the points out anew: eight warships are more than the empire starts with.
    for (int i = 0; i < 8; ++i) Ship_(&state, i, 0, 0, 100, 100);
    s_player& me = state.players[0];
    me.command_points = 5;
    me.command_points_used = 8;
    me.surplus_bc = 5;
    s_colony& sol = state.colonies[0];
    sol.buildings[BUILDING_STAR_BASE] = 0;
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_NONE;
    const char* const over = "The fleet uses 8 of 5 command points";
    DOCTEST_CHECK(Has_Text_(All_Recommend_Texts_(Recommend_()), over));  // no base to build: the numbers
    Building_(&state, BUILDING_STAR_BASE, 60, "Star Base", true);
    const std::vector<mentat::s_queue_plan> queues = Computed_().queues;
    DOCTEST_REQUIRE(queues.size() == 1);
    DOCTEST_REQUIRE(queues[0].product == BUILDING_STAR_BASE);
    DOCTEST_CHECK(queues[0].command > 0);
    const std::string all = All_Recommend_Texts_(Recommend_());
    DOCTEST_CHECK(Has_Text_(all, "add Star Base to the queue"));
    DOCTEST_CHECK_FALSE(Has_Text_(all, over));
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

DOCTEST_TEST_CASE("recommend ships: the fleet against its command points, a warship on its way, a scout") {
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
    War_(&state, 0, 1);
    Design_(&state, 0, "Frigate", 0, 1, 40);
    // Over the command points each one costs 10 BC a turn (the author's game on turns 122-130): no warship the treasury cannot
    // carry, unless the enemy is at the colonies; a Star Base when a colony brings one out soon.
    me.command_points = 5;
    me.command_points_used = 6;
    me.surplus_bc = 9;
    DOCTEST_CHECK_FALSE(mentat::Fleet_Affordable(0, 0, false));
    DOCTEST_CHECK(Has_Text_(All_Recommend_Texts_(Recommend_()), "The fleet uses 6 of 5 command points; each one over costs 10 BC a turn, and the treasury changes by 9 a turn"));
    me.surplus_bc = 10;  // the frigate's one point
    DOCTEST_CHECK(mentat::Fleet_Affordable(0, 0, false));
    {
        // Trade goods are part of that income, and the colony would build the ship instead (the author's game on turn 212).
        const int16_t housing = sol.producing[0];
        sol.producing[0] = COLONY_PRODUCTION_TRADE_GOODS;
        const int32_t trade = prudence::Builder_Trade(0);
        DOCTEST_CHECK(trade > 0);
        DOCTEST_CHECK_FALSE(mentat::Fleet_Affordable(0, 0, false));
        DOCTEST_CHECK(mentat::Fleet_Affordable(0, 0, true));  // in a queue already: the trade is gone from the income
        DOCTEST_CHECK(Has_Text_(All_Recommend_Texts_(Recommend_()), "is Trade Goods of a colony that would have to build the ship"));
        me.surplus_bc = static_cast<int16_t>(10 + trade);
        DOCTEST_CHECK(mentat::Fleet_Affordable(0, 0, false));
        sol.producing[0] = housing;
    }
    me.surplus_bc = 0;
    Building_(&state, BUILDING_STAR_BASE, 100, "Star Base", true);
    sol.buildings[BUILDING_STAR_BASE] = 0;
    // The numbers, unless a Star Base on its way covers the points.
    const char* const over = "The fleet uses 6 of 5 command points";
    std::string all = All_Recommend_Texts_(Recommend_());
    DOCTEST_CHECK(Has_Text_(all, over));
    const int16_t head_before = sol.producing[0];
    sol.producing[0] = BUILDING_STAR_BASE;
    DOCTEST_CHECK_FALSE(Has_Text_(All_Recommend_Texts_(Recommend_()), over));
    sol.producing[0] = head_before;
    me.command_points = 20;
    me.command_points_used = 0;
    me.surplus_bc = 20;
    Ship_(&state, 1, 0, 0, 100, 100);
    state.ships[1].status = 6;
    sol.producing[3] = COLBLDG::Colony_Production_From_Ship_Index(1);
    // A settling ship out of a queue counts for the planets, as the game queues it (the author's game on turn 12: an outpost ship
    // queued, "in a queue: 0").
    state.ships[1].d.ship_type = SHIP_TYPE_COLONY;
    DOCTEST_CHECK(mentat::Settler_Ships(0, COLONY_PRODUCTION_COLONY_SHIP, SHIP_TYPE_COLONY) == 1);
    sol.producing[3] = COLONY_PRODUCTION_COLONY_SHIP;
    DOCTEST_CHECK(mentat::Settler_Ships(0, COLONY_PRODUCTION_COLONY_SHIP, SHIP_TYPE_COLONY) == 1);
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
    DOCTEST_CHECK(mentat::Utf8(line->text) == "Fleet: harvesters take 25 BC at Sol every 3 turns; ships in orbit there wear them down.");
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
    DOCTEST_CHECK(Has_Text_(why, "Our estimate: ship points at the star 5, the harvesters last 2 turns; the next raid is in 3 turns."));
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
        "Fleet: the predator at Zeta has swallowed a ship of yours and devours it in 2 turns; leaving the star or a second ship of yours there saves it.");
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
        "Fleet: in 4 turns a stronger swarm of harvesters appears at Sol, sent by their base at Zeta.");
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(line->why), "5 turns later"));
    beasts::State()->record[0].ends = MOX::stardate - 2;  // overdue (the swarm could not be placed): at least one turn
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Find_(Advice_(), mentat::ADVICE_SWARM_BACK)->text), "in 1 turn a stronger swarm"));
    // MAX_HARVESTERS swarms alive elsewhere: the strike is held until one of them falls (the screen check of 07.12.2026).
    for (int32_t i = 0; i < beasts::MAX_HARVESTERS; ++i) Put_Beast_(beasts::KIND_HARVESTERS, -1, 1, -1, 0, 6, MOX::stardate, 0);
    line = Find_(advice = Advice_(), mentat::ADVICE_SWARM_BACK);
    DOCTEST_REQUIRE(line != nullptr);
    DOCTEST_CHECK(mentat::Utf8(line->text) ==
        "Fleet: a stronger swarm of harvesters appears at Sol as soon as one of the 3 swarms alive falls; their base at Zeta sends it.");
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

DOCTEST_TEST_CASE("recommend ships: none needed in peace; at war with no armed design the line says what is missing") {
    s_scope scope;
    s_recommend_scope tables;
    s_weapon_scope weapons;
    s_hull_scope hulls;
    test::s_game_state state;
    Setup_(&state);
    s_player& me = state.players[0];
    s_colony& sol = state.colonies[0];
    sol.production[ECON_INDUSTRY] = 20;
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_HOUSING;
    Design_(&state, 0, "Frigate", 0, 1, 40);
    DOCTEST_CHECK(First_(Recommend_(), mentat::AREA_SHIPS) == "No new ships are needed now.");
    DOCTEST_CHECK(Has_Text_(First_Why_(Recommend_(), mentat::AREA_SHIPS), "You are at war with no one. Free planets in reach: "));
    me.ship_designs[0].name[0] = 0;
    DOCTEST_CHECK(First_(Recommend_(), mentat::AREA_SHIPS) == "No new ships are needed now.");
    War_(&state, 0, 1);
    DOCTEST_CHECK(First_(Recommend_(), mentat::AREA_SHIPS) ==
                  "You are at war, but none of your colonies can build an armed ship of your designs now.");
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
        l.general_skills = LEADER_GENERAL_SKILL_ASSASSIN;  // the computer always pays for one (aileader::Wants_Leader)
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
        ("with the upkeep paid the treasury changes by " + std::to_string(30 - OFFICER::Officer_Maintenance(0, 3)) + " a turn").c_str()));
    DOCTEST_CHECK(Has_Text_(First_Why_(Recommend_(), mentat::AREA_LEADERS), "The leader also brings in 10 BC a turn, already counted in that change."));
    me.surplus_bc = 0;  // the leader pays the upkeep out of their own money
    DOCTEST_CHECK(Has_Text_(First_(Recommend_(), mentat::AREA_LEADERS), "hire Ottar"));
    me.surplus_bc = 20;
    state.leaders[3].general_skills = LEADER_GENERAL_SKILL_RESEARCHER;
    DOCTEST_CHECK(Has_Text_(First_Why_(Recommend_(), mentat::AREA_LEADERS),
        ("The leader also adds " + std::to_string(5 * ottar_level + 5) + " research points a turn, wherever they serve.").c_str()));
    state.leaders[3].general_skills = LEADER_GENERAL_SKILL_ASSASSIN;
    // A warship to command: the more skilled ship leader.
    Armed_Ship_(&state, 0, 0, 0, 100, 100);
    r = Recommend_();
    DOCTEST_CHECK(Has_Text_(First_(r, mentat::AREA_LEADERS), "hire Sirius, a ship leader"));
    DOCTEST_CHECK(Has_Text_(First_(r, mentat::AREA_LEADERS), "; the Ship Officers tab, POOL, HIRE, then the leader's portrait."));
    DOCTEST_CHECK(Has_Text_(First_Why_(r, mentat::AREA_LEADERS), "you have 1 warship."));
    // The computer hires first and buys with what is left (NEXTTURN::Next_Turn_Calc): an outpost ship queued at Sol, 60 of 100 paid, costs
    // 80 BC, and no purchase takes the treasury below three quarters of itself (AIBUILD::Empire_Buy_Outright).
    const int32_t ship_leader_cost = OFFICER::Officer_Cost(0, 4);
    s_colony& sol = state.colonies[0];
    const int16_t sol_head = sol.producing[0];
    Ship_(&state, 1, 0, 0, 100, 100);
    state.ships[1].status = 6;
    state.ships[1].d.ship_type = SHIP_TYPE_OUTPOST;
    state.ships[1].d.cost = 100;
    sol.producing[0] = COLBLDG::Colony_Production_From_Ship_Index(1);
    sol.production_spent = 60;
    me.bc = ship_leader_cost + 140;
    DOCTEST_CHECK_FALSE(Area_(Recommend_(), mentat::AREA_LEADERS)[0]->none);
    DOCTEST_CHECK(Computed_().purchases.empty());
    me.bc = ship_leader_cost + 400;
    DOCTEST_CHECK_FALSE(Area_(Recommend_(), mentat::AREA_LEADERS)[0]->none);
    DOCTEST_REQUIRE(Computed_().purchases.size() == 1);
    DOCTEST_CHECK(Computed_().purchases[0].price == 80);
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
    const int32_t hire_cost = OFFICER::Officer_Cost(0, 3);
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
    War_(&state, 0, 1);
    DOCTEST_CHECK(Area_(Recommend_(), mentat::AREA_LEADERS)[0]->none);  // a war: the reserve stays whole
    me.treaty[1] = state.players[1].treaty[0] = 3;
    me.contact[1] = 0;
    me.contact[3] = 0;  // peace: the reserve is 50
    r = Recommend_();
    DOCTEST_CHECK(First_(r, mentat::AREA_LEADERS) == "Leaders: hire Ottar, a colony leader, for " + cost + " BC (" + upkeep +
        " BC a turn) now: the leader leaves the pool in 2 turns; the Colony Leaders tab, POOL, HIRE, then the leader's portrait.");
    const int32_t income = 20 - ottar_upkeep;
    DOCTEST_CHECK(First_Why_(r, mentat::AREA_LEADERS) == "20 BC stay in the treasury, below the reserve of 50 BC, but there is peace, and "
        "it grows by " + std::to_string(income) + " a turn with the upkeep paid and is back to the reserve in " +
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
    // Rich, but the computer would not pay: none of the skills it wants, and nothing at the post either.
    me.surplus_bc = 20;
    state.leaders[4].status = LEADER_POSTED_;
    state.leaders[3].general_skills = 0;
    r = Recommend_();
    DOCTEST_CHECK(Area_(r, mentat::AREA_LEADERS)[0]->none);
    DOCTEST_CHECK(Has_Text_(First_(r, mentat::AREA_LEADERS), ("Ottar waits for hire for " + std::to_string(OFFICER::Officer_Cost(0, 3)) +
        " BC, but the hire would not pay now.").c_str()));
    DOCTEST_CHECK(Has_Text_(First_Why_(r, mentat::AREA_LEADERS), "the price would never pay for itself."));
    // Megawealth brings money wherever they serve: hired, with the turns to the price.
    state.leaders[3].general_skills = LEADER_GENERAL_SKILL_MEGAWEALTH;
    const int32_t repays = leader_rules::Payback(0, 3);
    DOCTEST_REQUIRE(repays > 1);
    DOCTEST_CHECK(Has_Text_(First_Why_(Recommend_(), mentat::AREA_LEADERS), ("The price pays for itself in about " + std::to_string(repays) + " turns.").c_str()));
    state.leaders[3].general_skills = LEADER_GENERAL_SKILL_ASSASSIN;
    state.leaders[4].status = 4;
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

DOCTEST_TEST_CASE("leader rules: the computer hires and posts by the choice the mentat puts into words") {
    s_scope scope;
    s_recommend_scope tables;
    test::s_game_state state;
    Setup_(&state);
    struct s_flags {
        bool enabled = advisor::enabled, rule = advisor::rules_leaders;
        ~s_flags() { advisor::enabled = enabled; advisor::rules_leaders = rule; }
    } flags;
    s_player& me = state.players[0];
    me.bc = 1000;
    me.surplus_bc = 20;
    me.traits[TRAIT_CURRENT_GOVERNMENT] = GOVERNMENT_UNIFICATION;  // no morale
    const auto leader = [&state](int index, uint32_t skills, int8_t status) {
        s_leader_data& l = state.leaders[index];
        l.type = LEADER_TYPE_COLONY;
        l.player_index = 0;
        l.status = status;
        l.special_skills = skills;
        l.location = -1;
        l.eta = 0;
        l.skill_value = 10;
    };
    Hands_(&state, 0, 6, 0, 4);
    state.stars[0].officer_index[0] = -1;
    // A farming leader, none of whose skills the original computer hires for, offers service.
    leader(3, LEADER_COLONY_SKILL_FARMING_LEADER2, -1);
    state.leaders[3].player_index = -1;
    me.officer_for_hire = 3;
    const int32_t cost = OFFICER::Officer_Cost(0, 3);
    DOCTEST_REQUIRE(cost > 0);

    // The human decides for themselves, and so does a computer without the rule.
    advisor::enabled = true;
    advisor::rules_leaders = true;
    me.objectives = PLAYER_OBJECTIVE_HUMAN;
    DOCTEST_CHECK_FALSE(leader_rules::Enabled(0));
    me.objectives = PLAYER_OBJECTIVE_HUMAN - 1;
    DOCTEST_CHECK(leader_rules::Enabled(0));
    advisor::rules_leaders = false;
    DOCTEST_CHECK_FALSE(leader_rules::Enabled(0));
    advisor::rules_leaders = true;

    // The original computer wants none of the leader's skills: hired only if what they add at Sol repays the price in time.
    test::s_saved_value<int32_t> saved_payback{advisor::leader_payback_turns};
    const int32_t worth = leader_rules::Worth(0, 3);
    DOCTEST_REQUIRE(worth > 0);
    DOCTEST_CHECK(worth == leader_rules::Best_Post(0, 3, {}).value - 100 * leader_rules::Net_Upkeep(0, 3));
    const int32_t payback = leader_rules::Payback(0, 3);
    DOCTEST_CHECK(payback == (cost * 100 + worth - 1) / worth);
    {
        // The same leader idle in the headquarters goes to Sol the same turn: another one like that adds nothing there, and the check
        // leaves the post as it was.
        test::s_saved_value<s_leader_data> idle{state.leaders[4]};
        state.leaders[4] = state.leaders[3];
        state.leaders[4].status = leader_rules::IN_HQ;
        state.leaders[4].player_index = 0;
        const int8_t governor = state.stars[0].officer_index[0];
        DOCTEST_CHECK(leader_rules::Post_If_Hired(0, 3).value == 0);
        DOCTEST_CHECK(leader_rules::Worth(0, 3) == worth - leader_rules::Best_Post(0, 3, {}).value);
        DOCTEST_CHECK(state.stars[0].officer_index[0] == governor);
    }
    const leader_rules::s_purse rich = {.bc = 10000, .reserve = 50, .income = 100};
    advisor::leader_payback_turns = payback - 1;
    DOCTEST_CHECK((leader_rules::Answer(0, 3, rich) == leader_rules::ANSWER_NO_USE));
    state.leaders[3].general_skills = LEADER_GENERAL_SKILL_ASSASSIN;
    DOCTEST_CHECK((leader_rules::Answer(0, 3, rich) == leader_rules::ANSWER_HIRE));
    state.leaders[3].general_skills = 0;
    advisor::leader_payback_turns = payback;
    DOCTEST_CHECK((leader_rules::Answer(0, 3, rich) == leader_rules::ANSWER_HIRE));

    {
        // A captain without a skill to pay for, but with a technology the player has not: the computer does not count it (its bench
        // was not passed), and the mentat names it beside the advice (a new game on turn 48: Sparky's repair unit).
        test::s_saved_value<s_leader_data> captain{state.leaders[4]};
        leader(4, 0, leader_rules::FOR_HIRE);
        state.leaders[4].type = LEADER_TYPE_SHIP;
        const leader_rules::s_purse fleet = {.bc = 10000, .reserve = 50, .income = 100, .warships = true};
        DOCTEST_CHECK((leader_rules::Answer(0, 4, fleet) == leader_rules::ANSWER_NO_USE));
        constexpr int16_t REPAIR = TECH_APP_AUTOMATED_REPAIR_UNIT;
        state.leaders[4].tech_application[0] = REPAIR;
        s_tech_app_data& application = TECHDATA::technology_applications[REPAIR];
        test::s_saved_value<s_tech_app_data> saved_application{application};
        application.tech_field_id = 1;
        s_tech_field_data& field = TECHDATA::technology_fields[1];
        test::s_saved_value<s_tech_field_data> saved_field{field};
        advisor::leader_payback_turns = 30;
        field.cost = 900;
        test::s_saved_value<char*> name{application.name};
        char repair[] = "Automated Repair Unit";
        application.name = repair;
        DOCTEST_CHECK(leader_rules::Technologies(0, 4) == std::vector<int16_t>{REPAIR});
        DOCTEST_CHECK(leader_rules::Technology_Worth(0, 4) == static_cast<int32_t>(field.cost));
        DOCTEST_CHECK((leader_rules::Answer(0, 4, fleet) == leader_rules::ANSWER_NO_USE));
        {
            test::s_saved_value<int8_t> offered{me.officer_for_hire};
            test::s_saved_value<int16_t> science{me.research_produced};
            Armed_Ship_(&state, 0, 0, 0, 100, 100);
            me.officer_for_hire = 4;
            me.research_produced = 12;
            const std::string why = First_Why_(Recommend_(), mentat::AREA_LEADERS);
            DOCTEST_CHECK(Has_Text_(why, "this one has neither."));
            DOCTEST_CHECK(Has_Text_(why, "Automated Repair Unit"));
            DOCTEST_CHECK(Has_Text_(why, "900 research points, about 75 turns"));
            state.ships[0].owner = 1;
            // Without a warship the refusal has another reason, the technology is the same (the Alkari on turn 169: Sparky for 0 BC).
            const std::string no_ships = First_Why_(Recommend_(), mentat::AREA_LEADERS);
            DOCTEST_CHECK(Has_Text_(no_ships, "A ship leader commands a warship"));
            DOCTEST_CHECK(Has_Text_(no_ships, "Automated Repair Unit"));
        }
        test::s_saved_value<uint8_t> known{me.tech_applications[REPAIR]};
        me.tech_applications[REPAIR] = TECH_RESEARCH_STATUS_RESEARCHED;
        DOCTEST_CHECK(leader_rules::Technologies(0, 4).empty());
        advisor::leader_payback_turns = payback;
    }

    // Too dear: into the pool. The money there: hired from it, and posted to Sol.
    const int32_t keep = prudence::Reserve(0);
    me.bc = cost + keep - 1;
    leader_rules::Play(0);
    DOCTEST_CHECK(me.officer_for_hire == -1);
    DOCTEST_CHECK(me.bc == cost + keep - 1);
    DOCTEST_CHECK(state.leaders[3].status == leader_rules::FOR_HIRE);
    DOCTEST_CHECK(state.leaders[3].player_index == 0);
    me.bc = cost + keep;
    leader_rules::Play(0);
    DOCTEST_CHECK(me.bc == keep);
    DOCTEST_CHECK(state.stars[0].officer_index[0] == 3);
    // A better one, offered with the money there, takes the place at once.
    advisor::leader_payback_turns = 200;
    leader(4, LEADER_COLONY_SKILL_FARMING_LEADER2, -1);
    state.leaders[4].player_index = -1;
    state.leaders[4].xp = 500;
    me.officer_for_hire = 4;
    me.bc = 1000;
    leader_rules::Play(0);
    DOCTEST_CHECK(state.stars[0].officer_index[0] == 4);
    DOCTEST_CHECK(state.leaders[3].player_index == 0);
    // Never into a deficit, unless the leader brings more than they cost.
    leader(5, 0, leader_rules::FOR_HIRE);
    state.leaders[5].general_skills = LEADER_GENERAL_SKILL_ASSASSIN;
    me.surplus_bc = -30;
    const leader_rules::s_purse purse = {.bc = 1000, .reserve = 50, .income = -30};
    DOCTEST_CHECK((leader_rules::Answer(0, 5, purse) == leader_rules::ANSWER_TOO_DEAR));
    state.leaders[5].type = LEADER_TYPE_SHIP;
    DOCTEST_CHECK((leader_rules::Answer(0, 5, purse) == leader_rules::ANSWER_NO_SHIPS));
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
    // A diplomat works from the HQ as well: no post to advise (the Alkari on turn 162: Garron "loses the skills in the HQ").
    state.leaders[3].general_skills = LEADER_GENERAL_SKILL_DIPLOMAT;
    DOCTEST_CHECK(Area_(Recommend_(), mentat::AREA_LEADERS)[0]->none);
    // Commando counts for the defence of the system they govern.
    state.leaders[3].general_skills = LEADER_GENERAL_SKILL_COMMANDO;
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
    ottar.general_skills = LEADER_GENERAL_SKILL_ASSASSIN;
    r = Recommend_();
    DOCTEST_REQUIRE(Area_(r, mentat::AREA_LEADERS).size() == 2);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Area_(r, mentat::AREA_LEADERS)[1]->text), "hire Ottar, a colony leader"));
    Armed_Ship_(&state, 0, 0, 0, 100, 100);
    strncpy(state.ships[0].d.name, "Frigate 2", sizeof(state.ships[0].d.name) - 1);
    r = Recommend_();
    const std::vector<const mentat::s_recommendation*> lines = Area_(r, mentat::AREA_LEADERS);
    DOCTEST_REQUIRE(lines.size() == 3);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(lines[0]->text), "Gelis, a colony leader, idles in the Officers HQ"));
    DOCTEST_CHECK(mentat::Utf8(lines[1]->text) == "Leaders: Altos, a ship leader, idles in the Officers HQ: give them the warship Frigate 2 that has no leader; the Ship "
        "Officers tab, that ship in the grid, then the leader's portrait and YES (the leader takes a few turns to get there).");
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(lines[1]->why), "Warships without a leader: 1."));
    // In the dock for a refit it cannot be picked on that screen.
    state.ships[0].status = refit_rules::SHIP_IN_REFIT;
    DOCTEST_CHECK_FALSE(Has_Text_(All_Recommend_Texts_(Recommend_()), "Altos, a ship leader, idles"));
    state.ships[0].status = 0;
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

DOCTEST_TEST_CASE("advice: the line count by level, and none outside the advice mode") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    for (int16_t& item : state.colonies[0].producing) item = COLONY_PRODUCTION_NONE;
    state.colonies[0].production[ECON_INDUSTRY] = 10;
    Building_(&state, BUILDING_AUTOMATED_FACTORY, 60, "Automated Factory", true);
    for (int i = 0; i < 4; ++i) state.players[i].total_pop = 100;
    state.players[0].relations[1] = 70;
    state.players[0].relations[3] = 70;
    state.players[0].surplus_food = -4;
    state.players[0].bc = 50;
    state.players[0].surplus_bc = -20;
    state.colonies[0].pop[0] = 0x400 | 1;
    state.players[0].spies[0] = 2;  // at home, to be sent out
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

DOCTEST_TEST_CASE("economy: the computer in the player's seat lands and sends the settling ships, by its own rules") {
    s_scope scope;
    s_recommend_scope tables;
    s_weapon_scope weapons;
    s_hull_scope hulls;
    test::s_game_state state;
    Setup_(&state);
    Basics_(&state);
    s_player& me = state.players[0];
    me.contact[1] = me.contact[3] = 0;
    me.ship_range = 12;
    me.ship_speed = 2;
    MOX::NUM_STARS = 3;
    const char* names[] = {"Sol", "Vega", "Deneb"};
    for (int16_t i = 0; i < 3; ++i) {
        s_star_data& star = state.stars[i];
        strcpy(star.name, names[i]);
        star.visited = 1;
        star.wormhole_star_id = -1;
        star.y = 100;
        star.x = static_cast<int16_t>(100 + 60 * i);
        state.planets[i].star_index = i;
        star.planet_index[0] = i;
        for (int k = 1; k < 5; ++k) star.planet_index[k] = -1;
        if (i == 0) continue;
        state.planets[i].colony_index = -1;
        state.planets[i].planet_type = PLANET_TYPE_ASTEROID;
    }
    state.stars[0].has_colony = 1;
    MOX::planet_count = 3;
    Ship_(&state, 0, 0, 0, 100, 100);
    state.ships[0].d.ship_type = SHIP_TYPE_OUTPOST;
    std::vector<mentat::s_settler_plan> plans = Computed_().settlers;
    DOCTEST_REQUIRE(plans.size() == 1);
    DOCTEST_CHECK(plans[0].outpost);
    DOCTEST_CHECK(plans[0].from == 0);
    DOCTEST_CHECK(plans[0].star == 2);  // the farthest site in reach: the range grows most (AIMOVE::Dispatch_Advisor_Outpost_Ships)
    DOCTEST_CHECK(plans[0].planet == 2);
    DOCTEST_CHECK(plans[0].turns > 0);
    DOCTEST_CHECK(Has_Text_(Line_Of_(Advice_(), mentat::ADVICE_ECON_EXPAND), ("send the outpost ship to " + mentat::Planet_Name(2) + ".").c_str()));
    // A second ship takes the other site.
    Ship_(&state, 1, 0, 0, 100, 100);
    state.ships[1].d.ship_type = SHIP_TYPE_OUTPOST;
    plans = Computed_().settlers;
    DOCTEST_REQUIRE(plans.size() == 2);
    DOCTEST_CHECK(plans[0].planet != plans[1].planet);
    // Two colony ships at a star with two free worlds: each lands on one of its own, and the planets are free again afterwards.
    {
        const auto planets = state.planets;
        const s_star_data sun = state.stars[0];
        for (const int16_t planet : {3, 4}) {
            state.planets[planet] = state.planets[0];
            state.planets[planet].colony_index = -1;
            state.planets[planet].planet_type = PLANET_TYPE_PLANET;
            state.planets[planet].climate = PLANET_CLIMATE_TERRAN;
            state.planets[planet].gravity_class = PLANET_GRAVITY_NORMAL_G;
            state.planets[planet].food_per_farmer = 4;
            state.planets[planet].size = PLANET_SIZE_HUGE;
            state.stars[0].planet_index[planet - 2] = planet;
        }
        MOX::planet_count = 5;
        for (const int ship : {0, 1}) state.ships[ship].d.ship_type = SHIP_TYPE_COLONY;
        // While a warship can still explore a star in reach, the ship is not spent on a world a Colony Base would settle.
        {
            TECHDATA::buildings[BUILDING_COLONY_BASE].cost = 200;
            const uint8_t base = me.tech_applications[TECHDATA::buildings[BUILDING_COLONY_BASE].tech_app];
            me.tech_applications[TECHDATA::buildings[BUILDING_COLONY_BASE].tech_app] = TECH_RESEARCH_STATUS_RESEARCHED;
            state.stars[2].visited = 0;
            Ship_(&state, 2, 0, 0, 100, 100);
            mentat::s_computer_turn turn = Computed_();
            DOCTEST_CHECK(turn.settlers.empty());
            DOCTEST_CHECK(turn.settler_waits == 0);
            DOCTEST_CHECK(turn.settler_scouts);
            // The base in work keeps its planet meanwhile: it is not thrown out for trade goods.
            const s_colony yard = state.colonies[0];
            for (auto& item : state.colonies[0].producing) item = COLONY_PRODUCTION_NONE;
            state.colonies[0].producing[0] = BUILDING_COLONY_BASE;
            turn = Computed_();
            DOCTEST_CHECK(turn.settler_scouts);
            DOCTEST_CHECK(std::none_of(turn.queues.begin(), turn.queues.end(), [](const mentat::s_queue_plan& q) { return q.colony == 0; }));
            state.colonies[0] = yard;
            state.stars[2].visited = 1;
            turn = Computed_();
            DOCTEST_CHECK(turn.settlers.size() == 2);
            DOCTEST_CHECK_FALSE(turn.settler_scouts);
            me.tech_applications[TECHDATA::buildings[BUILDING_COLONY_BASE].tech_app] = base;
            state.ships[2].status = 5;
        }
        plans = Computed_().settlers;
        DOCTEST_REQUIRE(plans.size() == 2);
        DOCTEST_CHECK(std::min(plans[0].planet, plans[1].planet) == 3);
        DOCTEST_CHECK(std::max(plans[0].planet, plans[1].planet) == 4);
        // A finished Colony Base goes before the ship: the game's window asks for its planet, the computer has the one of most worth.
        {
            state.ships[1].status = 5;
            state.planets[3].size = PLANET_SIZE_TINY;
            state.colonies[0].buildings[BUILDING_COLONY_BASE] = 1;
            const mentat::s_computer_turn turn = Computed_();
            DOCTEST_CHECK(state.colonies[0].buildings[BUILDING_COLONY_BASE] == 1);
            DOCTEST_REQUIRE(turn.bases.size() == 1);
            DOCTEST_CHECK(turn.bases[0].colony == 0);
            DOCTEST_CHECK(turn.bases[0].planet == 4);
            DOCTEST_REQUIRE(turn.settlers.size() == 1);
            DOCTEST_CHECK(turn.settlers[0].planet == 3);
            const std::string line = Line_Of_(Advice_(), mentat::ADVICE_ECON_EXPAND);
            DOCTEST_CHECK(Has_Text_(line, "the Colony Base at Sol is ready"));
            DOCTEST_CHECK(Has_Text_(line, ("click " + mentat::Planet_Name(4)).c_str()));
            // A gas giant holds no colony, whatever its size gives by the formula (the Human game, turn 74: Sol V, a giant).
            state.planets[4].planet_type = PLANET_TYPE_GAS_GIANT;
            DOCTEST_REQUIRE(Computed_().bases.size() == 1);
            DOCTEST_CHECK(Computed_().bases[0].planet == 3);
            state.planets[4].planet_type = PLANET_TYPE_PLANET;
            state.colonies[0].buildings[BUILDING_COLONY_BASE] = 0;
            DOCTEST_CHECK(Computed_().bases.empty());
            state.planets[3].size = PLANET_SIZE_HUGE;
            state.ships[1].status = 0;
        }
        // Worlds at a star the player has not explored are not known, nor what guards them: no ship is sent there.
        state.stars[0].planet_index[1] = state.stars[0].planet_index[2] = -1;
        state.planets[3].star_index = state.planets[4].star_index = 1;
        state.stars[1].planet_index[1] = 3;
        state.stars[1].planet_index[2] = 4;
        plans = Computed_().settlers;
        DOCTEST_REQUIRE(!plans.empty());
        DOCTEST_CHECK(plans[0].star == 1);
        state.stars[1].visited = 0;
        DOCTEST_CHECK(Computed_().settlers.empty());
        DOCTEST_CHECK(Computed_().settler_waits == 0);
        DOCTEST_CHECK(Has_Text_(Line_Of_(Advice_(), mentat::ADVICE_ECON_EXPAND), "keep the colony ship at Sol for now."));
        state.stars[1].visited = 1;
        DOCTEST_CHECK(Computed_().settler_waits == -1);
        {
            // At the star already, it stays and lands, though another empire reaches the star too and no warship is there for an escort.
            state.ships[1].status = 5;
            state.ships[0].location = 1;
            state.ships[0].x = state.stars[1].x;
            state.players[1].ship_range = 2;  // reaches the ship's star and not Sol, where the next free world would draw the ship
            state.stars[1].planet_index[2] = -1;
            state.planets[4].star_index = 0;
            state.stars[0].planet_index[2] = 4;
            me.contact[1] = 1;
            const s_colony neighbour = state.colonies[1];
            const int16_t colonies = MOX::NUM_COLONIES;
            MOX::NUM_COLONIES = std::max<int16_t>(colonies, 2);
            state.colonies[1].owner = 1;
            state.colonies[1].planet = 2;
            plans = Computed_().settlers;
            DOCTEST_REQUIRE(plans.size() == 1);
            DOCTEST_CHECK(plans[0].from == 1);
            DOCTEST_CHECK(plans[0].star == 1);
            DOCTEST_CHECK(plans[0].turns == 0);
            // From Sol the original sends no ship there without warships. No ship of the neighbour's could be there by then: it goes alone.
            state.ships[0].location = 0;
            state.ships[0].x = state.stars[0].x;
            state.stars[0].planet_index[2] = -1;
            plans = Computed_().settlers;
            DOCTEST_REQUIRE(plans.size() == 1);
            DOCTEST_CHECK(plans[0].from == 0);
            DOCTEST_CHECK(plans[0].star == 1);
            DOCTEST_CHECK(plans[0].turns > 0);
            {
                // A warship of the neighbour's at that very star: with no treaty the settlers wait, and the line says for what.
                Armed_Ship_(&state, 2, 1, 1, state.stars[1].x, state.stars[1].y);
                state.players[1].ship_speed = 2;
                test::s_saved_value<int8_t> treaty{me.treaty[1]};
                me.treaty[1] = 0;
                mentat::s_computer_turn turn = Computed_();
                DOCTEST_CHECK(turn.settlers.empty());
                DOCTEST_CHECK(turn.settler_waits == 0);
                DOCTEST_CHECK(turn.settler_goal == 1);
                DOCTEST_CHECK(turn.settler_threat == 1);
                std::vector<mentat::s_advice> economy = Economy_(2, 0, turn);
                DOCTEST_CHECK(Has_Text_(Line_Of_(economy, mentat::ADVICE_ECON_EXPAND), "keep the colony ship at Sol for now."));
                DOCTEST_CHECK(Has_Text_(Why_Of_(economy, mentat::ADVICE_ECON_EXPAND), "The best free planet is at Vega, but the warships of the"));
                // Bound by a pact it is no danger.
                me.treaty[1] = 1;
                turn = Computed_();
                DOCTEST_CHECK(turn.settlers.size() == 1);
                DOCTEST_CHECK(turn.settler_goal == -1);
                state.ships[2].status = 5;
            }
            state.colonies[1] = neighbour;
            MOX::NUM_COLONIES = colonies;
            state.stars[0].planet_index[2] = -1;
            me.contact[1] = 0;
            state.ships[0].location = 0;
            state.ships[0].x = state.stars[0].x;
            state.ships[1].status = 0;
        }
        state.stars[1].planet_index[1] = state.stars[1].planet_index[2] = -1;
        for (const int planet : {3, 4}) DOCTEST_CHECK(MOX::planet[planet].colony_index == -1);
        MOX::planet_count = 3;
        state.planets = planets;
        state.stars[0] = sun;
        for (const int ship : {0, 1}) state.ships[ship].d.ship_type = SHIP_TYPE_OUTPOST;
    }
    state.ships[1].status = 5;
    // A site in the ship's own system is settled at once.
    state.planets[3] = state.planets[1];
    state.planets[3].star_index = 0;
    state.stars[0].planet_index[1] = 3;
    MOX::planet_count = 4;
    plans = Computed_().settlers;
    DOCTEST_REQUIRE(plans.size() == 1);
    DOCTEST_CHECK(plans[0].planet == 3);
    DOCTEST_CHECK(plans[0].turns == 0);
    {
        // In a hyperspace flux no ship leaves its star.
        test::s_saved_value<s_event_data> flux{EVENTS::event_data[EVENT_HYPERSPACE_FLUX]};
        EVENTS::event_data[EVENT_HYPERSPACE_FLUX].status = 2;
        state.stars[0].planet_index[1] = -1;
        MOX::planet_count = 3;
        DOCTEST_CHECK(Computed_().settlers.empty());
    }
}

DOCTEST_TEST_CASE("economy: in peace, ships idle in orbit explore where the computer would send them, the nearest star first") {
    s_scope scope;
    s_recommend_scope tables;
    s_weapon_scope weapons;
    s_hull_scope hulls;
    test::s_game_state state;
    Setup_(&state);
    Basics_(&state);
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
    me.ship_speed = 2;
    Armed_Ship_(&state, 0, 0, 0, 100, 100);  // a warship in orbit at Sol
    // The fixture has met two empires: the warship may be needed at home (at the tutor level the computer explores all the same).
    test::s_saved_value<decltype(MOX::settings.game_difficulty)> difficulty{MOX::settings.game_difficulty};
    MOX::settings.game_difficulty = GAME_DIFFICULTY_AVERAGE;
    DOCTEST_CHECK_FALSE(Has_Kind_(Explore_(), mentat::ADVICE_ECON_EXPLORE));
    me.contact[1] = 0;
    me.contact[3] = 0;
    DOCTEST_CHECK(mentat::In_Peace(0));
    std::vector<mentat::s_advice> advice = Explore_();
    // The map shows an unexplored star with no name: the line says where it lies from the ship's star.
    DOCTEST_CHECK(Line_Of_(advice, mentat::ADVICE_ECON_EXPLORE) ==
        "Fleet: 1 ship waits in orbit while 2 unexplored stars lie in reach: explore the nearest, 5 parsecs east of Sol.");
    DOCTEST_CHECK_FALSE(Has_Text_(Line_Of_(advice, mentat::ADVICE_ECON_EXPLORE), "Near"));
    {
        // No ship flies in a hyperspace flux, but for a trans-dimensional race (a new game on turn 71: "explore" every turn of it).
        test::s_saved_value<s_event_data> flux{EVENTS::event_data[EVENT_HYPERSPACE_FLUX]};
        EVENTS::event_data[EVENT_HYPERSPACE_FLUX].status = 2;
        DOCTEST_CHECK_FALSE(Has_Kind_(Explore_(), mentat::ADVICE_ECON_EXPLORE));
        me.traits[TRAIT_TRANS_DIMENSIONAL] = 1;
        DOCTEST_CHECK(Has_Kind_(Explore_(), mentat::ADVICE_ECON_EXPLORE));
        me.traits[TRAIT_TRANS_DIMENSIONAL] = 0;
    }
    state.stars[2].x = 200;  // up and to the right on the map: north-east
    state.stars[2].y = 0;
    DOCTEST_CHECK(Has_Text_(Line_Of_(Explore_(), mentat::ADVICE_ECON_EXPLORE), "parsecs north-east of Sol."));
    state.stars[2].x = 100;  // straight down: south
    state.stars[2].y = 250;
    DOCTEST_CHECK(Has_Text_(Line_Of_(Explore_(), mentat::ADVICE_ECON_EXPLORE), "5 parsecs south of Sol."));
    state.stars[2].x = 250;
    state.stars[2].y = 100;
    DOCTEST_REQUIRE(Find_(advice, mentat::ADVICE_ECON_EXPLORE) != nullptr);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(Find_(advice, mentat::ADVICE_ECON_EXPLORE)->why), "1 of 3 stars explored."));
    // A second ship already flies to Near: the line names the other star.
    Ship_(&state, 1, 0, 0, 150, 100);
    state.ships[1].status = 1;
    state.ships[1].location = static_cast<int16_t>(2 + SHIP_LOCATION_MOVING_OFFSET);
    DOCTEST_CHECK(Line_Of_(Explore_(), mentat::ADVICE_ECON_EXPLORE) ==
        "Fleet: 1 ship waits in orbit while 1 unexplored star lies in reach: explore the nearest, 10 parsecs east of Sol.");
    me.ship_range = 4;  // 120 map units: no star left in reach
    DOCTEST_CHECK_FALSE(Has_Kind_(Explore_(), mentat::ADVICE_ECON_EXPLORE));
    me.ship_range = 12;
    state.stars[1].visited = 1;  // both explored or targeted
    DOCTEST_CHECK_FALSE(Has_Kind_(Explore_(), mentat::ADVICE_ECON_EXPLORE));
    state.stars[1].visited = 0;
    {
        // The computer sends no ship where an enemy the player sees waits; the one in sight of Sol's scanners is.
        state.stars[1].x = 130;
        DOCTEST_CHECK(Has_Kind_(Explore_(), mentat::ADVICE_ECON_EXPLORE));
        Armed_Ship_(&state, 2, MAX_PLAYERS, 1, 130, 100);
        DOCTEST_CHECK(SHIPSTAK::Is_Ship_Detected_By(2, 0));
        DOCTEST_CHECK_FALSE(Has_Kind_(Explore_(), mentat::ADVICE_ECON_EXPLORE));
        state.ships[2].status = 5;
        DOCTEST_CHECK(Has_Kind_(Explore_(), mentat::ADVICE_ECON_EXPLORE));
        state.stars[1].x = 400;
    }
    // Recommend puts it in the Ships area.
    DOCTEST_CHECK(Has_Text_(First_(Recommend_(), mentat::AREA_SHIPS), "explore the nearest, 10 parsecs east of Sol"));
}

}

// ---- the computer's turn in words (mentat_turn.cpp) ----

namespace {
    // The lines of a turn made by hand: what is worded is the computer's decision, not a rule of the mentat's.
    std::vector<mentat::s_advice> Worded_(const mentat::s_computer_turn& turn, std::vector<mentat::s_advice> alerts = {}) {
        mentat::s_read_only_scope read_only;
        mentat::s_advice_input in;
        DOCTEST_REQUIRE(mentat::Advice_Input(0, &in));
        in.turn = turn;
        in.turn.valid = true;
        const size_t first = alerts.size();
        mentat::Turn_Advice(0, in, &alerts);
        alerts.erase(alerts.begin(), alerts.begin() + static_cast<std::ptrdiff_t>(first));
        for (const mentat::s_advice& line : alerts) {
            Explained_(line.text, line.why);
            DOCTEST_CHECK_FALSE(line.orders.empty());
        }
        return alerts;
    }

    mentat::s_computer_turn Queue_(const mentat::s_queue_plan& plan) {
        mentat::s_computer_turn turn;
        turn.queues = {plan};
        return turn;
    }

    std::string One_(const std::vector<mentat::s_advice>& lines) {
        DOCTEST_REQUIRE(lines.size() == 1);
        return mentat::Utf8(lines[0].text) + " | " + mentat::Utf8(lines[0].why);
    }
} // namespace

DOCTEST_TEST_SUITE("mentat turn") {

DOCTEST_TEST_CASE("turn: a building goes into an empty queue or to the head of one, with what it brings") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    s_colony& sol = state.colonies[0];
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_NONE;
    Building_(&state, BUILDING_AUTOMATED_FACTORY, 60, "Automated Factory", true);
    Building_(&state, BUILDING_HYDROPONIC_FARM, 60, "Hydroponic Farm", true);
    Building_(&state, BUILDING_MARINE_BARRACKS, 60, "Marine Barracks", true);
    Building_(&state, BUILDING_SPACEPORT, 80, "Spaceport", true);
    mentat::s_queue_plan plan{.colony = 0, .product = BUILDING_AUTOMATED_FACTORY, .cost = 60, .turns = 6, .measured = true, .industry = 5, .bc = -1};
    std::vector<mentat::s_advice> lines = Worded_(Queue_(plan));
    DOCTEST_CHECK(One_(lines) == "Colony: Sol I: add Automated Factory to the queue; about 6 turns. | "
                                 "With this building (60 production): industry +5, income -1 BC.");
    DOCTEST_CHECK(lines[0].kind == mentat::ADVICE_ECON_IDLE);
    DOCTEST_CHECK(lines[0].urgency == 1);  // the colony builds nothing
    DOCTEST_CHECK(lines[0].orders[0].kind == mentat::ORDER_BUILD);
    DOCTEST_CHECK(lines[0].orders[0].product == BUILDING_AUTOMATED_FACTORY);
    // Why the computer took this one: what it repays.
    plan.payback = 12;
    DOCTEST_CHECK(Has_Text_(One_(Worded_(Queue_(plan))), "industry +5, income -1 BC. Once built it pays back its cost in 12 turns."));
    plan.payback = 0;
    // Something else at the head: the item goes before it, and the line names both.
    sol.producing[0] = BUILDING_SPACEPORT;
    lines = Worded_(Queue_(plan));
    DOCTEST_CHECK(Has_Text_(One_(lines), "Colony: Sol I: move Automated Factory to the head of the queue (now Spaceport); about 6 turns."));
    DOCTEST_CHECK(lines[0].kind == mentat::ADVICE_ECON_BUILD);
    DOCTEST_CHECK(lines[0].orders[0].kind == mentat::ORDER_BUILD_FIRST);
    // A farm while the empire is short of food says so.
    state.players[0].surplus_food = -2;
    plan = {.colony = 0, .product = BUILDING_HYDROPONIC_FARM, .cost = 60, .turns = 6, .measured = true, .food = 2};
    DOCTEST_CHECK(Has_Text_(One_(Worded_(Queue_(plan))), "The empire is short of food (2), and hunger kills people. With this building (60 production): food +2."));
    state.players[0].surplus_food = 0;
    // No figure to name: the purpose of the building, and what it costs.
    plan = {.colony = 0, .product = BUILDING_MARINE_BARRACKS, .cost = 60, .turns = 6, .measured = true, .bc = -1};
    DOCTEST_CHECK(Has_Text_(One_(Worded_(Queue_(plan))), "It guards the colony Sol I: an undefended colony falls even to a small fleet. 60 production, upkeep 1 BC a turn."));
    // A Star Base brings figures and guards the colony as well (the author's Darlok game on turn 251: "income +8" alone).
    Building_(&state, BUILDING_STAR_BASE, 400, "Star Base", true);
    plan = {.colony = 0, .product = BUILDING_STAR_BASE, .cost = 400, .turns = 16, .measured = true, .bc = 8, .command = 1};
    DOCTEST_CHECK(Has_Text_(One_(Worded_(Queue_(plan))), "command points +1, income +8 BC. It also guards the colony Sol I"));
    // Weighed by the recorded games (defence_worth.h): how often it saves the colony, and that nothing better is left to build there.
    plan.guard = 9;
    plan.last = true;
    DOCTEST_CHECK(Has_Text_(One_(Worded_(Queue_(plan))), "income +8 BC. As a defence it saves the colony Sol I in 9 cases of 100 within 50 turns. "
                                                         "No building that would repay its cost is left there now"));
    plan = {.colony = 0, .product = BUILDING_MARINE_BARRACKS, .cost = 60, .turns = 6, .measured = true, .bc = -1, .guard = 0};
    DOCTEST_CHECK(Has_Text_(One_(Worded_(Queue_(plan))), "It hardly changes the risk of losing the colony Sol I: so the recorded games say. 60 production, upkeep 1 BC a turn."));
    // The Space Academy has no figure in a turn at all.
    Building_(&state, BUILDING_SPACE_ACADEMY, 100, "Space Academy", true);
    plan = {.colony = 0, .product = BUILDING_SPACE_ACADEMY, .cost = 100, .turns = 7, .measured = true, .bc = -2};
    DOCTEST_CHECK(Has_Text_(One_(Worded_(Queue_(plan))), "Crews of ships built in Sol I start trained"));
}

DOCTEST_TEST_CASE("turn: where the race's taste and the sums differ the mentat tells both, or the one the player asked for") {
    s_scope scope;
    s_economy_scope tables;
    test::s_saved_value<uint8_t> which{mentat::taste};
    test::s_game_state state;
    Setup_(&state);
    s_colony& sol = state.colonies[0];
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_NONE;
    Building_(&state, BUILDING_AUTOMATED_FACTORY, 60, "Automated Factory", true);
    Building_(&state, BUILDING_MISSILE_BASE, 120, "Missile Base", true);
    mentat::s_computer_turn turn = Queue_({.colony = 0, .product = BUILDING_MISSILE_BASE, .cost = 120, .turns = 12, .instead = BUILDING_AUTOMATED_FACTORY,
        .measured = true, .bc = -2});
    turn.sums = {{.colony = 0, .product = BUILDING_AUTOMATED_FACTORY, .cost = 60, .turns = 6, .more = 40, .measured = true, .industry = 5, .bc = -1}};
    const auto lines = [&] {
        mentat::s_read_only_scope read_only;
        mentat::s_advice_input in;
        DOCTEST_REQUIRE(mentat::Advice_Input(0, &in));
        in.turn = turn;
        in.turn.valid = true;
        std::vector<mentat::s_advice> out;
        mentat::Turn_Advice(0, in, &out);
        return out;
    };
    mentat::taste = mentat::TASTE_BOTH;
    std::vector<mentat::s_advice> both = lines();
    DOCTEST_REQUIRE(both.size() == 2);
    DOCTEST_CHECK(mentat::Utf8(both[0].text) == "Colony: Sol I: add Missile Base to the queue; about 12 turns.");
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(both[0].why), "Automated Factory would be worth more, but your race likes strong defences"));
    DOCTEST_CHECK(mentat::Utf8(both[1].text) == "By the sums alone. Colony: Sol I: add Automated Factory to the queue; about 6 turns.");
    DOCTEST_CHECK(mentat::Utf8(both[1].why) == "With this building (60 production): industry +5, income -1 BC. "
                                               "For the same price that is 40% more than your race's choice (Missile Base).");
    DOCTEST_CHECK_FALSE(both[0].orders.empty());
    DOCTEST_CHECK(both[1].orders.empty());  // the first is what the computer would do
    // The sums would leave the queue as it is.
    turn.queues[0].before = turn.sums[0].before = BUILDING_AUTOMATED_FACTORY;
    sol.producing[0] = BUILDING_AUTOMATED_FACTORY;
    both = lines();
    DOCTEST_REQUIRE(both.size() == 2);
    DOCTEST_CHECK(mentat::Utf8(both[1].text) == "By the sums alone. Colony: colony Sol I: change nothing, Automated Factory stays first in the queue.");
    DOCTEST_CHECK(mentat::Utf8(both[1].why) == "For the same price Automated Factory gives 40% more than your race's choice (Missile Base).");
    mentat::taste = mentat::TASTE_SUMS;
    DOCTEST_CHECK(lines().empty());
    turn.queues[0].before = turn.sums[0].before = -1;
    sol.producing[0] = COLONY_PRODUCTION_NONE;
    // One answer only: worded as any other advice, and it is the one to carry out.
    DOCTEST_REQUIRE(lines().size() == 1);
    DOCTEST_CHECK(mentat::Utf8(lines()[0].text) == "Colony: Sol I: add Automated Factory to the queue; about 6 turns.");
    DOCTEST_CHECK(lines()[0].orders[0].product == BUILDING_AUTOMATED_FACTORY);
    mentat::taste = mentat::TASTE_RACE;
    DOCTEST_REQUIRE(lines().size() == 1);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(lines()[0].text), "add Missile Base"));
    // They agree: one line, whatever is asked for.
    turn.sums.clear();
    turn.queues[0].instead = -1;
    for (const uint8_t asked : {mentat::TASTE_BOTH, mentat::TASTE_RACE, mentat::TASTE_SUMS}) {
        mentat::taste = asked;
        DOCTEST_CHECK(lines().size() == 1);
    }
}

DOCTEST_TEST_CASE("turn: trade goods - in the way of a building, needed by the treasury, or the computer's own choice") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    s_colony& sol = state.colonies[0];
    s_player& me = state.players[0];
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_NONE;
    sol.production[ECON_INDUSTRY] = 10;
    Building_(&state, BUILDING_SPACEPORT, 80, "Spaceport", true);
    const mentat::s_queue_plan plan{.colony = 0, .product = BUILDING_SPACEPORT, .cost = 80, .turns = 8, .measured = true, .bc = 5};
    // Behind trade goods waits a building already (the author's game on turn 57): the goods out, nothing to queue.
    sol.producing[0] = COLONY_PRODUCTION_TRADE_GOODS;
    sol.producing[1] = BUILDING_SPACEPORT;
    std::vector<mentat::s_advice> lines = Worded_(Queue_(plan));
    DOCTEST_CHECK(Has_Text_(One_(lines), "the queue of the colony Sol I starts with Trade Goods, which takes all production, and Spaceport waits behind it"));
    DOCTEST_CHECK(lines[0].orders[0].kind == mentat::ORDER_UNBLOCK);
    // Trade goods alone: the building goes in and the goods give way.
    sol.producing[1] = COLONY_PRODUCTION_NONE;
    DOCTEST_CHECK(Has_Text_(One_(Worded_(Queue_(plan))), "Colony: Sol I: add Spaceport to the queue; about 8 turns."));
    // The computer finds nothing worth building: trade goods into an empty queue, never in place of a project under way.
    const mentat::s_queue_plan goods{.colony = 0, .product = COLONY_PRODUCTION_TRADE_GOODS};
    sol.producing[0] = COLONY_PRODUCTION_NONE;
    DOCTEST_CHECK(One_(Worded_(Queue_(goods))) ==
                  "Colony: Sol I: add Trade Goods to the queue. | Nothing in Sol I is worth building now: trade goods bring 5 BC a turn.");
    // It takes a ship off a poor empire's queue: the goods go first.
    sol.producing[0] = COLONY_PRODUCTION_SPY;
    me.surplus_bc = -3;
    DOCTEST_CHECK(Has_Text_(One_(Worded_(Queue_(goods))), "move Trade Goods to the head of the queue (now "));
    DOCTEST_CHECK(Has_Text_(One_(Worded_(Queue_(goods))), "trade goods bring 5 BC and keep the empire out of debt"));
    // It takes the ship out for good: so does the line, or the next one would have the goods out of the ship's way again.
    const mentat::s_queue_plan dropped{.colony = 0, .before = COLONY_PRODUCTION_SPY, .product = COLONY_PRODUCTION_TRADE_GOODS, .dropped = mentat::DROP_MONEY};
    lines = Worded_(Queue_(dropped));
    DOCTEST_CHECK(Has_Text_(One_(lines), "Colony: Sol I: take "));
    DOCTEST_CHECK(Has_Text_(One_(lines), " out of the queue (click it twice in the build list) and add Trade Goods."));
    DOCTEST_CHECK(Has_Text_(One_(lines), "BC a turn: there is no reserve, so "));
    DOCTEST_CHECK(Has_Text_(One_(lines), "trade goods bring 5 BC and keep the empire out of debt"));
    DOCTEST_CHECK(lines[0].orders[0].kind == mentat::ORDER_BUILD_INSTEAD);
    // What stood behind it is next, and nothing need be added.
    sol.producing[1] = BUILDING_SPACEPORT;
    const mentat::s_queue_plan next{.colony = 0, .before = COLONY_PRODUCTION_SPY, .product = BUILDING_SPACEPORT, .cost = 80, .turns = 8, .dropped = mentat::DROP_SIEGE};
    DOCTEST_CHECK(Has_Text_(One_(Worded_(Queue_(next))), "out of the queue (click it twice in the build list): Spaceport is next."));
    DOCTEST_CHECK(Has_Text_(One_(Worded_(Queue_(next))), "Foreign ships are at the colony Sol I or on their way there"));
}

DOCTEST_TEST_CASE("turn: a poor treasury takes the ship out of the queue, and the advice of the next look does not turn round") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    Basics_(&state);
    s_colony& sol = state.colonies[0];
    s_player& me = state.players[0];
    Hands_(&state, 0, 6, 12, 4);
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_NONE;
    sol.producing[0] = COLONY_PRODUCTION_SPY;
    me.bc = -400;
    const std::vector<mentat::s_queue_plan> queues = Computed_().queues;
    DOCTEST_REQUIRE(queues.size() == 1);
    DOCTEST_CHECK(queues[0].before == COLONY_PRODUCTION_SPY);
    DOCTEST_CHECK(queues[0].dropped == mentat::DROP_MONEY);
    // Carried out, the queue is as the computer wants it.
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_NONE;
    sol.producing[0] = queues[0].product;
    for (const mentat::s_queue_plan& plan : Computed_().queues) DOCTEST_CHECK(plan.product == queues[0].product);
}

DOCTEST_TEST_CASE("turn: colonists to other work, how many of whom, and what changes") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    state.colonies[0].producing[0] = BUILDING_SPACEPORT;
    mentat::s_computer_turn turn;
    turn.jobs = {{.colony = 0, .hands = {4, 1, 3}, .wanted = {2, 5, 1}, .food = {8, 4}, .industry = {3, 15}, .research = {9, 3}}};
    turn.industry_for_10_research = 18;
    state.players[0].research_produced = 24;
    state.players[0].industry_produced = 9;
    std::vector<mentat::s_advice> lines = Worded_(turn);
    DOCTEST_CHECK(One_(lines) == "Colony: Sol I: move 2 farmers to the workers and 2 scientists to the workers. | After the move: food 4 instead of 8, "
                                 "industry 15 instead of 3, research 3 instead of 9. Everyone is fed. A computer player of your race shares the rest so "
                                 "that the empire has about 18 production for 10 research; now it has 24 research and 9 production.");
    turn.industry_for_10_research = 0;
    DOCTEST_CHECK(Has_Text_(One_(Worded_(turn)), "Everyone is fed. More research would bring next to nothing"));
    DOCTEST_REQUIRE(lines[0].orders.size() == 2);
    DOCTEST_CHECK(lines[0].orders[0].count == 2);
    DOCTEST_CHECK(lines[0].orders[0].target == 1);
    {
        // Two farmers leave one colony and a worker takes to the fields of another: the second line names the first (the Human game, turn 126).
        mentat::s_computer_turn both = turn;
        state.colonies[1].owner = 0;
        state.colonies[1].planet = 1;
        both.jobs = {{.colony = 0, .hands = {4, 1, 0}, .wanted = {2, 3, 0}, .food = {8, 4}, .industry = {3, 9}},
            {.colony = 1, .hands = {1, 3, 0}, .wanted = {2, 2, 0}, .food = {2, 4}, .industry = {9, 7}}};
        lines = Worded_(both);
        DOCTEST_REQUIRE(lines.size() == 2);
        DOCTEST_CHECK_FALSE(Has_Text_(mentat::Utf8(lines[0].why), "lets farmers go"));
        DOCTEST_CHECK(Has_Text_(mentat::Utf8(lines[1].why), ("The colony " + mentat::Planet_Name(state.colonies[0].planet) + " lets farmers go to work where they bring more").c_str()));
        lines = Worded_(turn);
    }
    // Food to spare is why farmers may leave; hunger is why others go to the farms, and that is urgent.
    state.players[0].surplus_food = 6;
    DOCTEST_CHECK(Has_Text_(One_(Worded_(turn)), "The empire has more food than it eats (6 to spare)"));
    state.players[0].surplus_food = -3;
    turn.jobs = {{.colony = 0, .hands = {1, 3, 0}, .wanted = {2, 2, 0}, .food = {2, 4}, .industry = {9, 6}}};
    lines = Worded_(turn);
    DOCTEST_CHECK(Has_Text_(One_(lines), "move 1 worker to the farmers. | After the move: food 4 instead of 2, industry 6 instead of 9. The empire is short of food (3)"));
    DOCTEST_CHECK(lines[0].kind == mentat::ADVICE_ECON_FOOD);
    DOCTEST_CHECK(lines[0].urgency == 1);
    {
        // Under a blockade no food gets to the colony: its own shortage is the reason, whatever the empire has to spare (the Alkari on
        // turn 175: "the empire is short of food (4)" beside "3 to spare").
        test::s_saved_value<uint8_t> blockaded{state.stars[0].blockaded};
        test::s_saved_value<s_colony> colony{state.colonies[0]};
        state.players[0].surplus_food = 3;
        state.stars[0].blockaded = 1;
        state.colonies[0].maintenance[ECON_FOOD] = 7;
        state.colonies[0].production[ECON_FOOD] = 3;
        lines = Worded_(turn);
        DOCTEST_CHECK(Has_Text_(One_(lines), "An enemy fleet blockades the colony: no food gets there, and it lacks 4 of its own."));
        DOCTEST_CHECK(lines[0].urgency == 1);
    }
    {
        // Another colony starves and more farmers would not help it: the reason does not say that everyone is fed.
        test::s_saved_value<int16_t> fleet{state.players[0].n_freighters};
        state.players[0].surplus_food = -1;
        state.colonies[0].maintenance[ECON_FOOD] = state.colonies[0].production[ECON_FOOD] = 4;
        turn.jobs = {{.colony = 0, .hands = {2, 1, 3}, .wanted = {2, 3, 1}, .food = {4, 4}, .industry = {3, 9}, .research = {9, 3}}};
        state.players[0].n_freighters = 0;
        DOCTEST_CHECK(Has_Text_(One_(Worded_(turn)), "One more farmer here would not help: other colonies lack food (1), and there is no freighter to carry it."));
        state.players[0].n_freighters = 5;
        DOCTEST_CHECK(Has_Text_(One_(Worded_(turn)), "Food is short (1), but this colony needs no more farmers."));
    }
    {
        // The computer orders trade goods this very turn, or a work for a yard that had none: that is why the hands move, whatever is in work now.
        test::s_saved_value<bool> advised{advisor::enabled};
        test::s_saved_value<bool> designs{advisor::rules_battle_lessons};  // needs the ships' names
        advisor::enabled = true;
        advisor::rules_battle_lessons = false;
        state.players[0].surplus_food = 0;
        turn.jobs = {{.colony = 0, .hands = {2, 4, 1}, .wanted = {2, 1, 4}, .industry = {9, 3}, .research = {3, 12}, .yard = {BUILDING_SPACEPORT, COLONY_PRODUCTION_TRADE_GOODS}}};
        DOCTEST_CHECK(Has_Text_(One_(Worded_(turn)), "The colony builds nothing but trade goods"));
        turn.jobs = {{.colony = 0, .hands = {2, 1, 4}, .wanted = {2, 4, 1}, .industry = {3, 9}, .research = {12, 3}, .yard = {COLONY_PRODUCTION_TRADE_GOODS, BUILDING_SPACEPORT}}};
        DOCTEST_CHECK(Has_Text_(One_(Worded_(turn)), "something to build again, and with the present hands it would take more than 5 turns."));
        test::s_saved_value<bool> rule{advisor::rules_steady_hands};
        advisor::rules_steady_hands = false;
        DOCTEST_CHECK(Has_Text_(One_(Worded_(turn)), "Everyone is fed."));
    }
    // Hands that change places and bring the same are no news.
    state.players[0].surplus_food = 0;
    turn.jobs = {{.colony = 0, .hands = {1, 3, 0}, .wanted = {0, 4, 0}}};
    DOCTEST_CHECK(Worded_(turn).empty());
}

DOCTEST_TEST_CASE("turn: a purchase with what stays in the treasury; spies, transports, freighters, housing") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    s_colony& sol = state.colonies[0];
    s_player& me = state.players[0];
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_NONE;
    Building_(&state, BUILDING_SPACEPORT, 80, "Spaceport", true);
    sol.producing[0] = BUILDING_SPACEPORT;
    mentat::s_computer_turn turn;
    turn.purchases = {{.colony = 0, .price = 90, .turns = 7}};
    std::vector<mentat::s_advice> lines = Worded_(turn);
    DOCTEST_CHECK(Has_Text_(One_(lines), "Colony: buy Spaceport in the colony Sol I for 90 BC: it is finished this turn. | "
                                         "With its own industry the colony would need 7 turns. The price is 90 BC. You have 500 BC: 410 BC stay in the treasury"));
    DOCTEST_CHECK(lines[0].orders[0].kind == mentat::ORDER_BUY);
    turn.purchases[0].turns = -1;  // Colony_N_Turns_To_Produce of a colony that makes nothing
    DOCTEST_CHECK(Has_Text_(One_(Worded_(turn)), "would never finish it"));
    DOCTEST_CHECK_FALSE(Has_Text_(One_(Worded_(turn)), "After all the purchases"));
    // Two purchases a turn: each line names its own remainder and the one after both.
    turn.purchases.push_back({.colony = 0, .price = 60, .turns = 4});
    lines = Worded_(turn);
    DOCTEST_REQUIRE(lines.size() == 2);
    for (const mentat::s_advice& line : lines) {
        DOCTEST_CHECK(Has_Text_(mentat::Utf8(line.why), "After all the purchases advised now (2) 350 BC stay in the treasury."));
    }
    turn.purchases.pop_back();
    sol.producing[0] = COLONY_PRODUCTION_NONE;
    DOCTEST_CHECK(Has_Text_(One_(Worded_(Queue_({.colony = 0, .product = COLONY_PRODUCTION_SPY, .cost = 100, .turns = 10}))), "The empire has few agents"));
    DOCTEST_CHECK(Has_Text_(One_(Worded_(Queue_({.colony = 0, .product = COLONY_PRODUCTION_TRANSPORT_SHIP, .cost = 100, .turns = 10}))), "Only landed troops take a foreign colony"));
    const mentat::s_queue_plan freighters{.colony = 0, .product = COLONY_PRODUCTION_FREIGHTERS, .cost = 50, .turns = 5};
    lines = Worded_(Queue_(freighters));
    DOCTEST_CHECK(Has_Text_(One_(lines), "The empire grows, and a new colony lives on the food brought to it"));
    DOCTEST_CHECK(lines[0].kind == mentat::ADVICE_ECON_BUILD);
    // The only colony is hungry: nothing can be carried to it, and the settlers on their way stay the reason.
    me.surplus_food = -4;
    DOCTEST_CHECK(Has_Text_(One_(Worded_(Queue_(freighters))), "a new colony lives on the food brought to it"));
    state.colonies[1] = sol;
    MOX::NUM_COLONIES = 2;
    lines = Worded_(Queue_(freighters));
    DOCTEST_CHECK(Has_Text_(One_(lines), "The colonies are short of food (4), free freighters: 0."));
    DOCTEST_CHECK(lines[0].kind == mentat::ADVICE_ECON_FOOD);
    MOX::NUM_COLONIES = 1;
    DOCTEST_CHECK(Has_Text_(One_(Worded_(Queue_({.colony = 0, .product = COLONY_PRODUCTION_HOUSING}))), "Sol I has room for people (1 of "));
    // A refit without its ship, or a turn that could not be worked out, has no line.
    DOCTEST_CHECK(Worded_(Queue_({.colony = 0, .product = COLONY_PRODUCTION_REFIT})).empty());
    std::vector<mentat::s_advice> none;
    mentat::Turn_Advice(0, mentat::s_advice_input{}, &none);
    DOCTEST_CHECK(none.empty());
}

DOCTEST_TEST_CASE("the log of the computer's decisions: what changed in its turn, why, and what stands still") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    test::s_saved_value<int32_t> level{decision_log::level};
    test::s_saved_value<int32_t> date{MOX::stardate};
    test::s_saved_value<bool> seat{AIBUILD::best_play};
    s_colony& sol = state.colonies[0];
    s_player& me = state.players[0];
    MOX::NUM_COLONIES = 1;
    state.players[1].eliminated = 0;
    me.treaty[1] = 0;
    me.objectives = PLAYER_OBJECTIVE_EXPANSIONIST;
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_NONE;
    Building_(&state, BUILDING_SPACEPORT, 80, "Spaceport", true);
    MOX::stardate = 35011;
    const auto turn = [&](auto&& orders) {
        decision_log::Turn_Starts();
        orders();
        std::string all;
        for (const std::string& line : decision_log::Turn_Is_Decided()) all += line + "\n";
        return all;
    };
    const auto build = [&] {
        decision_log::Why(0, decision_log::QUEUE, 0, "it is worth most");
        decision_log::Why(0, decision_log::QUEUE, 0, "it is worth most");  // said twice, written once
        sol.producing[0] = BUILDING_SPACEPORT;
    };
    decision_log::level = decision_log::NOTHING;
    DOCTEST_CHECK(turn(build).empty());
    sol.producing[0] = COLONY_PRODUCTION_NONE;
    decision_log::level = decision_log::ORDERS;
    std::string said = turn(build);
    DOCTEST_CHECK_MESSAGE(said == "decision: stardate 35011 player 0 queue: colony 0 (Sol I) builds " + std::to_string(BUILDING_SPACEPORT) + " Spaceport after nothing; why: it is worth most\n", said);
    DOCTEST_CHECK(turn([] {}).empty());  // nothing new, and nobody listens between the turns
    DOCTEST_CHECK_FALSE(decision_log::Listens());
    said = turn([&] {
        AIBUILD::best_play = true;  // the computer in the player's seat, for the mentat: no order of the turn
        decision_log::Why(0, decision_log::RESEARCH, 0, "for the mentat");
        AIBUILD::best_play = false;
        me.treaty[1] = 4;
        me.current_research_field = 7;
        me.spies[1] = 2;
    });
    DOCTEST_CHECK_MESSAGE(said.find("research: field 7") != std::string::npos, said);
    DOCTEST_CHECK_MESSAGE(said.find("for the mentat") == std::string::npos, said);
    DOCTEST_CHECK_MESSAGE(said.find("diplomacy: treaty 4 with player 1 after 0") != std::string::npos, said);
    DOCTEST_CHECK_MESSAGE(said.find("spies: at player 1 2 (mission 0) after 0") != std::string::npos, said);
    // The tax: a new rate with the sums, and one that stays, for that is a decision too; without a word of the engine's, nothing.
    said = turn([&] {
        decision_log::Why(0, decision_log::STRATEGY, 1, "the sums");
        decision_log::Why(0, decision_log::STRATEGY, 2, "");
        me.tax_rate = 30;
    });
    DOCTEST_CHECK_MESSAGE(said.find("taxes: 30 after 0; why: the sums\n") != std::string::npos, said);
    said = turn([&] {
        decision_log::Why(0, decision_log::STRATEGY, 1, "the sums");
        decision_log::Why(0, decision_log::STRATEGY, 2, "9 BC short all the same");
    });
    DOCTEST_CHECK_MESSAGE(said.find("taxes: 30 stays, 9 BC short all the same; why: the sums\n") != std::string::npos, said);
    DOCTEST_CHECK(turn([] {}).empty());
    // What stands still: every ten turns.
    sol.producing[0] = COLONY_PRODUCTION_TRADE_GOODS;
    DOCTEST_CHECK(turn([] {}).empty());
    MOX::stardate = 35020;
    said = turn([] {});
    DOCTEST_CHECK_MESSAGE(said.find("queue: colony 0 (Sol I) still builds") != std::string::npos, said);
    DOCTEST_CHECK_MESSAGE(said.find("empire: race") != std::string::npos, said);
}

DOCTEST_TEST_CASE("turn: a colony ship, or what takes the planet sooner - a Colony Base, an outpost ship") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    for (int16_t& item : state.colonies[0].producing) item = COLONY_PRODUCTION_NONE;
    Building_(&state, BUILDING_COLONY_BASE, 200, "Colony Base", true);
    state.planets[1].star_index = 0;
    state.planets[1].colony_index = -1;
    state.planets[1].planet_type = PLANET_TYPE_PLANET;
    state.stars[0].planet_index[0] = 0;
    state.stars[0].planet_index[1] = 1;
    for (int i = 2; i < 5; ++i) state.stars[0].planet_index[i] = -1;
    MOX::planet_count = 2;
    state.stars[0].visited = 1;
    state.players[0].ship_range = 3;
    std::vector<mentat::s_advice> lines = Worded_(Queue_({.colony = 0, .product = COLONY_PRODUCTION_COLONY_SHIP, .cost = 500, .turns = 25}));
    DOCTEST_CHECK(One_(lines) == "Colony: Sol I: add a colony ship to the queue; about 25 turns. | Free planets in reach: 1; colony ships of yours out or "
                                 "in a queue: 0. Every colony adds production and votes.");
    DOCTEST_CHECK(lines[0].kind == mentat::ADVICE_COLONIZE);
    // The author's decision of 17.12.2026: a colony ship of 84 turns gives way.
    mentat::s_queue_plan plan{.colony = 0, .product = BUILDING_COLONY_BASE, .cost = 200, .turns = 34, .planet = 1, .ship_turns = 84};
    DOCTEST_CHECK(One_(Worded_(Queue_(plan))) == "Colony: build Colony Base in the colony Sol I (200 production) for the free planet Sol II of its system. | "
                                                 "A colony ship would take 84 turns; Colony Base settles a free planet of its own system in 34 turns.");
    plan.ship_turns = 0;  // the computer's own choice: no colony ship to compare with
    DOCTEST_CHECK(Has_Text_(One_(Worded_(Queue_(plan))), "Colony Base settles a free planet of its own system in 34 turns, with no ship."));
    plan = {.colony = 0, .product = COLONY_PRODUCTION_OUTPOST_SHIP, .cost = 100, .turns = 17, .planet = 1, .ship_turns = 84, .opens = 2};
    DOCTEST_CHECK(Has_Text_(One_(Worded_(Queue_(plan))), "for the free planet Sol II: an outpost there brings 2 unexplored stars within your ships' range. | A colony ship would take 84 turns"));
    plan.opens = 0;
    DOCTEST_CHECK(Has_Text_(One_(Worded_(Queue_(plan))), "(100 production) for the free planet Sol II. |"));
    // By worth (12.10): what the settler gives back, and when.
    plan = {.colony = 0, .product = BUILDING_COLONY_BASE, .cost = 200, .turns = 10, .planet = 1, .repaid = 40};
    DOCTEST_CHECK(Has_Text_(One_(Worded_(Queue_(plan))), "| Ready in 10 turns; once it lands, the colony gives back the cost in about 40 turns: better than any building"));
    plan = {.colony = 0, .product = COLONY_PRODUCTION_COLONY_SHIP, .cost = 500, .turns = 25, .planet = 1, .repaid = 60};
    DOCTEST_CHECK(Has_Text_(One_(Worded_(Queue_(plan))), "build a colony ship in the colony Sol I (500 production) for the free planet Sol II. | Ready in 25 turns;"));
    plan = {.colony = 0, .product = COLONY_PRODUCTION_OUTPOST_SHIP, .cost = 100, .turns = 17, .planet = 1, .opens = 2};
    DOCTEST_CHECK(Has_Text_(One_(Worded_(Queue_(plan))), "its place is Sol II: from there 2 unexplored stars will be within your ships' range. | Ready in 17 turns."));
    plan.opens = 0;
    DOCTEST_CHECK(Has_Text_(One_(Worded_(Queue_(plan))), "its place is Sol II. | Ready in 17 turns. The outpost extends the range"));
    DOCTEST_CHECK(Has_Text_(One_(Worded_(Queue_({.colony = 0, .product = COLONY_PRODUCTION_OUTPOST_SHIP, .cost = 100, .turns = 17}))), "Outpost sites in reach: 0"));
}

DOCTEST_TEST_CASE("turn: a warship is the design the computer takes, with why a warship now") {
    s_scope scope;
    s_recommend_scope tables;
    s_weapon_scope weapons;
    s_hull_scope hulls;
    test::s_game_state state;
    Setup_(&state);
    s_colony& sol = state.colonies[0];
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_NONE;
    // A frigate: attack 10, hits 10, 40 production; a cruiser: attack 40, hits 40, 200 production.
    Design_(&state, 0, "Frigate", 0, 1, 40);
    Design_(&state, 1, "Cruiser", 2, 4, 200);
    const auto plan = [](int16_t design, int32_t turns) {
        return mentat::s_queue_plan{.colony = 0, .product = COLBLDG::Colony_Production_From_Ship_Design_Index(design), .cost = design == 0 ? 40 : 200,
            .turns = turns, .design = design};
    };
    std::string line = One_(Worded_(Queue_(plan(1, 10))));
    DOCTEST_CHECK(Has_Text_(line, "Colony: Sol I: add Cruiser to the queue; about 10 turns. | The fleet is small"));
    DOCTEST_CHECK(Has_Text_(line, "Cruiser gives the most fighting power for its price: about 59 damage in a battle, hits 40, 200 production."));
    {
        test::s_saved_value<uint8_t> combat_flag{MOX::settings.strategic_combat_flag};
        MOX::settings.strategic_combat_flag = 1;
        DOCTEST_CHECK(Has_Text_(One_(Worded_(Queue_(plan(1, 10)))), "for its price: attack 40, hits 40, 200 production."));
    }
    War_(&state, 0, 1);
    DOCTEST_CHECK(Has_Text_(One_(Worded_(Queue_(plan(1, 10)))), "You are at war with Bbbb. Of your designs Cruiser gives the most"));
    // The words follow the computer's choice, whatever it is.
    DOCTEST_CHECK(Has_Text_(One_(Worded_(Queue_(plan(0, 2)))), "add Frigate to the queue; about 2 turns."));
}

DOCTEST_TEST_CASE("turn: an old ship is rebuilt to the player's best design of its hull, in tactical games") {
    s_scope scope;
    s_recommend_scope tables;
    s_weapon_scope weapons;
    s_hull_scope hulls;
    test::s_game_state state;
    Setup_(&state);
    test::s_saved_value<uint8_t> combat_flag{MOX::settings.strategic_combat_flag};
    MOX::settings.strategic_combat_flag = 0;
    s_colony& sol = state.colonies[0];
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_NONE;
    s_player& me = state.players[0];
    // The player keeps the designs in any order: the cruisers stand in the slots 0 and 3.
    Design_(&state, 0, "Old Cruiser", 2, 2, 100);
    Design_(&state, 1, "Frigate", 0, 1, 40);
    Design_(&state, 3, "New Cruiser", 2, 4, 200);
    Armed_Ship_(&state, 0, 0, 0, 100, 100);
    state.ships[0].d = me.ship_designs[0];
    state.ships[0].d.previous_owner = 0;
    std::vector<mentat::s_advice> lines = Worded_(Queue_({.colony = 0, .product = COLONY_PRODUCTION_REFIT, .cost = 200, .turns = 10, .ship = 0, .design = 3}));
    DOCTEST_CHECK(One_(lines) == "Colony: Sol I: refit the ship Old Cruiser: the REFIT button of the build screen, the ship, then the design New Cruiser; "
        "200 production, about 10 turns. | Old Cruiser is behind your technology. After the refit it does about 59 damage in a battle instead of 29; "
        "100 production spent on it add as much fighting power as 29 spent on a new ship, and it takes no more command points.");
    DOCTEST_CHECK(lines[0].orders[0].kind == mentat::ORDER_REFIT);
    // Its captain may stay aboard, and a queue at work gets the ship in front.
    strncpy(state.leaders[3].name, "Altos", sizeof(state.leaders[3].name) - 1);
    state.ships[0].officer_index = 3;
    sol.producing[0] = BUILDING_MARINE_BARRACKS;
    const std::string line = One_(Worded_(Queue_({.colony = 0, .product = COLONY_PRODUCTION_REFIT, .cost = 200, .turns = 10, .ship = 0, .design = 3})));
    DOCTEST_CHECK(Has_Text_(line, "then the design New Cruiser, and move it to the head of the queue (now "));
    DOCTEST_CHECK(Has_Text_(line, "command points. The ship's captain is Altos: when the game asks about the Officers HQ, answer NO and the captain stays aboard."));
    // No figure changes: the computer refits for the devices, and the line says that.
    me.ship_designs[3] = me.ship_designs[0];
    DOCTEST_CHECK(Has_Text_(One_(Worded_(Queue_({.colony = 0, .product = COLONY_PRODUCTION_REFIT, .cost = 200, .turns = 10, .ship = 0, .design = 3}))), "its equipment is new"));
}

DOCTEST_TEST_CASE("turn: the computer in the player's seat settles its diplomacy, by what the player sees") {
    s_scope scope;
    s_actions_scope actions;
    s_recommend_scope tables;
    s_weapon_scope weapons;
    s_hull_scope hulls;
    test::s_game_state state;
    Setup_(&state);
    Both_Contact_(&state, 1, 3);
    s_player& me = state.players[0];
    s_player& bbbb = state.players[1];
    s_player& dddd = state.players[3];
    bbbb.personality = dddd.personality = PLAYER_PERSONALITY_ERRATIC;
    Hulls_(&state, 0, 1, 0);
    Hulls_(&state, 1, 1, 1);
    Hulls_(&state, 2, 2, 3);
    me.relations[1] = 40;
    me.relations[3] = -30;
    // The chance is the rule's own: the score of an answer and every roll of the hundred that makes it a yes.
    for (const int treaty : {0, 3}) {
        DOCTEST_CAPTURE(treaty);
        me.treaty[1] = bbbb.treaty[0] = static_cast<int8_t>(treaty);
        bbbb.relations[0] = 40;  // the same as you see: what it says is what it thinks
        const mentat::s_neighbour_plan with = Computed_().diplomacy.with[1];
        const auto chance = [](int16_t bar) {
            int32_t yes = 0;
            const int32_t score = diplomac::Proposal_Score(1, 0, bar, 0);
            for (int32_t roll = 1; roll <= 100; ++roll) yes += score + roll >= 0 ? 1 : 0;
            return yes;
        };
        DOCTEST_CHECK(with.pact == (treaty == 0 ? chance(diplomac::PACT_BAR) : 0));
        DOCTEST_CHECK(with.trade == chance(diplomac::TRADE_BAR));  // they need no pact
        DOCTEST_CHECK(with.research == chance(diplomac::RESEARCH_BAR));
        DOCTEST_CHECK(diplomac::Valid_Treaty_Proposal(0, 1, 7) == 1);  // and the diplomacy screen takes both
        DOCTEST_CHECK(diplomac::Valid_Treaty_Proposal(0, 1, 8) == 1);
        DOCTEST_CHECK(with.offer == (treaty == 0 ? mentat::OFFER_PACT : mentat::OFFER_RESEARCH));
        DOCTEST_CHECK(with.alliance == 0);  // never under relations of 50
    }
    me.relations[1] = bbbb.relations[0] = 20;
    const int32_t next = Computed_().diplomacy.with[1].next;  // from there on the next treaty is likelier signed than not
    me.relations[1] = bbbb.relations[0] = static_cast<int8_t>(next - 1);
    DOCTEST_CHECK(Computed_().diplomacy.with[1].trade < prudence::ASK_CHANCE);
    me.relations[1] = bbbb.relations[0] = static_cast<int8_t>(next);
    DOCTEST_CHECK(Computed_().diplomacy.with[1].trade == prudence::ASK_CHANCE);
    me.relations[1] = bbbb.relations[0] = 40;
    // What it thinks in secret, and whom its fleet is stronger than, change nothing.
    const mentat::s_neighbour_plan open = Computed_().diplomacy.with[1];
    bbbb.relations[0] = -70;
    bbbb.threats[0] = 100;
    DOCTEST_CHECK(Computed_().diplomacy.with[1].trade == open.trade);
    DOCTEST_CHECK(Computed_().diplomacy.with[1].defence == open.defence);
    DOCTEST_CHECK(open.defence == 3);  // Dddd: disliked, and a match for you both
    // Its warships leave the player's sight: no known threat to sign against.
    MOX::NUM_STARS = 2;
    state.stars[1].x = 900;
    state.stars[1].y = 900;
    for (const int i : {2, 3}) {
        state.ships[i].location = 1;
        state.ships[i].x = state.ships[i].y = 900;
    }
    DOCTEST_CHECK(Computed_().diplomacy.with[1].defence == -1);
    // At war: when they listen again, and when the computer has had enough.
    War_(&state, 0, 3);
    Quiet_(&state, 0, 3, 4);
    mentat::s_neighbour_plan war = Computed_().diplomacy.with[3];
    DOCTEST_CHECK(war.peace_in == 6);
    DOCTEST_CHECK(war.quiet == 4);
    DOCTEST_CHECK_FALSE(war.peace);
    DOCTEST_CHECK(war.trade == 0);
    Quiet_(&state, 0, 3, 200);
    war = Computed_().diplomacy.with[3];
    DOCTEST_CHECK(war.peace);
    DOCTEST_CHECK(war.peace_in == 0);
    // Nothing of it is left in the game: the player is still human, the dice where they lay.
    const std::vector<s_player> players = state.players;
    const std::vector<s_ship_data> ships = state.ships;
    game_random::Set_Random_Seed(4711);
    (void)Computed_();
    DOCTEST_CHECK(game_random::Get_Random_Seed() == 4711);
    DOCTEST_CHECK(memcmp(players.data(), state.players.data(), players.size() * sizeof(s_player)) == 0);
    DOCTEST_CHECK(memcmp(ships.data(), state.ships.data(), ships.size() * sizeof(s_ship_data)) == 0);
    DOCTEST_CHECK(me.objectives == PLAYER_OBJECTIVE_HUMAN);
}

DOCTEST_TEST_CASE("turn: the computer in the player's seat sends the warships, by what the player sees") {
    s_scope scope;
    s_recommend_scope tables;
    s_weapon_scope weapons;
    s_hull_scope hulls;
    test::s_game_state state;
    Setup_(&state);
    Basics_(&state);
    s_player& me = state.players[0];
    s_colony& sol = state.colonies[0];
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_NONE;
    Hands_(&state, 0, 6, 12, 4);
    me.contact[1] = state.players[1].contact[0] = 1;
    me.ship_range = 5;
    me.ship_speed = 2;
    // Sol, a colony of the player's; Vega, a star of the player's ships; both explored.
    strcpy(state.stars[1].name, "Vega");
    state.stars[1].x = 130;
    state.stars[1].y = 100;
    state.stars[0].visited = state.stars[1].visited = 1;
    state.stars[0].has_colony = 1;
    MOX::NUM_STARS = 2;
    const auto warship = [&state](int index, int owner, int star, int beams) {
        Armed_Ship_(&state, index, owner, star, state.stars[star].x, state.stars[star].y);
        s_ship_design& d = state.ships[index].d;
        d.size = 2;
        d.cost = 100;
        d.speed = 2;
        d.previous_owner = static_cast<int8_t>(owner);
        d.ship_weapon[0].count = d.ship_weapon[0].current_count = static_cast<int16_t>(beams);
    };
    warship(0, 0, 1, 6);
    warship(1, 0, 1, 6);
    warship(2, 1, 0, 4);
    const std::vector<s_ship_data> ships(MOX::ship, MOX::ship + MOX::NUM_SHIPS);
    // At peace the computer keeps an eye on the neighbour's ship at Sol: no battle is spoken of.
    for (const mentat::s_fleet_plan& plan : Computed_().fleets) {
        DOCTEST_CHECK(plan.mission == mentat::FLEET_WATCH);
        DOCTEST_CHECK(plan.rival == 1);
        DOCTEST_CHECK(plan.chance == -1);
    }
    War_(&state, 0, 1);
    std::vector<mentat::s_fleet_plan> fleets = Computed_().fleets;
    DOCTEST_REQUIRE(!fleets.empty());
    DOCTEST_CHECK(fleets[0].mission == mentat::FLEET_INTERCEPT);
    DOCTEST_CHECK(fleets[0].from == 1);
    DOCTEST_CHECK(fleets[0].to == 0);
    DOCTEST_CHECK(fleets[0].ships.size() == 2);
    DOCTEST_CHECK(fleets[0].rival == 1);
    DOCTEST_CHECK(fleets[0].turns > 0);
    DOCTEST_CHECK(fleets[0].percent > 0);
    DOCTEST_CHECK(fleets[0].percent <= 100);
    // Two ships of cost 100 hold the player's own colony against one: the attacker's odds turned round.
    DOCTEST_CHECK(fleets[0].chance == 100 - war_odds::Battle_Percent({1, 100}, {2, 200}, true, true));
    DOCTEST_CHECK(fleets[0].chance > 50);
    // The ships stand where they stood, with no order.
    for (size_t i = 0; i < ships.size(); ++i) {
        DOCTEST_CHECK(MOX::ship[i].status == ships[i].status);
        DOCTEST_CHECK(MOX::ship[i].location == ships[i].location);
        DOCTEST_CHECK(MOX::ship[i].mission == ships[i].mission);
    }
    // One line for it, with the order, and no second one from the alert.
    std::vector<mentat::s_advice> advice = Advice_();
    const mentat::s_advice* defend = Find_(advice, mentat::ADVICE_DEFEND);
    DOCTEST_REQUIRE(defend != nullptr);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(defend->text), "send 2 warships from Vega to Sol to defend the colony"));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(defend->why), "Bbbb"));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(defend->why), ("about " + std::to_string(fleets[0].chance) + "%").c_str()));
    DOCTEST_CHECK(defend->orders.size() == 2);
    DOCTEST_CHECK(defend->orders[0].kind == mentat::ORDER_FLEET);
    DOCTEST_CHECK(defend->orders[0].target == 0);
    DOCTEST_CHECK(std::count_if(advice.begin(), advice.end(), [](const mentat::s_advice& line) { return line.kind == mentat::ADVICE_DEFEND; }) == 1);
    DOCTEST_CHECK_FALSE(Has_Text_(Advice_Texts_(advice), "{"));
    // The same ships already on their way: keep them on course.
    for (int i = 0; i < 2; ++i) {
        MOX::ship[i].status = 1;
        MOX::ship[i].location = SHIP_LOCATION_MOVING_OFFSET + 0;
        MOX::ship[i].x = 120;
        MOX::ship[i].turns_left = 1;
    }
    advice = Advice_();
    defend = Find_(advice, mentat::ADVICE_DEFEND);
    DOCTEST_REQUIRE(defend != nullptr);
    DOCTEST_CHECK(defend->text.key == "mentat.advice.defend_coming");

    // A ship on its way to Sol that no scanner of the player's reaches: the computer would know of it, the player does not.
    warship(0, 0, 1, 6);
    warship(1, 0, 1, 6);
    MOX::ship[2].status = 1;
    MOX::ship[2].location = SHIP_LOCATION_MOVING_OFFSET + 0;
    MOX::ship[2].x = 2000;
    MOX::ship[2].y = 2000;
    MOX::ship[2].turns_left = 3;
    DOCTEST_REQUIRE_FALSE(SHIPSTAK::Is_Ship_Detected_By(2, 0));
    for (const mentat::s_fleet_plan& plan : Computed_().fleets) DOCTEST_CHECK(plan.mission != mentat::FLEET_INTERCEPT);
    DOCTEST_CHECK(Find_(Advice_(), mentat::ADVICE_DEFEND) == nullptr);

    // The enemy's colony at Altair, undefended: an attack, once the player has been there.
    strcpy(state.stars[2].name, "Altair");
    state.stars[2].x = 160;
    state.stars[2].y = 100;
    state.stars[2].has_colony = 2;
    MOX::NUM_STARS = 3;
    state.planets[1] = state.planets[0];
    state.planets[1].star_index = 2;
    state.planets[1].colony_index = 1;
    state.stars[2].planet_index[0] = 1;
    MOX::planet_count = 2;
    state.colonies[1] = state.colonies[0];
    state.colonies[1].owner = 1;
    state.colonies[1].planet = 1;
    for (uint8_t& building : state.colonies[1].buildings) building = 0;
    MOX::NUM_COLONIES = 2;
    const auto attacks = [](const std::vector<mentat::s_fleet_plan>& plans) {
        return std::find_if(plans.begin(), plans.end(), [](const mentat::s_fleet_plan& plan) {
            return plan.mission == mentat::FLEET_ATTACK || plan.mission == mentat::FLEET_RAID || plan.mission == mentat::FLEET_BLOCKADE;
        });
    };
    fleets = Computed_().fleets;
    DOCTEST_CHECK(attacks(fleets) == fleets.end());
    state.stars[2].visited = 1;
    fleets = Computed_().fleets;
    const auto attack = attacks(fleets);
    DOCTEST_REQUIRE(attack != fleets.end());
    DOCTEST_CHECK(attack->from == 1);
    DOCTEST_CHECK(attack->to == 2);
    DOCTEST_CHECK(attack->rival == 1);
    DOCTEST_CHECK(attack->ships.size() == 2);
    DOCTEST_CHECK(attack->chance == -1);  // no warship seen there: no battle to speak of
    advice = Advice_();
    const auto line = std::find_if(advice.begin(), advice.end(), [](const mentat::s_advice& a) { return !a.orders.empty() && a.orders[0].kind == mentat::ORDER_FLEET; });
    DOCTEST_REQUIRE(line != advice.end());
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(line->text), "Altair I (Bbbb)"));
    DOCTEST_CHECK_FALSE(Has_Text_(mentat::Utf8(line->why), "{"));
    // A like colony with a fortress at the same star is not the one the computer goes for: the figure told is the weak one's.
    DOCTEST_CHECK(attack->planet == 1);
    state.planets[2] = state.planets[1];
    state.planets[2].colony_index = 2;
    state.stars[2].planet_index[1] = 2;
    MOX::planet_count = 3;
    state.colonies[2] = state.colonies[1];
    state.colonies[2].planet = 2;
    state.colonies[2].buildings[BUILDING_STAR_FORTRESS] = 1;
    state.colonies[2].buildings[BUILDING_MISSILE_BASE] = 1;
    MOX::NUM_COLONIES = 3;
    fleets = Computed_().fleets;
    const auto weak = attacks(fleets);
    DOCTEST_REQUIRE(weak != fleets.end());
    DOCTEST_CHECK(weak->planet == 1);
    DOCTEST_CHECK(weak->percent < 100);
    state.stars[2].planet_index[1] = -1;
    MOX::NUM_COLONIES = 2;
    MOX::planet_count = 2;
    // Ships that lie there already go on with it. They won the sky last turn: the colony is blockaded.
    for (int i = 0; i < 2; ++i) warship(i, 0, 2, 6);
    state.stars[2].blockaded_by[1] = 1;
    {
        test::s_saved_value<bool> raids{advisor::rules_raid_worth};
        advisor::rules_raid_worth = false;
        DOCTEST_CHECK(Computed_().fleets.empty());
        // Bomb and go: this colony makes nothing, so there is nothing to stay for, and the player is told so.
        advisor::rules_raid_worth = true;
        fleets = Computed_().fleets;
        DOCTEST_REQUIRE(fleets.size() == 1);
        DOCTEST_CHECK(fleets[0].from == 2);
        DOCTEST_CHECK(fleets[0].left == 1);
        DOCTEST_CHECK(fleets[0].ships.size() == 2);
        DOCTEST_CHECK(attacks(fleets) == fleets.end());
        DOCTEST_CHECK(fleets[0].mission == mentat::FLEET_STAGE);
        DOCTEST_CHECK(fleets[0].to == 0);
    }
    // Troops at Vega follow them when the computer would attack there (AIMOVE::Compute_Attack_Worthiness). A colony that makes nothing is
    // blockaded only: the troops stay with the reserve.
    warship(3, 0, 1, 0);
    MOX::ship[3].d.ship_type = SHIP_TYPE_TRANSPORT;
    {
        test::s_saved_value<bool> sorties{advisor::rules_attack_worth};
        advisor::rules_attack_worth = true;
        for (const mentat::s_fleet_plan& plan : Computed_().fleets) DOCTEST_CHECK(plan.mission == mentat::FLEET_LAND_STAGE);
    }
    state.colonies[1].production[ECON_INDUSTRY] = 40;
    fleets = Computed_().fleets;
    DOCTEST_REQUIRE(fleets.size() == 1);
    DOCTEST_CHECK(fleets[0].mission == mentat::FLEET_LAND);
    DOCTEST_CHECK(fleets[0].ships == std::vector<int16_t>{3});
    DOCTEST_CHECK(fleets[0].to == 2);
    DOCTEST_CHECK(fleets[0].planet == 1);
    DOCTEST_CHECK(fleets[0].rival == 1);
    DOCTEST_CHECK(MOX::ship[3].status == 0);
    advice = Advice_();
    const auto troops = std::find_if(advice.begin(), advice.end(), [](const mentat::s_advice& a) { return a.text.key == "mentat.recommend.ships.fleet_land"; });
    DOCTEST_REQUIRE(troops != advice.end());
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(troops->text), "send 1 transport with troops from Vega to Altair I (Bbbb)"));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(troops->why), "the troops take the colony"));
    DOCTEST_REQUIRE(troops->orders.size() == 1);
    DOCTEST_CHECK(troops->orders[0].product == 3);
    DOCTEST_CHECK(troops->orders[0].target == 2);
    MOX::ship[3].status = 5;
    state.colonies[1].production[ECON_INDUSTRY] = 0;
    state.stars[2].blockaded_by[1] = 0;
    // At peace nobody is attacked: ships apart gather at the point the computer keeps, and stay there.
    for (int i = 0; i < 2; ++i) warship(i, 0, 1, 6);
    me.treaty[1] = state.players[1].treaty[0] = 3;
    fleets = Computed_().fleets;
    DOCTEST_REQUIRE(fleets.size() == 1);
    DOCTEST_CHECK(fleets[0].mission == mentat::FLEET_STAGE);
    DOCTEST_CHECK(fleets[0].to == 0);
    DOCTEST_CHECK(Has_Text_(Why_Of_(Advice_(), mentat::ADVICE_ECON_WARSHIP), "In peace the fleet waits where it lies best"));
    for (int i = 0; i < 2; ++i) warship(i, 0, 0, 6);
    DOCTEST_CHECK(Computed_().fleets.empty());
}

DOCTEST_TEST_CASE("turn: the strength of a carrier counts the bombs of its squadrons when the lessons of battles are heeded") {
    s_scope scope;
    s_recommend_scope tables;
    s_weapon_scope weapons;
    s_hull_scope hulls;
    test::s_game_state state;
    Setup_(&state);
    Basics_(&state);
    test::s_saved_value<uint8_t> combat_flag{MOX::settings.strategic_combat_flag};
    test::s_saved_value<bool> advisor_on{advisor::enabled};
    test::s_saved_value<bool> lessons_on{advisor::rules_battle_lessons};
    test::s_saved_value<decltype(advisor::active_players)> players{advisor::active_players};
    MOX::settings.strategic_combat_flag = 0;
    advisor::enabled = true;
    advisor::active_players = 0xFF;
    state.players[0].tech_applications[TECH_APP_NUCLEAR_BOMB] = TECH_RESEARCH_STATUS_RESEARCHED;
    Armed_Ship_(&state, 0, 0, 0, 100, 100);
    s_ship_weapons& mount = state.ships[0].d.ship_weapon[0];
    const auto strength = [&](int16_t weapon, bool heeded) {
        mount.type = weapon;
        advisor::rules_battle_lessons = heeded;
        return AIPOWER::Ship_Strength_Vs_Ships(&game::current, legacy_world::Ship_Id(0), legacy_world::Player_Id(1));
    };
    // As in the original: a carrier of bombers is no warship.
    DOCTEST_CHECK(strength(WEAPON_BOMBER, false) == 0);
    DOCTEST_CHECK(strength(WEAPON_HEAVY_FIGHTER, false) == 0);
    DOCTEST_CHECK(strength(WEAPON_BOMBER, true) > 0);
    DOCTEST_CHECK(strength(WEAPON_HEAVY_FIGHTER, true) > strength(WEAPON_BOMBER, true));
    // Bombs in the ship's own bay still do nothing to ships, and the other weapons are rated as before.
    DOCTEST_CHECK(strength(WEAPON_NUCLEAR_BOMB, true) == 0);
    DOCTEST_CHECK(strength(2, true) == strength(2, false));
    advisor::active_players = 0xFE;
    DOCTEST_CHECK(strength(WEAPON_BOMBER, true) == 0);
}

DOCTEST_TEST_CASE("turn: the computer in the player's seat sends an outdated ship to the yard") {
    s_scope scope;
    s_recommend_scope tables;
    s_weapon_scope weapons;
    s_hull_scope hulls;
    test::s_game_state state;
    Setup_(&state);
    Basics_(&state);
    test::s_saved_value<uint8_t> combat_flag{MOX::settings.strategic_combat_flag};
    test::s_saved_value<decltype(TECHDATA::shields[0].tech_app_id)> shield_app{TECHDATA::shields[SHIELD_CLASS_I_SHIELD].tech_app_id};
    MOX::settings.strategic_combat_flag = 0;
    s_player& me = state.players[0];
    s_colony& sol = state.colonies[0];
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_NONE;
    Hands_(&state, 0, 6, 12, 4);
    state.planets[0].mineral_class = 4;
    sol.industry_per_worker = COLCALC::minerals_per_mine[4];
    sol.buildings[BUILDING_STAR_BASE] = 1;  // large hulls
    TECHDATA::shields[SHIELD_CLASS_I_SHIELD].tech_app_id = TECH_APP_CLASS_I_SHIELD;
    me.tech_applications[TECH_APP_CLASS_I_SHIELD] = TECH_RESEARCH_STATUS_RESEARCHED;
    Design_(&state, 3, "New Cruiser", 2, 4, 200);  // not in the slot the computer keeps for the hull
    Armed_Ship_(&state, 0, 0, 0, 100, 100);
    s_ship_design& ship = state.ships[0].d;
    ship.size = 2;
    ship.ship_type = SHIP_TYPE_COMBAT;
    ship.cost = 180;  // as dear as the new design, but with half the beams: the refit costs 40
    ship.previous_owner = 0;
    ship.ship_weapon[0].count = 2;
    // A neighbour with a stronger fleet, far from Sol: the computer wants more power of its own.
    me.contact[1] = state.players[1].contact[0] = 1;
    me.ship_range = 3;
    me.ship_speed = 1;
    strcpy(state.stars[1].name, "Vega");
    state.stars[1].x = 200;
    MOX::NUM_STARS = 2;
    for (int i = 1; i < 5; ++i) {
        Armed_Ship_(&state, i, 1, 1, 200, 100);
        state.ships[i].d.size = 2;
        state.ships[i].d.previous_owner = 1;
    }
    // What the computer orders on twenty turns in a row (it throws dice by the weights): the refits, the last of them, the new ships.
    struct s_orders {
        int32_t refits = 0;
        int32_t ships = 0;
        mentat::s_queue_plan refit;
    };
    const auto orders = []() {
        s_orders sum;
        test::s_saved_value<decltype(MOX::stardate)> date{MOX::stardate};
        for (int turn = 0; turn < 20; ++turn) {
            ++MOX::stardate;
            for (const mentat::s_queue_plan& plan : Computed_().queues) {
                if (plan.product == COLONY_PRODUCTION_REFIT) {
                    ++sum.refits;
                    sum.refit = plan;
                } else if (COLBLDG::Colony_Production_Is_Ship_Design(plan.product)) {
                    ++sum.ships;
                }
            }
        }
        return sum;
    };
    const std::vector<s_ship_design> designs(std::begin(me.ship_designs), std::end(me.ship_designs));
    test::s_saved_value<bool> rule{advisor::rules_refits};
    advisor::rules_refits = false;
    s_orders seen = orders();
    DOCTEST_CHECK(seen.refits == 0);  // the original computer pays for none
    DOCTEST_CHECK(seen.ships > 0);
    advisor::rules_refits = true;
    seen = orders();
    DOCTEST_CHECK(seen.refits > 0);
    DOCTEST_CHECK(seen.ships == 0);  // the refit gives more power for the production
    DOCTEST_CHECK(seen.refit.colony == 0);
    DOCTEST_CHECK(seen.refit.ship == 0);
    DOCTEST_CHECK(seen.refit.design == 3);
    DOCTEST_CHECK(seen.refit.cost == AIBUILD::Refit_Cost(&me, &ship, &me.ship_designs[3]));
    // The game itself is as it was: the ship in orbit, the designs in their slots.
    DOCTEST_CHECK(state.ships[0].status == 0);
    DOCTEST_CHECK(ship.ship_weapon[0].count == 2);
    DOCTEST_CHECK(std::memcmp(designs.data(), me.ship_designs, sizeof(me.ship_designs)) == 0);
    // A dear refit: the new ship. Out of command points no new ship is wanted, and the refit, which takes none, is made after all.
    ship.cost = 100;
    seen = orders();
    DOCTEST_CHECK(seen.refits == 0);
    DOCTEST_CHECK(seen.ships > 0);
    ship.cost = 180;
    me.command_points_used = me.command_points;
    me.bc = 10;
    seen = orders();
    DOCTEST_CHECK(seen.refits > 0);
    DOCTEST_CHECK(seen.ships == 0);
    // No better design of the hull: no refit.
    me.ship_designs[3].ship_weapon[0].count = 2;
    DOCTEST_CHECK(orders().refits == 0);
    test::s_saved_value<bool> advised{advisor::enabled};
    advisor::enabled = true;
    DOCTEST_CHECK(refit_rules::Weighed(0));
    MOX::settings.strategic_combat_flag = 1;  // the strategic game keeps every ship up to date by itself
    DOCTEST_CHECK_FALSE(refit_rules::Weighed(0));
}

DOCTEST_TEST_CASE("turn: a carrier is an armed ship") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    s_ship_design design = {};
    DOCTEST_CHECK(mentat::Design_Power(0, design).attack == 0);
    design.ship_weapon[0].type = WEAPON_INTERCEPTOR;
    design.ship_weapon[0].count = 1;
    DOCTEST_CHECK(mentat::Design_Power(0, design).attack > 0);
}

DOCTEST_TEST_CASE("turn: a reinforced hull and heavy armour make a ship tougher in tactical battles") {
    s_scope scope;
    s_hull_scope hulls;
    test::s_game_state state;
    Setup_(&state);
    const auto strategic = MOX::settings.strategic_combat_flag;
    s_ship_design design = {};
    design.size = 2;
    MOX::settings.strategic_combat_flag = 0;
    DOCTEST_CHECK(mentat::Design_Power(0, design).hits == 40);
    struct_::Set_Bit_Field(design.special_device_flags, SPECIAL_REINFORCED_HULL);
    DOCTEST_CHECK(mentat::Design_Power(0, design).hits == 80);
    struct_::Set_Bit_Field(design.special_device_flags, SPECIAL_HEAVY_ARMOR);
    DOCTEST_CHECK(mentat::Design_Power(0, design).hits == 120);
    MOX::settings.strategic_combat_flag = 1;
    DOCTEST_CHECK(mentat::Design_Power(0, design).hits == 40);
    MOX::settings.strategic_combat_flag = strategic;
}

DOCTEST_TEST_CASE("turn: a new ship design, its parts and what the battles say for it, in the four languages") {
    s_scope scope;
    s_recommend_scope tables;
    s_weapon_scope weapons;
    s_hull_scope hulls;
    test::s_game_state state;
    Setup_(&state);
    Design_(&state, 1, "Cruiser", 2, 4, 200);
    mentat::s_design_plan plan;
    plan.slot = 1;
    plan.design = state.players[0].ship_designs[1];
    plan.damage[0] = 30;
    plan.damage[1] = 80;
    plan.hits[0] = 90;
    plan.hits[1] = 240;
    plan.weapon_class[0] = lessons::BEAM;
    plan.weapon_class[1] = lessons::MISSILE;
    plan.yield[0] = 15;
    plan.yield[1] = 38;
    plan.battles = 7;
    text_language::language = text_language::LANGUAGE_EN;
    std::string why = mentat::Utf8(mentat::Design_Why(plan));
    // The number stands after the name; the same weapon in two mounts (another arc) is one item.
    static char beam[] = "Laser Cannon";
    TECHDATA::weapons[2].name = beam;
    plan.design.ship_weapon[1] = plan.design.ship_weapon[0];
    plan.design.ship_weapon[1].count = 3;
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(mentat::Design_Text(0, plan)),
        "hold Alt and type AD, and the computer redoes them all. Instead of Cruiser you get a ship with: Laser Cannon x7"));
    plan.design.ship_weapon[0].count = 1;
    plan.design.ship_weapon[1].count = 0;
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(mentat::Design_Text(0, plan)), "you get a ship with: Laser Cannon."));
    DOCTEST_CHECK(Has_Text_(why, "In your battles so far (7) beams did 15% of the damage they could, missiles 38%."));
    DOCTEST_CHECK(Has_Text_(why, "it should do 80 damage in a battle, your present design 30."));
    DOCTEST_CHECK(Has_Text_(why, "Its armour and hull for the same price: 240 points, now 90."));
    plan.devices = {SPECIAL_REINFORCED_HULL, SPECIAL_HEAVY_ARMOR};
    why = mentat::Utf8(mentat::Design_Why(plan));
    DOCTEST_CHECK(Has_Text_(why, "First of all "));
    DOCTEST_CHECK(Has_Text_(why, "in a battle, your present design 30."));
    for (const uint8_t language : {text_language::LANGUAGE_EN, text_language::LANGUAGE_RU, text_language::LANGUAGE_DE, text_language::LANGUAGE_FR}) {
        DOCTEST_CAPTURE(static_cast<int>(language));
        text_language::language = language;
        for (const int32_t battles : {0, 7}) {
            for (int32_t c = 0; c < lessons::WEAPON_CLASSES; ++c) {
                plan.battles = battles;
                plan.weapon_class[1] = c;
                why = mentat::Utf8(mentat::Design_Text(0, plan)) + mentat::Utf8(mentat::Design_Why(plan));
                DOCTEST_CAPTURE(why);
                DOCTEST_CHECK_FALSE(Has_Text_(why, "mentat."));
                DOCTEST_CHECK_FALSE(Has_Text_(why, "{"));
            }
        }
    }
}

DOCTEST_TEST_CASE("turn: every line in the four languages, with no key, placeholder or forbidden character") {
    s_scope scope;
    s_recommend_scope tables;
    s_weapon_scope weapons;
    s_hull_scope hulls;
    test::s_game_state state;
    Setup_(&state);
    s_colony& sol = state.colonies[0];
    sol.production[ECON_INDUSTRY] = 20;
    Design_(&state, 0, "Frigate", 0, 1, 40);
    for (const int building : {BUILDING_AUTOMATED_FACTORY, BUILDING_MARINE_BARRACKS, BUILDING_TERRAFORMING, BUILDING_SPACEPORT, BUILDING_COLONY_BASE,
             BUILDING_STAR_BASE, BUILDING_SPACE_ACADEMY, BUILDING_ALIEN_CONTROL_CENTER, BUILDING_ARTIFICIAL_PLANET, BUILDING_DIMENSIONAL_PORTAL}) {
        Building_(&state, building, 60, "Building", true);
    }
    std::vector<mentat::s_queue_plan> plans = {
        {.colony = 0, .product = BUILDING_AUTOMATED_FACTORY, .cost = 60, .turns = 1, .measured = true, .food = 1, .industry = 5, .research = 2, .bc = -1,
            .morale = 2, .population = 3, .growth = 40, .command = 1},
        {.colony = 0, .product = BUILDING_STAR_BASE, .cost = 60, .turns = 3, .measured = true, .bc = 8, .command = 1},
        {.colony = 0, .product = BUILDING_SPACE_ACADEMY, .cost = 60, .turns = 3},
        {.colony = 0, .product = BUILDING_ALIEN_CONTROL_CENTER, .cost = 60, .turns = 3},
        {.colony = 0, .product = BUILDING_ARTIFICIAL_PLANET, .cost = 60, .turns = 3},
        {.colony = 0, .product = BUILDING_DIMENSIONAL_PORTAL, .cost = 60, .turns = 3},
        {.colony = 0, .product = BUILDING_MARINE_BARRACKS, .cost = 60, .turns = 2},
        {.colony = 0, .product = BUILDING_TERRAFORMING, .cost = 60, .turns = 5},
        {.colony = 0, .product = BUILDING_SPACEPORT, .cost = 60, .turns = 21},
        {.colony = 0, .product = BUILDING_COLONY_BASE, .cost = 60, .turns = 3, .planet = 0, .ship_turns = 84},
        {.colony = 0, .product = BUILDING_COLONY_BASE, .cost = 60, .turns = 3, .planet = 0},
        {.colony = 0, .product = COLONY_PRODUCTION_OUTPOST_SHIP, .cost = 60, .turns = 3, .planet = 0, .ship_turns = 84, .opens = 1},
        {.colony = 0, .product = COLBLDG::Colony_Production_From_Ship_Design_Index(0), .cost = 40, .turns = 2},
    };
    for (const int16_t product : std::initializer_list<int16_t>{COLONY_PRODUCTION_COLONY_SHIP, COLONY_PRODUCTION_OUTPOST_SHIP, COLONY_PRODUCTION_SPY, COLONY_PRODUCTION_TRANSPORT_SHIP,
             COLONY_PRODUCTION_FREIGHTERS, COLONY_PRODUCTION_HOUSING, COLONY_PRODUCTION_TRADE_GOODS}) {
        plans.push_back({.colony = 0, .product = product, .cost = 60, .turns = 4});
    }
    for (const uint8_t language : {text_language::LANGUAGE_EN, text_language::LANGUAGE_RU, text_language::LANGUAGE_DE, text_language::LANGUAGE_FR}) {
        DOCTEST_CAPTURE(static_cast<int>(language));
        text_language::language = language;
        std::string all;
        for (const int16_t food : {0, -3, 5}) {
            state.players[0].surplus_food = food;
            state.players[0].surplus_bc = static_cast<int16_t>(food);
            for (const int16_t head : std::initializer_list<int16_t>{COLONY_PRODUCTION_NONE, BUILDING_SPACEPORT}) {
                sol.producing[0] = head;
                for (const mentat::s_queue_plan& plan : plans) all += Advice_Texts_(Worded_(Queue_(plan)));
                mentat::s_computer_turn turn;
                turn.jobs = {{.colony = 0, .hands = {3, 1, 1}, .wanted = {1, 2, 2}, .food = {6, 2}, .industry = {3, 6}, .research = {3, 6}},
                    {.colony = 0, .hands = {1, 3, 1}, .wanted = {3, 1, 1}, .food = {2, 6}, .industry = {9, 3}},
                    {.colony = 0, .hands = {1, 1, 5}, .wanted = {2, 5, 0}, .food = {2, 4}, .industry = {3, 15}, .research = {15, 0}},
                    {.colony = 0, .hands = {1, 5, 1}, .wanted = {1, 1, 5}}};
                all += Advice_Texts_(Worded_(turn));
            }
        }
        DOCTEST_CHECK(all.size() > 5000);
        DOCTEST_CHECK_FALSE(Has_Text_(all, "{"));
        DOCTEST_CHECK_FALSE(Has_Text_(all, "mentat."));
        if (language != text_language::LANGUAGE_RU) continue;
        DOCTEST_CHECK_FALSE(Has_Text_(all, "\xD1\x91"));      // no yo
        DOCTEST_CHECK_FALSE(Has_Text_(all, "\xD0\x81"));
        DOCTEST_CHECK_FALSE(Has_Text_(all, "\xC2\xAB"));      // no guillemets
        DOCTEST_CHECK_FALSE(Has_Text_(all, "\xE2\x80\x94"));  // no em dash
        DOCTEST_CHECK(Has_Text_(all, "2 фермеров в рабочие") == false);
        DOCTEST_CHECK(Has_Text_(all, "переведите 1 фермера в рабочие и 1 фермера в ученые."));
        DOCTEST_CHECK(Has_Text_(all, "еда +1, производство +5, наука +2, мораль +10%, предел населения +3, прирост населения +40 тыс. за ход, командные очки +1, доход -1 МК."));
    }
}

DOCTEST_TEST_CASE("turn: worked out twice it is the same, and the game stays as it was") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    s_colony& sol = state.colonies[0];
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_NONE;
    Hands_(&state, 0, 4, 2, 4);
    sol.production[ECON_INDUSTRY] = 10;
    Building_(&state, BUILDING_AUTOMATED_FACTORY, 60, "Automated Factory", true);
    const std::vector<s_player> players = state.players;
    const std::vector<s_colony> colonies = state.colonies;
    const std::vector<s_planet_data> planets = state.planets;
    game_random::Set_Random_Seed(4242);
    const mentat::s_computer_turn first = Computed_();
    const mentat::s_computer_turn second = Computed_();
    DOCTEST_CHECK(first.valid);
    DOCTEST_CHECK(game_random::Get_Random_Seed() == 4242);
    DOCTEST_CHECK(memcmp(players.data(), state.players.data(), players.size() * sizeof(s_player)) == 0);
    DOCTEST_CHECK(memcmp(colonies.data(), state.colonies.data(), colonies.size() * sizeof(s_colony)) == 0);
    DOCTEST_CHECK(memcmp(planets.data(), state.planets.data(), planets.size() * sizeof(s_planet_data)) == 0);
    DOCTEST_CHECK_FALSE(AIBUILD::best_play);
    DOCTEST_CHECK(prudence::seated == -1);
    DOCTEST_REQUIRE(first.queues.size() == second.queues.size());
    for (size_t i = 0; i < first.queues.size(); ++i) DOCTEST_CHECK(first.queues[i].product == second.queues[i].product);
    DOCTEST_REQUIRE(first.jobs.size() == second.jobs.size());
}

DOCTEST_TEST_CASE("freighters: the colony with the most industry builds them, right after what it has bought") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    s_colony strong = state.colonies[0], weak = state.colonies[0];
    strong.production[ECON_INDUSTRY] = 30;
    weak.production[ECON_INDUSTRY] = 10;
    for (s_colony* colony : {&strong, &weak}) {
        colony->bought_outright = 0;
        for (int16_t& item : colony->producing) item = COLONY_PRODUCTION_NONE;
    }
    strong.producing[0] = BUILDING_AUTOMATED_FACTORY;
    strong.producing[1] = BUILDING_MARINE_BARRACKS;
    s_colony built = strong, idle = weak;
    aidudes::Queue_Freighters({&idle, &built});
    DOCTEST_CHECK(built.producing[0] == COLONY_PRODUCTION_FREIGHTERS);
    DOCTEST_CHECK(built.producing[1] == BUILDING_AUTOMATED_FACTORY);
    DOCTEST_CHECK(built.producing[2] == BUILDING_MARINE_BARRACKS);
    DOCTEST_CHECK(idle.producing[0] == COLONY_PRODUCTION_NONE);

    // Bought: the factory is finished this turn, and the settlement of one colonist does not get the freighters for that.
    built = strong;
    built.bought_outright = 20;
    for (int32_t turn = 0; turn < 2; ++turn) {  // asked twice, ordered once
        aidudes::Queue_Freighters({&idle, &built});
        DOCTEST_CHECK(built.producing[0] == BUILDING_AUTOMATED_FACTORY);
        DOCTEST_CHECK(built.producing[1] == COLONY_PRODUCTION_FREIGHTERS);
        DOCTEST_CHECK(built.producing[2] == BUILDING_MARINE_BARRACKS);
        DOCTEST_CHECK(built.producing[3] == COLONY_PRODUCTION_NONE);
        DOCTEST_CHECK(idle.producing[0] == COLONY_PRODUCTION_NONE);
    }

    // They are missing when food waits for them, when settlers are on their way, and when a colony starves, the empire has none at all and
    // another colony could grow the food.
    s_player& me = state.players[0];
    s_colony fertile = strong, barren = weak;
    Hands_(&state, 0, 1, 2, 0);
    std::copy(std::begin(state.colonies[0].pop), std::end(state.colonies[0].pop), std::begin(fertile.pop));
    fertile.n_pops = 3;
    fertile.food2_per_farmer = 4;
    fertile.production[ECON_FOOD] = fertile.maintenance[ECON_FOOD] = 3;
    barren.food2_per_farmer = 0;
    barren.production[ECON_FOOD] = 0;
    barren.maintenance[ECON_FOOD] = 1;
    const std::vector<s_colony*> both{&fertile, &barren}, alone{&barren};
    me.surplus_food = 0;
    me.surplus_freighters = 0;
    me.n_freighters = 0;
    DOCTEST_CHECK_FALSE(aidudes::Freighters_Short(me, 0, both));
    DOCTEST_CHECK(aidudes::Freighters_Short(me, 1, alone));
    me.surplus_food = -1;
    DOCTEST_CHECK(aidudes::Freighters_Short(me, 0, both));
    DOCTEST_CHECK_FALSE(aidudes::Freighters_Short(me, 0, alone));  // nobody to bring it food
    fertile.n_pops = 1;                                            // farmers all: it grows no more
    DOCTEST_CHECK_FALSE(aidudes::Freighters_Short(me, 0, both));
    fertile.n_pops = 3;
    me.n_freighters = 5;
    DOCTEST_CHECK_FALSE(aidudes::Freighters_Short(me, 0, both));
    me.surplus_freighters = -1;
    DOCTEST_CHECK(aidudes::Freighters_Short(me, 0, alone));

    idle.producing[0] = COLONY_PRODUCTION_FREIGHTERS;  // built already
    built = strong;
    aidudes::Queue_Freighters({&idle, &built});
    DOCTEST_CHECK(built.producing[0] == BUILDING_AUTOMATED_FACTORY);
}

DOCTEST_TEST_CASE("turn: an idle colony hears of one building for ten turns, not of another every turn") {
    s_scope scope;
    s_economy_scope tables;
    test::s_saved_value<bool> by_the_dice{advisor::rules_building_worth};
    advisor::rules_building_worth = false;
    test::s_game_state state;
    Setup_(&state);
    s_colony& sol = state.colonies[0];
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_NONE;
    sol.production[ECON_INDUSTRY] = 10;
    for (const int building : {BUILDING_AUTOMATED_FACTORY, BUILDING_MARINE_BARRACKS, BUILDING_BIOSPHERES, BUILDING_HYDROPONIC_FARM, BUILDING_SPACEPORT}) {
        Building_(&state, building, 60, "Building", true);
        state.players[0].tech_applications[TECHDATA::buildings[building].tech_app] = TECH_RESEARCH_STATUS_RESEARCHED;
    }
    const auto advised = [] {
        for (const mentat::s_queue_plan& plan : Computed_().queues) {
            if (plan.colony == 0) return static_cast<int32_t>(plan.product);
        }
        return 0;
    };
    const int32_t date = MOX::stardate / 10 * 10;
    const int32_t kept = MOX::stardate;
    std::set<int32_t> spans;
    for (int32_t span = 0; span < 12; ++span) {
        MOX::stardate = date + span * 10;
        const int32_t first = advised();
        spans.insert(first);
        for (int32_t turn = 1; turn < 10; turn += 4) {
            MOX::stardate = date + span * 10 + turn;
            DOCTEST_CHECK(advised() == first);
        }
    }
    DOCTEST_CHECK(spans.size() > 1);  // still the computer's dice, not its heaviest weight alone
    // One more building to choose from takes the advice only to itself: each building keeps a die of its own.
    uint8_t& known = state.players[0].tech_applications[TECHDATA::buildings[BUILDING_BIOSPHERES].tech_app];
    const uint8_t researched = known;
    int32_t taken = 0;
    for (int32_t span = 0; span < 40; ++span) {
        MOX::stardate = date + span * 10;
        known = 0;
        const int32_t without = advised();
        known = researched;
        const int32_t with = advised();
        DOCTEST_CAPTURE(without);
        DOCTEST_CAPTURE(with);
        taken += with == BUILDING_BIOSPHERES;
        DOCTEST_CHECK((with == without || with == BUILDING_BIOSPHERES));
    }
    MOX::stardate = kept;
    DOCTEST_CHECK(taken > 0);
}

DOCTEST_TEST_CASE("building worth: the promise is the game's own figure, and nothing is left behind") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    s_colony& sol = state.colonies[0];
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_NONE;
    Hands_(&state, 0, 3, 5, 4);
    sol.producing[0] = COLONY_PRODUCTION_TRADE_GOODS;
    Building_(&state, BUILDING_AUTOMATED_FACTORY, 60, "Automated Factory", true);
    Building_(&state, BUILDING_RESEARCH_LAB, 60, "Research Laboratory", true);
    Building_(&state, BUILDING_BIOSPHERES, 60, "Biospheres", true);
    Building_(&state, BUILDING_TERRAFORMING, 250, "Terraforming", true);
    MOX::planet[sol.planet].climate = sol.climate = PLANET_CLIMATE_TUNDRA;
    const s_colony colony = sol;
    const s_planet_data planet = MOX::planet[sol.planet];
    game_random::Set_Random_Seed(77);
    building_worth::s_worth of[BUILDING_COUNT];
    for (const int16_t building : {BUILDING_AUTOMATED_FACTORY, BUILDING_RESEARCH_LAB, BUILDING_BIOSPHERES, BUILDING_TERRAFORMING}) {
        of[building] = building_worth::Reckon(&sol, building);
        DOCTEST_CHECK(memcmp(&colony, &sol, sizeof(colony)) == 0);
        DOCTEST_CHECK(memcmp(&planet, &MOX::planet[sol.planet], sizeof(planet)) == 0);
    }
    // The same sums for all of them at once, for the purchases (purchase_worth.h).
    const std::vector<building_worth::s_work> works = building_worth::Works(&sol, building_worth::Rates(sol.owner));
    for (const int16_t building : {BUILDING_AUTOMATED_FACTORY, BUILDING_RESEARCH_LAB, BUILDING_BIOSPHERES, BUILDING_TERRAFORMING}) {
        const auto work = std::find_if(works.begin(), works.end(), [building](const auto& w) { return w.building == building; });
        DOCTEST_REQUIRE(work != works.end());
        DOCTEST_CHECK(work->yields == doctest::Approx(of[building].yields));
    }
    DOCTEST_CHECK(memcmp(&colony, &sol, sizeof(colony)) == 0);
    DOCTEST_CHECK(game_random::Get_Random_Seed() == 77);

    s_colony without = sol, with = sol;
    without.producing[0] = with.producing[0] = COLONY_PRODUCTION_NONE;
    with.buildings[BUILDING_AUTOMATED_FACTORY] = 1;
    sol = without;
    COLCALC::Pre_Import_Computing(&sol);
    const int32_t before = sol.production[ECON_INDUSTRY] - sol.maintenance[ECON_INDUSTRY];
    sol = with;
    COLCALC::Pre_Import_Computing(&sol);
    const int32_t after = sol.production[ECON_INDUSTRY] - sol.maintenance[ECON_INDUSTRY];
    sol = colony;
    const building_worth::s_worth& factory = of[BUILDING_AUTOMATED_FACTORY];
    DOCTEST_CHECK(after > before);
    DOCTEST_CHECK(factory.industry == after - before);
    DOCTEST_CHECK(factory.turns == (60 + before - 1) / before);
    DOCTEST_CHECK(factory.payback > 0);
    DOCTEST_CHECK(factory.payback < 60);
    DOCTEST_CHECK(of[BUILDING_RESEARCH_LAB].research > 0);
    DOCTEST_CHECK(factory.worth > of[BUILDING_BIOSPHERES].worth);  // the original's scores say the other way round
    DOCTEST_CHECK(of[BUILDING_BIOSPHERES].colonists >= 0);

    // Industry is weighed as industry alone. An empty queue brings the money of trade goods as well: counted with it, a unit was worth 1.25.
    DOCTEST_CHECK(factory.money <= 0);  // its upkeep, no trade
    const double tax = (after - before) * state.players[0].tax_rate / 100.0;
    DOCTEST_CHECK(factory.gain <= after - before + building_worth::MONEY_RATE * (tax + 1));
    const double at_work = [&sol]() {
        sol.producing[0] = BUILDING_AUTOMATED_FACTORY;
        COLCALC::Pre_Import_Computing(&sol);
        return building_worth::Makes(sol.owner, sol);
    }();
    for (const int16_t idle : {COLONY_PRODUCTION_TRADE_GOODS, COLONY_PRODUCTION_AI_TRADE_GOODS, COLONY_PRODUCTION_NONE}) {
        sol.producing[0] = idle;
        COLCALC::Pre_Import_Computing(&sol);
        DOCTEST_CHECK(building_worth::Makes(sol.owner, sol) == doctest::Approx(at_work));
    }
    sol = colony;
}

DOCTEST_TEST_CASE("building worth: the computer's dice keep the defence, the economy goes by what repays") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    s_colony& sol = state.colonies[0];
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_NONE;
    Hands_(&state, 0, 3, 5, 4);
    uint16_t can[BUILDING_COUNT] = {};
    for (const int building : {BUILDING_AUTOMATED_FACTORY, BUILDING_BIOSPHERES, BUILDING_MISSILE_BASE}) {
        Building_(&state, building, 60, "Building", true);
        can[building] = 1;
    }
    DOCTEST_CHECK(building_worth::Instead_Of(BUILDING_MISSILE_BASE, &sol, can, false) == BUILDING_MISSILE_BASE);
    DOCTEST_CHECK(building_worth::Instead_Of(COLONY_PRODUCTION_HOUSING, &sol, can, false) == COLONY_PRODUCTION_HOUSING);
    DOCTEST_CHECK(building_worth::Instead_Of(BUILDING_BIOSPHERES, &sol, can, false) == BUILDING_AUTOMATED_FACTORY);
    // Nothing pays back what it costs: trade goods.
    TECHDATA::buildings[BUILDING_AUTOMATED_FACTORY].cost = TECHDATA::buildings[BUILDING_BIOSPHERES].cost = 30000;
    DOCTEST_CHECK(building_worth::Instead_Of(BUILDING_BIOSPHERES, &sol, can, false) ==
        (COLCALC::Colony_Can_Build_Product(&sol, COLONY_PRODUCTION_TRADE_GOODS) == 1 ? COLONY_PRODUCTION_TRADE_GOODS : BUILDING_BIOSPHERES));

    // Whom it is for: computers with the advisor's rules, half of the seats in a bench, never a human's own automatic building.
    test::s_saved_value<bool> advised{advisor::enabled};
    advisor::enabled = true;
    DOCTEST_CHECK_FALSE(building_worth::Enabled(0));
    DOCTEST_CHECK(building_worth::Enabled(1));
    test::s_saved_value<int32_t> seats{advisor::building_worth_scope};
    advisor::building_worth_scope = 1;
    DOCTEST_CHECK_FALSE(building_worth::Enabled(1));
    DOCTEST_CHECK(building_worth::Enabled(2));
    advisor::building_worth_scope = 2;
    DOCTEST_CHECK(building_worth::Enabled(1));
    DOCTEST_CHECK_FALSE(building_worth::Enabled(2));
    test::s_saved_value<bool> rule{advisor::rules_building_worth};
    advisor::rules_building_worth = false;
    DOCTEST_CHECK_FALSE(building_worth::Enabled(1));
}

DOCTEST_TEST_CASE("settled hands: the works are chosen for a colony whose farmers are in the fields") {
    s_scope scope;
    s_recommend_scope tables;
    test::s_game_state state;
    Setup_(&state);
    Basics_(&state);
    test::s_saved_value<bool> advised{advisor::enabled};
    test::s_saved_value<bool> rule{advisor::rules_settled_hands};
    test::s_saved_value<bool> designs{advisor::rules_battle_lessons};  // needs the ships' names
    advisor::enabled = true;
    advisor::rules_battle_lessons = false;
    s_colony& sol = state.colonies[0];
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_NONE;
    // Eight people, half of them needed in the fields: the enrichment frees some of them, the computer's first arrangement has none there.
    Hands_(&state, 0, 4, 4, 4);
    sol.climate = PLANET_CLIMATE_TERRAN;
    state.planets[sol.planet].climate = PLANET_CLIMATE_TERRAN;
    Building_(&state, BUILDING_SOIL_ENRICHMENT, 10, "Soil Enrichment", true);
    const auto chosen = [](const mentat::s_computer_turn& turn) {
        const auto found = std::find_if(turn.queues.begin(), turn.queues.end(), [](const mentat::s_queue_plan& q) { return q.colony == 0; });
        return found == turn.queues.end() ? COLONY_PRODUCTION_NONE : found->product;
    };
    const s_colony before = sol;
    const s_player owner = state.players[0];
    advisor::rules_settled_hands = false;
    const mentat::s_computer_turn without = Computed_();
    advisor::rules_settled_hands = true;
    const mentat::s_computer_turn with = Computed_();
    DOCTEST_CHECK(chosen(without) != BUILDING_SOIL_ENRICHMENT);
    DOCTEST_CHECK(chosen(with) == BUILDING_SOIL_ENRICHMENT);
    // The rehearsal leaves nothing behind: the same hands in the end, the same freighters, the player's own colony untouched.
    DOCTEST_REQUIRE(with.jobs.size() == without.jobs.size());
    for (size_t i = 0; i < with.jobs.size(); ++i) {
        mentat::s_job_plan same = without.jobs[i];
        std::copy(std::begin(with.jobs[i].yard), std::end(with.jobs[i].yard), same.yard);  // the work chosen is what may differ
        DOCTEST_CHECK(std::memcmp(&with.jobs[i], &same, sizeof(mentat::s_job_plan)) == 0);
    }
    DOCTEST_CHECK(std::memcmp(&before, &sol, sizeof(s_colony)) == 0);
    DOCTEST_CHECK(std::memcmp(&owner, &state.players[0], sizeof(s_player)) == 0);
}

DOCTEST_TEST_CASE("steady hands: nobody moves without a reason") {
    s_scope scope;
    s_recommend_scope tables;
    test::s_game_state state;
    Setup_(&state);
    Basics_(&state);
    test::s_saved_value<bool> advised{advisor::enabled};
    test::s_saved_value<bool> rule{advisor::rules_steady_hands};
    test::s_saved_value<bool> designs{advisor::rules_battle_lessons};  // needs the ships' names
    advisor::enabled = true;
    advisor::rules_battle_lessons = false;
    s_colony& sol = state.colonies[0];
    sol.climate = PLANET_CLIMATE_TERRAN;
    state.planets[sol.planet].climate = PLANET_CLIMATE_TERRAN;
    Building_(&state, BUILDING_AUTOMATED_FACTORY, 60, "Automated Factory", true);

    struct s_seen {
        int32_t hands[3];
        int32_t food;
    };
    // The colony as the computer leaves it, with these hands the turn before and this in its yard.
    const auto placed = [&](int farmers, int workers, int scientists, int16_t work, int32_t cost, int32_t spent) {
        for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_NONE;
        Hands_(&state, 0, farmers, workers + scientists, 14);  // the morale of a colony without a capital takes two thirds
        for (int i = 0; i < scientists; ++i) POP::Set_Prof(&sol.pop[farmers + workers + i], POP::PROF_SCIENTIST);
        sol.producing[0] = work;
        sol.production_spent = static_cast<decltype(sol.production_spent)>(spent);
        TECHDATA::buildings[BUILDING_AUTOMATED_FACTORY].cost = static_cast<uint16_t>(cost);
        COLCALC::Do_Player_Colony_Calculations(0);
        const s_colony kept_colony = sol;
        const s_player kept_player = state.players[0];
        auto ai = std::make_unique<AIDATA::s_state>();
        const game::s_view world = legacy_world::World();
        test::s_saved_value<bool> best{AIBUILD::best_play};
        AIBUILD::best_play = true;
        aidudes::s_ai_colony_context ctx{legacy_world::Player_Id(0), &state.players[0], &ai->players[0].colony_work, &world, false};
        aidudes::Collect_AI_Colonies(&ctx);
        const auto before = steady_hands::Remember(ctx);
        for (auto& info : ctx.work->colonies) aidudes::Do_Unblockaded_Colony(&world, &info);
        aidudes::Assign_Additional_Research_Industry(&ctx);
        aidudes::Industry_Sanity_Check(&ctx);
        aidudes::Assign_Additional_Unblockaded_Farmers(&ctx);
        steady_hands::Keep(&ctx, 0, before);
        s_seen seen{};
        for (int i = 0; i < sol.n_pops; ++i) ++seen.hands[POP::Get_Prof(POP::Load(&sol.pop[i]))];
        seen.food = state.players[0].surplus_food;
        sol = kept_colony;
        state.players[0] = kept_player;
        return seen;
    };
    const auto told = [](const s_seen& seen) {
        return std::to_string(seen.hands[0]) + "/" + std::to_string(seen.hands[1]) + "/" + std::to_string(seen.hands[2]);
    };

    advisor::rules_steady_hands = true;
    // Anew the computer would have three scientists: all but one of them go, and one is no reason to move anybody.
    const s_seen shared = placed(5, 5, 0, BUILDING_AUTOMATED_FACTORY, 5000, 0);
    DOCTEST_CHECK(shared.food >= 0);
    DOCTEST_CHECK(told(shared) == "5/3/2");
    DOCTEST_CHECK(told(placed(5, 3, 2, BUILDING_AUTOMATED_FACTORY, 5000, 0)) == "5/3/2");
    // Nothing to build: everybody but the farmers and one in five to science.
    DOCTEST_CHECK(told(placed(5, 5, 0, COLONY_PRODUCTION_TRADE_GOODS, 60, 0)) == "5/2/3");
    // The empire wants no more research, so anew they would all be workers. A work that two of them finish within five turns calls nobody back;
    // one that takes them longer does. So with a ship.
    state.players[0].do_not_research = 1;
    DOCTEST_CHECK(told(placed(5, 2, 3, BUILDING_AUTOMATED_FACTORY, 60, 58)) == "5/2/3");
    DOCTEST_CHECK(told(placed(5, 2, 3, BUILDING_AUTOMATED_FACTORY, 5000, 0)) == "5/4/1");
    DOCTEST_CHECK(told(placed(5, 4, 1, BUILDING_AUTOMATED_FACTORY, 5000, 0)) == "5/4/1");
    DOCTEST_CHECK(told(placed(5, 2, 3, COLONY_PRODUCTION_TRANSPORT_SHIP, 60, 5000)) == "5/2/3");
    state.players[0].do_not_research = 0;
    // Hunger is: as many farmers as it takes.
    const s_seen fed = placed(1, 5, 4, BUILDING_AUTOMATED_FACTORY, 5000, 0);
    DOCTEST_CHECK(fed.food >= 0);
    DOCTEST_CHECK(fed.hands[POP::PROF_FARMER] > 1);
    // Farmers nobody needs leave the fields, but for the food of those who are born.
    const s_seen freed = placed(9, 1, 0, BUILDING_AUTOMATED_FACTORY, 5000, 0);
    DOCTEST_CHECK(freed.hands[POP::PROF_FARMER] < 9);
    DOCTEST_CHECK(freed.food >= 0);
    DOCTEST_CHECK(freed.hands[POP::PROF_WORKER] >= 2);

    // Whom it is for.
    DOCTEST_CHECK_FALSE(steady_hands::Enabled(0));
    DOCTEST_CHECK(steady_hands::Enabled(1));
    advisor::rules_steady_hands = false;
    DOCTEST_CHECK_FALSE(steady_hands::Enabled(1));
}

DOCTEST_TEST_CASE("defence worth: a base by the risk it takes off, after the better buildings") {
    // The risk by the age of the game, and a base never takes off more than there is.
    DOCTEST_CHECK(defence_worth::Risk(50) < 0.03);
    DOCTEST_CHECK(defence_worth::Risk(100) == doctest::Approx(0.126).epsilon(0.02));
    DOCTEST_CHECK(defence_worth::Risk(150) > 0.28);
    DOCTEST_CHECK(defence_worth::Risk(400) == defence_worth::Risk(200));
    DOCTEST_CHECK(defence_worth::Cut(BUILDING_STAR_BASE, 50, false) == defence_worth::Risk(50));
    DOCTEST_CHECK(defence_worth::Cut(BUILDING_STAR_BASE, 150, false) == doctest::Approx(0.085));
    DOCTEST_CHECK(defence_worth::Cut(BUILDING_BATTLESTATION, 150, true) == 0);
    DOCTEST_CHECK(defence_worth::Cut(BUILDING_MISSILE_BASE, 150, true) == doctest::Approx(0.06));
    DOCTEST_CHECK(defence_worth::Cut(BUILDING_GROUND_BATTERIES, 150, true) == 0);

    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    s_colony& sol = state.colonies[0];
    sol.owner = 1;
    s_player& owner = state.players[1];
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_NONE;
    Hands_(&state, 0, 3, 5, 4);
    uint16_t can[BUILDING_COUNT] = {};
    for (const int building : {BUILDING_AUTOMATED_FACTORY, BUILDING_MISSILE_BASE, BUILDING_STAR_BASE}) {
        Building_(&state, building, building == BUILDING_STAR_BASE ? 400 : 60, "Building", true);
        can[building] = 1;
    }
    test::s_saved_value<decltype(MOX::stardate)> date{MOX::stardate};
    MOX::stardate = 35150;
    DOCTEST_CHECK(defence_worth::Measured(sol, BUILDING_FLUX_SHIELD) == (sol.climate != PLANET_CLIMATE_RADIATED));
    DOCTEST_CHECK_FALSE(defence_worth::Measured(sol, BUILDING_STELLAR_CONVERTER));

    // Command points: nothing while the fleet is within them, the upkeep they save at the limit.
    owner.command_points = 100;
    const double free = defence_worth::Of(&sol, BUILDING_STAR_BASE);
    owner.command_points = static_cast<decltype(owner.command_points)>(fleet_worth::Command_Used(1));
    const double saved = 10 * building_worth::MONEY_RATE * advisor::building_horizon * building_worth::Discount(building_worth::Reckon(&sol, BUILDING_STAR_BASE).turns);
    DOCTEST_CHECK(defence_worth::Of(&sol, BUILDING_STAR_BASE) - free == doctest::Approx(saved * COLCALC::command_points.star_base / 400));
    owner.command_points = 100;

    test::s_saved_value<bool> advised{advisor::enabled};
    test::s_saved_value<bool> buildings{advisor::rules_building_worth};
    test::s_saved_value<bool> rule{advisor::rules_defence_worth};
    advisor::enabled = advisor::rules_building_worth = true;
    advisor::rules_defence_worth = false;
    DOCTEST_CHECK(building_worth::Instead_Of(BUILDING_MISSILE_BASE, &sol, can, false) == BUILDING_MISSILE_BASE);
    advisor::rules_defence_worth = true;
    DOCTEST_CHECK(defence_worth::Of(&sol, BUILDING_MISSILE_BASE) < building_worth::Best(&sol, can).worth);
    DOCTEST_CHECK(building_worth::Instead_Of(BUILDING_MISSILE_BASE, &sol, can, false) == BUILDING_AUTOMATED_FACTORY);
    DOCTEST_CHECK(building_worth::Instead_Of(BUILDING_MISSILE_BASE, &sol, can, true) == BUILDING_MISSILE_BASE);          // somebody is coming
    DOCTEST_CHECK(building_worth::Instead_Of(BUILDING_STELLAR_CONVERTER, &sol, can, false) == BUILDING_STELLAR_CONVERTER);  // never measured
    can[BUILDING_AUTOMATED_FACTORY] = 0;
    DOCTEST_CHECK(building_worth::Instead_Of(BUILDING_MISSILE_BASE, &sol, can, false) == BUILDING_MISSILE_BASE);  // the economy stands
    test::s_saved_value<int32_t> seats{advisor::trial_scope};
    advisor::trial_scope = 1 << 2;  // the defence rule for player 2 alone
    DOCTEST_CHECK_FALSE(defence_worth::Enabled(1));
    DOCTEST_CHECK(defence_worth::Enabled(2));
    advisor::trial_scope = 1 << (8 + 1);  // the bar of a war for player 1
    DOCTEST_CHECK_FALSE(defence_worth::Enabled(1));
    test::s_saved_value<bool> age{advisor::rules_war_age};
    advisor::rules_war_age = true;
    DOCTEST_CHECK(war_odds::Refitted(1));
    DOCTEST_CHECK_FALSE(war_odds::Refitted(2));
    advisor::trial_scope = 0;

    // Silicoid like a defence: it waits only for a building worth more than twice as much.
    can[BUILDING_AUTOMATED_FACTORY] = 1;
    owner.race = STOCK_RACE_SILICOID;
    test::s_saved_value<bool> tastes{advisor::rules_race_taste};
    advisor::rules_race_taste = true;
    const double base = defence_worth::Of(&sol, BUILDING_MISSILE_BASE), factory = building_worth::Best(&sol, can).worth;
    DOCTEST_CHECK(defence_worth::Sooner(&sol, BUILDING_MISSILE_BASE, can, false) ==
        (factory > 2 * base ? BUILDING_AUTOMATED_FACTORY : BUILDING_NO_BUILDING));
    DOCTEST_CHECK(race_taste::Defence_Share(1) == race_taste::FAVOURITE);
    owner.race = STOCK_RACE_HUMAN;
    DOCTEST_CHECK(race_taste::Defence_Share(1) == 1);
}

DOCTEST_TEST_CASE("odds: battles and wars by the recorded games") {
    using war_odds::Battle_Percent;
    DOCTEST_CHECK(Battle_Percent({4, 400}, {4, 400}, true, false) == 51);   // even forces, open space
    DOCTEST_CHECK(Battle_Percent({4, 400}, {4, 400}, true, true) == 65);    // who comes to a colony mostly knows why
    DOCTEST_CHECK(Battle_Percent({8, 800}, {4, 400}, true, false) == 73);
    DOCTEST_CHECK(Battle_Percent({4, 400}, {8, 800}, true, false) == 29);
    DOCTEST_CHECK(Battle_Percent({8, 800}, {4, 400}, false, false) == 91);  // the strategic battle leaves less to chance
    DOCTEST_CHECK(Battle_Percent({1, 100}, {0, 0}, true, true) == 98);
    DOCTEST_CHECK(Battle_Percent({0, 0}, {1, 100}, true, true) == 2);
    DOCTEST_CHECK(Battle_Percent({99, 99000}, {1, 10}, true, true) == 98);  // never a certainty

    const war_odds::s_war even = war_odds::War_Percent({50, 50, 50}, {50, 50, 50}, false);
    DOCTEST_CHECK(even.gain == 21);
    DOCTEST_CHECK(even.lose == 12);
    const war_odds::s_war strong = war_odds::War_Percent({150, 120, 100}, {50, 50, 50}, false);
    DOCTEST_CHECK(strong.gain > even.gain);
    DOCTEST_CHECK(strong.lose < even.lose);
    const war_odds::s_war weak = war_odds::War_Percent({50, 50, 50}, {150, 120, 100}, false);
    DOCTEST_CHECK(weak.gain < even.gain);
    DOCTEST_CHECK(weak.lose > even.lose);

    // Refitted: a great lead promises less, and the bar is lower as the game grows old.
    const war_odds::s_war now = war_odds::War_Percent({150, 120, 100}, {50, 50, 50}, true);
    DOCTEST_CHECK(now.gain < strong.gain);
    DOCTEST_CHECK(war_odds::War_Percent({50, 50, 50}, {50, 50, 50}, true).gain == 24);
    DOCTEST_CHECK(war_odds::War_Percent({50, 50, 50}, {50, 50, 50}, true).lose == 17);
    DOCTEST_CHECK(war_odds::War_Bar(0) == 16);
    DOCTEST_CHECK(war_odds::War_Bar(70) == 16);
    DOCTEST_CHECK(war_odds::War_Bar(90) == 13);
    DOCTEST_CHECK(war_odds::War_Bar(110) == 10);
    DOCTEST_CHECK(war_odds::War_Bar(400) == 10);
}

DOCTEST_TEST_CASE("war worth: a war is begun when it is expected to pay, and against a council winner always") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    test::s_saved_value<bool> advised{advisor::enabled};
    test::s_saved_value<bool> rule{advisor::rules_war_worth};
    advisor::enabled = true;
    advisor::rules_war_worth = true;
    s_player& attacker = state.players[1];
    s_player& target = state.players[2];
    const auto graph = [](s_player& p, int32_t value) {
        for (int8_t* history : {p.fleet_history, p.tech_history, p.population_history}) std::fill_n(history, std::size(p.fleet_history), static_cast<int8_t>(value));
    };
    graph(attacker, 60);
    graph(target, 60);
    // Even forces: 21 in 100 gain, 12 lose; the bar is 20 points, 10 for a warlike race.
    const int32_t even = war_odds::War_Points(1, 2);
    DOCTEST_CHECK(even < 0);
    DOCTEST_CHECK(war_odds::Holds_Back(1, 2));
    graph(attacker, 200);
    graph(target, 20);
    DOCTEST_CHECK(war_odds::War_Points(1, 2) > 0);
    DOCTEST_CHECK_FALSE(war_odds::Holds_Back(1, 2));
    DOCTEST_CHECK(war_odds::War_Points(2, 1) < even);
    advisor::rules_war_worth = false;
    DOCTEST_CHECK_FALSE(war_odds::Holds_Back(2, 1));
    advisor::rules_war_worth = true;
    DOCTEST_CHECK_FALSE(war_odds::Holds_Back(0, 1));  // a human decides alone

    // With the bar by age the same lead is enough late and not yet early.
    test::s_saved_value<bool> age{advisor::rules_war_age};
    test::s_saved_value<decltype(MOX::stardate)> date{MOX::stardate};
    advisor::rules_war_age = true;
    MOX::stardate = 35050;
    const int32_t early = war_odds::War_Points(1, 2);
    MOX::stardate = 35200;
    DOCTEST_CHECK(war_odds::War_Points(1, 2) == early + 2 * (war_odds::WAR_BAR_YOUNG - war_odds::WAR_BAR_OLD));

    // The leader's character moves it by 3 points, but nobody goes below 10 points up to turn 110 and below 2 later.
    test::s_saved_value<bool> tastes{advisor::rules_race_taste};
    advisor::rules_race_taste = true;
    attacker.personality = PLAYER_PERSONALITY_HONORABLE;
    const int32_t late = war_odds::War_Points(1, 2);
    attacker.personality = PLAYER_PERSONALITY_PACIFIST;
    DOCTEST_CHECK(war_odds::War_Points(1, 2) == late - 2 * race_taste::TEMPER);
    attacker.personality = PLAYER_PERSONALITY_RUTHLESS;
    DOCTEST_CHECK(war_odds::War_Points(1, 2) == late + 2 * race_taste::TEMPER);
    attacker.traits[TRAIT_WARLORD] = 1;  // a warlike race: 10 - 5 - 3
    attacker.traits[TRAIT_TELEPATHIC] = 1;
    DOCTEST_REQUIRE(advisor::Race_Leanings(attacker.traits).war >= 1);
    DOCTEST_CHECK(war_odds::War_Points(1, 2) == late + 2 * (war_odds::WAR_BAR_OLD - war_odds::WAR_BAR_LEAST));
    MOX::stardate = 35050;
    DOCTEST_CHECK(war_odds::War_Points(1, 2) == early + 2 * (war_odds::WAR_BAR_YOUNG - war_odds::WAR_BAR_OLD));  // 16 - 5 - 3 = 8: no, 10

    // The foe a race likes most: the least bar at once, whatever its leanings; the others as before.
    attacker.traits[TRAIT_WARLORD] = attacker.traits[TRAIT_TELEPATHIC] = 0;
    attacker.personality = PLAYER_PERSONALITY_HONORABLE;
    MOX::stardate = 35200;
    DOCTEST_CHECK(war_odds::War_Points(1, 2) == late);
    attacker.race = STOCK_RACE_ALKARI;
    attacker.broken_treaties_modifier[2] = -10;
    DOCTEST_CHECK(race_taste::Motive(1, 2) == race_taste::FOE_FAITHLESS);
    DOCTEST_CHECK(war_odds::War_Points(1, 2) == late + 2 * (war_odds::WAR_BAR_OLD - war_odds::WAR_BAR_LEAST));
    advisor::rules_race_taste = false;
    DOCTEST_CHECK(war_odds::War_Points(1, 2) == late);
}

DOCTEST_TEST_CASE("race taste: of the foes that are nearly as good the race takes the one it likes, and says why") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    test::s_saved_value<bool> advised{advisor::enabled}, wars{advisor::rules_war_worth}, age{advisor::rules_war_age}, tastes{advisor::rules_race_taste};
    test::s_saved_value<decltype(MOX::stardate)> date{MOX::stardate};
    advisor::enabled = advisor::rules_war_worth = advisor::rules_war_age = advisor::rules_race_taste = true;
    MOX::stardate = 35200;
    MOX::NUM_PLAYERS = 5;
    s_player& me = state.players[1];
    strcpy(state.players[4].race_name, "Eeee");
    state.players[4].objectives = PLAYER_OBJECTIVE_MILITARIST;
    state.players[4].eliminated = 0;
    const auto graph = [&](int p, int32_t fleet, int32_t technology, int32_t people) {
        std::fill_n(state.players[p].fleet_history, std::size(me.fleet_history), static_cast<int8_t>(fleet));
        std::fill_n(state.players[p].tech_history, std::size(me.tech_history), static_cast<int8_t>(technology));
        std::fill_n(state.players[p].population_history, std::size(me.population_history), static_cast<int8_t>(people));
    };
    for (const int p : {0, 2, 3, 4}) {
        me.contact[p] = me.within_range[p] = 1;
        me.treaty[p] = 0;
        me.peace_duration[p] = 0;
        me.trade_treaty[p] = me.research_treaty[p] = me.tribute_treaty[p] = 0;
        me.broken_treaties_modifier[p] = 0;
        for (int q = 0; q < 5; ++q) state.players[p].treaty[q] = 0;
    }
    graph(1, 120, 120, 120);
    graph(0, 10, 10, 10);  // the human: another road leads to a war with them (diplomac.cpp)
    graph(2, 60, 40, 50);
    graph(3, 50, 44, 50);
    graph(4, 55, 40, 60);
    const auto points = [](int16_t p) { return war_odds::War_Worth(1, p); };
    DOCTEST_REQUIRE(3 * std::min({points(2), points(3), points(4)}) >= 2 * std::max({points(2), points(3), points(4)}));
    const auto foe = [&](int race, int16_t chosen, uint32_t spared = 0) {
        me.race = static_cast<uint8_t>(race);
        return static_cast<int>(race_taste::Foe(1, chosen, spared));
    };
    DOCTEST_CHECK(foe(STOCK_RACE_MRRSHAN, 3) == 2);
    DOCTEST_CHECK(foe(STOCK_RACE_SILICOID, 2) == 3);
    DOCTEST_CHECK(foe(STOCK_RACE_PSILON, 2) == 3);
    DOCTEST_CHECK(foe(STOCK_RACE_HUMAN, 2) == 4);
    DOCTEST_CHECK(foe(STOCK_RACE_ELERIAN, 2) == 4);
    DOCTEST_CHECK(foe(STOCK_RACE_GNOLAM, 2) == 2);
    DOCTEST_CHECK(points(static_cast<int16_t>(foe(STOCK_RACE_MEKLAR, 3))) == std::max({points(2), points(3), points(4)}));
    // No such reason, no other foe; then one.
    DOCTEST_CHECK(foe(STOCK_RACE_ALKARI, 2) == 2);
    me.broken_treaties_modifier[4] = -15;
    DOCTEST_CHECK(foe(STOCK_RACE_ALKARI, 2) == 4);
    DOCTEST_CHECK(foe(STOCK_RACE_DARLOK, 2) == 2);
    War_(&state, 3, 4);
    DOCTEST_CHECK(foe(STOCK_RACE_TRILARIAN, 2) == 2);  // no ally of theirs is at war
    state.players[2].treaty[0] = state.players[0].treaty[2] = 4;
    me.treaty[0] = 2;
    DOCTEST_CHECK(foe(STOCK_RACE_TRILARIAN, 3) == 2);
    me.treaty[0] = 0;
    // The nearest and the most settled: at the stars the race has been to.
    MOX::NUM_STARS = 4;
    MOX::planet_count = 4;
    MOX::NUM_COLONIES = 4;
    const int owners[4] = {1, 2, 3, 4}, xs[4] = {100, 400, 200, 300};
    for (int i = 0; i < 4; ++i) {
        state.stars[i].x = static_cast<int16_t>(xs[i]);
        state.stars[i].y = 100;
        state.stars[i].visited = 0xFF;
        state.planets[i].star_index = static_cast<int16_t>(i);
        state.planets[i].colony_index = static_cast<int16_t>(i);
        state.colonies[i].owner = static_cast<int8_t>(owners[i]);
        state.colonies[i].planet = static_cast<int16_t>(i);
        state.colonies[i].outpost_flag = 0;
    }
    DOCTEST_CHECK(foe(STOCK_RACE_BULRATHI, 2) == 3);
    DOCTEST_CHECK(foe(STOCK_RACE_KLACKON, 4) == 3);
    state.stars[2].visited = 0;
    DOCTEST_CHECK(foe(STOCK_RACE_BULRATHI, 2) == 4);
    state.stars[2].visited = 0xFF;
    // Not one it may not attack, with whom it has a treaty worth more, or whose war would bring too little.
    DOCTEST_CHECK(foe(STOCK_RACE_BULRATHI, 2, 1u << 3) == 4);
    DOCTEST_CHECK(race_taste::Field(1, 2, 1u << 3) == "h-.s.");
    me.peace_duration[3] = 5;
    DOCTEST_CHECK(foe(STOCK_RACE_BULRATHI, 2) == 4);
    me.peace_duration[3] = 0;
    graph(3, 127, 127, 127);
    DOCTEST_CHECK(foe(STOCK_RACE_BULRATHI, 2) == 4);
    DOCTEST_CHECK(foe(STOCK_RACE_MRRSHAN, 4) == 2);  // the strongest of all is no prey
    DOCTEST_CHECK(race_taste::Motive(1, 2) == race_taste::FOE_ANY);  // nor would "the strongest fleet" be true of the other
    graph(3, 50, 44, 50);
    DOCTEST_CHECK(race_taste::Motive(1, 2) == race_taste::FOE_STRONGEST);
    DOCTEST_CHECK(race_taste::Liked_Percent(1, 2) == 100);
    DOCTEST_CHECK(race_taste::Liked_Percent(1, 0) == 0);
    DOCTEST_CHECK(race_taste::Motive(0, 2) == race_taste::FOE_ANY);  // a human's reasons are their own

    test::s_saved_value<bool> ring{news::enabled};
    news::enabled = true;
    news::Clear();
    news::Add(news::KIND_WAR, 1, 2, race_taste::Motive(1, 2));
    DOCTEST_CHECK(Has_Text_(news::Describe(*news::Nth_Newest(0)), "player 1 declared war on player 2 (strongest)"));
    news::Clear();

    // The second answer, by the odds alone: another foe, the same one, or no war yet.
    const int16_t best = points(2) >= points(3) && points(2) >= points(4) ? 2 : points(3) >= points(4) ? 3 : 4;
    const int16_t other = best == 2 ? 3 : 2;
    if (points(best) > points(other)) DOCTEST_CHECK(race_taste::War_By_Sums(1, other).foe == best);
    DOCTEST_CHECK_FALSE(race_taste::War_By_Sums(1, other).waits);
    DOCTEST_CHECK(race_taste::War_By_Sums(1, best).foe == -1);
    graph(1, 50, 40, 50);  // no better than the others: the bar holds every war back
    DOCTEST_CHECK(race_taste::War_By_Sums(1, best).waits);
    DOCTEST_CHECK(race_taste::War_By_Sums(1, best).foe == best);
    graph(1, 120, 120, 120);

    advisor::rules_race_taste = false;
    {
        const prudence::s_seat seat(1, 0);  // the player's own advice keeps the taste when the rivals play at full strength
        DOCTEST_CHECK(race_taste::Enabled(1));
        DOCTEST_CHECK(race_taste::Temper(1) == 0);  // ... but not the temper of a leader
    }
    DOCTEST_CHECK(foe(STOCK_RACE_BULRATHI, 2) == 2);
    DOCTEST_CHECK(race_taste::Motive(1, 3) == race_taste::FOE_ANY);
    advisor::rules_race_taste = true;
    advisor::trial_scope = 1 << (16 + 2);
    DOCTEST_CHECK_FALSE(race_taste::Enabled(1));
    DOCTEST_CHECK(race_taste::Enabled(2));
    advisor::trial_scope = 0;
}

DOCTEST_TEST_CASE("attack worth: what a sortie wins against what it risks") {
    using war_odds::Sortie;
    const double prize = 3000;
    DOCTEST_CHECK(Sortie(100, 0, 500, prize, true) > 0.9 * war_odds::CHANGES_HANDS * prize);  // nobody defends it
    DOCTEST_CHECK(Sortie(300, 100, 500, prize, true) > Sortie(150, 100, 500, prize, true));
    DOCTEST_CHECK(Sortie(150, 100, 500, prize, true) > 0);
    DOCTEST_CHECK(Sortie(150, 100, 5000, prize, true) < 0);  // a fleet that costs more than it can win stays
    DOCTEST_CHECK(Sortie(150, 100, 500, 100, true) < 0);
    DOCTEST_CHECK(Sortie(0, 100, 500, prize, true) == -500);
}

DOCTEST_TEST_CASE("fleet worth: a warship by what it adds to the economy, within the command points") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    DOCTEST_CHECK(fleet_worth::Share(0) == 0);
    DOCTEST_CHECK(fleet_worth::Share(100) == doctest::Approx(0.03));
    DOCTEST_CHECK(fleet_worth::Share(400) == doctest::Approx(0.045));  // no later states were measured
    // The table of mentat.md 12.13: about turn 100 an economy of 64, a ship of 65; at once, within the limit.
    DOCTEST_CHECK(fleet_worth::Of(0.03, 64, 65, 0, 0) == doctest::Approx(0.03 * 64 * advisor::building_horizon / 65));
    DOCTEST_CHECK(fleet_worth::Of(0.03, 64, 65, 20, 0) < fleet_worth::Of(0.03, 64, 65, 5, 0));
    DOCTEST_CHECK(fleet_worth::Of(0.03, 64, 65, 0, 1) < 0);  // 10 BC a turn for one point over it is more than the ship brings
    DOCTEST_CHECK(fleet_worth::Of(0.03, 64, 0, 0, 0) == 0);
    DOCTEST_CHECK(fleet_worth::Of(0.03, 640, 65, 0, 2, 0.5) > 0);
    DOCTEST_CHECK(fleet_worth::Of(0.03, 640, 65, 0, 2, 1) < 0);  // the same ship while a tax pays for the points over the limit

    s_player& me = state.players[0];
    s_colony& sol = state.colonies[0];
    sol.production[ECON_INDUSTRY] = 40;
    sol.maintenance[ECON_INDUSTRY] = 0;
    sol.production[ECON_RESEARCH] = 20;
    DOCTEST_CHECK(fleet_worth::Economy(0) >= 40 + 0.65 * 20 - 0.001);
    me.ship_designs[SHIP_SIZE_MEDIUM].cost = 80;
    test::s_saved_value<decltype(MOX::stardate)> date{MOX::stardate};
    MOX::stardate = 35100;
    const int32_t used = fleet_worth::Command_Used(0);
    me.command_points = static_cast<decltype(me.command_points)>(used + 10);
    const double free = fleet_worth::Of_Ship(0, sol, SHIP_SIZE_MEDIUM);
    DOCTEST_CHECK(free == doctest::Approx(fleet_worth::Of(0.03, fleet_worth::Economy(0), 80, 2, 0)));
    DOCTEST_CHECK(free > 1);
    race_taste::s_favourite favourite;
    DOCTEST_CHECK(fleet_worth::Before_Buildings(0, &sol, SHIP_SIZE_MEDIUM, 0, &favourite));  // nothing in the colony's list repays its cost
    DOCTEST_CHECK(favourite.instead_of == -1);
    me.command_points = static_cast<decltype(me.command_points)>(used);
    DOCTEST_CHECK(fleet_worth::Of_Ship(0, sol, SHIP_SIZE_MEDIUM) < 0);
    DOCTEST_CHECK_FALSE(fleet_worth::Before_Buildings(0, &sol, SHIP_SIZE_MEDIUM, 0));
    me.ship_designs[SHIP_SIZE_MEDIUM].cost = 0;
    DOCTEST_CHECK(fleet_worth::Of_Ship(0, sol, SHIP_SIZE_MEDIUM) == 0);

    DOCTEST_CHECK_FALSE(fleet_worth::Enabled(1));  // off until an exam proves it
    test::s_saved_value<bool> advised{advisor::enabled};
    test::s_saved_value<bool> rule{advisor::rules_fleet_worth};
    advisor::enabled = advisor::rules_fleet_worth = true;
    DOCTEST_CHECK(fleet_worth::Enabled(1));
    test::s_saved_value<int32_t> seats{advisor::worth_scope};
    advisor::worth_scope = 1;
    DOCTEST_CHECK_FALSE(fleet_worth::Enabled(1));
}

DOCTEST_TEST_CASE("fleet worth: with no rival in reach the computer builds a warship for its worth, and the mentat says so") {
    s_scope scope;
    s_recommend_scope tables;
    s_weapon_scope weapons;
    s_hull_scope hulls;
    test::s_game_state state;
    Setup_(&state);
    Basics_(&state);
    s_colony& sol = state.colonies[0];
    s_player& me = state.players[0];
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_NONE;
    Hands_(&state, 0, 6, 12, 4);
    state.planets[0].mineral_class = 4;
    sol.industry_per_worker = COLCALC::minerals_per_mine[4];
    me.ship_range = 3;
    me.ship_speed = 1;
    me.command_points = 100;
    Design_(&state, SHIP_SIZE_SMALL, "Dart", SHIP_SIZE_SMALL, 1, 10);
    Design_(&state, SHIP_SIZE_MEDIUM, "Lancer", SHIP_SIZE_MEDIUM, 2, 12);  // the colony makes 6 a turn: at 20 the ship would not repay itself
    test::s_saved_value<decltype(MOX::stardate)> date{MOX::stardate};
    test::s_saved_value<bool> advised{advisor::enabled};
    test::s_saved_value<bool> rule{advisor::rules_fleet_worth};
    test::s_saved_value<bool> designs{advisor::rules_battle_lessons};
    advisor::enabled = true;
    advisor::rules_battle_lessons = false;  // no new designs: the scene has no tables for them
    const auto for_worth = [](int32_t* adds) {
        int32_t count = 0;
        for (int turn = 0; turn < 10; ++turn) {
            MOX::stardate = 35140 + turn;
            for (const mentat::s_queue_plan& plan : Computed_().queues) {
                if (plan.adds <= 0) continue;
                DOCTEST_CHECK(COLBLDG::Colony_Production_Is_Ship_Design(plan.product));
                *adds = plan.adds;
                ++count;
            }
        }
        return count;
    };
    int32_t adds = 0;
    advisor::rules_fleet_worth = false;
    DOCTEST_CHECK(for_worth(&adds) == 0);
    advisor::rules_fleet_worth = true;
    DOCTEST_CHECK(for_worth(&adds) > 0);
    DOCTEST_CHECK(adds == 4);  // 0.03 % for each of 140 turns
    MOX::stardate = 35149;
    DOCTEST_CHECK(Has_Text_(Why_Of_(Advice_(), mentat::ADVICE_ECON_WARSHIP), "each one adds about 4% to the economy"));
    test::s_saved_value<decltype(COLCALC::command_points.starting)> start{COLCALC::command_points.starting};
    COLCALC::command_points.starting = 0;  // the computer counts the points anew: none is free
    DOCTEST_CHECK(for_worth(&adds) == 0);
}

DOCTEST_TEST_CASE("troops worth: the exact chance of a landing is the game's own dice, and a second transport only when it pays") {
    // Against the game's fight itself: 4,000 landings of each kind.
    struct s_kind { int16_t ours, marines, hits, tanks, tank_strength, infantry, infantry_strength, militia, militia_strength; int8_t tank_hits; };
    const s_kind kinds[] = {{10, 4, 1, 0, 0, 2, 10, 2, 0, 1}, {30, 8, 2, 2, 50, 6, 40, 3, 20, 3}, {0, 4, 1, 0, 0, 8, 25, 0, 0, 1}, {120, 4, 1, 0, 0, 12, 0, 0, 0, 1}};
    for (const s_kind& k : kinds) {
        s_invasion_side_info ours = {};
        s_invasion_side_info theirs = {};
        ours.unit_counts[UNIT_MARINES] = k.marines, ours.unit_strengths[UNIT_MARINES] = k.ours, ours.unit_hps[UNIT_MARINES] = static_cast<int8_t>(k.hits);
        theirs.unit_counts[0] = k.tanks, theirs.unit_strengths[0] = k.tank_strength, theirs.unit_hps[0] = k.tank_hits;
        theirs.unit_counts[1] = k.infantry, theirs.unit_strengths[1] = k.infantry_strength, theirs.unit_hps[1] = 1;
        theirs.unit_counts[2] = k.militia, theirs.unit_strengths[2] = k.militia_strength, theirs.unit_hps[2] = 1;
        int won = 0;
        for (int i = 0; i < 4000; ++i) {
            s_invasion_side_info a = ours;
            s_invasion_side_info b = theirs;
            invasion::Find_Troops(&a);
            invasion::Find_Troops(&b);
            invasion::Resolve_Ground_Combat(&a, &b);
            won += static_cast<uint8_t>(a.current_troop_type_idx) < UNIT_COUNT ? 1 : 0;
        }
        DOCTEST_CHECK(troops_worth::Chance(ours, theirs) == doctest::Approx(won / 4000.0).epsilon(0.001).scale(30));  // +-0.03
    }
    s_invasion_side_info nobody = {};
    s_invasion_side_info empty = {};
    DOCTEST_CHECK(troops_worth::Chance(nobody, empty) == 0);
    nobody.unit_counts[UNIT_MARINES] = 4;
    DOCTEST_CHECK(troops_worth::Chance(nobody, empty) == 1);
}

DOCTEST_TEST_CASE("troops worth: transports only for a target of the war, a fleet waits for its troops, and the mentat names the colony") {
    s_scope scope;
    s_recommend_scope tables;
    s_weapon_scope weapons;
    s_hull_scope hulls;
    test::s_game_state state;
    Setup_(&state);
    Basics_(&state);
    s_colony& sol = state.colonies[0];
    s_player& me = state.players[0];
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_NONE;
    Hands_(&state, 0, 6, 12, 4);
    state.planets[0].mineral_class = 4;
    sol.industry_per_worker = COLCALC::minerals_per_mine[4];
    sol.buildings[BUILDING_MARINE_BARRACKS] = 1;
    sol.production[ECON_INDUSTRY] = 30;
    state.stars[0].has_colony = 1;
    me.ship_range = 10;
    me.ship_speed = 1;
    me.command_points = 100;
    me.tech_applications[TECH_APP_TRANSPORT] = TECH_RESEARCH_STATUS_RESEARCHED;
    strcpy(state.stars[1].name, "Altair");
    state.stars[1].x = 130;
    state.stars[1].y = 100;
    state.stars[1].has_colony = 2;
    state.stars[1].visited = 1;
    MOX::NUM_STARS = 2;
    state.planets[1] = state.planets[0];
    state.planets[1].star_index = 1;
    state.planets[1].colony_index = 1;
    state.stars[1].planet_index[0] = 1;
    MOX::planet_count = 2;
    s_colony& altair = state.colonies[1];
    altair = sol;
    altair.owner = 1;
    altair.planet = 1;
    altair.production[ECON_INDUSTRY] = 40;
    for (uint8_t& building : altair.buildings) building = 0;
    altair.military[0] = 2;
    altair.military[1] = 0;
    MOX::NUM_COLONIES = 2;
    test::s_saved_value<decltype(MOX::stardate)> date{MOX::stardate};
    test::s_saved_value<bool> advised{advisor::enabled}, rule{advisor::rules_troops_worth}, designs{advisor::rules_battle_lessons};
    advisor::enabled = advisor::rules_troops_worth = true;
    advisor::rules_battle_lessons = false;  // no new designs: the scene has no tables for them
    MOX::stardate = 35140;

    // In peace no transports are begun, at war as many as the colony takes; more marines there take more.
    DOCTEST_CHECK(troops_worth::Orders(0, {0}, {}, false).empty());
    War_(&state, 0, 1);
    const troops_worth::s_need need = troops_worth::Need(0, 1, 0);
    DOCTEST_REQUIRE(need.ships > 0);
    DOCTEST_CHECK(need.percent > 50);
    DOCTEST_CHECK(need.worth > 0);
    altair.military[0] = 12;
    DOCTEST_CHECK(troops_worth::Need(0, 1, 0).ships > need.ships);
    altair.military[0] = 2;
    std::vector<troops_worth::s_order> orders = troops_worth::Orders(0, {0}, {}, false);
    DOCTEST_REQUIRE(orders.size() == 1);
    DOCTEST_CHECK(orders[0].product == COLONY_PRODUCTION_TRANSPORT_SHIP);
    DOCTEST_CHECK(orders[0].target == 1);
    DOCTEST_CHECK_FALSE(orders[0].siege);
    DOCTEST_CHECK(troops_worth::Orders(0, {0}, {}, true).empty());  // an empty treasury begins no reserve
    DOCTEST_CHECK(troops_worth::Orders(0, {}, {0}, false).empty()); // ... and no building is put off for one
    sol.buildings[BUILDING_MARINE_BARRACKS] = 0;
    Building_(&state, BUILDING_MARINE_BARRACKS, 60, "Marine Barracks", true);
    orders = troops_worth::Orders(0, {0}, {}, false);
    DOCTEST_REQUIRE(orders.size() == 1);
    DOCTEST_CHECK(orders[0].product == BUILDING_MARINE_BARRACKS);
    sol.buildings[BUILDING_MARINE_BARRACKS] = 1;

    // The mentat says what the engine worked out.
    {
        const mentat::s_computer_turn turn = Computed_();
        const auto plan = std::find_if(turn.queues.begin(), turn.queues.end(), [](const mentat::s_queue_plan& p) { return p.product == COLONY_PRODUCTION_TRANSPORT_SHIP; });
        DOCTEST_REQUIRE(plan != turn.queues.end());
        DOCTEST_CHECK(plan->target == 1);
        DOCTEST_CHECK(plan->troops > 0);
        const std::string why = Why_Of_(Advice_(), mentat::ADVICE_ECON_WARSHIP);
        DOCTEST_CHECK(Has_Text_(why, "Altair I is worth the most"));
        DOCTEST_CHECK(Has_Text_(why, ("a chance of about " + std::to_string(plan->troops_chance) + "%").c_str()));
        DOCTEST_CHECK_FALSE(Has_Text_(why, "{"));
    }

    // A fleet over the colony since last turn: without troops on their way it bombs, with them it waits, with them there they land.
    Armed_Ship_(&state, 0, 0, 1, 130, 100);
    MOX::NUM_SHIPS = std::max<int16_t>(MOX::NUM_SHIPS, 1);
    state.stars[1].blockaded_by[1] = 1;
    int16_t fleet[8] = {0};
    DOCTEST_CHECK(troops_worth::Siege(0, fleet, 1, 1) == troops_worth::BOMBS);
    DOCTEST_CHECK_FALSE(troops_worth::Stays(0, 1));
    int32_t count = 1;
    for (; count <= need.ships + 1; ++count) {
        Armed_Ship_(&state, count, 0, -1, 120, 100);
        MOX::ship[count].d.ship_type = SHIP_TYPE_TRANSPORT;
        MOX::ship[count].status = 1;
        MOX::ship[count].location = SHIP_LOCATION_MOVING_OFFSET + 1;
        MOX::ship[count].turns_left = 2;
        fleet[count] = static_cast<int16_t>(count);
    }
    DOCTEST_CHECK(troops_worth::Siege(0, fleet, 1, 1) == troops_worth::WAITS);
    DOCTEST_CHECK(troops_worth::Stays(0, 1));
    DOCTEST_REQUIRE(!troops_worth::Errands(0).empty());
    DOCTEST_CHECK(troops_worth::Errands(0)[0].star == 1);
    for (int32_t i = 1; i < count; ++i) MOX::ship[i].turns_left = 11;  // too late for this siege
    DOCTEST_CHECK(troops_worth::Siege(0, fleet, 1, 1) == troops_worth::BOMBS);
    for (int32_t i = 1; i < count; ++i) MOX::ship[i].status = 0, MOX::ship[i].location = 1;
    DOCTEST_CHECK(troops_worth::Siege(0, fleet, count, 1) == troops_worth::LANDS);
    DOCTEST_CHECK(troops_worth::Will_Win(fleet, count, 1));
    altair.military[0] = 60;
    DOCTEST_CHECK(troops_worth::Siege(0, fleet, count, 1) == troops_worth::BOMBS);
    DOCTEST_CHECK_FALSE(troops_worth::Will_Win(fleet, count, 1));
    DOCTEST_CHECK_FALSE(troops_worth::Worth_Trying(fleet, count, 1));
    {
        // The garrison between the two: they would lose more often than win, and yet it pays; nothing else is coming.
        int32_t tries = 0;
        for (int8_t marines = 1; marines < 20; ++marines) {
            altair.military[0] = marines;
            tries += troops_worth::Worth_Trying(fleet, count, 1) && !troops_worth::Worth_Landing(fleet, count, 1);
            DOCTEST_CHECK((!troops_worth::Worth_Landing(fleet, count, 1) || troops_worth::Worth_Trying(fleet, count, 1)));
        }
        DOCTEST_CHECK(tries > 0);
    }
    altair.military[0] = 2;

    // Two colonies besieged and troops for one: they are promised to the one worth more, and only its fleet waits.
    strcpy(state.stars[2].name, "Vega");
    state.stars[2].x = 100;
    state.stars[2].y = 130;
    state.stars[2].has_colony = 2;
    state.stars[2].visited = 1;
    state.stars[2].blockaded_by[1] = 1;
    MOX::NUM_STARS = 3;
    state.planets[2] = state.planets[1];
    state.planets[2].star_index = 2;
    state.planets[2].colony_index = 2;
    state.stars[2].planet_index[0] = 2;
    MOX::planet_count = 3;
    state.colonies[2] = altair;
    state.colonies[2].planet = 2;
    state.colonies[2].production[ECON_INDUSTRY] = 80;
    MOX::NUM_COLONIES = 3;
    DOCTEST_REQUIRE(troops_worth::Need(0, 2, 0).worth > troops_worth::Need(0, 1, 0).worth);
    for (int32_t i = 1; i < count; ++i) MOX::ship[i].location = 0, MOX::ship[i].x = MOX::ship[i].y = 100;
    MOX::NUM_SHIPS = static_cast<int16_t>(1 + need.ships);
    const std::vector<troops_worth::s_errand> errands = troops_worth::Errands(0);
    DOCTEST_REQUIRE(!errands.empty());
    for (const troops_worth::s_errand& errand : errands) DOCTEST_CHECK(errand.star == 2);
    DOCTEST_CHECK(troops_worth::Siege(0, fleet, 1, 2) == troops_worth::WAITS);
    DOCTEST_CHECK(troops_worth::Siege(0, fleet, 1, 1) == troops_worth::BOMBS);
    DOCTEST_CHECK_FALSE(troops_worth::Stays(0, 1));

    // The yards are asked for what a siege lacks itself: Vega is served, Altair is not.
    orders = troops_worth::Orders(0, {0}, {}, false);
    DOCTEST_REQUIRE(orders.size() == 1);
    DOCTEST_CHECK(orders[0].siege);
    DOCTEST_CHECK(orders[0].target == 1);
    // Transports that come too late, however many, do not keep the yards silent.
    for (int32_t i = 1; i <= 8; ++i) {
        Armed_Ship_(&state, i, 0, -1, 100, 100);
        MOX::ship[i].d.ship_type = SHIP_TYPE_TRANSPORT;
        MOX::ship[i].status = 1;
        MOX::ship[i].location = SHIP_LOCATION_MOVING_OFFSET + 0;
        MOX::ship[i].turns_left = 11;
    }
    MOX::NUM_SHIPS = 9;
    orders = troops_worth::Orders(0, {0}, {}, false);
    DOCTEST_REQUIRE(orders.size() == 1);
    DOCTEST_CHECK(orders[0].target == 2);

    // Those bound for a star of our own go on from there: they count for the siege they still reach in time.
    for (int32_t i = 1; i <= 8; ++i) MOX::ship[i].turns_left = 1;
    DOCTEST_CHECK(troops_worth::Siege(0, fleet, 1, 2) == troops_worth::WAITS);
    DOCTEST_CHECK_FALSE(troops_worth::Errands(0).empty());
    // Bound for another siege they stay with it.
    for (int32_t i = 1; i <= 8; ++i) MOX::ship[i].location = SHIP_LOCATION_MOVING_OFFSET + 1;
    DOCTEST_CHECK(troops_worth::Siege(0, fleet, 1, 2) == troops_worth::BOMBS);
    DOCTEST_CHECK(troops_worth::Siege(0, fleet, 1, 1) == troops_worth::WAITS);

    // Too few for both sieges, they serve the one that gains more by each of them, though the other colony is worth a little more.
    {
        for (int32_t i = 1; i <= 8; ++i) MOX::ship[i].status = 0, MOX::ship[i].location = 0;
        state.colonies[2].military[0] = 12;
        const troops_worth::s_need great = troops_worth::Need(0, 2, 5), small = troops_worth::Need(0, 1, 5);
        DOCTEST_REQUIRE(great.ships > small.ships);
        state.colonies[1].production[ECON_INDUSTRY] = 70;
        DOCTEST_REQUIRE(troops_worth::Need(0, 1, 5).worth < troops_worth::Need(0, 2, 5).worth);
        MOX::NUM_SHIPS = static_cast<int16_t>(1 + great.ships);
        DOCTEST_CHECK(troops_worth::Siege(0, fleet, 1, 1) == troops_worth::WAITS);
        state.colonies[1].production[ECON_INDUSTRY] = 40;
        state.colonies[2].military[0] = 2;
        MOX::NUM_SHIPS = 9;
    }

    // Of two enemy colonies at one star the fleet turns to the one its troops are meant for.
    {
        test::s_saved_value<int16_t> star{state.planets[2].star_index};
        state.planets[2].star_index = 1;
        DOCTEST_CHECK(troops_worth::Target_At(0, 1) == 2);
        state.colonies[2].production[ECON_INDUSTRY] = 10;
        DOCTEST_CHECK(troops_worth::Target_At(0, 1) == 1);
        state.colonies[2].production[ECON_INDUSTRY] = 80;
        DOCTEST_CHECK(troops_worth::Target_At(0, 0) == -1);
    }

    // The sky is won just now: the fleet waits for what the yard is going to build, and not for a yard that has something better to do.
    state.stars[2].blockaded_by[1] = 0;
    MOX::NUM_SHIPS = 1;
    DOCTEST_CHECK(troops_worth::Siege(0, fleet, 1, 2) == troops_worth::WAITS);
    DOCTEST_CHECK_FALSE(troops_worth::Orders(0, {0}, {}, false).empty());
    {
        test::s_saved_value<bool> buildings{advisor::rules_building_worth}, played{AIBUILD::best_play};
        advisor::rules_building_worth = AIBUILD::best_play = true;
        Building_(&state, BUILDING_AUTOMATED_FACTORY, 1, "Automated Factory", true);
        DOCTEST_REQUIRE(building_worth::Enabled(0));
        state.stars[2].blockaded_by[1] = 1;
        DOCTEST_CHECK(troops_worth::Orders(0, {0}, {}, false).empty());
        state.stars[2].blockaded_by[1] = 0;
        DOCTEST_CHECK(troops_worth::Siege(0, fleet, 1, 2) == troops_worth::BOMBS);
    }

    // Bomb and go (raid_worth.h): the fleet hangs over Altair, no troops are coming, and Vega lies open.
    advisor::rules_troops_worth = false;
    test::s_saved_value<bool> raids{advisor::rules_raid_worth}, sorties{advisor::rules_attack_worth}, played{AIBUILD::best_play};
    advisor::rules_attack_worth = AIBUILD::best_play = true;
    const auto people = [&](int32_t player, uint8_t count) { std::fill(std::begin(state.players[player].population_history), std::end(state.players[player].population_history), count); };
    people(0, 40);
    people(1, 40);
    const war_odds::s_battle sure{1, 0};
    // Among two what the enemy loses is ours, among five equals a quarter of it, and less of a dwarf than of an equal.
    DOCTEST_CHECK(raid_worth::Share(0, 1) == doctest::Approx(1.0).epsilon(0.01));
    {
        test::s_saved_value<decltype(MOX::NUM_PLAYERS)> players{MOX::NUM_PLAYERS};
        MOX::NUM_PLAYERS = 5;
        for (int32_t i = 2; i < 5; ++i) people(i, 40), state.players[i].eliminated = 0;
        DOCTEST_CHECK(raid_worth::Share(0, 1) == doctest::Approx(0.25));
        people(1, 20);
        DOCTEST_CHECK(raid_worth::Share(0, 1) < 0.15);
        people(1, 80);
        DOCTEST_CHECK(raid_worth::Share(0, 1) > 0.3);
        people(1, 40);
        // A third at war with the same enemy may pick the colony up: that counts against the raid when it leads, and for it when it is a dwarf.
        const auto raid = [&](uint8_t third) {
            people(2, third);
            const double alone = raid_worth::Go(0, 1, 6, 2, sure, 0, {});
            War_(&state, 2, 1);
            const double watched = raid_worth::Go(0, 1, 6, 2, sure, 0, {});
            state.players[2].treaty[1] = state.players[1].treaty[2] = 0;
            return watched - alone;
        };
        altair.n_pops = 8;
        state.players[2].ship_range = 10;
        state.colonies[0].owner = 2;  // a star of its own, for the range
        state.stars[0].has_colony = 5;
        DOCTEST_CHECK(raid(80) < 0);
        DOCTEST_CHECK(raid(20) > 0);
        state.colonies[0].owner = 0;
        state.stars[0].has_colony = 1;
    }
    altair.n_pops = 8;
    const double day = raid_worth::Damage(0, 1, 4, 1), five = raid_worth::Damage(0, 1, 4, 5);
    DOCTEST_CHECK(day > 0);
    DOCTEST_CHECK(five > day);
    DOCTEST_CHECK(five < 5 * day);  // fewer and fewer targets are left
    DOCTEST_CHECK(raid_worth::Damage(0, 1, 0.4, 5) == 0);  // no whole hit a day: a destroyer does nothing, however long it stays
    DOCTEST_CHECK(raid_worth::Go(0, 1, 6, 6, sure, 0, {}) < raid_worth::Go(0, 1, 6, 2, sure, 0, {}));
    DOCTEST_CHECK(raid_worth::Go(0, 1, 6, 2, {1, 0.5}, 100, {}) < raid_worth::Go(0, 1, 6, 2, sure, 100, {}));
    DOCTEST_CHECK(raid_worth::Go(0, 1, 6, 2, {0.5, 0}, 0, {}) < raid_worth::Go(0, 1, 6, 2, sure, 0, {}));
    DOCTEST_CHECK(raid_worth::Go(0, 1, 0, 2, sure, 0, {2000, 1}) > raid_worth::Go(0, 1, 0, 2, sure, 0, {2000, 8}));  // the troops that come sooner
    DOCTEST_CHECK(raid_worth::Go(0, 1, 0, 2, sure, 0, {2000, 8}) > raid_worth::Go(0, 1, 0, 2, sure, 0, {}));
    DOCTEST_CHECK(raid_worth::Stay(0, 1, 6) > raid_worth::Stay(0, 1, 0));
    DOCTEST_CHECK(raid_worth::Stay(0, 1, 0) > 0);  // the blockade
    state.stars[1].blockaded_by[1] |= 4;
    DOCTEST_CHECK(raid_worth::Stay(0, 1, 0) == 0);  // ... which another empire holds as well
    state.stars[1].blockaded_by[1] = 1;
    {   // the blockade holds the star: a second colony of this enemy there counts as well
        const double alone = raid_worth::Stay(0, 1, 0);
        const int16_t planet = MOX::star[1].planet_index[1];
        MOX::star[1].planet_index[1] = MOX::star[1].planet_index[0];
        DOCTEST_CHECK(raid_worth::Stay(0, 1, 0) == doctest::Approx(2 * alone));
        MOX::star[1].planet_index[1] = planet;
    }
    altair.n_pops = 1;
    state.stars[2].has_colony = 0;
    DOCTEST_CHECK(raid_worth::Damage(0, 1, 6, 5) > 0);  // the enemy's only star: the colony is wiped out
    {   // ... unless the last colonist grows as fast as the ship hits
        s_colony plain = altair;
        for (uint8_t& building : altair.buildings) building = 0;
        altair.military[0] = altair.military[1] = 0;
        altair.production_spent = 0;
        altair.pop_roundoff[altair.pop[0] & 0xF] = 300;
        altair.pop_growth[altair.pop[0] & 0xF] = 0;
        DOCTEST_CHECK(raid_worth::Damage(0, 1, 1.5, 6) > 0);
        altair.pop_growth[altair.pop[0] & 0xF] = 100;
        DOCTEST_CHECK(raid_worth::Damage(0, 1, 1.5, 6) == 0);
        altair = plain;
    }
    state.stars[2].has_colony = 2;
    state.players[0].ship_range = 0;
    DOCTEST_CHECK(raid_worth::Damage(0, 1, 6, 5) == 0);  // it has others, but none in range: the last colonist is spared (COMBFIND)
    state.players[0].ship_range = 10;

    // The whole way: with one colonist left there the fleet goes on to Vega, and the mentat says why. Without the rule it stays.
    // For a human player: nobody sits in their seat until the engine reckons the turn.
    AIBUILD::best_play = false;
    state.players[0].objectives = PLAYER_OBJECTIVE_HUMAN;
    MOX::NUM_SHIPS = 1;
    MOX::ship[0].location = 1;
    altair.production[ECON_INDUSTRY] = 1;
    state.colonies[2].n_pops = 8;
    advisor::rules_raid_worth = false;
    DOCTEST_CHECK(Computed_().fleets.empty());
    advisor::rules_raid_worth = true;
    {
        const mentat::s_computer_turn turn = Computed_();
        DOCTEST_REQUIRE(turn.fleets.size() == 1);
        DOCTEST_CHECK(turn.fleets[0].from == 1);
        DOCTEST_CHECK(turn.fleets[0].to == 2);
        DOCTEST_CHECK(turn.fleets[0].left == 1);
        std::string all;
        for (const mentat::s_advice& line : Worded_(turn)) all += mentat::Utf8(line.why) + "\n";
        DOCTEST_CHECK(Has_Text_(all, "Another turn over Altair I brings less than a new target does"));
        DOCTEST_CHECK_FALSE(Has_Text_(all, "{"));
    }
    // A colony with much to lose holds it.
    altair.n_pops = 20;
    altair.production[ECON_INDUSTRY] = 200;
    state.colonies[2].production[ECON_INDUSTRY] = 10;
    DOCTEST_CHECK(Computed_().fleets.empty());
}

DOCTEST_TEST_CASE("defence worth: the engine marks the defence that waits, the mentat says so") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    Basics_(&state);
    s_colony& sol = state.colonies[0];
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_NONE;
    Hands_(&state, 0, 6, 12, 4);
    Building_(&state, BUILDING_RESEARCH_LAB, 60, "Laboratory", true);
    Building_(&state, BUILDING_MISSILE_BASE, 120, "Missile Base", true);
    for (const int building : {BUILDING_AUTOMATED_FACTORY, BUILDING_MARINE_BARRACKS, BUILDING_ARMOR_BARRACKS}) sol.buildings[building] = 1;  // they come first
    test::s_saved_value<decltype(MOX::stardate)> date{MOX::stardate};
    test::s_saved_value<bool> advised{advisor::enabled};
    test::s_saved_value<bool> buildings{advisor::rules_building_worth};
    test::s_saved_value<bool> rule{advisor::rules_defence_worth};
    test::s_saved_value<bool> designs{advisor::rules_battle_lessons};
    advisor::enabled = advisor::rules_building_worth = true;
    advisor::rules_battle_lessons = false;  // no new designs: the scene has no tables for them
    MOX::stardate = 35150;
    // The table of the draw is empty in a test: these two with even chances.
    const auto table = std::make_unique<decltype(AIBUILD::rules.autobuild)>(AIBUILD::rules.autobuild);
    for (const int building : {BUILDING_RESEARCH_LAB, BUILDING_MISSILE_BASE}) {
        production_rules::s_candidate& candidate = AIBUILD::rules.autobuild.candidates[building];
        candidate = {};
        candidate.enabled = true;
        candidate.weight.value_terms[0].value = 10;
        candidate.weight.value_terms[0].clamp = candidate.weight.clamp = {.minimum = 0, .maximum = 100};
    }

    // The engine: a computer's colony, the dice thrown again and again.
    sol.owner = 1;
    std::copy(std::begin(state.players[0].tech_applications), std::end(state.players[0].tech_applications), std::begin(state.players[1].tech_applications));
    const auto marks = [&] {
        int32_t bases = 0;
        const game::s_view world = legacy_world::World();
        const auto ai = std::make_unique<AIDATA::s_state>();
        DOCTEST_REQUIRE(AIDATA::Compute_AI_Data(ai.get(), &world));
        for (int i = 0; i < 40; ++i) {
            sol.producing[0] = COLONY_PRODUCTION_NONE;
            AIBUILD::Assign_Colony_New_Building(ai.get(), &world, legacy_world::Colony_Id(0), &sol);
            bases += sol.producing[0] == BUILDING_MISSILE_BASE;
        }
        for (const AIDATA::s_build_needs::s_waiting& w : ai->players[1].build.defences_waiting) {
            DOCTEST_CHECK(w.colony == 0);
            DOCTEST_CHECK(w.defence == BUILDING_MISSILE_BASE);
            DOCTEST_CHECK(building_worth::Of_Economy(w.building));
        }
        return std::pair{bases, static_cast<int32_t>(ai->players[1].build.defences_waiting.size())};
    };
    advisor::rules_defence_worth = false;
    const auto [built, none] = marks();
    DOCTEST_CHECK(built > 0);
    DOCTEST_CHECK(none == 0);
    advisor::rules_defence_worth = true;
    const auto [still, waiting] = marks();
    DOCTEST_CHECK(still == 0);
    DOCTEST_CHECK(waiting > 0);
    AIBUILD::rules.autobuild = *table;

    // The mentat: the mark in words, and no figure where the defence takes off next to nothing.
    sol.owner = 0;
    sol.producing[0] = COLONY_PRODUCTION_NONE;
    mentat::s_computer_turn turn = Computed_();
    const auto plan = std::find_if(turn.queues.begin(), turn.queues.end(), [](const mentat::s_queue_plan& q) { return q.payback > 0; });
    DOCTEST_REQUIRE(plan != turn.queues.end());
    const auto why = [&turn] {
        std::string all;
        for (const mentat::s_advice& line : Worded_(turn)) all += mentat::Utf8(line.text) + ": " + mentat::Utf8(line.why) + "\n";
        return all;
    };
    DOCTEST_CHECK_FALSE(Has_Text_(why(), "can wait"));
    plan->defence = BUILDING_MISSILE_BASE;
    plan->defence_cut = 6;
    DOCTEST_CHECK(Has_Text_(why(), "(Missile Base) can wait: in 50 turns it saves the colony in 6 cases of 100"));
    plan->defence_cut = 0;
    DOCTEST_CHECK(Has_Text_(why(), "(Missile Base) can wait: it hardly lowers the risk"));
}

DOCTEST_TEST_CASE("colony worth: a planet by what its colony will yield, a settler against the buildings") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    test::s_saved_value<bool> advised{advisor::enabled};
    advisor::enabled = true;
    MOX::NUM_STARS = 1;
    s_star_data& star = state.stars[0];
    star.visited = 0xFF;
    star.wormhole_star_id = -1;
    for (int k = 0; k < 5; ++k) star.planet_index[k] = static_cast<int16_t>(k < 3 ? k : -1);
    MOX::planet_count = 3;
    for (int k = 1; k < 3; ++k) {
        state.planets[k] = state.planets[0];
        state.planets[k].star_index = 0;
        state.planets[k].colony_index = -1;
        state.planets[k].planet_type = PLANET_TYPE_PLANET;
    }
    for (int k = 0; k < 3; ++k) {
        state.planets[k].climate = PLANET_CLIMATE_TERRAN;
        state.planets[k].gravity_class = PLANET_GRAVITY_NORMAL_G;
        state.planets[k].food_per_farmer = 4;
    }
    state.planets[1].size = PLANET_SIZE_SMALL;
    state.planets[2].size = PLANET_SIZE_HUGE;
    Hands_(&state, 0, 3, 5, 4);
    s_colony& sol = state.colonies[0];
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_NONE;
    sol.owner = 1;
    for (int i = 0; i < sol.n_pops; ++i) POP::Set_Race(&sol.pop[i], 1);
    const s_colony before = sol;
    const double small = colony_worth::Of_Planet(1, 1), huge = colony_worth::Of_Planet(1, 2);
    DOCTEST_CHECK(small > 0);
    DOCTEST_CHECK(huge > small);
    DOCTEST_CHECK(memcmp(&before, &sol, sizeof(sol)) == 0);
    // The best planet of the star, and the next one once a ship before took it.
    DOCTEST_CHECK(COLONIZE::Colony_Planet(1, 0) == 2);
    DOCTEST_CHECK(COLONIZE::Colony_Planet(1, 0, std::vector<int16_t>{2}) == 1);
    DOCTEST_CHECK(COLONIZE::Colony_Planet(1, 0, std::vector<int16_t>{2, 1}) == -1);
    const int32_t soon = colony_worth::Repaid_In(1, 2, 100), later = colony_worth::Repaid_In(1, 2, 300);
    DOCTEST_CHECK(soon > 0);
    DOCTEST_CHECK(later > soon);
    DOCTEST_CHECK(colony_worth::Repaid_In(1, 2, 1000000) == 0);

    Building_(&state, BUILDING_COLONY_BASE, 200, "Colony Base", false);
    state.players[1].tech_applications[TECHDATA::buildings[BUILDING_COLONY_BASE].tech_app] = TECH_RESEARCH_STATUS_RESEARCHED;
    sol.production[ECON_INDUSTRY] = 20;
    sol.maintenance[ECON_INDUSTRY] = 0;
    std::vector<colony_worth::s_order> orders = colony_worth::Orders(1, {0}, false, false);
    DOCTEST_REQUIRE(orders.size() == 1);
    DOCTEST_CHECK(orders[0].product == BUILDING_COLONY_BASE);
    DOCTEST_CHECK(orders[0].planet == 2);
    DOCTEST_CHECK(orders[0].turns == 10);
    DOCTEST_CHECK(orders[0].worth > orders[0].instead);
    DOCTEST_CHECK(orders[0].repaid > 0);
    DOCTEST_CHECK(memcmp(&before.producing, &sol.producing, sizeof(sol.producing)) == 0);
    TECHDATA::buildings[BUILDING_COLONY_BASE].cost = 30000;  // more than the colony will ever give back
    DOCTEST_CHECK(colony_worth::Orders(1, {0}, false, false).empty());
    TECHDATA::buildings[BUILDING_COLONY_BASE].cost = 200;
    // In the yard it is worth the best planet left to it, and to a purchase that much beyond its cost.
    sol.producing[0] = BUILDING_COLONY_BASE;
    const double leaning = advisor::Weight_Percent(1, advisor::WEIGHT_COLONIZATION) / 100.0;
    DOCTEST_CHECK(colony_worth::In_Yard(0) == doctest::Approx(leaning * huge * building_worth::Discount(1)));
    DOCTEST_CHECK(purchase_worth::Queue(0).steps[0].beyond == doctest::Approx(leaning * huge * building_worth::Discount(1) - 200));
    sol.producing[1] = BUILDING_COLONY_BASE;  // another one takes the huge planet
    DOCTEST_CHECK(colony_worth::In_Yard(0) == doctest::Approx(leaning * small * building_worth::Discount(1)));
    sol.producing[0] = COLONY_PRODUCTION_NONE;
    // At war the second settler waits for the first.
    DOCTEST_CHECK(colony_worth::Orders(1, {0}, false, true).empty());

    DOCTEST_CHECK(colony_worth::Enabled(1));  // on by default since the exam of 28.12.2026
    test::s_saved_value<bool> settles{advisor::rules_colony_worth};
    test::s_saved_value<bool> researches{advisor::rules_research_worth};
    advisor::rules_colony_worth = advisor::rules_research_worth = true;
    DOCTEST_CHECK_FALSE(colony_worth::Enabled(0));
    DOCTEST_CHECK(colony_worth::Enabled(1));
    test::s_saved_value<int32_t> seats{advisor::worth_scope};
    advisor::worth_scope = 1;
    DOCTEST_CHECK_FALSE(colony_worth::Enabled(1));
    DOCTEST_CHECK_FALSE(research_worth::Enabled(1));
    DOCTEST_CHECK(research_worth::Enabled(2));
}

DOCTEST_TEST_CASE("research worth: the field that adds most to the colonies, the dice keep the weapons") {
    s_scope scope;
    s_recommend_scope recommend;
    test::s_game_state state;
    Setup_(&state);
    Basics_(&state);
    s_player& me = state.players[0];
    Hands_(&state, 0, 3, 5, 4);
    for (int f = 1; f < TECH_FIELD_COUNT; ++f) if (me.tech_fields[f] == 2) me.tech_fields[f] = 0;
    for (auto& status : me.tech_applications) status = 0;
    for (s_tech_building_data& building : TECHDATA::buildings) building.tech_app = 0;  // only the two below
    for (uint8_t& building : state.colonies[0].buildings) building = 0;
    const auto offer = [&](int field, int building, int cost, int production) {
        Building_(&state, building, production, "Building", false, field);
        s_tech_field_data& data = TECHDATA::technology_fields[field];
        for (auto& app : data.tech) app = 0;
        data.tech[0] = static_cast<std::remove_reference_t<decltype(data.tech[0])>>(100 + building);
        data.cost = static_cast<decltype(data.cost)>(cost);
        me.tech_fields[field] = 2;
    };
    test::s_saved_value<decltype(COLCALC::production_worker_bonus.robo_miner_plant)> miner{COLCALC::production_worker_bonus.robo_miner_plant};
    COLCALC::production_worker_bonus.robo_miner_plant = 4;
    offer(7, BUILDING_AUTOMATED_FACTORY, 100, 60);
    offer(8, BUILDING_ROBO_MINER_PLANT, 4000, 60);
    me.research_produced = 20;
    const auto known = me.tech_applications[100 + BUILDING_AUTOMATED_FACTORY];
    const std::vector<research_worth::s_field> fields = research_worth::Fields(0);
    DOCTEST_CHECK(research_worth::Of_Application(0, 100 + BUILDING_AUTOMATED_FACTORY) > 0);
    DOCTEST_CHECK(research_worth::Of_Application(0, 100 + BUILDING_ROBO_MINER_PLANT) > 0);
    DOCTEST_CHECK(prudence::Research_Turns(0, 7) > 0);
    DOCTEST_CHECK(prudence::Research_Turns(0, 8) > 0);
    DOCTEST_REQUIRE(fields.size() == 2);
    DOCTEST_CHECK(fields[0].field == 7);  // the same kind of gain, forty times sooner
    DOCTEST_CHECK(fields[0].turns < fields[1].turns);
    DOCTEST_CHECK(fields[0].worth > fields[1].worth);
    DOCTEST_CHECK(me.tech_applications[100 + BUILDING_AUTOMATED_FACTORY] == known);
    DOCTEST_CHECK(research_worth::Instead_Of(0, 100 + BUILDING_ROBO_MINER_PLANT) == 100 + BUILDING_AUTOMATED_FACTORY);
    DOCTEST_CHECK(research_worth::Instead_Of(0, 1) == 1);  // nothing of the economy: the dice keep it
    // The draw falls on the economy as often as its applications weigh together (15 + 15), not one by one, against a gun of 20.
    std::vector<prudence::s_choice> order = {{9, 9, prudence::NEED_RANGE}, {1, 1, prudence::NEED_NONE}, {100 + BUILDING_ROBO_MINER_PLANT, 8, prudence::NEED_NONE},
        {100 + BUILDING_AUTOMATED_FACTORY, 7, prudence::NEED_NONE}};
    const auto weigh = [&order](uint32_t economy, uint32_t gun) {
        std::vector<prudence::s_choice> arranged = order;
        research_worth::Arrange(0, {{1, 1, gun}, {100 + BUILDING_ROBO_MINER_PLANT, 8, economy}, {100 + BUILDING_AUTOMATED_FACTORY, 7, economy}}, &arranged);
        return std::vector<int16_t>{arranged[0].field, arranged[1].field, arranged[2].field, arranged[3].field};
    };
    DOCTEST_CHECK(weigh(15, 20) == std::vector<int16_t>{9, 7, 1, 8});
    DOCTEST_CHECK(weigh(5, 20) == std::vector<int16_t>{9, 1, 7, 8});
}

DOCTEST_TEST_CASE("research on one scale: communications are worth the upkeep their command points save") {
    s_scope scope;
    s_recommend_scope recommend;
    test::s_game_state state;
    Setup_(&state);
    Basics_(&state);
    test::s_saved_value<bool> advised{advisor::enabled}, science{advisor::rules_research_worth}, arms{advisor::rules_arms_worth}, best_play{AIBUILD::best_play};
    advisor::enabled = advisor::rules_research_worth = advisor::rules_arms_worth = AIBUILD::best_play = true;
    DOCTEST_REQUIRE(research_worth::One_Scale(0));
    s_player& me = state.players[0];
    for (const int32_t application : {TECH_APP_TACHYON_COMMUNICATIONS, TECH_APP_SUB_SPACE_COMMUNICATIONS, TECH_APP_HYPERSPACE_COMMUNICATIONS})
        me.tech_applications[application] = TECH_RESEARCH_STATUS_AVAILABLE;
    MOX::NUM_COLONIES = 3;
    for (int32_t i = 0; i < 3; ++i) {
        if (i > 0) state.colonies[i] = state.colonies[0];
        for (uint8_t& building : state.colonies[i].buildings) building = 0;
        state.colonies[i].buildings[i == 0 ? BUILDING_STAR_BASE : BUILDING_BATTLESTATION] = 1;
    }
    const int32_t used = fleet_worth::Command_Used(0);
    const double point = prudence::COMMAND_POINT_BC * building_worth::MONEY_RATE * advisor::building_horizon;
    const auto worth = [&](int32_t limit, int32_t application) {
        me.command_points = static_cast<int16_t>(limit);
        return research_worth::Of_Application(0, static_cast<int16_t>(application));
    };
    const double none = worth(used + 5, TECH_APP_TACHYON_COMMUNICATIONS);  // points to spare: nothing is saved
    DOCTEST_CHECK(worth(used, TECH_APP_TACHYON_COMMUNICATIONS) == doctest::Approx(none + point));                // the next ship
    DOCTEST_CHECK(worth(used - 9, TECH_APP_TACHYON_COMMUNICATIONS) == doctest::Approx(none + 3 * point));        // one for each of three stations
    DOCTEST_CHECK(worth(used - 9, TECH_APP_SUB_SPACE_COMMUNICATIONS) == doctest::Approx(none + 6 * point));
    me.tech_applications[TECH_APP_SUB_SPACE_COMMUNICATIONS] = TECH_RESEARCH_STATUS_RESEARCHED;
    DOCTEST_CHECK(worth(used - 9, TECH_APP_HYPERSPACE_COMMUNICATIONS) == doctest::Approx(none + 3 * point));     // the best alone counts
    DOCTEST_CHECK(worth(used - 9, TECH_APP_TACHYON_COMMUNICATIONS) == doctest::Approx(none));
}

DOCTEST_TEST_CASE("research on one scale: a field is worth what it leads to, and the dice keep what is worth half of the best") {
    s_scope scope;
    s_recommend_scope recommend;
    test::s_game_state state;
    Setup_(&state);
    Basics_(&state);
    s_player& me = state.players[0];
    Hands_(&state, 0, 3, 5, 4);
    for (int f = 1; f < TECH_FIELD_COUNT; ++f) if (me.tech_fields[f] == 2) me.tech_fields[f] = 0;
    for (auto& status : me.tech_applications) status = 0;
    for (s_tech_building_data& building : TECHDATA::buildings) building.tech_app = 0;
    for (uint8_t& building : state.colonies[0].buildings) building = 0;
    const auto put = [&](int field, int application, int cost, int next) {
        s_tech_field_data& data = TECHDATA::technology_fields[field];
        for (auto& app : data.tech) app = 0;
        data.tech[0] = static_cast<std::remove_reference_t<decltype(data.tech[0])>>(application);
        data.cost = static_cast<decltype(data.cost)>(cost);
        data.next_field_id = static_cast<decltype(data.next_field_id)>(next);
        TECHDATA::technology_applications[application].tech_field_id = static_cast<int16_t>(field);
        me.tech_applications[application] = TECH_RESEARCH_STATUS_AVAILABLE;
    };
    test::s_saved_value<decltype(COLCALC::production_worker_bonus.robo_miner_plant)> miner{COLCALC::production_worker_bonus.robo_miner_plant};
    COLCALC::production_worker_bonus.robo_miner_plant = 40;
    constexpr int NOTHING = 3, FACTORY = 100 + BUILDING_AUTOMATED_FACTORY, MINER = 100 + BUILDING_ROBO_MINER_PLANT;
    Building_(&state, BUILDING_AUTOMATED_FACTORY, 60, "Factory", false, 9);
    Building_(&state, BUILDING_ROBO_MINER_PLANT, 60, "Miner", false, 8);
    put(7, NOTHING, 100, 8);  // adds nothing, but opens the miner
    put(8, MINER, 100, TECH_FIELD_COMPUTERS);
    put(9, FACTORY, 300, TECH_FIELD_COMPUTERS);
    me.tech_fields[7] = me.tech_fields[9] = 2;
    me.research_produced = 20;

    test::s_saved_value<bool> advised{advisor::enabled}, rule{advisor::rules_arms_worth}, best_play{AIBUILD::best_play};
    advisor::enabled = AIBUILD::best_play = true;
    advisor::rules_arms_worth = false;
    DOCTEST_REQUIRE(research_worth::Fields(0).size() == 1);  // the miner is not on offer yet
    DOCTEST_CHECK(research_worth::Fields(0)[0].field == 9);

    advisor::rules_arms_worth = true;
    DOCTEST_CHECK(research_worth::One_Scale(0));
    const uint32_t seed = game_random::Get_Random_Seed();
    std::vector<research_worth::s_field> fields = research_worth::Fields(0);
    DOCTEST_CHECK(game_random::Get_Random_Seed() == seed);
    DOCTEST_REQUIRE(fields.size() == 2);
    DOCTEST_CHECK(fields[0].field == 7);
    DOCTEST_CHECK(fields[0].application == NOTHING);
    DOCTEST_CHECK(fields[0].gives == 0);
    DOCTEST_CHECK(fields[0].leads == MINER);
    DOCTEST_CHECK(fields[0].leads_turns == std::max(1, prudence::Research_Turns(0, 7)) + std::max(1, prudence::Research_Turns(0, 8)));
    DOCTEST_CHECK(fields[1].leads == 0);
    DOCTEST_CHECK(me.tech_applications[MINER] == TECH_RESEARCH_STATUS_AVAILABLE);
    DOCTEST_CHECK(me.tech_fields[8] == 0);
    // The dice: a factory worth less than half of that gives way, one worth more stands.
    DOCTEST_REQUIRE(fields[1].worth < research_worth::DRAWN * fields[0].worth);
    DOCTEST_CHECK(research_worth::Instead_Of(0, FACTORY) == NOTHING);
    DOCTEST_CHECK(research_worth::Instead_Of(0, NOTHING) == NOTHING);
    for (int cost = 300; cost > 0 && fields[1].worth < research_worth::DRAWN * fields[0].worth; cost -= 5) {
        TECHDATA::technology_fields[9].cost = static_cast<decltype(TECHDATA::technology_fields[9].cost)>(cost);
        fields = research_worth::Fields(0);
    }
    DOCTEST_REQUIRE(fields[0].field == 7);
    DOCTEST_REQUIRE(fields[1].worth < fields[0].worth);
    DOCTEST_REQUIRE(fields[1].worth >= research_worth::DRAWN * fields[0].worth);
    DOCTEST_CHECK(research_worth::Instead_Of(0, FACTORY) == FACTORY);

    // The order the mentat reads: the needs, then the best first, whatever the weights of the dice.
    std::vector<prudence::s_choice> order = {{9, 11, prudence::NEED_RANGE}, {FACTORY, 9, prudence::NEED_NONE}, {5, 12, prudence::NEED_NONE}, {NOTHING, 7, prudence::NEED_NONE}};
    research_worth::Arrange(0, {{FACTORY, 9, 1000}, {5, 12, 500}, {NOTHING, 7, 1}}, &order);
    DOCTEST_REQUIRE(order.size() == 4);
    DOCTEST_CHECK(std::vector<int16_t>{order[0].field, order[1].field, order[2].field, order[3].field} == std::vector<int16_t>{11, 7, 9, 12});

    // Why, in words: what it leads to and how far that is.
    mentat::s_research_plan plan;
    plan.field = 7;
    plan.application = NOTHING;
    plan.turns = 5;
    plan.most = true;
    plan.leads = MINER;
    plan.leads_turns = 10;
    TECHDATA::technology_applications[MINER].name = const_cast<char*>("Robo Miners");
    const mentat::s_text leads = mentat::Research_Why(0, {}, plan, true);
    DOCTEST_CHECK(mentat::Utf8(leads).find("Robo Miners, 10 turns") != std::string::npos);
    plan.leads = 0;
    plan.stronger = 17;
    const mentat::s_text arms = mentat::Research_Why(0, {}, plan, true);
    DOCTEST_CHECK(mentat::Utf8(arms).find("about 17% stronger") != std::string::npos);
}

DOCTEST_TEST_CASE("arms worth: twice the hits or twice the guns count as the square law has them, and a race that likes warships takes them sooner") {
    s_scope scope;
    s_recommend_scope recommend;
    s_weapon_scope weapons;
    test::s_game_state state;
    Setup_(&state);
    s_player& me = state.players[0];

    arms_worth::s_craft now;
    now.design.cost = 100;
    now.design.ship_weapon[0].type = 2;
    now.design.ship_weapon[0].count = 4;
    now.hits = 100;
    const auto against = [&now](auto change) {
        arms_worth::s_craft then = now;
        change(then);
        return arms_worth::Ratio(then, now, 0, 1);
    };
    const double root = std::sqrt(2.0);
    DOCTEST_CHECK(against([](arms_worth::s_craft&) {}) == doctest::Approx(1));
    DOCTEST_CHECK(against([](arms_worth::s_craft& c) { c.hits = 200; }) == doctest::Approx(root));
    DOCTEST_CHECK(against([](arms_worth::s_craft& c) { c.design.ship_weapon[0].count = 8; }) == doctest::Approx(root));
    DOCTEST_CHECK(against([](arms_worth::s_craft& c) { c.hits = 200; c.design.ship_weapon[0].count = 8; }) == doctest::Approx(2));
    DOCTEST_CHECK(against([](arms_worth::s_craft& c) { c.design.cost = 200; }) == doctest::Approx(0.5));  // twice the money, half the ships
    DOCTEST_CHECK(against([](arms_worth::s_craft& c) { c.attack = 20; }) > 1.01);
    DOCTEST_CHECK(against([](arms_worth::s_craft& c) { c.defense = 20; }) > 1.01);
    DOCTEST_CHECK(against([](arms_worth::s_craft& c) { c.shield = 100; }) == doctest::Approx(2));  // it stops these guns, not the war
    now.design.ship_weapon[0].count = 0;
    DOCTEST_CHECK(against([](arms_worth::s_craft& c) { c.hits = 200; }) == 1);  // nobody shoots: nothing to compare

    // Trying an application out leaves the empire and the dice as they were.
    constexpr int IDLE = 151, FIELD = 12;
    TECHDATA::technology_applications[IDLE].tech_field_id = FIELD;
    me.tech_applications[IDLE] = TECH_RESEARCH_STATUS_AVAILABLE;
    me.tech_fields[FIELD] = 2;
    const uint32_t seed = game_random::Get_Random_Seed();
    const arms_worth::s_yard yard(0);
    DOCTEST_CHECK(yard.Stronger(IDLE) == doctest::Approx(1));
    DOCTEST_CHECK(yard.Stronger(0) == 1);
    DOCTEST_CHECK(me.tech_applications[IDLE] == TECH_RESEARCH_STATUS_AVAILABLE);
    DOCTEST_CHECK(me.tech_fields[FIELD] == 2);
    DOCTEST_CHECK(game_random::Get_Random_Seed() == seed);

    test::s_saved_value<bool> advised{advisor::enabled}, taste{advisor::rules_race_taste}, best_play{AIBUILD::best_play};
    test::s_saved_value<decltype(MOX::stardate)> date{MOX::stardate};
    advisor::enabled = advisor::rules_race_taste = AIBUILD::best_play = true;
    MOX::stardate = 35100;
    state.colonies[0].production[ECON_INDUSTRY] = 20;
    state.colonies[0].maintenance[ECON_INDUSTRY] = 0;
    me.race = STOCK_RACE_HUMAN;
    const double calm = arms_worth::s_yard(0).Warship();
    me.race = STOCK_RACE_BULRATHI;
    DOCTEST_CHECK(calm > 0);
    DOCTEST_CHECK(arms_worth::s_yard(0).Warship() == doctest::Approx(calm / race_taste::Warship_Share(0)));
    DOCTEST_CHECK(race_taste::Warship_Share(0) < 1);
}

DOCTEST_TEST_CASE("turn: the turns of a building are those the player's own build window counts") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    s_colony& sol = state.colonies[0];
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_NONE;
    sol.production[ECON_INDUSTRY] = 3;  // the player's own arrangement; the computer counts its colonies anew once it has moved people
    sol.maintenance[ECON_INDUSTRY] = 0;
    Building_(&state, BUILDING_AUTOMATED_FACTORY, 60, "Automated Factory", true);
    state.players[0].tech_applications[TECH_APP_AUTOMATED_FACTORIES] = TECH_RESEARCH_STATUS_RESEARCHED;
    const mentat::s_computer_turn turn = Computed_();
    DOCTEST_REQUIRE_FALSE(turn.queues.empty());
    for (const mentat::s_queue_plan& plan : turn.queues) {
        if (plan.colony == 0 && plan.cost > 0) DOCTEST_CHECK(plan.turns == (plan.cost + 2) / 3);
    }
}

DOCTEST_TEST_CASE("turn: a technology learnt long ago does not throw a player's queue anew") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    s_colony& sol = state.colonies[0];
    s_player& me = state.players[0];
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_NONE;
    sol.production[ECON_INDUSTRY] = 10;
    Building_(&state, BUILDING_AUTOMATED_FACTORY, 60, "Automated Factory", true);
    Building_(&state, BUILDING_MARINE_BARRACKS, 60, "Marine Barracks", true);
    me.tech_applications[TECH_APP_AUTOMATED_FACTORIES] = TECH_RESEARCH_STATUS_RESEARCHED;
    sol.producing[0] = BUILDING_MARINE_BARRACKS;
    MOX::settings.game_difficulty = GAME_DIFFICULTY_IMPOSSIBLE;
    // Only a computer's own turn takes the mark of a new technology off, so on a player it stands for the rest of the game.
    me.got_new_app = 1;
    const int32_t date = MOX::stardate;
    const auto changes = [&] {
        int32_t count = 0;
        for (int32_t turn = 0; turn < 20; ++turn) {
            MOX::stardate = date + turn * 10;  // the dice of the advice hold for ten turns
            for (const mentat::s_queue_plan& plan : Computed_().queues) count += plan.before == BUILDING_MARINE_BARRACKS;
        }
        MOX::stardate = date;
        return count;
    };
    me.objectives = PLAYER_OBJECTIVE_HUMAN;
    DOCTEST_CHECK(changes() == 0);
    // A computer in its own seat has just learnt it: some of its queues are thrown anew, as in the game.
    me.objectives = PLAYER_OBJECTIVE_INDUSTRIALIST;
    DOCTEST_CHECK(changes() > 0);
}

namespace {
    // The press secretary's rule (docs/LocalLLM/mentat.md 12.7): every order of a line is an act of the computer in the player's seat, and
    // every act of it has its line. Returns the acts counted.
    int32_t Speaks_For_The_Computer_() {
        mentat::s_read_only_scope read_only;
        mentat::s_advice_input in;
        DOCTEST_REQUIRE(mentat::Advice_Input(0, &in));
        const mentat::s_computer_turn& turn = in.turn;
        DOCTEST_REQUIRE(turn.valid);
        std::vector<mentat::s_advice> lines;
        mentat::Collect_Advice(0, mentat::DETAIL_DETAILED, in, &lines);
        std::vector<mentat::s_order> orders;
        for (const mentat::s_advice& line : lines) orders.insert(orders.end(), line.orders.begin(), line.orders.end());

        const auto queue_of = [&turn](const mentat::s_order& order) {
            return std::any_of(turn.queues.begin(), turn.queues.end(), [&order](const mentat::s_queue_plan& plan) {
                if (plan.colony != order.colony) return false;
                if (order.kind == mentat::ORDER_UNBLOCK) return true;
                if (order.kind == mentat::ORDER_REFIT) return plan.ship == order.product && plan.design == order.target;
                return plan.product == order.product;
            });
        };
        const auto flight_of = [&turn](const mentat::s_order& order) {
            const auto sent = [&order](const std::vector<mentat::s_fleet_plan>& plans) {
                return std::any_of(plans.begin(), plans.end(), [&order](const mentat::s_fleet_plan& plan) {
                    return plan.to == order.target && std::find(plan.ships.begin(), plan.ships.end(), order.product) != plan.ships.end();
                });
            };
            return sent(turn.fleets) || sent(turn.scouts) || std::any_of(turn.settlers.begin(), turn.settlers.end(),
                [&order](const mentat::s_settler_plan& plan) { return plan.ship == order.product && plan.star == order.target; });
        };
        for (const mentat::s_order& order : orders) {
            DOCTEST_CAPTURE(static_cast<int>(order.kind));
            DOCTEST_CAPTURE(order.colony);
            DOCTEST_CAPTURE(order.product);
            switch (order.kind) {
                case mentat::ORDER_BUILD:
                case mentat::ORDER_BUILD_FIRST:
                case mentat::ORDER_BUILD_INSTEAD:
                case mentat::ORDER_REFIT:
                case mentat::ORDER_UNBLOCK: DOCTEST_CHECK(queue_of(order)); break;
                case mentat::ORDER_BUY:
                    DOCTEST_CHECK(std::any_of(turn.purchases.begin(), turn.purchases.end(),
                        [&order](const mentat::s_purchase_plan& plan) { return plan.colony == order.colony && plan.price == order.count; }));
                    break;
                case mentat::ORDER_JOBS:
                    DOCTEST_CHECK(std::any_of(turn.jobs.begin(), turn.jobs.end(), [&order](const mentat::s_job_plan& plan) {
                        return plan.colony == order.colony && plan.hands[order.product] - plan.wanted[order.product] >= order.count &&
                            plan.wanted[order.target] - plan.hands[order.target] >= order.count;
                    }));
                    break;
                case mentat::ORDER_FLEET: DOCTEST_CHECK(flight_of(order)); break;
                case mentat::ORDER_GARRISON:
                    DOCTEST_CHECK(std::any_of(turn.fleets.begin(), turn.fleets.end(), [&order](const mentat::s_fleet_plan& plan) {
                        return plan.mission == mentat::FLEET_GARRISON && MOX::planet[plan.planet].colony_index == order.colony &&
                            std::find(plan.ships.begin(), plan.ships.end(), order.product) != plan.ships.end();
                    }));
                    break;
                case mentat::ORDER_RESEARCH:
                    DOCTEST_REQUIRE_FALSE(turn.research_now.empty());
                    DOCTEST_CHECK(order.target == turn.research_now[0].field);
                    DOCTEST_CHECK(order.product == turn.research_now[0].application);
                    break;
                default: DOCTEST_FAIL_CHECK("a line orders what no computer decides here");
            }
        }

        const auto told = [&orders](auto&& is) { return std::any_of(orders.begin(), orders.end(), is); };
        int32_t acts = 0;
        for (const mentat::s_queue_plan& plan : turn.queues) {
            ++acts;
            DOCTEST_CAPTURE(plan.product);
            DOCTEST_CHECK(told([&plan](const mentat::s_order& o) {
                return o.colony == plan.colony && (o.kind == mentat::ORDER_UNBLOCK || o.product == (plan.product == COLONY_PRODUCTION_REFIT ? plan.ship : plan.product));
            }));
        }
        for (const mentat::s_purchase_plan& plan : turn.purchases) {
            ++acts;
            DOCTEST_CHECK(told([&plan](const mentat::s_order& o) { return o.kind == mentat::ORDER_BUY && o.colony == plan.colony; }));
        }
        for (const mentat::s_job_plan& plan : turn.jobs) {
            // Hands that change places and bring the same are no news.
            if (plan.food[0] == plan.food[1] && plan.industry[0] == plan.industry[1] && plan.research[0] == plan.research[1]) continue;
            ++acts;
            DOCTEST_CHECK(told([&plan](const mentat::s_order& o) { return o.kind == mentat::ORDER_JOBS && o.colony == plan.colony; }));
        }
        for (const std::vector<mentat::s_fleet_plan>* plans : {&turn.fleets, &turn.scouts}) {
            for (const mentat::s_fleet_plan& plan : *plans) {
                for (const int16_t ship : plan.ships) {
                    ++acts;
                    DOCTEST_CHECK(told([&plan, ship](const mentat::s_order& o) {
                        return o.product == ship && (o.kind == mentat::ORDER_GARRISON || (o.kind == mentat::ORDER_FLEET && o.target == plan.to));
                    }));
                }
            }
        }
        for (const mentat::s_settler_plan& plan : turn.settlers) {
            ++acts;
            DOCTEST_CHECK(told([&plan](const mentat::s_order& o) { return o.kind == mentat::ORDER_FLEET && o.product == plan.ship && o.target == plan.star; }));
        }
        const auto line_of = [&lines](std::initializer_list<mentat::e_advice> kinds) {
            return std::any_of(lines.begin(), lines.end(), [&kinds](const mentat::s_advice& a) { return std::find(kinds.begin(), kinds.end(), a.kind) != kinds.end(); });
        };
        bool peace = false, offers = false;
        for (const mentat::s_neighbour_plan& with : turn.diplomacy.with) {
            peace |= with.peace;
            offers |= with.offer != mentat::OFFER_NONE;
        }
        DOCTEST_CHECK(line_of({mentat::ADVICE_PEACE}) == peace);
        DOCTEST_CHECK(line_of({mentat::ADVICE_ALLIANCE, mentat::ADVICE_RESEARCH_TREATY, mentat::ADVICE_TRADE, mentat::ADVICE_PACT}) == offers);
        DOCTEST_CHECK(line_of({mentat::ADVICE_SPY_SEND, mentat::ADVICE_SPY_SABOTAGE, mentat::ADVICE_SPY_STEAL}) == !turn.spies.empty());
        return acts + peace + offers + !turn.spies.empty();
    }
} // namespace

DOCTEST_TEST_CASE("the press secretary: every order of the advice is the computer's act, and every act of it has its line") {
    s_scope scope;
    s_recommend_scope tables;
    s_weapon_scope weapons;
    s_hull_scope hulls;
    test::s_game_state state;
    Setup_(&state);
    Basics_(&state);
    test::s_saved_value<decltype(MOX::settings.game_difficulty)> difficulty{MOX::settings.game_difficulty};
    MOX::settings.game_difficulty = GAME_DIFFICULTY_AVERAGE;
    s_player& me = state.players[0];
    me.ship_range = 12;
    me.ship_speed = 2;
    MOX::NUM_STARS = 3;
    const char* names[] = {"Sol", "Vega", "Altair"};
    for (int16_t i = 0; i < 3; ++i) {
        s_star_data& star = state.stars[i];
        strcpy(star.name, names[i]);
        star.wormhole_star_id = -1;
        star.x = static_cast<int16_t>(100 + 60 * i);
        star.y = 100;
        star.visited = i < 2 ? 1 : 0;
        star.planet_index[0] = i;
        for (int k = 1; k < 5; ++k) star.planet_index[k] = -1;
        state.planets[i].star_index = i;
        if (i > 0) {
            state.planets[i].colony_index = -1;
            state.planets[i].planet_type = PLANET_TYPE_ASTEROID;
        }
    }
    state.stars[0].has_colony = 1;
    MOX::planet_count = 3;
    s_colony& sol = state.colonies[0];
    Hands_(&state, 0, 1, 3, 4);
    Building_(&state, BUILDING_AUTOMATED_FACTORY, 60, "Automated Factory", true);
    Building_(&state, BUILDING_HYDROPONIC_FARM, 60, "Hydroponic Farm", true);
    Building_(&state, BUILDING_MARINE_BARRACKS, 60, "Marine Barracks", true);
    Design_(&state, 0, "Frigate", 0, 1, 40);
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_NONE;

    int32_t acts = 0;
    // Nobody met: a queue to fill, a ship to explore, an outpost ship to land.
    me.contact[1] = me.contact[3] = 0;
    Hulls_(&state, 0, 1, 0);
    state.stars[2].visited = 0;
    Ship_(&state, 1, 0, 0, 100, 100);
    state.ships[1].d.ship_type = SHIP_TYPE_OUTPOST;
    acts += Speaks_For_The_Computer_();
    // A rich treasury and work half done: a purchase.
    sol.producing[0] = BUILDING_AUTOMATED_FACTORY;
    sol.production[ECON_INDUSTRY] = 6;
    me.bc = 3000;
    acts += Speaks_For_The_Computer_();
    // Neighbours met: treaties, spies at home to send.
    me.contact[1] = me.contact[3] = 1;
    me.relations[1] = 70;
    me.spies[0] = 3;
    acts += Speaks_For_The_Computer_();
    // A war with a stronger fleet at the colony: ships to call home, peace to ask for.
    War_(&state, 0, 1);
    Quiet_(&state, 0, 1, 10);
    Hulls_(&state, 2, 3, 1);
    state.ships[0].location = 1;
    state.ships[0].x = state.stars[1].x;
    acts += Speaks_For_The_Computer_();
    // Hunger, debts and a rebel are told, and no order of the mentat's own comes with them.
    sol.pop[0] = 0x400 | 1;
    me.surplus_food = -4;
    me.bc = 5;
    me.surplus_bc = -9;
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_TRADE_GOODS;
    acts += Speaks_For_The_Computer_();
    DOCTEST_CHECK(acts >= 8);
}

DOCTEST_TEST_CASE("prudence: whom it holds for, a losing war, whom an empire spares") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    test::s_saved_value<bool> advisor_on{advisor::enabled};
    test::s_saved_value<bool> rule{advisor::rules_prudence};
    test::s_saved_value<int32_t> seats{advisor::prudence_scope};
    test::s_saved_value<decltype(advisor::active_players)> players{advisor::active_players};
    advisor::enabled = true;
    advisor::rules_prudence = true;
    advisor::prudence_scope = 0;
    advisor::active_players = 0xFF;
    // The computers, and the computer in the player's seat; never the player.
    DOCTEST_CHECK(prudence::Enabled(1));
    DOCTEST_CHECK_FALSE(prudence::Enabled(0));
    {
        const prudence::s_seat seat(0, 0);
        DOCTEST_CHECK(prudence::Enabled(0));
        advisor::rules_prudence = false;
        DOCTEST_CHECK_FALSE(prudence::Enabled(0));
        advisor::rules_prudence = true;
    }
    DOCTEST_CHECK_FALSE(prudence::Enabled(0));
    advisor::prudence_scope = 1;  // a bench: the even seats
    DOCTEST_CHECK_FALSE(prudence::Enabled(1));
    DOCTEST_CHECK(prudence::Enabled(2));
    advisor::prudence_scope = 2;
    DOCTEST_CHECK(prudence::Enabled(1));
    DOCTEST_CHECK_FALSE(prudence::Enabled(2));
    advisor::prudence_scope = 0;

    s_player& us = state.players[1];
    s_player& they = state.players[2];
    us.contact[2] = they.contact[1] = 1;
    us.total_ship_strength[2] = 20;
    they.total_ship_strength[1] = 31;  // more than half as strong again
    DOCTEST_CHECK_FALSE(prudence::Losing(1, 2));  // no war
    War_(&state, 1, 2);
    DOCTEST_CHECK(prudence::Losing(1, 2));
    DOCTEST_CHECK_FALSE(prudence::Losing(2, 1));
    they.total_ship_strength[1] = 30;
    DOCTEST_CHECK_FALSE(prudence::Losing(1, 2));
    us.ship_war_losses[2] = 4;
    they.ship_war_losses[1] = 2;
    DOCTEST_CHECK(prudence::Losing(1, 2));
    advisor::rules_prudence = false;
    DOCTEST_CHECK_FALSE(prudence::Losing(1, 2));
    advisor::rules_prudence = true;

    // In the player's seat, whoever is offered peace or a treaty this turn is spared.
    const prudence::s_seat seat(0, 1u << 3);
    DOCTEST_CHECK(prudence::Spares(0, 3));
    DOCTEST_CHECK_FALSE(prudence::Spares(0, 1));
    DOCTEST_CHECK_FALSE(prudence::Spares(1, 3));
}

DOCTEST_TEST_CASE("research on one scale: the race's field and the sums' field, told as the player chose") {
    mentat::s_computer_turn turn;
    mentat::s_research_plan food, liked, other, sums;
    food.field = 3;
    food.rule = mentat::RESEARCH_FOOD;
    liked.field = 7;
    liked.sums_field = 9;
    liked.sums_percent = 40;
    other.field = 8;
    sums.field = 9;
    turn.research = {food, liked, other, sums};
    const auto order = [&turn] {
        std::string fields;
        for (const mentat::s_research_plan& plan : mentat::Research_Told(turn)) fields += std::to_string(plan.field);
        return fields;
    };
    const auto before = mentat::taste;
    mentat::taste = mentat::TASTE_BOTH;
    DOCTEST_CHECK(order() == "3789");
    mentat::taste = mentat::TASTE_RACE;
    DOCTEST_CHECK(order() == "3789");
    mentat::taste = mentat::TASTE_SUMS;
    DOCTEST_CHECK(order() == "3978");  // the sums' field first, but not before the need of food
    turn.research[1].sums_field = 0;   // they agree
    DOCTEST_CHECK(order() == "3789");
    mentat::taste = before;
}

DOCTEST_TEST_CASE("a battle: a ship with nothing left is still a target, not a division by zero") {
    test::s_game_state state;
    std::vector<s_combat_data> ships(3);
    s_combat_data* const before = MOX::combat_data;
    MOX::combat_data = ships.data();
    std::vector<s_missile> missiles(MAX_COMBAT_FLYERS);  // none on its way
    s_missile* const missiles_before = MOX::missile;
    MOX::missile = missiles.data();
    const s_tech_weapon_data laser = TECHDATA::weapons[WEAPON_LASER_CANNON];
    TECHDATA::weapons[WEAPON_LASER_CANNON].type = WEAPON_TYPE_BEAM;
    TECHDATA::weapons[WEAPON_LASER_CANNON].min_damage = 4;
    TECHDATA::weapons[WEAPON_LASER_CANNON].max_damage = 8;
    for (int16_t i = 1; i < 3; ++i) {
        ships[i].owner = static_cast<int8_t>(i - 1);
        ships[i].weapons[0].weapon_id = WEAPON_LASER_CANNON;
        ships[i].weapons[0].count = 2;
        ships[i].structure_max = 10;
        ships[i].stasis_source_idx = COMBAT_SHIP_NONE;
    }
    DOCTEST_REQUIRE(CMBTAI::Get_Total_Hits(2) == 10);
    const int32_t whole = CMBTAI::Target_Ship_Value(1, 2, 0);
    ships[2].structure_damage = 10;
    DOCTEST_REQUIRE(CMBTAI::Get_Total_Hits(2) == 0);
    DOCTEST_CHECK(CMBTAI::Target_Ship_Value(1, 2, 0) > whole);  // one hit is enough: fire at it
    DOCTEST_CHECK(whole > -5000);  // a target worth a look (CMBTAI::Select_Ship_To_Target)
    TECHDATA::weapons[WEAPON_LASER_CANNON] = laser;
    MOX::combat_data = before;
    MOX::missile = missiles_before;
}

DOCTEST_TEST_CASE("a battle: a siege goes for what the loaded arms can bring down, and is given up when they can do nothing") {
    test::s_game_state state;
    std::vector<s_combat_data> ships(4);
    std::vector<s_missile> missiles(MAX_COMBAT_FLYERS);
    test::s_saved_value<s_combat_data*> ships_kept{MOX::combat_data};
    test::s_saved_value<s_missile*> missiles_kept{MOX::missile};
    test::s_saved_value<bool> rule{tacbattle::ai_siege};
    const auto attacker = MOX::combat_attacker_player;
    const auto count = MOX::combat_total_ship_count;
    const auto colony = MOX::cmbt_colony_id;
    const auto turn = MOX::combat_turn;
    MOX::combat_data = ships.data();
    MOX::missile = missiles.data();
    MOX::combat_attacker_player = 0;
    MOX::combat_total_ship_count = 4;
    MOX::cmbt_colony_id = -1;  // no planet with guns: unit 0 does not fight
    MOX::combat_turn = 10;
    const s_tech_weapon_data laser = TECHDATA::weapons[WEAPON_LASER_CANNON];
    s_tech_weapon_data& arm = TECHDATA::weapons[WEAPON_LASER_CANNON];
    arm.type = WEAPON_TYPE_BEAM;
    arm.min_damage = 4;
    arm.max_damage = 8;
    for (int16_t i = 1; i < 4; ++i) {
        s_combat_data& ship = ships[i];
        ship.owner = i == 1 ? 0 : 1;  // ours, and two bases of the enemy
        ship.ship_idx = i == 1 ? 0 : -1;
        ship.ftl_type = i == 1 ? 1 : 0;
        ship.x = static_cast<decltype(ship.x)>(10 * i);
        ship.y = 30;
        ship.tac_val_attack = 100;
        ship.structure_max = 100;
        ship.stasis_source_idx = COMBAT_SHIP_NONE;
        ship.black_hole_source_idx = COMBAT_SHIP_NONE;
        ship.special_cooldown = COMBAT_SHIP_NONE;
        ship.weapons[0].weapon_id = WEAPON_LASER_CANNON;
        ship.weapons[0].count = 4;
        ship.weapons[0].arc = 15;
        ship.weapons[0].ammo = -1;
        ship.weapons[0].active = 1;
    }
    tacbattle::ai_siege = false;
    DOCTEST_CHECK_FALSE(battle_plan::Besieges(0));
    tacbattle::ai_siege = true;
    DOCTEST_CHECK(battle_plan::Besieges(0));
    DOCTEST_CHECK_FALSE(battle_plan::Besieges(1));  // the defender waits by right
    DOCTEST_CHECK_FALSE(battle_plan::Siege_Is_Hopeless(0));

    // A disarmed base our marines once tried to take is still a target; the original leaves it alone (its search starts at -5000).
    ships[2].weapons[0].count = 0;
    CMBTFIR2::Set_Capturing_Flag(2);
    DOCTEST_CHECK(CMBTAI::Target_Ship_Value(1, 2, 0) > -5000);
    tacbattle::ai_siege = false;
    DOCTEST_CHECK(CMBTAI::Target_Ship_Value(1, 2, 0) <= -5000);
    tacbattle::ai_siege = true;
    ships[2].combat_status_flags = 0;
    ships[2].weapons[0].count = 4;

    // The log of the decisions: nothing while it is off, then the target and why a weapon was silent.
    test::s_saved_value<int32_t> journal{battle_log::level};
    battle_log::level = battle_log::NOTHING;
    { battle_log::s_turn silent(1); }
    DOCTEST_CHECK(battle_log::Kept().empty());
    battle_log::level = battle_log::STUCK;
    ships[1].weapons[0].shots_left = 4;
    ships[1].weapons[1] = ships[1].weapons[0];
    ships[1].weapons[1].ammo = 0;
    {
        battle_log::s_turn turn_of(1);
        turn_of.Aims(3, 2);
        ships[1].weapons[0].shots_left = 0;
        ships[2].structure_damage = 20;
    }
    battle_log::Side(0, {10, 4, 80, 2, 100, true}, true, true);
    DOCTEST_REQUIRE(battle_log::Kept().size() == 2);
    const std::string said = battle_log::Kept()[0];
    DOCTEST_CHECK_MESSAGE(said.find("ship 1") != std::string::npos, said);
    DOCTEST_CHECK_MESSAGE(said.find("goes for 2 () instead of 3 ()") != std::string::npos, said);
    DOCTEST_CHECK_MESSAGE(said.find("x4: fired 4") != std::string::npos, said);
    DOCTEST_CHECK_MESSAGE(said.find("x4: empty") != std::string::npos, said);
    DOCTEST_CHECK_MESSAGE(said.find("hits of 2 () 100 to 80") != std::string::npos, said);
    DOCTEST_CHECK(battle_log::Kept()[1].find("leaves, nothing can be brought down; deals 4 of 100, takes 2 of 80") != std::string::npos);
    battle_log::Battle_Over(false);
    DOCTEST_CHECK(battle_log::Kept().empty());
    battle_log::level = battle_log::NOTHING;
    ships[1].weapons[1] = {};
    ships[1].weapons[0].shots_left = 4;
    ships[2].structure_damage = 0;

    // The shield of one base lets nothing through: the other one.
    DOCTEST_CHECK(battle_plan::Siege_Target(1, 2) == 2);
    TECHDATA::shields[1].shield_class = 50;
    ships[2].shield_type = 1;
    ships[2].shield_current_hits = 10;
    DOCTEST_CHECK(battle_plan::Siege_Target(1, 2) == 3);
    DOCTEST_CHECK_FALSE(battle_plan::Siege_Is_Hopeless(0));
    // Both of them: leave, unless something is still flying at them.
    ships[3].shield_type = 1;
    ships[3].shield_current_hits = 10;
    DOCTEST_CHECK(battle_plan::Siege_Target(1, 2) == 2);
    DOCTEST_CHECK(battle_plan::Siege_Is_Hopeless(0));
    missiles[0].type = 1;
    missiles[0].owner = 0;
    DOCTEST_CHECK_FALSE(battle_plan::Siege_Is_Hopeless(0));
    missiles[0].owner = 1;
    DOCTEST_CHECK(battle_plan::Siege_Is_Hopeless(0));
    // An empty launcher does nothing either; the time counts too.
    ships[3].shield_type = 0;
    DOCTEST_CHECK_FALSE(battle_plan::Siege_Is_Hopeless(0));
    ships[1].weapons[0].ammo = 0;
    DOCTEST_CHECK(battle_plan::Siege_Is_Hopeless(0));
    ships[1].weapons[0].ammo = -1;
    ships[3].structure_max = 5000;
    DOCTEST_CHECK(battle_plan::Siege_Is_Hopeless(0));
    // An arm that wrecks what is inside kills nothing without engines.
    ships[3].structure_max = 100;
    arm.natural_mods = static_cast<decltype(arm.natural_mods)>(arm.natural_mods | WEAPON_NATURAL_FLAG_IGNORES_ARMOR_STRUCTURE);
    DOCTEST_CHECK(battle_plan::Siege_Is_Hopeless(0));
    // An enemy that can move may come: no siege, nothing of the rule applies.
    ships[3].ship_idx = 1;
    ships[3].ftl_type = 1;
    ships[3].drive_max_hits = 10;
    ships[3].drive_current_hits = 10;
    ships[3].combat_speed_base = 8;
    DOCTEST_CHECK_FALSE(battle_plan::Besieges(0));
    DOCTEST_CHECK_FALSE(battle_plan::Siege_Is_Hopeless(0));

    // Two fleets (combat ai_wear_down): fire the shield and the repairs make good is wasted, so the side turns to the one it can bring down.
    test::s_saved_value<bool> wear{tacbattle::ai_wear_down};
    arm.natural_mods = laser.natural_mods;
    tacbattle::ai_wear_down = false;
    battle_plan::Battle_Starts();
    const auto goes_for = [](int16_t ship, int16_t now, int16_t target, bool together) {
        const battle_plan::s_wear wear = battle_plan::Wear(ship, now);
        return wear.target == target && wear.together == together;
    };
    DOCTEST_CHECK(goes_for(1, 2, 2, false));  // its shield lets nothing through
    tacbattle::ai_wear_down = true;
    DOCTEST_CHECK(battle_plan::Weakest(0).target == 3);
    DOCTEST_CHECK(goes_for(1, 2, 3, true));
    DOCTEST_CHECK(goes_for(1, 3, 3, false));  // it falls anyway
    battle_plan::Fired(1, 2);                 // it goes there and fires past it: every weapon picks its target by itself
    DOCTEST_CHECK(goes_for(1, 3, 3, true));
    DOCTEST_CHECK(goes_for(1, 0, 0, false));  // the planet is no ship
    // The side keeps to its choice, and the weapons fire at it.
    DOCTEST_CHECK(battle_plan::Fires_At(1) == -1);
    battle_plan::Aimed(1, battle_plan::Wear(1, 3));
    DOCTEST_CHECK(battle_plan::Fires_At(1) == 3);
    battle_plan::Fired(1, 3);
    DOCTEST_CHECK(goes_for(1, 2, 3, true));
    // To the original an enemy without arms is worth less than nothing, and nobody finishes it off: the common target is fired at all the same.
    ships[3].weapons[0] = {};
    ships[1].weapons[0].shots_left = ships[1].weapons[0].count;
    ships[1].weapons[0].active = 1;
    DOCTEST_CHECK(CMBTAI::Target_Ship_Value(1, 3, 1) < 0);
    int32_t worth = 0;
    DOCTEST_CHECK(CMBTAI::Get_Current_Ship_Target(1, -1, &worth) == 3);
    DOCTEST_CHECK(worth > 0);
    // The figures are in hundredths, not a point for every arm.
    DOCTEST_CHECK(battle_plan::Weakest(0).net == battle_plan::Breaks(1, 3) - 100 * (battle_plan::Shield_Returns(3) + battle_plan::Repairs(3)));
    // The shield on this side stands before the hits: what does not fall in time is let go.
    for (auto& arc : ships[3].shield_arc_current) arc = 30000;
    DOCTEST_CHECK(goes_for(1, 3, 3, false));
    for (auto& arc : ships[3].shield_arc_current) arc = 0;
    battle_plan::Battle_Starts();
    DOCTEST_CHECK(battle_plan::Repairs(3) == 0);
    state.players[1].traits[TRAIT_CYBERNETIC] = 1;
    DOCTEST_CHECK(battle_plan::Repairs(3) >= COMBINIT::repair_rate.cyber);  // that many percent of a hull of 100 and its armor
    state.players[1].traits[TRAIT_CYBERNETIC] = 0;
    TECHDATA::shields[1].shield_class = 0;
    ships[2].structure_max = 9000;
    ships[3].shield_type = 1;
    ships[3].shield_arc_max = 9000;
    DOCTEST_CHECK(battle_plan::Weakest(0).target == 2);  // slowly, but it loses something
    DOCTEST_CHECK(goes_for(1, 3, 3, false));  // nobody can be brought down in time: as the original has it
    // The attacker goes near when only that is enough; the defender, for whom the time works, does not.
    ships[3].x = 70;
    bool nearer = false;
    for (int32_t arc = 0; arc < 400 && !nearer; ++arc) {
        ships[3].shield_arc_max = static_cast<decltype(ships[3].shield_arc_max)>(arc);
        battle_plan::Battle_Starts();
        battle_plan::Aimed(1, {3, true});
        nearer = battle_plan::Wear_Place(1, 3, 2) < 2 && battle_plan::Weakest(0).target == 3;
    }
    DOCTEST_CHECK(nearer);
    // An enemy that keeps moving and is no slower is not caught: only the fire from here counts, and that does not hurt it.
    DOCTEST_CHECK(battle_plan::Wear_Place(1, 2, 2) == 2);  // not the common target
    MOX::combat_turn = 11;
    DOCTEST_CHECK(battle_plan::Weakest(0).target == 3);  // it stood still
    ships[3].x = 71;
    DOCTEST_CHECK(battle_plan::Weakest(0).target == 2);
    ships[3].x = 70;
    MOX::combat_turn = 10;
    battle_plan::Aimed(3, {1, true});
    DOCTEST_CHECK(battle_plan::Fires_At(3) == 1);
    DOCTEST_CHECK(battle_plan::Wear_Place(3, 1, 2) == 2);
    {
        // ... unless nothing can happen to it there: the attacker's arms wear down nobody even at point blank (formula 9).
        const std::vector<s_combat_data> before = ships;
        ships[3].weapons[0] = ships[1].weapons[0];
        DOCTEST_CHECK_FALSE(battle_plan::Nothing_To_Fear(3));
        DOCTEST_CHECK(battle_plan::Wear_Place(3, 1, 2) == 2);
        for (int16_t i = 1; i < MOX::combat_total_ship_count; ++i) {
            if (ships[i].owner == 0) std::fill(std::begin(ships[i].weapons), std::end(ships[i].weapons), s_combat_weapon_slot{});
        }
        DOCTEST_CHECK(battle_plan::Nothing_To_Fear(3));
        DOCTEST_CHECK_FALSE(battle_plan::Nothing_To_Fear(1));
        DOCTEST_CHECK(battle_plan::Breaks_Here_And_Near(3, 1).second >= battle_plan::Breaks_Here_And_Near(3, 1).first);
        DOCTEST_CHECK(battle_plan::Wear_Place(3, 1, 2) < 2);
        DOCTEST_CHECK(battle_plan::Plan(3).safe_near);
        DOCTEST_CHECK_FALSE(battle_plan::Plan(1).safe_near);  // the attacker has the time against it, that is another reason
        DOCTEST_CHECK(battle_plan::Wear_Place(3, 1, 3) == 3);  // it draws back for a reason of its own
        tacbattle::ai_wear_down = false;
        DOCTEST_CHECK(battle_plan::Wear_Place(3, 1, 2) == 2);
        tacbattle::ai_wear_down = true;
        std::copy(before.begin(), before.end(), ships.begin());
    }
    // An attack in vain is known by the course of the battle: rounds of fire that cost the enemies nothing. Only with a human in it anybody leaves.
    test::s_saved_value<uint8_t> clock{COMBAT1::max_combat_turns};
    test::s_saved_value<std::remove_cvref_t<decltype(MOX::combat_defender_player)>> defender{MOX::combat_defender_player};
    MOX::combat_defender_player = 1;
    COMBAT1::max_combat_turns = 50;
    const auto fight = [&](int16_t rounds, int32_t loss) {  // every round of them costs the enemy so much
        battle_plan::Battle_Starts();
        ships[2].structure_max = 100;
        ships[2].structure_damage = 0;
        for (MOX::combat_turn = 0; MOX::combat_turn < rounds; ++MOX::combat_turn) {
            battle_plan::Aimed(3, {1, false});
            ships[2].structure_damage = static_cast<decltype(ships[2].structure_damage)>(ships[2].structure_damage + loss);
        }
        return battle_plan::In_Vain(0);
    };
    DOCTEST_CHECK_FALSE(fight(1, 0));   // too early to tell
    DOCTEST_CHECK(fight(25, 0));
    DOCTEST_CHECK_FALSE(fight(25, 3));  // three a round: 75 in the 25 rounds left are enough for what is left of it
    DOCTEST_CHECK(fight(25, 0));
    DOCTEST_CHECK_FALSE(battle_plan::In_Vain(1));  // the defender has the time on its side
    const auto objective = state.players[0].objectives;
    const auto other_objective = state.players[1].objectives;
    state.players[0].objectives = state.players[1].objectives = 0;
    DOCTEST_CHECK_FALSE(battle_plan::Leaves_In_Vain(0));
    state.players[1].objectives = PLAYER_OBJECTIVE_HUMAN;
    DOCTEST_CHECK(battle_plan::Leaves_In_Vain(0));
    ships[3].unit_status = 5;  // an enemy falls: the count begins again
    DOCTEST_CHECK_FALSE(battle_plan::In_Vain(0));
    ships[3].unit_status = 0;
    DOCTEST_CHECK(battle_plan::Leaves_In_Vain(0));
    {
        // Whether the side may leave: the battle's flag speaks of the computer's colonies. The human is told by their own.
        test::s_saved_value<int16_t> flag{MOX::ai_retreat_flag};
        test::s_saved_value<int16_t> colonies{MOX::NUM_COLONIES};
        MOX::NUM_COLONIES = 2;
        MOX::colony[0].owner = 0;
        MOX::colony[1].owner = 1;
        MOX::cmbt_colony_id = 1;
        state.players[0].objectives = PLAYER_OBJECTIVE_HUMAN;
        state.players[1].objectives = 0;
        MOX::ai_retreat_flag = 0;  // the computer defends its last colony
        DOCTEST_CHECK(CMBTAI::May_Leave(0));
        DOCTEST_CHECK_FALSE(CMBTAI::May_Leave(1));
        DOCTEST_CHECK(CMBTAI::Side_Would_Leave(0));
        DOCTEST_CHECK(battle_plan::Plan(1).order == battle_plan::e_order::LEAVE_VAIN);
        // The chance knows whether the attacker's fire wears down anybody: with laser it does, without arms it does not.
        DOCTEST_CHECK(battle_plan::Weakest(0).net > 0);
        DOCTEST_CHECK_FALSE(battle_plan::Plan(1).balance.in_vain);
        {
            const std::vector<s_combat_data> before = ships;
            for (int16_t i = 1; i < MOX::combat_total_ship_count; ++i) {
                if (ships[i].owner == 0) std::fill(std::begin(ships[i].weapons), std::end(ships[i].weapons), s_combat_weapon_slot{});
            }
            DOCTEST_CHECK(battle_plan::Plan(1).balance.in_vain);
            DOCTEST_CHECK(battle_plan::Plan(1).vain_seen);
            ships[3].special_status_flag = 4;  // a cloaked enemy: shields need not be the reason
            DOCTEST_CHECK_FALSE(battle_plan::Plan(1).vain_seen);
            std::copy(before.begin(), before.end(), ships.begin());
        }
        // Rounds in which a human held the fire are no rounds of fire: they say nothing.
        const auto rounds = [&](int every) {
            battle_plan::Battle_Starts();
            for (MOX::combat_turn = 0; MOX::combat_turn < 25; ++MOX::combat_turn) {
                if (every > 0 && MOX::combat_turn % every == 0) battle_plan::Shoots(1);
                battle_plan::Shoots(3);  // the enemy's shots are not theirs
                battle_plan::Aimed(3, {1, false});
            }
            return battle_plan::In_Vain(0);
        };
        DOCTEST_CHECK_FALSE(rounds(0));
        DOCTEST_CHECK_FALSE(rounds(12));  // three rounds of fire: too few to tell
        DOCTEST_CHECK(rounds(1));
        state.players[0].objectives = 0;  // a computer in the same place asks the flag, as ever
        DOCTEST_CHECK(rounds(0));         // and it does fire when it can
        DOCTEST_CHECK_FALSE(CMBTAI::May_Leave(0));
        MOX::ai_retreat_flag = 1;
        DOCTEST_CHECK(CMBTAI::May_Leave(0));
        state.players[1].objectives = PLAYER_OBJECTIVE_HUMAN;  // the human defends the last colony: there is nowhere to go
        DOCTEST_CHECK_FALSE(CMBTAI::May_Leave(1));
        MOX::cmbt_colony_id = -1;
        DOCTEST_CHECK(CMBTAI::May_Leave(1));
        state.players[0].objectives = PLAYER_OBJECTIVE_HUMAN;
        MOX::combat_defender_player = 10;  // a monster: the engine never leaves it
        DOCTEST_CHECK_FALSE(CMBTAI::May_Leave(0));
        MOX::combat_defender_player = 1;
        state.players[0].objectives = 0;
    }
    tacbattle::ai_wear_down = false;
    DOCTEST_CHECK_FALSE(battle_plan::Leaves_In_Vain(0));
    state.players[0].objectives = objective;
    state.players[1].objectives = other_objective;
    MOX::combat_turn = 10;
    DOCTEST_CHECK(battle_plan::Fires_At(1) == -1);
    DOCTEST_CHECK(battle_plan::Wear_Place(1, 3, 2) == 2);
    battle_plan::Battle_Starts();
    arm = laser;
    MOX::combat_attacker_player = attacker;
    MOX::combat_total_ship_count = count;
    MOX::cmbt_colony_id = colony;
    MOX::combat_turn = turn;
}

DOCTEST_TEST_CASE("a battle: the mentat words the engine's plan for the ship that waits, and nothing else") {
    test::s_game_state state;
    test::Load_Base_Texts();
    using battle_plan::e_order;
    const auto keys = [](const battle_plan::s_plan& plan) {
        std::string all;
        for (const mentat::s_text& line : mentat::Battle_Lines(plan)) {
            all += line.key.substr(std::string("mentat.battle.").size()) + " ";
            const std::string words = mentat::Utf8(line);
            DOCTEST_CHECK_MESSAGE(words.find_first_of("{}") == std::string::npos, words);
        }
        return all;
    };
    battle_plan::s_plan plan;
    DOCTEST_CHECK(keys(plan).empty());  // nobody waits for an order

    plan.order = e_order::FIGHT;
    plan.ship = "Lion";
    plan.balance = {3, 40, 200, 20, 100};  // we take 40 of his 100 in a round, he 20 of our 200
    plan.target = 2;
    plan.target_name = "Shark";
    plan.squares = 12;
    plan.hits = 60;
    plan.place = battle_plan::CLOSE;
    plan.nearer = true;
    plan.can_shoot = true;
    plan.here = {5, 10};
    plan.there = {30, 18};
    plan.close = {30, 18};
    DOCTEST_CHECK(keys(plan) == "chance target near_close ");
    plan.safe_near = true;
    DOCTEST_CHECK(keys(plan) == "chance target near_close_safe ");
    plan.safe_near = false;
    const std::vector<mentat::s_text> lines = mentat::Battle_Lines(plan);
    DOCTEST_CHECK(mentat::Utf8(lines[0]).find("you take 40 % of the enemy's strength, the enemy takes 10 % of yours") != std::string::npos);
    DOCTEST_CHECK(mentat::Utf8(lines[1]).find("Shark, 12 squares away") != std::string::npos);
    DOCTEST_CHECK(mentat::Utf8(lines[2]).find("about 30 instead of 5") != std::string::npos);
    plan.wears = 7;  // the side turns to it together: what a round takes beyond what comes back
    DOCTEST_CHECK(keys(plan) == "chance target_wear near_close ");
    DOCTEST_CHECK(mentat::Utf8(mentat::Battle_Lines(plan)[1]).find("about 7 more than its shield and repairs give back, and it holds 60") != std::string::npos);
    plan.wears = 0;
    plan.hits = 25;  // the volley from there is enough
    DOCTEST_CHECK(keys(plan) == "chance target_finish near_close ");
    plan.place = battle_plan::MIDDLE;
    plan.there = {5, 10};  // rockets: the same from everywhere
    DOCTEST_CHECK(keys(plan) == "chance target near_middle_plain ");
    plan.place = battle_plan::HERE;
    plan.nearer = false;
    DOCTEST_CHECK(keys(plan) == "chance target stay ");
    plan.close = {5, 10};
    DOCTEST_CHECK(keys(plan) == "chance target stay_plain ");
    plan.target = 0;  // a planet does not come nearer: the arms reach it from here, or there is nothing to say
    DOCTEST_CHECK(keys(plan) == "chance target_planet stay_planet ");
    plan.here.own = 0;
    DOCTEST_CHECK(keys(plan) == "chance target_planet ");
    plan.here.own = 5;
    plan.target = 2;

    // The shots are fired: nothing more to do.
    plan.can_shoot = false;
    DOCTEST_CHECK(keys(plan) == "chance done ");

    plan.order = e_order::LEAVE;
    DOCTEST_CHECK(keys(plan) == "leave ");
    plan.order = e_order::LEAVE_SIEGE;
    DOCTEST_CHECK(keys(plan) == "leave_siege ");
    plan.order = e_order::LEAVE_VAIN;
    DOCTEST_CHECK(keys(plan) == "leave_vain ");
    plan.order = e_order::LEAVE_EMPTY;
    DOCTEST_CHECK(keys(plan) == "chance leave_empty ");
    plan.order = e_order::LEAVE_DAMAGED;
    DOCTEST_CHECK(keys(plan) == "chance leave_damaged ");

    // The time: near the end it is said who gains by it.
    plan.order = e_order::FIGHT;
    plan.rounds_left = 21;
    DOCTEST_CHECK(keys(plan) == "chance done ");
    plan.rounds_left = 20;
    DOCTEST_CHECK(keys(plan) == "chance clock_defence done ");
    plan.balance.attacks = true;
    plan.rounds_left = 1;
    DOCTEST_CHECK(keys(plan) == "chance clock done ");

    // The attacker's fire wears down nobody: that is said to both, next to the chance it lowers.
    plan.vain_seen = true;
    DOCTEST_CHECK(keys(plan) == "chance vain clock done ");
    plan.balance.attacks = false;
    DOCTEST_CHECK(keys(plan) == "chance vain_defence clock_defence done ");
    plan.order = e_order::LEAVE;
    DOCTEST_CHECK(keys(plan) == "leave ");

    // The chance: with equal sides the time is for the defender, and the two chances make a whole.
    using battle_plan::Win_Chance;
    DOCTEST_CHECK(Win_Chance({0, 30, 100, 30, 100, true}) == 43);
    DOCTEST_CHECK(Win_Chance({0, 30, 100, 30, 100, false}) == 57);
    DOCTEST_CHECK(Win_Chance({0, 600, 2000, 300, 1000, true}) == 91);  // twice as many equal ships
    DOCTEST_CHECK(Win_Chance({0, 300, 1000, 600, 2000, false}) == 9);
    DOCTEST_CHECK(Win_Chance({0, 60, 100, 30, 100, true}) > 43);
    DOCTEST_CHECK(Win_Chance({0, 30, 50, 30, 100, true}) < 43);
    // The same ships after 30 rounds without a decision: the attacker's time runs out.
    DOCTEST_CHECK(Win_Chance({30, 600, 2000, 300, 1000, true}) == 20);
    DOCTEST_CHECK(Win_Chance({30, 300, 1000, 600, 2000, false}) == 80);
    DOCTEST_CHECK(Win_Chance({0, 30, 100, 30, 100, true, true}) == 10);  // equal ships behind shields nobody breaks
    DOCTEST_CHECK(Win_Chance({0, 30, 100, 30, 100, false, true}) == 90);
    DOCTEST_CHECK(Win_Chance({1, 30, 100, 30, 0}) == 100);
    DOCTEST_CHECK(Win_Chance({1, 0, 0, 30, 100}) == 0);
}

DOCTEST_TEST_CASE("the odds against monsters go by their strength: the game gives them no cost") {
    const tacbattle::s_fleet scout{1, 30}, monster{1, 0};
    DOCTEST_CHECK(war_odds::Battle_Percent(scout, monster, true, false) > 90);  // what a cost of nothing promised
    DOCTEST_CHECK(war_odds::Priced(monster, 4000, scout, 100).cost == 1200);
    DOCTEST_CHECK(war_odds::Battle_Percent(scout, war_odds::Priced(monster, 4000, scout, 100), true, false) < 10);
    DOCTEST_CHECK(war_odds::Battle_Percent(scout, war_odds::Priced(monster, 100, scout, 100), true, false) == war_odds::Battle_Percent(scout, scout, true, false));
    DOCTEST_CHECK(war_odds::Priced({2, 300}, 0, scout, 0).cost == 300);  // an empire's fleet has its own cost
}

// ---- the journal of the game (game_journal.h) ----
namespace {
    // A folder of its own for the journal's files, removed at the end.
    struct s_journal_scope {
        std::filesystem::path dir;
        std::string at;
        test::s_saved_value<uint8_t> mode{game_journal::mode};
        test::s_saved_value<char*> folder{game_journal::folder};
        test::s_saved_value<int32_t> date{MOX::stardate};
        explicit s_journal_scope(uint8_t what) {
            static int32_t number = 0;
            dir = std::filesystem::temp_directory_path() / ("orion2re-journal-" + std::to_string(std::random_device{}()) + "-" + std::to_string(++number));
            at = dir.string();
            game_journal::Clear();
            game_journal::mode = what;
            game_journal::folder = at.data();
            game_journal::Set_Star_Names({"Sol", "Vega"});
        }
        ~s_journal_scope() {
            game_journal::Clear();
            std::error_code ignored;
            std::filesystem::remove_all(dir, ignored);
        }
        std::vector<std::string> Names() const {
            std::vector<std::string> names;
            std::error_code ignored;
            for (const auto& entry : std::filesystem::directory_iterator(dir, ignored)) names.push_back(entry.path().filename().string());
            std::sort(names.begin(), names.end());
            return names;
        }
        std::string Read(const std::string& name) const {
            std::ifstream file(dir / name, std::ios::binary);
            return {std::istreambuf_iterator<char>(file), {}};
        }
    };

    bool Valid_Utf8_(const std::string& text) {
        for (size_t i = 0; i < text.size();) {
            const unsigned char c = static_cast<unsigned char>(text[i]);
            const size_t more = c < 0x80 ? 0 : (c >> 5) == 6 ? 1 : (c >> 4) == 14 ? 2 : (c >> 3) == 30 ? 3 : 9;
            if (more == 9 || i + more >= text.size() + (more == 0 ? 1 : 0)) return false;
            for (size_t k = 1; k <= more; ++k) {
                if ((static_cast<unsigned char>(text[i + k]) & 0xC0) != 0x80) return false;
            }
            i += more + 1;
        }
        return true;
    }

    // Every line is of a kind the head explains: a remark, a turn, a return to an earlier one, or a record of three or four columns.
    void Known_Lines_(const std::string& text) {
        DOCTEST_CHECK(Valid_Utf8_(text));
        std::istringstream lines(text);
        for (std::string line; std::getline(lines, line);) {
            if (line.empty() || line.starts_with("# ") || (line.starts_with("=== ") && line.ends_with(" ===")) || (line.starts_with("--- ") && line.ends_with(" ---"))) continue;
            const auto bars = std::count(line.begin(), line.end(), '|');
            DOCTEST_CHECK_MESSAGE((bars == 2 || bars == 3), line);
        }
        DOCTEST_CHECK_MESSAGE(text.find("journal.") == std::string::npos, text);  // a key without its text
        DOCTEST_CHECK_MESSAGE(text.find('{') == std::string::npos, text);         // a value that was not filled in
    }

    std::vector<char> Bytes_Of_(const test::s_game_state& state) {
        std::vector<char> bytes;
        const auto add = [&](const void* at, size_t size) { bytes.insert(bytes.end(), static_cast<const char*>(at), static_cast<const char*>(at) + size); };
        add(MOX::player, sizeof(s_player) * MAX_PLAYERS);
        add(MOX::star, sizeof(s_star_data) * static_cast<size_t>(MOX::NUM_STARS));
        add(MOX::colony, sizeof(s_colony) * static_cast<size_t>(MOX::NUM_COLONIES));
        add(MOX::ship, sizeof(s_ship_data) * static_cast<size_t>(MOX::NUM_SHIPS));
        (void)state;
        return bytes;
    }
} // namespace

DOCTEST_TEST_CASE("the journal of the game: what the engine would do, what the player did, and where they differ") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    s_journal_scope journal(game_journal::YOU);
    s_colony& sol = state.colonies[0];
    s_player& me = state.players[0];
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_NONE;
    Building_(&state, BUILDING_SPACEPORT, 80, "Spaceport", true);
    Field_(&state, 40, "Astro Engineering", 80, 141, "Spaceports");
    const std::vector<char> before = Bytes_Of_(state);
    game_journal::Turn_Starts(0);
    game_journal::Turn_Starts(0);  // the report is shown more than once: written once
    DOCTEST_CHECK(Bytes_Of_(state) == before);
    DOCTEST_REQUIRE(journal.Names() == std::vector<std::string>{"alkari-001-you.txt"});
    std::string text = journal.Read("alkari-001-you.txt");
    DOCTEST_CHECK_MESSAGE(text.find("=== Turn 100 (3510.0): colonies 1, outposts 0,") != std::string::npos, text);
    DOCTEST_CHECK(text.find("=== Turn 100") == text.rfind("=== Turn 100"));
    DOCTEST_CHECK_MESSAGE(text.find("\nengine | ") != std::string::npos, text);
    DOCTEST_CHECK(text.find("\nyou | ") == std::string::npos);

    sol.producing[0] = COLONY_PRODUCTION_TRADE_GOODS;
    sol.bought_outright = 1;
    me.tax_rate = 30;
    me.spies[1] = (1 << 6) | 3;
    me.treaty[1] = 4;
    me.trade_treaty[3] = 1;
    game_journal::Act({0, std::string("actions.diplomacy.") + orders::DIP_NAMES[orders::DIP_RIVAL] + ".name", 3, -1, {}});
    game_journal::Act({1, "journal.act.peace", 3, -1, {}});  // a rival's: not in this file
    game_journal::Answer({0, "Title", "A long tale", "Take it"});
    game_journal::Turn_Ends(0);
    text = journal.Read("alkari-001-you.txt");
    Known_Lines_(text);
    for (const char* const part : {"you | building | Sol I: ", "ordered (was: nothing)", "you | purchases | Sol I: bought outright: ", "you | taxes | tax 30% (was: 0%)",
             "you | spies | Bbbb: agents 3, mission: sabotage (was: agents 0, mission: theft of technology)", "you | diplomacy | Bbbb: war (was: peace)",
             "you | diplomacy | Dddd: trade treaty (was: no trade treaty)", "you | diplomacy | Dddd: ", "you | choice | Title: Take it | A long tale",
             "OTHERWISE | taxes | the engine would take a tax of 0%; you take 30%", "OTHERWISE | diplomacy | Bbbb: the engine would not declare war", "OTHERWISE | purchases | Sol I: the engine would not buy the project outright"}) {
        DOCTEST_CHECK_MESSAGE(text.find(part) != std::string::npos, part << "\n" << text);
    }
    DOCTEST_CHECK_MESSAGE(text.find("Propose peace") == std::string::npos, text);

    // The next turn: a battle, and the engine's words that stand are not repeated.
    const size_t size = text.size();
    MOX::stardate = 35101;
    game_journal::Battle({.stardate = 35100, .star = 0, .colony = 0, .side = {1, 0}, .ships = {5, 2}, .left = {0, 2}, .retreated = {1, 0}, .cost = {500, 300}, .rounds = 9});
    game_journal::Turn_Starts(0);
    text = journal.Read("alkari-001-you.txt").substr(size);
    Known_Lines_(text);
    DOCTEST_CHECK_MESSAGE(text.find("game | battle | Sol I: the defender held. Bbbb (ships 5, left 0, retreated 1) against Own race (ships 2, left 2); rounds: 9 | the attacker's chance") !=
                              std::string::npos, text);
    // The rate stands on the turn's line; the engine says again that it would end the tax, how the player decided is told already.
    DOCTEST_CHECK_MESSAGE(text.find("a turn, tax 30%)") != std::string::npos, text);
    DOCTEST_CHECK_MESSAGE(text.find("engine | taxes | ") != std::string::npos, text);
    game_journal::Turn_Ends(0);
    DOCTEST_CHECK(journal.Read("alkari-001-you.txt").size() == size + text.size());  // nothing was changed
    // An empty treasury: what it took is told with the next turn, once.
    {
        const size_t told = journal.Read("alkari-001-you.txt").size();
        game_journal::Broke({.player = 0, .stardate = 35101, .ships = 2, .ship_cost = 120, .buildings = 1, .build_cost = 60});
        game_journal::Broke({.player = 1, .stardate = 35101, .ships = 1, .ship_cost = 40});  // a rival's: not in this file
        MOX::stardate = 35102;
        me.bc = 0;
        game_journal::Turn_Starts(0);
        const std::string after = journal.Read("alkari-001-you.txt").substr(told);
        Known_Lines_(after);
        DOCTEST_CHECK_MESSAGE(after.find("game | taxes | the treasury is empty: scrapped ships 2 (worth 120), buildings 1 (worth 60)") != std::string::npos, after);
        DOCTEST_CHECK_MESSAGE(after.find("(worth 40)") == std::string::npos, after);
        game_journal::Turn_Ends(0);
    }
    game_journal::Game_Ends(0);
    text = journal.Read("alkari-001-you.txt").substr(size);
    Known_Lines_(text);
    DOCTEST_CHECK_MESSAGE(text.find("game | the end | you won the game") != std::string::npos, text);
    DOCTEST_CHECK_MESSAGE(text.find("how often you decided otherwise than the engine: ") != std::string::npos, text);
}

DOCTEST_TEST_CASE("the journal of the game holds nothing that was typed") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    s_journal_scope journal(game_journal::ALL);
    s_player& me = state.players[0];
    me.race = 200;  // a race of the player's own
    strcpy(me.name, "SECRETRULER");
    strcpy(me.race_name, "SECRETRACE");
    strcpy(state.stars[0].name, "SECRETSTAR");
    for (s_ship_design& design : me.ship_designs) strcpy(design.name, "SECRETSHIP");
    MOX::NUM_SHIPS = 2;
    Armed_Ship_(&state, 0, 0, 0, 100, 100);
    Armed_Ship_(&state, 1, 0, 0, 100, 100);
    strcpy(state.ships[0].d.name, "SECRETSHIP");
    strcpy(state.ships[1].d.name, "SECRETOLD");
    const std::vector<char> before = Bytes_Of_(state);
    {
        const game_journal::s_plain_names plain;
        DOCTEST_CHECK(std::string(me.race_name) == "Own race");
        DOCTEST_CHECK(std::string(state.stars[0].name) == "Star 0");
        DOCTEST_CHECK(std::string(state.ships[0].d.name) == "Design 1");
        DOCTEST_CHECK(std::string(state.ships[1].d.name) == "Old design");
        const game_journal::s_plain_names inner;  // the names are plain already
        DOCTEST_CHECK(std::string(state.players[1].race_name) == "Bbbb");
        DOCTEST_CHECK(plain.Clean("SECRETRULER of SECRETSTAR") == "Ruler of Star 0");
    }
    DOCTEST_CHECK(Bytes_Of_(state) == before);
    game_journal::Turn_Starts(0);
    state.colonies[0].producing[0] = COLONY_PRODUCTION_TRADE_GOODS;
    std::swap(me.ship_designs[0].cost, me.ship_designs[1].cost);
    me.ship_designs[0].size = 3;
    game_journal::Answer({0, "News for SECRETRULER", "The SECRETRACE of SECRETSTAR built a SECRETSHIP", "Yes, SECRETRULER"});
    game_journal::Battle({.stardate = 35100, .star = 0, .side = {0, 1}, .ships = {5, 2}, .left = {0, 2}, .cost = {500, 300}, .rounds = 9});
    game_journal::Turn_Ends(0);
    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "pacts: stardate 35100, player 1 proposes a pact to player 0 at star 0");
    game_journal::Rivals({{1, "queue", "colony 0 builds 1 Spaceport", "it is worth most"}});
    game_journal::Game_Ends(1);
    DOCTEST_REQUIRE(journal.Names() == std::vector<std::string>{"own-001-rivals.txt", "own-001-you.txt"});
    for (const std::string& name : journal.Names()) {
        const std::string text = journal.Read(name);
        Known_Lines_(text);
        DOCTEST_CHECK_MESSAGE(text.find("SECRET") == std::string::npos, text);
        DOCTEST_CHECK_MESSAGE(text.find(journal.at) == std::string::npos, text);
    }
    DOCTEST_CHECK(journal.Read("own-001-you.txt").find("The Own race of Star 0 built a Design 1") != std::string::npos);
}

DOCTEST_TEST_CASE("the journal of the game: the rivals' decisions come from the modules on the list alone") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    s_journal_scope journal(game_journal::ALL);
    game_journal::Turn_Starts(0);
    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "spy_ops: stardate 35100, player 1 sends a poisoner to player 2 (star 0): 2d10 = 12 (5+7) + 2 (spies) = 14 vs 11 - success (+3)");
    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "pacts: stardate 35100, players 1 and 3 sign a defence pact against player 2");
    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "pacts: stardate 35101, players 1 and 3 sign a defence pact against player 2");  // the same again
    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "war choice: stardate 35101, player 3: war on player 1, chance 61%%, against -1");
    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "savegame: stardate 35100, written to C:/Users/somebody/SAVE1.GAM");
    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "pacts of C:/Users/somebody: stardate 35100, x");
    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "loading C:/Users/somebody/data");
    MOX::stardate = 35101;
    game_journal::Rivals({{2, "queue", "colony 0 (Sol I) builds 7 Spaceport after nothing", "it is worth most"}, {2, "fleet", "3 warships from star 0 to star 0", ""}});
    const std::string text = journal.Read("alkari-001-rivals.txt");
    Known_Lines_(text);
    for (const char* const part : {"=== Turn 100 (3510.0) ===", "Bbbb | spies | sends a poisoner to Cccc (star 0 (Sol)) | 2d10 = 12 (5+7) + 2 (spies) = 14 vs 11 - success (+3)",
             "galaxy | diplomacy | Bbbb and Dddd sign a defence pact against Cccc", "=== Turn 101 (3510.1) ===", "Dddd | diplomacy | war on Bbbb, chance 61%",
             "Cccc | building | colony 0 (Sol I) builds 7 Spaceport after nothing | it is worth most", "Cccc | fleet | 3 warships from star 0 (Sol) to star 0 (Sol)\n"}) {
        DOCTEST_CHECK_MESSAGE(text.find(part) != std::string::npos, part << "\n" << text);
    }
    DOCTEST_CHECK(text.find("sign a defence pact") == text.rfind("sign a defence pact"));
    DOCTEST_CHECK_MESSAGE(text.find("somebody") == std::string::npos, text);
    DOCTEST_CHECK(journal.Read("alkari-001-you.txt").find("poisoner") == std::string::npos);  // no plans of theirs in the player's own file
    // Without the rivals' file nothing is heard.
    game_journal::mode = game_journal::YOU;
    DOCTEST_CHECK_FALSE(game_journal::Wants_Rivals());
}

DOCTEST_TEST_CASE("the journal of the game: its files go on after a load, and another game has its own") {
    s_scope scope;
    s_economy_scope tables;
    test::s_game_state state;
    Setup_(&state);
    s_journal_scope journal(game_journal::YOU);
    MOX::stardate = 35000;
    game_journal::Turn_Starts(0);
    game_journal::Turn_Ends(0);
    MOX::stardate = 35001;
    game_journal::Turn_Starts(0);
    ++game_journal::loads;  // a saved game of the turn before
    MOX::stardate = 35000;
    game_journal::Turn_Ends(0);  // of the turn that is no more: nothing to compare
    game_journal::Turn_Starts(0);
    std::string text = journal.Read("alkari-001-you.txt");
    Known_Lines_(text);
    DOCTEST_CHECK_MESSAGE(text.find("--- A saved game was loaded: turn 0 again") != std::string::npos, text);
    // The program is started anew, and the game of turn 1 loaded: the same file.
    char* const at = game_journal::folder;
    game_journal::Clear();
    game_journal::Set_Star_Names({"Sol", "Vega"});
    game_journal::folder = at;
    MOX::stardate = 35001;
    game_journal::Turn_Starts(0);
    DOCTEST_CHECK(journal.Names().size() == 1);
    // The same map from its first turn, and another map: files of their own.
    game_journal::Clear();
    MOX::stardate = 35000;
    game_journal::Turn_Starts(0);
    DOCTEST_CHECK(journal.Names() == std::vector<std::string>{"alkari-001-you.txt", "alkari-002-you.txt"});
    state.stars[0].x = 321;
    MOX::stardate = 35007;
    game_journal::Turn_Starts(0);
    DOCTEST_CHECK(journal.Names() == std::vector<std::string>{"alkari-001-you.txt", "alkari-002-you.txt", "alkari-003-you.txt"});
    // No journal of a network game, none of a computer, none when it is off.
    const std::string third = journal.Read("alkari-003-you.txt");
    MOX::stardate = 35008;
    MOX::game_type = 2;
    game_journal::Turn_Starts(0);
    MOX::game_type = 0;
    game_journal::Turn_Starts(1);
    game_journal::mode = game_journal::OFF;
    game_journal::Turn_Starts(0);
    DOCTEST_CHECK(journal.Read("alkari-003-you.txt") == third);
    DOCTEST_CHECK(journal.Names().size() == 3);
    // A folder that cannot be made (a file stands there): said once, the game goes on.
    game_journal::Clear();
    game_journal::mode = game_journal::YOU;
    std::string blocked = (journal.dir / "alkari-001-you.txt").string();
    game_journal::folder = blocked.data();
    game_journal::Turn_Starts(0);
    DOCTEST_CHECK(game_journal::Failed(MOX::stardate));
    mentat::s_summary summary;
    mentat::Build_Summary(0, mentat::DETAIL_BRIEF, &summary);
    DOCTEST_CHECK_MESSAGE(Has_Text_(All_Lines_(summary), "The journal of the game cannot be written"), All_Lines_(summary));
    DOCTEST_CHECK_FALSE(game_journal::Failed(MOX::stardate + 2));
}

}

DOCTEST_TEST_CASE("purchase worth: a unit of industry by what it brings forward, and the price of money") {
    using namespace purchase_worth;
    test::s_saved_value<int32_t> horizon{advisor::building_horizon};
    advisor::building_horizon = 77;
    const auto queue = [](double makes, double spent, std::vector<s_step> steps) {
        s_queue q{.colony = 0, .spent = spent, .makes = std::vector<double>(78, makes), .steps = std::move(steps)};
        Reckon(&q);
        return q;
    };
    // A colony with nothing better ahead: a unit is a unit, at 10, 5 and 2 BC.
    const s_queue ships = queue(10, 50, {{.cost = 100}});
    DOCTEST_CHECK(Now(ships, 0, 5) == doctest::Approx(0.1));
    DOCTEST_CHECK(Now(ships, 0, 20) == doctest::Approx(0.2));
    DOCTEST_CHECK(Now(ships, 0, 50) == doctest::Approx(0.5));
    DOCTEST_CHECK(Whole(ships, 0, 0) == doctest::Approx(100.0 / 400));
    DOCTEST_CHECK(Whole(ships, 0, 50) == doctest::Approx(0.5));
    // Two units a turn and a building that yields 240 beyond its cost: every unit brings it half a turn forward.
    const s_queue young = queue(2, 30, {{.cost = 60, .beyond = 240}});
    DOCTEST_CHECK(Now(young, 0, 0) == doctest::Approx((1 + 240 / (2 * 77.0)) / 10));
    DOCTEST_CHECK(Whole(young, 0, 30) == doctest::Approx((30 + 240 * (1 - std::exp(-15 / 77.0))) / 60));
    // The building behind the one in the yard counts too, less for the turns it is off.
    const s_queue behind = queue(2, 0, {{.cost = 60}, {.cost = 60, .beyond = 240}});
    DOCTEST_CHECK(behind.steps[0].ahead == doctest::Approx(240 * std::exp(-30 / 77.0)));
    DOCTEST_CHECK(Now(behind, 0, 0) < Now(young, 0, 0));
    DOCTEST_CHECK(Now(behind, 0, 0) > Now(ships, 0, 0));
    // A colony that will soon make more does not need the money so much.
    s_queue grows = behind;
    for (size_t i = 0; i < grows.makes.size(); ++i) grows.makes[i] = 2 + 0.5 * static_cast<double>(i);
    Reckon(&grows);
    DOCTEST_CHECK(grows.steps[0].industry > 2);
    DOCTEST_CHECK(Now(grows, 0, 0) < Now(behind, 0, 0));
    // The price of money: the least with plenty; with little, what keeps it for the better purchase (60 BC of 100, the ships cost 100).
    DOCTEST_CHECK(Price({ships, young}, 1000, 0, 0.5, 0.98) == 0.5);
    // More money than the works of the horizon can take: a BC is worth less and less, down to what it will be worth at the end.
    DOCTEST_CHECK(Price({ships}, 100000, 0, 0.1, 0.98) == 0.1);
    const double rich = Price({ships}, 1000, 0, 0.1, 0.98);
    DOCTEST_CHECK(rich < 0.5);
    DOCTEST_CHECK(rich > 0.1);
    DOCTEST_CHECK(rich < Price({ships}, 300, 0, 0.1, 0.98));
    const double dear = Price({ships, young}, 100, 0, 0.5, 0.98);
    DOCTEST_CHECK(dear > 0.5);
    DOCTEST_CHECK(dear <= Whole(young, 0, 30));
    // ... and also when that purchase can be paid only a few turns later.
    DOCTEST_CHECK(Price({queue(10, 80, {{.cost = 100}}), queue(2, 0, {{.cost = 60, .beyond = 2000}})}, 100, 20, 0.5, 0.98) > 0.5);
}

DOCTEST_TEST_CASE("purchase worth: the computer in the player's seat spends all but its reserve, and the mentat says why") {
    s_scope scope;
    s_recommend_scope tables;
    test::s_game_state state;
    Setup_(&state);
    Basics_(&state);
    test::s_saved_value<bool> on{advisor::enabled};
    test::s_saved_value<bool> rule{advisor::rules_purchase_worth};
    test::s_saved_value<bool> designs{advisor::rules_battle_lessons};  // needs the ships' names
    advisor::enabled = true;
    advisor::rules_battle_lessons = false;
    s_player& me = state.players[0];
    s_colony& sol = state.colonies[0];
    me.surplus_bc = 20;
    // An outpost ship, 60 of 100 made: 80 BC.
    Ship_(&state, 1, 0, 0, 100, 100);
    state.ships[1].status = 6;
    state.ships[1].d.ship_type = SHIP_TYPE_OUTPOST;
    state.ships[1].d.cost = 100;
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_NONE;
    sol.producing[0] = COLBLDG::Colony_Production_From_Ship_Index(1);
    sol.production_spent = 60;
    const int32_t keeps = purchase_worth::Keeps(0);
    DOCTEST_CHECK(keeps >= prudence::Reserve(0));
    // The original keeps three quarters: 80 BC take more than 320.
    me.bc = keeps + 80;
    advisor::rules_purchase_worth = false;
    DOCTEST_CHECK(Computed_().purchases.empty());
    advisor::rules_purchase_worth = true;
    mentat::s_computer_turn turn = Computed_();
    DOCTEST_REQUIRE(turn.purchases.size() == 1);
    DOCTEST_CHECK(turn.purchases[0].price == 80);
    DOCTEST_CHECK(turn.purchases[0].unit == 2);
    DOCTEST_CHECK(me.bc == keeps + 80);  // the player's own money is left alone
    std::vector<mentat::s_advice> advice;
    {
        mentat::s_read_only_scope read_only;
        mentat::s_advice_input in;
        DOCTEST_REQUIRE(mentat::Advice_Input(0, &in));
        mentat::Turn_Advice(0, in, &advice);
    }
    const auto line = std::find_if(advice.begin(), advice.end(), [](const mentat::s_advice& a) { return a.kind == mentat::ADVICE_ECON_BUY; });
    DOCTEST_REQUIRE(line != advice.end());
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(line->why), ("80 BC. You have " + std::to_string(keeps + 80) + " BC: " + std::to_string(keeps) + " BC stay in the treasury. More than half of it is done").c_str()));
    // One BC less, and the reserve comes first.
    me.bc = keeps + 79;
    DOCTEST_CHECK(Computed_().purchases.empty());
    // Two thirds of the work still to do: later it is cheaper. With more money than there are uses for it, why wait.
    sol.production_spent = 30;
    sol.production[ECON_INDUSTRY] = 8;
    sol.maintenance[ECON_INDUSTRY] = 0;
    me.surplus_bc = 0;
    me.bc = keeps + 200;
    purchase_worth::s_plan plan = purchase_worth::Plan(0, {});
    DOCTEST_CHECK(plan.buys.empty());
    DOCTEST_CHECK(plan.best.colony == 0);
    DOCTEST_CHECK(plan.price > 0.2);
    me.bc = 20000;
    plan = purchase_worth::Plan(0, {});
    DOCTEST_REQUIRE(plan.buys.size() == 1);
    DOCTEST_CHECK(plan.buys[0].unit == 5);
    DOCTEST_CHECK(plan.price < 0.2);
    // In a deficit a BC is kept for the tax it saves, unless the treasury outlasts it anyway.
    me.surplus_bc = -20;
    DOCTEST_CHECK(purchase_worth::Plan(0, {}).price < 0.2);
    me.bc = keeps + 400;
    DOCTEST_CHECK(purchase_worth::Plan(0, {}).price >= tax_worth::KEPT_IN_NEED);
}

DOCTEST_TEST_CASE("tax worth: what a BC in the treasury is worth, by the surprises of the next turn") {
    using tax_worth::Cushion;
    using tax_worth::Enough;
    DOCTEST_CHECK(Enough(100, 10) == doctest::Approx(40));
    DOCTEST_CHECK(Enough(100, -10) == doctest::Approx(40 + 5 * 10));  // ahead of five turns of the deficit
    DOCTEST_CHECK(Enough(5, 0) == doctest::Approx(8));                // no empire is too small for a surprise
    // Below zero every BC short costs three units of industry more, and the first of them sixty.
    DOCTEST_CHECK(Cushion(-10, 100, -10) - Cushion(-20, 100, -10) > 10 * tax_worth::SCRAPPED_PER_BC);
    DOCTEST_CHECK(Cushion(1, 100, -10) - Cushion(-1, 100, -10) > 0.9 * tax_worth::SCRAPPED);
    // With money for every surprise a BC saves a later tax in a deficit, or buys something, and in the end is worth nothing.
    DOCTEST_CHECK(Cushion(60, 100, -10) - Cushion(50, 100, -10) == doctest::Approx(10 * tax_worth::KEPT_IN_NEED));
    DOCTEST_CHECK(Cushion(60, 100, 10) == doctest::Approx(Cushion(50, 100, 10)));
    DOCTEST_CHECK(Cushion(500, 100, -10) == doctest::Approx(Cushion(90, 100, -10)));
}

DOCTEST_TEST_CASE("tax worth: the smallest rate that keeps the treasury, back to none when the money suffices, and the mentat's words for it") {
    s_scope scope;
    s_recommend_scope tables;
    test::s_game_state state;
    Setup_(&state);
    Basics_(&state);
    s_player& me = state.players[0];
    s_colony& sol = state.colonies[0];
    Hands_(&state, 0, 6, 14, 4);
    state.planets[0].mineral_class = 4;
    sol.industry_per_worker = COLCALC::minerals_per_mine[4];
    for (int16_t& item : sol.producing) item = COLONY_PRODUCTION_NONE;
    Building_(&state, BUILDING_AUTOMATED_FACTORY, 600, "Automated Factory", true);
    sol.producing[0] = BUILDING_AUTOMATED_FACTORY;
    const auto after = [&me](int32_t rate) {  // the game's own reckoning
        me.tax_rate = static_cast<decltype(me.tax_rate)>(rate);
        COLCALC::Do_Player_Colony_Calculations(0);
        return static_cast<int32_t>(me.bc) + me.surplus_bc;
    };
    me.bc = 0;
    const int32_t income = after(0), most = after(50) - income;
    DOCTEST_REQUIRE(most >= 8);
    // So much short that a part of the industry covers it.
    me.bc = -(income + most / 3);
    after(0);
    tax_worth::s_choice choice = tax_worth::Set(0);
    DOCTEST_CHECK(choice.made);
    DOCTEST_CHECK(choice.rate > 0);
    DOCTEST_CHECK(choice.rate < 50);
    DOCTEST_CHECK(me.tax_rate == choice.rate);
    DOCTEST_CHECK(choice.without == -(most / 3));
    DOCTEST_CHECK(choice.left >= 0);
    DOCTEST_CHECK(choice.left == me.bc + me.surplus_bc);
    DOCTEST_CHECK(choice.cost > 0);
    DOCTEST_CHECK(after(choice.rate - 10) < choice.left);
    // The colony that trades anyway gives its BC for half the price: never a lower rate.
    const int32_t busy = choice.rate;
    after(0);
    sol.producing[0] = COLONY_PRODUCTION_TRADE_GOODS;
    me.bc = 0;
    me.bc = -(after(0) + most / 3);
    after(0);
    choice = tax_worth::Set(0);
    DOCTEST_CHECK(choice.rate >= busy);
    DOCTEST_CHECK(choice.cost == 0);
    // What a BC costs meanwhile, for the command points over the limit.
    {
        test::s_saved_value<bool> on{advisor::enabled};
        test::s_saved_value<bool> tax{advisor::rules_tax_worth};
        test::s_saved_value<bool> computed{AIBUILD::best_play};
        AIBUILD::best_play = true;  // the player's own advice
        advisor::enabled = advisor::rules_tax_worth = true;
        sol.producing[0] = BUILDING_AUTOMATED_FACTORY;
        me.bc = 100;
        const int32_t base = after(0) - me.bc;
        DOCTEST_CHECK(tax_worth::Price(0) == building_worth::MONEY_RATE);
        DOCTEST_CHECK(tax_worth::Raised(0) == 0);
        const int32_t taxed = after(30) - me.bc;
        DOCTEST_CHECK(tax_worth::Price(0) == 1);
        DOCTEST_CHECK(tax_worth::Covers(0));
        DOCTEST_CHECK(tax_worth::Raised(0) == taxed - base);  // the game's own sum
        me.bc = -(after(30) - me.bc) - 5;  // the rate its people bear does not suffice
        after(30);
        DOCTEST_CHECK_FALSE(tax_worth::Covers(0));
        DOCTEST_CHECK(tax_worth::Price(0) == 2);
        after(0);
        DOCTEST_CHECK(tax_worth::Covers(0));  // still to be set
        me.bc = 100;
        after(50);
        DOCTEST_CHECK_FALSE(tax_worth::Covers(0));
        DOCTEST_CHECK(tax_worth::Price(0) == 2);  // two units on trade goods for a BC
        advisor::rules_tax_worth = false;
        DOCTEST_CHECK(tax_worth::Price(0) == building_worth::MONEY_RATE);
        DOCTEST_CHECK(tax_worth::Raised(0) == 0);
    }
    // What no rate covers comes from trade goods for one turn; what was made for the work stays with the colony.
    {
        sol.producing[0] = BUILDING_AUTOMATED_FACTORY;
        sol.producing[1] = COLONY_PRODUCTION_NONE;
        sol.production_spent = 77;
        me.bc = 0;
        me.bc = -after(50) - 3;
        after(0);
        const std::array<int16_t, 7> queue = std::to_array(sol.producing);
        choice = tax_worth::Set(0);
        DOCTEST_REQUIRE(choice.traders.size() == 1);
        DOCTEST_CHECK(choice.traders[0] == 0);
        DOCTEST_CHECK(sol.producing[0] == COLONY_PRODUCTION_TRADE_GOODS);
        DOCTEST_CHECK(sol.production_spent == 77);
        DOCTEST_CHECK(choice.left >= 0);
        DOCTEST_CHECK(choice.left == me.bc + me.surplus_bc);
        DOCTEST_CHECK(choice.traded >= 3);
        // Half of every BC made goes to an overlord: it takes twice the industry, and what a BC costs is twice as much.
        {
            test::s_saved_value<bool> on{advisor::enabled};
            test::s_saved_value<bool> tax{advisor::rules_tax_worth};
            test::s_saved_value<bool> computed{AIBUILD::best_play};
            AIBUILD::best_play = advisor::enabled = advisor::rules_tax_worth = true;
            state.players[1].bc_produced = 0;
            me.tribute_treaty[1] = 10;
            sol.producing[0] = BUILDING_AUTOMATED_FACTORY;
            me.bc = 100;
            after(30);
            DOCTEST_CHECK(tax_worth::Price(0) == 2);
            me.bc = 0;
            me.bc = -after(50) - 1;
            after(0);
            const tax_worth::s_choice vassal = tax_worth::Set(0);
            DOCTEST_CHECK(vassal.traders.size() == 1);
            DOCTEST_CHECK(vassal.left == me.bc + me.surplus_bc);
            DOCTEST_CHECK(vassal.left >= 0);
            me.tribute_treaty[1] = 0;
            sol.producing[0] = BUILDING_AUTOMATED_FACTORY;
            me.bc = 0;
            me.bc = -after(50) - 3;
        }
        // With more work in the queue all of it waits behind the trade goods.
        std::copy(queue.begin(), queue.end(), sol.producing);
        sol.producing[1] = BUILDING_MARINE_BARRACKS;
        after(0);
        choice = tax_worth::Set(0);
        DOCTEST_CHECK(choice.traders.size() == 1);
        DOCTEST_CHECK(sol.producing[0] == COLONY_PRODUCTION_TRADE_GOODS);
        DOCTEST_CHECK(sol.producing[1] == BUILDING_AUTOMATED_FACTORY);
        DOCTEST_CHECK(sol.producing[2] == BUILDING_MARINE_BARRACKS);
        DOCTEST_CHECK(sol.producing[3] == COLONY_PRODUCTION_NONE);
        DOCTEST_CHECK(sol.production_spent == 77);
        DOCTEST_CHECK(choice.left >= 0);
        // Not when the queue is full, nor instead of freighters.
        for (const bool full : {true, false}) {
            std::copy(queue.begin(), queue.end(), sol.producing);
            if (full) std::fill(std::begin(sol.producing), std::end(sol.producing), static_cast<int16_t>(BUILDING_AUTOMATED_FACTORY));
            else sol.producing[0] = COLONY_PRODUCTION_FREIGHTERS;
            const int16_t head = sol.producing[0];
            after(0);
            choice = tax_worth::Set(0);
            DOCTEST_CHECK(choice.traders.empty());
            DOCTEST_CHECK(sol.producing[0] == head);
            DOCTEST_CHECK(choice.left < 0);
        }
        std::copy(queue.begin(), queue.end(), sol.producing);
        sol.production_spent = 0;
    }
    // A people that bears no tax pays less of it, and the words say what the rest costs.
    {
        test::s_saved_value<bool> unrest{stability::enabled};
        test::s_saved_value<bool> temper{stability::tax_temper};
        test::s_saved_value<decltype(me.race)> race{me.race};
        const auto government = me.traits[TRAIT_CURRENT_GOVERNMENT];
        stability::enabled = stability::tax_temper = true;
        sol.producing[0] = BUILDING_AUTOMATED_FACTORY;
        me.traits[TRAIT_CURRENT_GOVERNMENT] = GOVERNMENT_DEMOCRACY;
        me.bc = 0;
        me.bc = -after(0) - most * 3 / 4;  // three quarters of what the highest rate brings
        const auto rate = [&](uint8_t of) {
            me.race = of;
            after(0);
            return tax_worth::Set(0);
        };
        const tax_worth::s_choice bears = rate(STOCK_RACE_BULRATHI), human = rate(STOCK_RACE_HUMAN);
        DOCTEST_CHECK(bears.rate >= human.rate);
        DOCTEST_CHECK(bears.mood <= human.mood);
        me.traits[TRAIT_CURRENT_GOVERNMENT] = government;
    }
    // Money enough: the tax ends.
    sol.producing[0] = BUILDING_AUTOMATED_FACTORY;
    me.bc = 500;
    after(30);
    choice = tax_worth::Set(0);
    DOCTEST_CHECK(choice.rate == 0);
    DOCTEST_CHECK(me.tax_rate == 0);

    // The mentat says what the computer would set in the player's place, and touches nothing.
    test::s_saved_value<bool> advised{advisor::enabled};
    test::s_saved_value<bool> rule{advisor::rules_tax_worth};
    test::s_saved_value<bool> designs{advisor::rules_battle_lessons};
    advisor::enabled = true;
    advisor::rules_battle_lessons = false;
    me.bc = -(income + most / 3);
    after(0);
    advisor::rules_tax_worth = false;
    DOCTEST_CHECK(Find_(Advice_(), mentat::ADVICE_ECON_TAX) == nullptr);
    advisor::rules_tax_worth = true;
    const int32_t surplus = me.surplus_bc;
    std::vector<mentat::s_advice> advice = Advice_();
    const mentat::s_advice* line = Find_(advice, mentat::ADVICE_ECON_TAX);
    DOCTEST_REQUIRE(line != nullptr);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(line->text), "Main screen: raise the tax from 0% to "));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(line->why), "short this very turn"));
    DOCTEST_REQUIRE(line->orders.size() == 1);
    DOCTEST_CHECK(line->orders[0].kind == mentat::ORDER_TAX);
    DOCTEST_CHECK(line->orders[0].count > 0);
    DOCTEST_CHECK(me.tax_rate == 0);
    DOCTEST_CHECK(me.surplus_bc == surplus);
    // No rate covers it: a colony's work waits for a turn of trade goods, and the tax line says how much of the money that is.
    sol.producing[1] = COLONY_PRODUCTION_NONE;
    me.bc = 0;
    me.bc = -after(50) - 3;
    after(0);
    advice = Advice_();
    line = Find_(advice, mentat::ADVICE_ECON_TAX);
    DOCTEST_REQUIRE(line != nullptr);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(line->why), "come from Trade Goods"));
    bool waits = false;
    for (const mentat::s_advice& a : advice) {
        waits = waits || (Has_Text_(mentat::Utf8(a.text), "Trade Goods") && a.orders.size() == 1 && a.orders[0].kind == mentat::ORDER_BUILD_INSTEAD);
    }
    DOCTEST_CHECK(waits);
    DOCTEST_CHECK(sol.producing[0] == BUILDING_AUTOMATED_FACTORY);  // it only speaks
    // A player's queue of several items: the trade goods go in front of them, and nothing is taken out.
    sol.producing[1] = BUILDING_MARINE_BARRACKS;
    waits = false;
    for (const mentat::s_advice& a : Advice_()) {
        if (a.orders.size() != 1 || a.orders[0].kind != mentat::ORDER_BUILD_FIRST || a.orders[0].product != COLONY_PRODUCTION_TRADE_GOODS) continue;
        waits = Has_Text_(mentat::Utf8(a.text), "move Trade Goods to the head of the queue") && !Has_Text_(mentat::Utf8(a.text) + mentat::Utf8(a.why), "{");
    }
    DOCTEST_CHECK(waits);
    sol.producing[1] = COLONY_PRODUCTION_NONE;
    me.bc = 500;
    after(30);
    advice = Advice_();
    line = Find_(advice, mentat::ADVICE_ECON_TAX);
    DOCTEST_REQUIRE(line != nullptr);
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(line->text), "end the tax, it is 30% now"));
    DOCTEST_CHECK(Has_Text_(mentat::Utf8(line->why), "The money suffices with this tax"));
    DOCTEST_CHECK(line->orders[0].count == 0);
    after(0);
    DOCTEST_CHECK(Find_(Advice_(), mentat::ADVICE_ECON_TAX) == nullptr);
}

DOCTEST_TEST_CASE("raid worth: what the foretold hits destroy is what the game's own bombs destroy, armoured marines and heavy races too") {
    s_scope scope;
    s_recommend_scope tables;
    test::s_game_state state;
    Setup_(&state);
    Basics_(&state);
    state.colonies[1] = state.colonies[0];
    s_colony& target = state.colonies[1];
    target.owner = 1;
    target.planet = 1;
    state.planets[1] = state.planets[0];
    state.planets[1].star_index = 1;
    state.planets[1].colony_index = 1;
    MOX::NUM_COLONIES = 2;
    MOX::star[1].has_colony = 1 << 1;  // the enemy's only star: nobody is spared
    const auto rest = [](const s_colony& c) {
        double price = 0, buildings = 0;
        for (int16_t i = 1; i < BUILDING_COUNT; ++i) {
            if (c.buildings[i] != 0) ++buildings, price += COLCALC::Colony_Product_Cost(const_cast<s_colony*>(&c), i);
        }
        return std::pair{buildings, price};
    };
    for (const int32_t armour : {0, 1, 2}) {
        state.players[1].tech_applications[TECH_APP_POWERED_ARMOR] = armour > 0 ? TECH_RESEARCH_STATUS_RESEARCHED : 0;
        state.players[1].tech_applications[TECH_APP_BATTLEOIDS] = armour > 0 ? TECH_RESEARCH_STATUS_RESEARCHED : 0;
        state.players[1].traits[TRAIT_HEAVY_G_WORLD] = armour > 1 ? 1 : 0;
        for (const int32_t hits : {2, 6, 12}) {
            target.n_pops = 8;
            target.military[0] = 6;
            target.military[1] = 4;
            target.production_spent = 0;
            for (uint8_t& building : target.buildings) building = 0;
            for (const int32_t building : {BUILDING_MARINE_BARRACKS, BUILDING_AUTOMATED_FACTORY, BUILDING_RESEARCH_LAB}) target.buildings[building] = 1;
            const s_colony before = target;
            const auto [built, price] = rest(before);
            const double head = building_worth::Makes(0, target) / target.n_pops * 0.9 * advisor::building_horizon;  // REGROWN
            const double foretold = raid_worth::Damage(0, 1, hits + 0.5, 1);
            double sum = 0;
            constexpr int32_t GAMES = 3000;
            for (int32_t i = 0; i < GAMES; ++i) {
                target = before;
                s_combat_bomb_result result{};
                result.attacker_idx = 0;
                result.colony_idx = 1;
                result.bomb_hits_remaining = hits;
                BOMB::Apply_Bomb_Hits(&result);
                sum += (before.n_pops - target.n_pops) * head + (built - rest(target).first) * price / built;
            }
            DOCTEST_INFO("armour ", armour, ", hits ", hits, ": foretold ", foretold, ", destroyed ", sum / GAMES);
            DOCTEST_CHECK(sum / GAMES == doctest::Approx(foretold).epsilon(0.08));
        }
    }
}

DOCTEST_TEST_CASE("raid worth: the hits foretold for a day of bombs are those the bombardment makes, in both kinds of combat") {
    s_scope scope;
    s_recommend_scope tables;
    test::s_game_state state;
    Setup_(&state);
    Basics_(&state);
    test::s_saved_value<uint8_t> combat_flag{MOX::settings.strategic_combat_flag};
    test::s_saved_value<s_animation_header*> screen{MOX::screen_seg};
    static void* const memory = allocate::Allocate_Space(4000000);  // once: the game never gives it back either
    MOX::screen_seg = static_cast<s_animation_header*>(memory);
    state.colonies[1] = state.colonies[0];
    state.colonies[1].owner = 1;
    state.colonies[1].planet = 1;
    state.colonies[1].n_pops = 42;
    state.colonies[1].military[0] = 60;  // with fewer targets than hits the ships stop, there is nothing left
    state.planets[1] = state.planets[0];
    state.planets[1].star_index = 1;
    state.planets[1].colony_index = 1;
    MOX::NUM_COLONIES = 2;
    state.players[0].tech_applications[TECH_APP_NUCLEAR_BOMB] = TECH_RESEARCH_STATUS_RESEARCHED;
    const auto fleet = [](int32_t count, int8_t size, std::initializer_list<s_ship_weapons> arms) {
        MOX::NUM_SHIPS = static_cast<int16_t>(count);
        for (int32_t i = 0; i < MAX_SHIPS; ++i) {  // the bombardment looks at every slot
            s_ship_data& ship = MOX::ship[i];
            ship = {};
            ship.owner = -1;
            if (i >= count) continue;
            ship.owner = 0;
            ship.location = 1;
            ship.officer_index = -1;
            ship.d.ship_type = SHIP_TYPE_COMBAT;
            ship.d.size = size;
            int32_t slot = 0;
            for (const s_ship_weapons& arm : arms) ship.d.ship_weapon[slot++] = arm;
        }
    };
    const auto compare = [&](std::string what, int32_t shield) {
        for (uint8_t& building : state.colonies[1].buildings) building = 0;
        if (shield == 1) state.colonies[1].buildings[BUILDING_RADIATION_SHIELD] = 1;
        double foretold = 0;
        for (int32_t i = 0; i < MOX::NUM_SHIPS; ++i) foretold += raid_worth::Ship_Hits(i)[shield];
        foretold = std::max(0.0, foretold - 0.5);
        double sum = 0;
        for (int32_t i = 0; i < 400; ++i) {
            s_combat_bomb_result result{};
            result.attacker_idx = 0;
            result.colony_idx = 1;
            COMBAT::Bombardment(&result);
            sum += result.bomb_hits_remaining;
        }
        DOCTEST_INFO(what, ", shield ", shield, ": foretold ", foretold, ", made ", sum / 400);
        DOCTEST_CHECK(sum / 400 == doctest::Approx(foretold).epsilon(0.12).scale(3));
    };
    const s_ship_weapons laser{WEAPON_LASER_CANNON, 6, 6, WEAPON_FIRING_ARC_360, 0, -1}, heavy{WEAPON_LASER_CANNON, 6, 6, WEAPON_FIRING_ARC_360, WEAPON_MOD_FLAG_HEAVY_MOUNT, -1},
        bomb{WEAPON_NUCLEAR_BOMB, 4, 4, WEAPON_FIRING_ARC_360, 0, 10}, missile{WEAPON_NUCLEAR_MISSILE, 4, 4, WEAPON_FIRING_ARC_360, 0, 5};
    MOX::settings.strategic_combat_flag = 1;
    for (const auto& [count, size] : {std::pair<int32_t, int8_t>{1, 1}, {4, 1}, {1, 2}, {1, 3}, {4, 3}, {2, 4}}) {
        fleet(count, size, {});
        compare("strategic, " + std::to_string(count) + " of size " + std::to_string(size), 0);
    }
    MOX::settings.strategic_combat_flag = 0;
    for (const int32_t shield : {0, 1}) {
        fleet(3, 2, {bomb});
        compare("bombs", shield);
        fleet(3, 2, {missile});
        compare("missiles", shield);
        fleet(8, 2, {laser});
        compare("lasers", shield);
        fleet(8, 2, {heavy});
        compare("heavy lasers", shield);
        fleet(2, 3, {bomb, missile, laser});
        compare("all of them", shield);
    }
}
