#include "pch.h"

#include "doctest/doctest.h"
#include "../fixtures/game_state.h"
#include "../fixtures/texts_fixture.h"
#include "game/council.h"
#include "game/diplodef.h"
#include "game/mentat.h"
#include "game/mentat_review.h"
#include "game/msg.h"
#include "game/news.h"
#include "game/orders.h"
#include "game/random.h"
#include "game/rivalry.h"
#include "game/rules_sections.h"
#include "game/serialization.h"
#include "game/text_language.h"
#include "game/texts.h"

#include <algorithm>
#include <memory>
#include <string>

// M3: the history of the human's turns and the game review (src/game/mentat_review*.cpp).

namespace {
    namespace review = mentat::review;

    // The mentat's settings and the globals the history reads, put back at the end of each case.
    struct s_scope {
        test::s_saved_value<uint8_t> mode{mentat::mode};
        test::s_saved_value<uint8_t> language{text_language::language};
        test::s_saved_value<int8_t> game_type{MOX::game_type};
        test::s_saved_value<bool> news_enabled{news::enabled};
        test::s_saved_value<bool> orders_enabled{orders::enabled};
        test::s_saved_value<bool> rivalry_enabled{rivalry::enabled};

        s_scope() {
            mentat::mode = mentat::MODE_SUMMARY;
            text_language::language = text_language::LANGUAGE_EN;
            MOX::game_type = 0;
            news::enabled = true;
            test::Load_Base_Texts();
            Clear_();
        }
        ~s_scope() {
            Clear_();
            texts::Reset();
        }
        static void Clear_() {
            mentat::Clear();
            review::Clear();
            news::Clear();
            orders::Clear();
            rivalry::Clear();
            memset(MSG_::first_msg, 0, sizeof(MSG_::first_msg));
            memset(MSG_::n_msgs, 0, sizeof(MSG_::n_msgs));
            memset(MSG_::msgs, 0, sizeof(MSG_::msgs));
        }
    };

    // Four empires; player 0 is the human and knows 1 and 3. One colony of the human. Nobody is at war.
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
        state->players[0].total_pop = 25;
        state->players[0].research_produced = 12;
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

    // A warship (a hull, strength 1) of `owner` at the map point (x, y).
    void Ship_(test::s_game_state* state, int index, int owner, int x, int y) {
        s_ship_data& ship = state->ships[index];
        ship = s_ship_data{};
        ship.owner = static_cast<int8_t>(owner);
        ship.status = 0;
        ship.location = 0;
        ship.x = static_cast<int16_t>(x);
        ship.y = static_cast<int16_t>(y);
        ship.d.ship_type = SHIP_TYPE_COMBAT;
        if (index + 1 > MOX::NUM_SHIPS) MOX::NUM_SHIPS = static_cast<int16_t>(index + 1);
    }

    review::s_record Rec_(int turn) {
        review::s_record r;
        r.stardate = review::FIRST_STARDATE + turn;
        r.colonies = 5;
        r.population = 100;
        r.income = 50;
        r.fleet = 10;
        return r;
    }

    std::vector<review::s_point> Points_(const std::vector<review::s_record>& history) {
        std::vector<review::s_point> out;
        review::Find_Points(history, 0, &out);
        return out;
    }

    const review::s_point* Find_(const std::vector<review::s_point>& points, review::e_point kind, int who = -100) {
        for (const review::s_point& p : points) {
            if (p.kind == kind && (who == -100 || p.who == who)) return &p;
        }
        return nullptr;
    }

    bool Same_(const review::s_record& a, const review::s_record& b) {
        if (a.stardate != b.stardate || a.colonies != b.colonies || a.population != b.population || a.bc != b.bc ||
            a.income != b.income || a.research != b.research || a.fleet != b.fleet || a.votes != b.votes || a.wars != b.wars ||
            a.treaties != b.treaties || a.council != b.council || a.notes != b.notes) {
            return false;
        }
        for (int i = 0; i < review::RATINGS; ++i) {
            if (a.rank[i] != b.rank[i]) return false;
        }
        for (int i = 0; i < review::SLOTS; ++i) {
            if (a.neighbour[i] != b.neighbour[i]) return false;
        }
        return true;
    }

    std::unique_ptr<uint8_t[]> Saved_(uint32_t* size) {
        *size = review::Save_Size();
        auto buffer = std::make_unique<uint8_t[]>(*size);
        SERIAL::Writer_ writer(buffer.get(), *size, "test overflow");
        review::Write_Save(&writer);
        DOCTEST_REQUIRE(writer.Length() == *size);
        return buffer;
    }

    bool Loads_(const uint8_t* data, uint32_t size) {
        SERIAL::Reader_ reader(data, size, "test underflow", true);
        std::string error;
        return review::Parse_Save(&reader, &error);
    }

    constexpr uint32_t HEADER = 6;
    constexpr uint32_t RECORD = 44;
}

DOCTEST_TEST_SUITE("mentat review") {

DOCTEST_TEST_CASE("a record per human turn: the figures of the empire, once a stardate, only for the first human") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    Ship_(&state, 0, 0, 100, 100);  // yours
    Ship_(&state, 1, 0, 100, 100);
    Ship_(&state, 2, 1, 110, 100);  // theirs, near your colony: detected
    Ship_(&state, 3, 2, 110, 100);  // an empire you have not met: not counted
    state.players[0].treaty[3] = 4;  // at war with Dddd
    DOCTEST_CHECK(review::Empty());
    review::Record_Turn(0);
    DOCTEST_REQUIRE(review::History().size() == 1);
    const review::s_record& r = review::History()[0];
    DOCTEST_CHECK(r.stardate == 35100);
    DOCTEST_CHECK(r.colonies == 1);
    DOCTEST_CHECK(r.population == 25);
    DOCTEST_CHECK(r.bc == 500);
    DOCTEST_CHECK(r.income == 20);
    DOCTEST_CHECK(r.research == 12);
    DOCTEST_CHECK(r.votes == 3);
    DOCTEST_CHECK(r.fleet == 2);
    DOCTEST_CHECK(r.neighbour[1] == 1);
    DOCTEST_CHECK(r.neighbour[2] == 0);
    DOCTEST_CHECK(r.wars == (1u << 3));
    DOCTEST_CHECK(r.treaties == 1);  // Bbbb at treaty 3; Dddd is a war
    DOCTEST_CHECK(review::Player() == 0);
    // Once for a stardate; a computer's turn is not recorded.
    review::Record_Turn(0);
    review::Record_Turn(1);
    DOCTEST_CHECK(review::History().size() == 1);
    MOX::stardate = 35101;
    review::Record_Turn(0);
    DOCTEST_CHECK(review::History().size() == 2);
    // The second human is not recorded: the history is of the first.
    state.players[1].objectives = PLAYER_OBJECTIVE_HUMAN;
    MOX::stardate = 35102;
    review::Record_Turn(1);
    DOCTEST_CHECK(review::History().size() == 2);
    // The turn start of the mentat takes the record too.
    mentat::Turn_Start(0);
    DOCTEST_CHECK(review::History().size() == 3);
}

DOCTEST_TEST_CASE("nothing is kept with the mentat off, in a network game, or after the game ended") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    mentat::mode = mentat::MODE_OFF;
    review::Record_Turn(0);
    mentat::Turn_Start(0);
    review::Note(0, review::NOTE_CHOICE);
    review::Game_Over(0);
    DOCTEST_CHECK(review::Empty());
    DOCTEST_CHECK(review::Take_Request() == false);
    const SAVEGAME::s_rules_section* section = SAVEGAME::Find_Rules_Section(SAVEGAME::SECTION_TYPE_MENTAT_HISTORY);
    DOCTEST_REQUIRE(section != nullptr);
    DOCTEST_CHECK_FALSE(section->has_state());
    mentat::mode = mentat::MODE_SUMMARY;
    MOX::game_type = 2;  // a network game: the mentat is off
    review::Record_Turn(0);
    DOCTEST_CHECK(review::Empty());
    MOX::game_type = 0;
    DOCTEST_CHECK_FALSE(section->has_state());  // nothing recorded yet
    review::Record_Turn(0);
    DOCTEST_CHECK(section->has_state());
    mentat::mode = mentat::MODE_OFF;
    DOCTEST_CHECK_FALSE(section->has_state());  // the section is written only while the mentat is on
}

DOCTEST_TEST_CASE("thinning: every turn for FULL_TURNS, then every other; the notes of a skipped turn go to the last record") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    for (int turn = 1; turn <= 400; ++turn) {
        MOX::stardate = review::FIRST_STARDATE + turn;
        review::Record_Turn(0);
        if (turn == 301) review::Note(0, review::NOTE_CHOICE);
    }
    const std::vector<review::s_record>& history = review::History();
    DOCTEST_CHECK(history.size() == 350);  // 300 and 50 even turns of 301..400
    for (size_t i = 0; i < history.size(); ++i) {
        const int turn = history[i].stardate - review::FIRST_STARDATE;
        if (turn > review::FULL_TURNS) DOCTEST_CHECK(turn % 2 == 0);
        if (i > 0) DOCTEST_CHECK(history[i].stardate > history[i - 1].stardate);
    }
    DOCTEST_CHECK(history.back().stardate == review::FIRST_STARDATE + 400);
    // Turn 301 was skipped: its note is on turn 300's record.
    const review::s_record* at300 = nullptr;
    for (const review::s_record& r : history) {
        if (r.stardate == review::FIRST_STARDATE + 300) at300 = &r;
    }
    DOCTEST_REQUIRE(at300 != nullptr);
    DOCTEST_CHECK((at300->notes & review::NOTE_CHOICE) != 0);
    // The hard bound holds however long the game.
    for (int turn = 401; turn <= 2500; ++turn) {
        MOX::stardate = review::FIRST_STARDATE + turn;
        review::Record_Turn(0);
    }
    DOCTEST_CHECK(review::History().size() <= static_cast<size_t>(review::MAX_RECORDS));
    DOCTEST_CHECK(review::Save_Size() <= HEADER + static_cast<uint32_t>(review::MAX_RECORDS) * RECORD);
}

DOCTEST_TEST_CASE("what the news says: own acts go to the turn they were done in, the council to the turn it shows") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    MOX::stardate = 35100;
    review::Record_Turn(0);
    news::Add(news::KIND_WAR, 0, 1, 0);          // stamped 35100: your war
    news::Add(news::KIND_WAR, 1, 3, 0);          // another's war: not yours
    news::Add(news::KIND_COLONY_FOUNDED, 0, -1, 4);
    news::Add(news::KIND_COUNCIL, 1, -1, 0);
    state.players[0].trade_treaty[1] = 1;        // a trade treaty signed
    MOX::stardate = 35101;
    review::Record_Turn(0);
    DOCTEST_REQUIRE(review::History().size() == 2);
    const review::s_record& first = review::History()[0];
    DOCTEST_CHECK((first.notes & review::NOTE_WAR) != 0);
    DOCTEST_CHECK((first.notes & review::NOTE_COLONY) != 0);
    DOCTEST_CHECK((first.notes & review::NOTE_TREATY) != 0);
    DOCTEST_CHECK((first.notes & review::NOTE_PEACE) == 0);
    DOCTEST_CHECK(first.council == review::COUNCIL_NONE);
    DOCTEST_CHECK(review::History()[1].council == 1);
    // Taken, peace and alliance; nobody elected.
    news::Add(news::KIND_COLONY_TAKEN, 0, 3, 7);
    news::Add(news::KIND_PEACE, 3, 0, 0);
    news::Add(news::KIND_ALLIANCE, 0, 1, 0);
    news::Add(news::KIND_COUNCIL, -1, -1, 0);
    MOX::stardate = 35102;
    review::Record_Turn(0);
    const review::s_record& second = review::History()[1];
    DOCTEST_CHECK((second.notes & (review::NOTE_TAKEN | review::NOTE_PEACE | review::NOTE_ALLIANCE)) ==
        (review::NOTE_TAKEN | review::NOTE_PEACE | review::NOTE_ALLIANCE));
    DOCTEST_CHECK(review::History()[2].council == review::COUNCIL_NOBODY);
    // Another's war is not an act of yours.
    news::Add(news::KIND_WAR, 1, 2, 0);
    MOX::stardate = 35103;
    review::Record_Turn(0);
    DOCTEST_CHECK((review::History()[2].notes & review::NOTE_WAR) == 0);
}

DOCTEST_TEST_CASE("the human's acts are noted: orders, a diplomacy act, a decision; only the history's human") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    orders::enabled = true;
    rivalry::enabled = true;
    state.players[0].treaty[1] = 0;
    state.players[0].within_range[1] = 1;
    state.players[1].within_range[0] = 1;
    review::Record_Turn(0);
    DOCTEST_REQUIRE(review::History().size() == 1);
    DOCTEST_CHECK(review::History()[0].notes == 0);
    review::Note(1, review::NOTE_CHOICE);  // not the history's human
    DOCTEST_CHECK(review::History()[0].notes == 0);
    review::Note(0, review::NOTE_CHOICE);
    DOCTEST_CHECK(review::History()[0].notes == review::NOTE_CHOICE);
    orders::s_order smear;
    smear.kind = orders::KIND_SMEAR;
    smear.player = 0;
    smear.target = 1;
    DOCTEST_REQUIRE(orders::Add(smear));
    DOCTEST_CHECK((review::History()[0].notes & review::NOTE_ORDER_SPY) != 0);
    DOCTEST_CHECK((review::History()[0].notes & review::NOTE_ORDER_DIP) == 0);
    DOCTEST_CHECK(orders::Dip_Do(orders::DIP_RIVAL, 0, 1) == orders::DIP_OK);
    DOCTEST_CHECK((review::History()[0].notes & review::NOTE_ORDER_DIP) != 0);
    // A refused act is no act.
    const uint16_t notes = review::History()[0].notes;
    DOCTEST_CHECK(orders::Dip_Do(orders::DIP_RIVAL, 0, 1) != orders::DIP_OK);
    DOCTEST_CHECK(review::History()[0].notes == notes);
}

DOCTEST_TEST_CASE("the save section: a round trip, and bad payloads are refused") {
    s_scope scope;
    for (int i = 0; i < 5; ++i) {
        review::s_record r = Rec_(i + 1);
        r.rank[0] = static_cast<uint8_t>(i + 1);
        r.colonies = static_cast<int16_t>(10 - i);
        r.bc = 1000 * i - 300;
        r.income = static_cast<int16_t>(-i);
        r.research = static_cast<int16_t>(7 * i);
        r.neighbour[2] = static_cast<uint16_t>(300 * i);
        r.votes = static_cast<int16_t>(i);
        r.wars = static_cast<uint8_t>(i);
        r.treaties = static_cast<uint8_t>(i + 1);
        r.council = i == 3 ? static_cast<int8_t>(2) : (i == 4 ? review::COUNCIL_NOBODY : review::COUNCIL_NONE);
        r.notes = static_cast<uint16_t>(i * 37 & review::NOTE_ALL);
        DOCTEST_REQUIRE(review::Append(0, r, 0));
    }
    review::Set_Ended(review::END_LOST);
    const std::vector<review::s_record> before = review::History();
    uint32_t size = 0;
    const auto buffer = Saved_(&size);
    DOCTEST_CHECK(size == HEADER + 5 * RECORD);
    review::Clear();
    DOCTEST_CHECK(review::Empty());
    DOCTEST_REQUIRE(Loads_(buffer.get(), size));
    DOCTEST_CHECK(review::Empty());  // not committed yet
    review::Commit_Save();
    DOCTEST_REQUIRE(review::History().size() == before.size());
    for (size_t i = 0; i < before.size(); ++i) DOCTEST_CHECK(Same_(before[i], review::History()[i]));
    DOCTEST_CHECK(review::Player() == 0);
    DOCTEST_CHECK(review::Ended() == review::END_LOST);
    // The empty history round-trips too (an ended game with nothing recorded is not a state: Empty is false only with the end).
    // Bad payloads.
    const auto mutated = [&](uint32_t offset, uint8_t value) {
        auto copy = std::make_unique<uint8_t[]>(size);
        std::copy(buffer.get(), buffer.get() + size, copy.get());
        copy[offset] = value;
        review::Clear();
        return Loads_(copy.get(), size);
    };
    DOCTEST_CHECK_FALSE(mutated(0, 2));                          // another version
    DOCTEST_CHECK_FALSE(mutated(2, 9));                          // a bad player
    DOCTEST_CHECK_FALSE(mutated(3, 3));                          // a bad end
    DOCTEST_CHECK_FALSE(mutated(4, 0xFF));                       // too many records (the count's low byte), the size no longer fits
    DOCTEST_CHECK_FALSE(mutated(HEADER + 4, 9));                 // a rank above the empires
    DOCTEST_CHECK_FALSE(mutated(HEADER + 41, 50));               // a bad council result
    DOCTEST_CHECK_FALSE(mutated(HEADER + 43, 0xFF));             // notes with unknown bits
    DOCTEST_CHECK_FALSE(mutated(HEADER + RECORD, 0));            // a stardate that does not rise (low byte of the second record: 35002 -> ...)
    DOCTEST_CHECK_FALSE(mutated(HEADER + 8, 0x80));              // a negative colony count (high byte of colonies)
    review::Clear();
    DOCTEST_CHECK_FALSE(Loads_(buffer.get(), size - 1));         // truncated
    DOCTEST_CHECK_FALSE(Loads_(buffer.get(), 3));
    DOCTEST_CHECK(review::Empty());
    review::Commit_Save();                                       // a failed parse leaves nothing to commit
    DOCTEST_CHECK(review::Empty());
    // The registry's entry writes the same bytes.
    DOCTEST_REQUIRE(Loads_(buffer.get(), size));
    review::Commit_Save();
    const SAVEGAME::s_rules_section* section = SAVEGAME::Find_Rules_Section(SAVEGAME::SECTION_TYPE_MENTAT_HISTORY);
    DOCTEST_REQUIRE(section != nullptr);
    DOCTEST_CHECK(section->size() == size);
    DOCTEST_CHECK(section->has_state());
    section->clear();
    DOCTEST_CHECK(review::Empty());
}

DOCTEST_TEST_CASE("turning points: every kind is found, with its figures") {
    std::vector<review::s_record> h;
    for (int t = 1; t <= 4; ++t) h.push_back(Rec_(t));
    // Turn 2: the rank rises in population (4 to 2); turn 3: the fleet rank falls; turn 4: nothing.
    h[0].rank[0] = 4;
    h[1].rank[0] = 2;
    h[1].rank[1] = 1;
    h[2].rank[1] = 3;
    h[0].rank[2] = h[1].rank[2] = h[2].rank[2] = h[3].rank[2] = 2;
    h[2].rank[0] = h[3].rank[0] = 2;
    h[3].rank[1] = 3;
    const std::vector<review::s_point> points = Points_(h);
    const review::s_point* up = Find_(points, review::POINT_RANK_UP, 0);
    DOCTEST_REQUIRE(up != nullptr);
    DOCTEST_CHECK(up->from == 4);
    DOCTEST_CHECK(up->to == 2);
    DOCTEST_CHECK(up->stardate == review::FIRST_STARDATE + 2);
    const review::s_point* down = Find_(points, review::POINT_RANK_DOWN, 1);
    DOCTEST_REQUIRE(down != nullptr);
    DOCTEST_CHECK(down->from == 1);
    DOCTEST_CHECK(down->to == 3);
    DOCTEST_CHECK(down->score == up->score);  // two places either way
}

DOCTEST_TEST_CASE("turning points: colonies, population, income") {
    std::vector<review::s_record> h;
    for (int t = 1; t <= 6; ++t) h.push_back(Rec_(t));
    h[1].colonies = 8;                  // +3
    h[2].colonies = 8;
    h[3].colonies = 5;                  // -3
    h[4].colonies = 5;
    h[4].population = 100;
    h[5].colonies = 5;
    h[5].population = 70;               // -30%
    h[5].income = 20;                   // -60%
    std::vector<review::s_point> points = Points_(h);
    const review::s_point* gain = Find_(points, review::POINT_COLONIES_GAIN);
    const review::s_point* loss = Find_(points, review::POINT_COLONIES_LOSS);
    DOCTEST_REQUIRE(gain != nullptr);
    DOCTEST_REQUIRE(loss != nullptr);
    DOCTEST_CHECK(gain->from == 5);
    DOCTEST_CHECK(gain->to == 8);
    DOCTEST_CHECK(loss->from == 8);
    DOCTEST_CHECK(loss->to == 5);
    DOCTEST_CHECK(loss->score > gain->score);  // a loss weighs more than a gain of the same size
    const review::s_point* pop = Find_(points, review::POINT_POPULATION_FALL);
    DOCTEST_REQUIRE(pop != nullptr);
    DOCTEST_CHECK(pop->from == 100);
    DOCTEST_CHECK(pop->to == 70);
    const review::s_point* income = Find_(points, review::POINT_INCOME_FALL);
    DOCTEST_REQUIRE(income != nullptr);
    DOCTEST_CHECK(income->from == 50);
    DOCTEST_CHECK(income->to == 20);
    // A small fall is no turning point: 5% of the population, 10 of 50 BC.
    h[5].population = 95;
    h[5].income = 40;
    points = Points_(h);
    DOCTEST_CHECK(Find_(points, review::POINT_POPULATION_FALL) == nullptr);
    DOCTEST_CHECK(Find_(points, review::POINT_INCOME_FALL) == nullptr);
    // A rise is none either.
    h[5].population = 150;
    h[5].income = 90;
    points = Points_(h);
    DOCTEST_CHECK(Find_(points, review::POINT_POPULATION_FALL) == nullptr);
    DOCTEST_CHECK(Find_(points, review::POINT_INCOME_FALL) == nullptr);
}

DOCTEST_TEST_CASE("turning points: the balance of fleets crosses even, wars begin and end, the council elects") {
    std::vector<review::s_record> h;
    for (int t = 1; t <= 7; ++t) h.push_back(Rec_(t));
    for (review::s_record& r : h) r.neighbour[1] = 10;  // even
    h[1].fleet = 20;  // the human leads...
    h[2].fleet = 20;
    h[3].fleet = 5;   // ...and loses the lead
    h[4].fleet = 5;
    h[5].fleet = 5;
    h[6].fleet = 5;
    h[5].neighbour[1] = 0;  // the neighbour out of sight
    std::vector<review::s_point> points = Points_(h);
    const review::s_point* won = Find_(points, review::POINT_BALANCE_WON, 1);
    const review::s_point* lost = Find_(points, review::POINT_BALANCE_LOST, 1);
    DOCTEST_REQUIRE(won != nullptr);
    DOCTEST_REQUIRE(lost != nullptr);
    DOCTEST_CHECK(won->stardate == review::FIRST_STARDATE + 2);
    DOCTEST_CHECK(won->mine == 20);
    DOCTEST_CHECK(won->mine_was == 10);
    DOCTEST_CHECK(won->theirs == 10);
    DOCTEST_CHECK(lost->stardate == review::FIRST_STARDATE + 4);
    DOCTEST_CHECK(lost->mine == 5);
    DOCTEST_CHECK(lost->mine_was == 20);
    DOCTEST_CHECK(points.size() == 2);  // no neighbour in sight: no point at 6 and 7
    // A lead of a few percent is noise, not a crossing.
    for (review::s_record& r : h) {
        r.fleet = 100;
        r.neighbour[1] = 100;
    }
    h[2].fleet = 104;
    h[3].fleet = 96;
    DOCTEST_CHECK(Points_(h).empty());
    // War: Cccc (2) begins and ends.
    for (review::s_record& r : h) {
        r.fleet = 10;
        r.neighbour[1] = 0;
    }
    h[2].wars = 1u << 2;
    h[3].wars = 1u << 2;
    h[4].wars = 0;
    points = Points_(h);
    const review::s_point* begin = Find_(points, review::POINT_WAR_BEGIN, 2);
    const review::s_point* end = Find_(points, review::POINT_WAR_END, 2);
    DOCTEST_REQUIRE(begin != nullptr);
    DOCTEST_REQUIRE(end != nullptr);
    DOCTEST_CHECK(begin->stardate == review::FIRST_STARDATE + 3);
    DOCTEST_CHECK(begin->from == 0);
    DOCTEST_CHECK(begin->to == 1);
    DOCTEST_CHECK(end->stardate == review::FIRST_STARDATE + 5);
    DOCTEST_CHECK(begin->score > end->score);
    // The council: you, another, nobody.
    h[2].wars = h[3].wars = 0;
    h[1].council = 0;
    h[3].council = 2;
    h[5].council = review::COUNCIL_NOBODY;
    points = Points_(h);
    const review::s_point* me = Find_(points, review::POINT_COUNCIL, 0);
    const review::s_point* other = Find_(points, review::POINT_COUNCIL, 2);
    const review::s_point* nobody = Find_(points, review::POINT_COUNCIL, review::COUNCIL_NOBODY);
    DOCTEST_REQUIRE(me != nullptr);
    DOCTEST_REQUIRE(other != nullptr);
    DOCTEST_REQUIRE(nobody != nullptr);
    DOCTEST_CHECK(me->score > other->score);
    DOCTEST_CHECK(other->score > nobody->score);
}

DOCTEST_TEST_CASE("turning points: the largest by size, at most MAX_POINTS, in the order of the turns") {
    std::vector<review::s_record> h;
    for (int t = 1; t <= 40; ++t) h.push_back(Rec_(t));
    // One colony lost every second turn (19 changes of 1), and a great loss of 4 more at turn 31.
    for (int t = 0; t < 40; ++t) h[t].colonies = static_cast<int16_t>(60 - t / 2 - (t >= 30 ? 4 : 0));
    const std::vector<review::s_point> points = Points_(h);
    DOCTEST_CHECK(points.size() == static_cast<size_t>(review::MAX_POINTS));
    for (size_t i = 1; i < points.size(); ++i) DOCTEST_CHECK(points[i].stardate >= points[i - 1].stardate);
    const review::s_point* great = nullptr;
    for (const review::s_point& p : points) {
        if (p.from - p.to == 5) great = &p;
    }
    DOCTEST_REQUIRE(great != nullptr);
    DOCTEST_CHECK(great->stardate == review::FIRST_STARDATE + 31);
    // The ones kept are the highest scores: none below the best that was dropped.
    int32_t lowest = 1000;
    for (const review::s_point& p : points) lowest = std::min(lowest, p.score);
    DOCTEST_CHECK(lowest >= review::MIN_SCORE);
    // Nothing at all: no points.
    std::vector<review::s_record> flat;
    for (int t = 1; t <= 10; ++t) flat.push_back(Rec_(t));
    DOCTEST_CHECK(Points_(flat).empty());
    DOCTEST_CHECK(Points_(std::vector<review::s_record>()).empty());
}

DOCTEST_TEST_CASE("turning points: what was done in the five turns before is attached") {
    std::vector<review::s_record> h;
    for (int t = 1; t <= 20; ++t) h.push_back(Rec_(t));
    h[2].notes = review::NOTE_ORDER_SPY;                       // turn 3: out of reach of a point at turn 10 (more than 5 before)
    h[5].notes = review::NOTE_CHOICE | review::NOTE_WAR;       // turn 6: 4 turns before turn 10
    h[8].notes = review::NOTE_ORDER_DIP;                       // turn 9: the turn before
    h[9].notes = review::NOTE_TREATY;                          // turn 10: the turn of the change itself: not a cause
    h[9].colonies = 2;                                         // turn 10: three colonies lost
    for (int t = 10; t < 20; ++t) h[t].colonies = 2;
    h[15].notes = review::NOTE_COLONY;
    std::vector<review::s_point> points = Points_(h);
    DOCTEST_REQUIRE(points.size() == 1);
    DOCTEST_CHECK(points[0].stardate == review::FIRST_STARDATE + 10);
    DOCTEST_CHECK(points[0].done == (review::NOTE_CHOICE | review::NOTE_WAR | review::NOTE_ORDER_DIP));
    DOCTEST_CHECK(points[0].done_turns == review::DONE_TURNS);
    // Nothing done: an empty set.
    h[5].notes = 0;
    h[8].notes = 0;
    points = Points_(h);
    DOCTEST_REQUIRE(points.size() == 1);
    DOCTEST_CHECK(points[0].done == 0);
    // A change at the second record: only one turn of history before it.
    std::vector<review::s_record> short_history = {Rec_(1), Rec_(2)};
    short_history[0].notes = review::NOTE_CHOICE;
    short_history[1].colonies = 1;
    points = Points_(short_history);
    DOCTEST_REQUIRE(points.size() == 1);
    DOCTEST_CHECK(points[0].done == review::NOTE_CHOICE);
    DOCTEST_CHECK(points[0].done_turns == 1);
}

DOCTEST_TEST_CASE("the review text: keys of both languages, no placeholder left, plurals and names") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    std::vector<review::s_record> h;
    for (int t = 1; t <= 12; ++t) h.push_back(Rec_(t));
    h[4].colonies = 2;                                // turn 5: three colonies lost (5 -> 2)
    for (int t = 5; t < 12; ++t) h[t].colonies = 2;
    h[2].notes = review::NOTE_CHOICE | review::NOTE_ORDER_SPY;
    h[6].wars = 1u << 1;                              // turn 7: war with Bbbb
    h[7].wars = 1u << 1;
    for (int t = 8; t < 12; ++t) h[t].wars = 1u << 1;
    h[9].council = 0;                                 // turn 10: you elected
    h[10].council = 3;                                // turn 11: Dddd elected
    h[10].rank[1] = 1;
    h[11].rank[1] = 3;                                // turn 12: fleet rank falls
    h[5].notes = 0;
    for (const review::s_record& r : h) DOCTEST_REQUIRE(review::Append(0, r, 0));
    review::Set_Ended(review::END_WON);
    review::s_review result;
    review::Build_Review(&result);
    DOCTEST_CHECK(result.records == 12);
    DOCTEST_CHECK(result.first_turn == 1);
    DOCTEST_CHECK(result.last_turn == 12);
    DOCTEST_CHECK(result.ended == review::END_WON);
    DOCTEST_REQUIRE(result.entries.size() == 5);
    for (const char* language : {"en", "ru"}) {
        text_language::language = std::string(language) == "ru" ? text_language::LANGUAGE_RU : text_language::LANGUAGE_EN;
        for (const review::s_entry& entry : result.entries) {
            for (const mentat::s_text* text : {&entry.what, &entry.changed, &entry.done}) {
                const std::string line = mentat::Utf8(*text);
                DOCTEST_CAPTURE(language);
                DOCTEST_CAPTURE(line);
                DOCTEST_CHECK_FALSE(line.empty());
                DOCTEST_CHECK(line.find('{') == std::string::npos);
                DOCTEST_CHECK(line.find("mentat.") == std::string::npos);
                DOCTEST_CHECK(line.find("\xD1\x91") == std::string::npos);      // no yo
                DOCTEST_CHECK(line.find("\xC2\xAB") == std::string::npos);      // no guillemets
                DOCTEST_CHECK(line.find("\xE2\x80\x94") == std::string::npos);  // no em dash
            }
        }
    }
    text_language::language = text_language::LANGUAGE_EN;
    std::string english;
    for (const review::s_entry& entry : result.entries) english += mentat::Utf8(entry.what) + "|" + mentat::Utf8(entry.changed) + "|" + mentat::Utf8(entry.done) + "\n";
    DOCTEST_CHECK(english.find("lost: 3 colonies") != std::string::npos);
    DOCTEST_CHECK(english.find("colonies were 5, now 2") != std::string::npos);
    DOCTEST_CHECK(english.find("a war began: empire Bbbb") != std::string::npos);
    DOCTEST_CHECK(english.find("you were elected") != std::string::npos);
    DOCTEST_CHECK(english.find("empire Dddd elected") != std::string::npos);
    DOCTEST_CHECK(english.find("an order to the spies") != std::string::npos);
    DOCTEST_CHECK(english.find("a decision answered") != std::string::npos);
    DOCTEST_CHECK(english.find("no acts of yours on record") != std::string::npos);
    text_language::language = text_language::LANGUAGE_RU;
    const std::string russian_what = mentat::Utf8(result.entries[0].what);
    DOCTEST_CHECK(russian_what == "\xD0\xBF\xD0\xBE\xD1\x82\xD0\xB5\xD1\x80\xD1\x8F\xD0\xBD\xD0\xBE: 3 \xD0\xBA\xD0\xBE\xD0\xBB\xD0\xBE\xD0\xBD\xD0\xB8\xD0\xB8");  // "потеряно: 3 колонии"
    text_language::language = text_language::LANGUAGE_EN;
    for (const char* key : {"mentat.review.tab", "mentat.review.intro", "mentat.review.empty", "mentat.review.no_points", "mentat.review.won", "mentat.review.lost"}) {
        DOCTEST_CAPTURE(key);
        DOCTEST_CHECK(std::string(texts::Get_Utf8(key)) != key);
    }
}

DOCTEST_TEST_CASE("the end of the game: the result is kept, the review is asked for once, the recording stops") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    review::Game_Over(0);  // no history: the mentat has not been with this game
    DOCTEST_CHECK(review::Ended() == review::END_NONE);
    DOCTEST_CHECK_FALSE(review::Take_Request());
    review::Record_Turn(0);
    MOX::stardate = 35105;
    review::Game_Over(0);  // the human wins
    DOCTEST_CHECK(review::Ended() == review::END_WON);
    DOCTEST_CHECK(review::History().size() == 2);  // the last figures are on record
    DOCTEST_CHECK(review::Take_Request());
    DOCTEST_CHECK_FALSE(review::Take_Request());  // once
    MOX::stardate = 35106;
    review::Record_Turn(0);
    DOCTEST_CHECK(review::History().size() == 2);
    review::Game_Over(1);  // not again
    DOCTEST_CHECK(review::Ended() == review::END_WON);
    review::Clear();
    // Another wins; the human is eliminated: no last record.
    MOX::stardate = 35100;
    review::Record_Turn(0);
    state.players[0].eliminated = 1;
    review::Game_Over(-1);
    DOCTEST_CHECK(review::Ended() == review::END_LOST);
    DOCTEST_CHECK(review::History().size() == 1);
    DOCTEST_CHECK(review::Take_Request());
    review::s_review result;
    review::Build_Review(&result);
    DOCTEST_CHECK(result.ended == review::END_LOST);
    DOCTEST_CHECK(result.records == 1);
}

DOCTEST_TEST_CASE("the review reads only: the game state and game_random are untouched; the history is all that is written") {
    s_scope scope;
    test::s_game_state state;
    Setup_(&state);
    Ship_(&state, 0, 0, 100, 100);
    Ship_(&state, 1, 1, 110, 100);
    state.players[0].treaty[3] = 4;
    news::Add(news::KIND_WAR, 0, 3, 0);
    news::Add(news::KIND_COUNCIL, 1, -1, 0);
    const std::vector<s_player> players = state.players;
    const std::vector<s_ship_data> ships = state.ships;
    const std::vector<s_colony> colonies = state.colonies;
    const std::vector<s_star_data> stars = state.stars;
    const int32_t news_count = news::Count();
    game_random::Set_Random_Seed(777);
    for (int turn = 0; turn < 12; ++turn) {
        MOX::stardate = 35100 + turn;
        mentat::Turn_Start(0);
        review::s_review result;
        review::Build_Review(&result);
        std::vector<review::s_point> points;
        review::Find_Points(review::History(), 0, &points);
    }
    MOX::stardate = 35112;
    review::Game_Over(0);
    review::s_review result;
    review::Build_Review(&result);
    DOCTEST_CHECK(review::History().size() == 13);
    DOCTEST_CHECK(game_random::Get_Random_Seed() == 777);
    DOCTEST_CHECK(memcmp(players.data(), state.players.data(), players.size() * sizeof(s_player)) == 0);
    DOCTEST_CHECK(memcmp(ships.data(), state.ships.data(), ships.size() * sizeof(s_ship_data)) == 0);
    DOCTEST_CHECK(memcmp(colonies.data(), state.colonies.data(), colonies.size() * sizeof(s_colony)) == 0);
    DOCTEST_CHECK(memcmp(stars.data(), state.stars.data(), stars.size() * sizeof(s_star_data)) == 0);
    DOCTEST_CHECK(news::Count() == news_count);
    DOCTEST_CHECK(MOX::stardate == 35112);
    DOCTEST_CHECK(orders::Empty());
}

}
