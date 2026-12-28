#include "pch.h"

#include "doctest/doctest.h"
#include "../fixtures/game_state.h"
#include "../fixtures/texts_fixture.h"
#include "game/chronicle.h"
#include "game/news.h"
#include "game/race_taste.h"
#include "game/rules_sections.h"
#include "game/serialization.h"
#include "game/text_language.h"
#include "game/texts.h"

#include <cstring>
#include <memory>

namespace {
    struct s_chronicle_scope {
        test::s_saved_value<bool> enabled{chronicle::enabled};
        test::s_saved_value<bool> news_enabled{news::enabled};
        test::s_saved_value<uint8_t> language{text_language::language};
        test::s_saved_value<int8_t> game_type{MOX::game_type};

        s_chronicle_scope() {
            chronicle::enabled = true;
            news::enabled = true;
            text_language::language = text_language::LANGUAGE_EN;
            MOX::game_type = 0;
            test::Load_Base_Texts();
            chronicle::Clear();
            news::Clear();
        }
        ~s_chronicle_scope() {
            chronicle::Clear();
            news::Clear();
            texts::Reset();
        }
    };

    // Four empires; player 0 is the human and knows 1 and 3 (2 is unknown to it); race names Aaaa, Bbbb, Cccc, Dddd.
    // Star 0 is Sol with the human's colony 0.
    void Setup_(test::s_game_state* state) {
        MOX::NUM_PLAYERS = 4;
        MOX::stardate = 35100;
        MOX::PLAYER_NUM = 0;
        const char* names[4] = {"Aaaa", "Bbbb", "Cccc", "Dddd"};
        for (int i = 0; i < 4; ++i) {
            s_player& player = state->players[i];
            player.objectives = i == 0 ? PLAYER_OBJECTIVE_HUMAN : PLAYER_OBJECTIVE_MILITARIST;
            player.eliminated = 0;
            strcpy(player.race_name, names[i]);
            for (int j = 0; j < 4; ++j) player.contact[j] = 0;
        }
        state->players[0].contact[1] = 1;
        state->players[0].contact[3] = 1;
        state->players[1].contact[0] = 1;
        state->players[3].contact[0] = 1;
        strcpy(state->stars[0].name, "Sol");
        MOX::NUM_STARS = 1;
        state->planets[0].star_index = 0;
        MOX::planet_count = 1;
        state->colonies[0].owner = 0;
        state->colonies[0].planet = 0;
        MOX::NUM_COLONIES = 1;
    }

    const chronicle::s_entry* Last_() {
        return chronicle::Nth(chronicle::Count() - 1);
    }
} // namespace

DOCTEST_TEST_SUITE("chronicle") {

DOCTEST_TEST_CASE("only a human empire in a game that is not a network game keeps a chronicle, and only with the setting") {
    s_chronicle_scope scope;
    test::s_game_state state;
    Setup_(&state);
    DOCTEST_CHECK(chronicle::Keeps(0));
    DOCTEST_CHECK_FALSE(chronicle::Keeps(1));   // a computer
    DOCTEST_CHECK_FALSE(chronicle::Keeps(-1));
    DOCTEST_CHECK_FALSE(chronicle::Keeps(4));   // no such empire
    DOCTEST_CHECK(chronicle::Panel_Available());
    chronicle::Add(1, chronicle::GROUP_YOU, "chronicle.news.war_on_you", {{"name", "x"}});
    DOCTEST_CHECK(chronicle::Empty());
    state.players[0].eliminated = 1;
    DOCTEST_CHECK_FALSE(chronicle::Keeps(0));
    state.players[0].eliminated = 0;
    MOX::game_type = 2;
    DOCTEST_CHECK_FALSE(chronicle::Keeps(0));
    MOX::game_type = 0;
    chronicle::enabled = false;
    DOCTEST_CHECK_FALSE(chronicle::Keeps(0));
    DOCTEST_CHECK_FALSE(chronicle::Panel_Available());
    chronicle::Add(0, chronicle::GROUP_YOU, "chronicle.news.war_on_you", {{"name", "x"}});
    DOCTEST_CHECK(chronicle::Empty());
}

DOCTEST_TEST_CASE("a line keeps its stardate, group, key and values; the text comes from the table in either encoding") {
    s_chronicle_scope scope;
    test::s_game_state state;
    Setup_(&state);
    chronicle::Add(0, chronicle::GROUP_YOU, "chronicle.news.war_on_you", {{"name", chronicle::Empire(1)}});
    DOCTEST_REQUIRE(chronicle::Count() == 1);
    const chronicle::s_entry* e = Last_();
    DOCTEST_CHECK(e->stardate == 35100);
    DOCTEST_CHECK(e->player == 0);
    DOCTEST_CHECK(e->group == chronicle::GROUP_YOU);
    DOCTEST_CHECK_FALSE(e->shown);
    DOCTEST_CHECK(chronicle::Game(*e) == "The Bbbb declared war on you.");
    DOCTEST_CHECK(chronicle::Utf8(*e) == "The Bbbb declared war on you.");
    // The names.
    DOCTEST_CHECK(chronicle::Empire(3) == "Dddd");
    DOCTEST_CHECK(chronicle::Empire(8) == texts::Get("chronicle.antarans"));
    DOCTEST_CHECK(chronicle::Empire(7) == "?");
    DOCTEST_CHECK(chronicle::Star(0) == "Sol");
    DOCTEST_CHECK(chronicle::Star(1) == "?");
    DOCTEST_CHECK(chronicle::Colony(0) == "Sol");
    DOCTEST_CHECK(chronicle::Colony(5) == "?");
    DOCTEST_CHECK(chronicle::Num(-12) == "-12");
}

DOCTEST_TEST_CASE("the lines are bounded; the window's step shows the unshown lines of its empire once") {
    s_chronicle_scope scope;
    test::s_game_state state;
    Setup_(&state);
    DOCTEST_CHECK(chronicle::Has_New(0, false) == 0);
    for (int32_t i = 0; i < chronicle::MAX_ENTRIES + 5; ++i) {
        chronicle::s_entry e;
        e.stardate = 35000 + i;
        e.player = static_cast<int8_t>(i % 2 == 0 ? 0 : 2);
        e.key = "k";
        chronicle::Push(e);
    }
    DOCTEST_CHECK(chronicle::Count() == chronicle::MAX_ENTRIES);
    DOCTEST_CHECK(chronicle::Nth(0)->stardate == 35005);  // the five oldest are gone
    DOCTEST_CHECK(chronicle::Nth(chronicle::MAX_ENTRIES) == nullptr);
    DOCTEST_CHECK(chronicle::Unshown(0) == chronicle::MAX_ENTRIES / 2);
    DOCTEST_CHECK(chronicle::Has_New(0, false) == 1);
    const uint32_t revision = chronicle::Revision();
    chronicle::Mark_Shown(0);
    DOCTEST_CHECK(chronicle::Revision() != revision);
    DOCTEST_CHECK(chronicle::Unshown(0) == 0);
    DOCTEST_CHECK(chronicle::Unshown(2) == chronicle::MAX_ENTRIES / 2);
    DOCTEST_CHECK(chronicle::Has_New(0, false) == 0);
    DOCTEST_CHECK(chronicle::Has_New(2, false) == 0);  // a computer keeps none, whatever is held for it

    // Cut to the bounds: a long value and too many values.
    chronicle::s_entry big;
    big.player = 0;
    big.key = "k";
    for (int32_t i = 0; i < chronicle::MAX_ARGS + 3; ++i) big.args.emplace_back("n", std::string(300, 'x'));
    chronicle::Push(big);
    DOCTEST_CHECK(static_cast<int32_t>(Last_()->args.size()) == chronicle::MAX_ARGS);
    DOCTEST_CHECK(static_cast<int32_t>(Last_()->args[0].second.size()) == chronicle::MAX_STRING);
}

DOCTEST_TEST_CASE("the galaxy's news reaches the human that may read it, about the human in its own group") {
    s_chronicle_scope scope;
    test::s_game_state state;
    Setup_(&state);
    news::Add(news::KIND_WAR, 1, 3, 0);  // two empires the human knows
    DOCTEST_REQUIRE(chronicle::Count() == 1);
    DOCTEST_CHECK(Last_()->group == chronicle::GROUP_GALAXY);
    DOCTEST_CHECK(chronicle::Game(*Last_()) == "The Bbbb declared war on the Dddd.");
    news::Add(news::KIND_WAR, 3, 0, 0);
    DOCTEST_CHECK(Last_()->key == "chronicle.news.war_on_you");
    news::Add(news::KIND_WAR, 1, 3, race_taste::FOE_STRONGEST);
    DOCTEST_CHECK(chronicle::Game(*Last_()) == "The Bbbb declared war on the Dddd. Their motive: the strongest fleet among the neighbours.");
    news::Add(news::KIND_WAR, 1, 0, race_taste::FOE_NEAREST);
    DOCTEST_CHECK(chronicle::Game(*Last_()) == "The Bbbb declared war on you. Their motive: the nearest neighbour.");
    DOCTEST_CHECK(Last_()->group == chronicle::GROUP_YOU);
    news::Add(news::KIND_WAR, 1, 3, race_taste::FOE_FEUD);
    DOCTEST_CHECK(chronicle::Game(*Last_()) == "The Bbbb declared war on the Dddd. Their motive: an old feud.");
    news::Add(news::KIND_WAR, 1, 3, race_taste::FOE_SUREST + 16 * 55);
    DOCTEST_CHECK(chronicle::Game(*Last_()) == "The Bbbb declared war on the Dddd. Their motive: a chance of 55% to gain colonies by the sums.");
    news::Add(news::KIND_PEACE, 1, 3, 0 + 2);
    DOCTEST_CHECK(Last_()->key == "chronicle.news.peace_by");
    news::Add(news::KIND_PEACE, 0, 1, 0);
    DOCTEST_CHECK(chronicle::Game(*Last_()) == "You made peace with the Bbbb.");
    news::Add(news::KIND_COLONY_TAKEN, 1, 0, 0);
    DOCTEST_CHECK(chronicle::Game(*Last_()) == "The Bbbb took your colony at Sol.");
    const int32_t before = chronicle::Count();
    news::Add(news::KIND_ELIMINATED, 2, -1, 0);         // an empire the human never met
    news::Add(news::KIND_COLONY_FOUNDED, 1, -1, 0);     // founded colonies are not copied
    news::Add(news::KIND_EYES_ON, 1, 3, 0, 3);          // private to empire 3
    DOCTEST_CHECK(chronicle::Count() == before);
    news::Add(news::KIND_EYES_ON, 1, 0, 0, 0);          // the human's own spies
    DOCTEST_CHECK(Last_()->key == "chronicle.news.eyes_on_you");
    news::Add(news::KIND_COUNCIL, -1, -1, 0);           // galaxy-wide
    DOCTEST_CHECK(Last_()->key == "chronicle.news.council_none");
    chronicle::enabled = false;
    news::Add(news::KIND_WAR, 1, 3, 0);
    DOCTEST_CHECK(chronicle::Count() == before + 2);
}

DOCTEST_TEST_CASE("the save section round trips, is written only with lines, and bad payloads are refused") {
    s_chronicle_scope scope;
    test::s_game_state state;
    Setup_(&state);
    const SAVEGAME::s_rules_section* section = SAVEGAME::Find_Rules_Section(SAVEGAME::SECTION_TYPE_CHRONICLE);
    DOCTEST_REQUIRE(section != nullptr);
    DOCTEST_CHECK_FALSE(section->has_state());
    chronicle::Add(0, chronicle::GROUP_COLONIES, "chronicle.news.war", {{"name", "Bbbb"}, {"other", ""}});
    MOX::stardate = 35101;
    chronicle::Add(0, chronicle::GROUP_GALAXY, "chronicle.news.council_none");
    chronicle::Mark_Shown(0);
    chronicle::Add(0, chronicle::GROUP_YOU, "chronicle.news.war_on_you", {{"name", "Dddd"}});
    DOCTEST_CHECK(section->has_state());
    const uint32_t size = chronicle::Save_Size();
    auto buffer = std::make_unique<uint8_t[]>(size);
    SERIAL::Writer_ writer(buffer.get(), size, "test overflow");
    chronicle::Write_Save(&writer);
    DOCTEST_REQUIRE(writer.Length() == size);
    chronicle::Clear();
    {
        SERIAL::Reader_ reader(buffer.get(), size, "test underflow", true);
        std::string error;
        DOCTEST_REQUIRE(chronicle::Parse_Save(&reader, &error));
        DOCTEST_CHECK(chronicle::Empty());  // not committed yet
        chronicle::Commit_Save();
    }
    DOCTEST_REQUIRE(chronicle::Count() == 3);
    DOCTEST_CHECK(chronicle::Nth(0)->stardate == 35100);
    DOCTEST_CHECK(chronicle::Nth(0)->group == chronicle::GROUP_COLONIES);
    DOCTEST_CHECK(chronicle::Nth(0)->args.size() == 2);
    DOCTEST_CHECK(chronicle::Nth(0)->args[1].second.empty());
    DOCTEST_CHECK(chronicle::Nth(1)->shown);
    DOCTEST_CHECK(chronicle::Nth(1)->args.empty());
    DOCTEST_CHECK_FALSE(chronicle::Nth(2)->shown);
    DOCTEST_CHECK(chronicle::Game(*chronicle::Nth(2)) == "The Dddd declared war on you.");

    std::string error;
    buffer[0] = 9;  // the version
    SERIAL::Reader_ bad_version(buffer.get(), size, "test underflow", true);
    DOCTEST_CHECK_FALSE(chronicle::Parse_Save(&bad_version, &error));
    buffer[0] = 1;
    SERIAL::Reader_ short_one(buffer.get(), size - 1, "test underflow", true);
    DOCTEST_CHECK_FALSE(chronicle::Parse_Save(&short_one, &error));
    buffer[2] = 0xFF;  // the count
    buffer[3] = 0xFF;
    SERIAL::Reader_ too_many(buffer.get(), size, "test underflow", true);
    DOCTEST_CHECK_FALSE(chronicle::Parse_Save(&too_many, &error));
    chronicle::Commit_Save();  // nothing pending: the lines stay
    DOCTEST_CHECK(chronicle::Count() == 3);
}

}
