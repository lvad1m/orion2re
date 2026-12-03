#include "pch.h"

#include "doctest/doctest.h"

#include "game/text_language.h"

DOCTEST_TEST_CASE("the twin table maps both ways, case-insensitively, and unknown names pass through") {
    DOCTEST_CHECK(std::string(text_language::Twin_Name("estrings.lbx")) == "estrruss.lbx");
    DOCTEST_CHECK(std::string(text_language::Twin_Name("ESTRINGS.LBX")) == "estrruss.lbx");
    DOCTEST_CHECK(std::string(text_language::Twin_Name("Fonts.lbx")) == "fntsr.lbx");
    DOCTEST_CHECK(std::string(text_language::Twin_Name("rstring0.lbx")) == "rstrrus0.lbx");
    DOCTEST_CHECK(std::string(text_language::Twin_Name("hestrngs.lbx")) == "hrstrngs.lbx");
    DOCTEST_CHECK(std::string(text_language::Original_Name("JIMTXTR.LBX")) == "jimtext.lbx");
    DOCTEST_CHECK(std::string(text_language::Original_Name("crdtsru.lbx")) == "credits.lbx");
    DOCTEST_CHECK(text_language::Twin_Name("combat.lbx") == nullptr);
    DOCTEST_CHECK(text_language::Twin_Name("estrruss.lbx") == nullptr);
    DOCTEST_CHECK(text_language::Original_Name("combat.lbx") == nullptr);
    DOCTEST_CHECK(text_language::Twin_Name(nullptr) == nullptr);

    // Every table entry round-trips.
    static const char* const originals[] = {"antarmsg", "billtex2", "billtext", "councmsg", "credits", "diplomse",
        "estrings", "eventmsg", "fonts", "herodata", "help", "hestrngs", "jimtext", "jimtext2", "kentext", "kentext1",
        "maintext", "racename", "racestuf", "rstring0", "shipname", "skildesc", "starname", "techdesc", "techname"};
    for (const char* name : originals) {
        const std::string original = std::string(name) + ".lbx";
        const char* twin = text_language::Twin_Name(original.c_str());
        DOCTEST_REQUIRE(twin != nullptr);
        DOCTEST_CHECK(original == text_language::Original_Name(twin));
    }
}

DOCTEST_TEST_CASE("From_Utf8 writes Cyrillic as CP866 and everything unknown as a question mark") {
    std::string bytes;
    DOCTEST_CHECK(text_language::From_Utf8("Hello, world 123", &bytes));
    DOCTEST_CHECK(bytes == "Hello, world 123");

    DOCTEST_CHECK(text_language::From_Utf8("\xD0\x90\xD0\xAF", &bytes)); // АЯ
    DOCTEST_CHECK(bytes == "\x80\x9F");
    DOCTEST_CHECK(text_language::From_Utf8("\xD0\xB0\xD0\xBF\xD1\x80\xD1\x8F", &bytes)); // апря
    DOCTEST_CHECK(bytes == "\xA0\xAF\xE0\xEF");
    DOCTEST_CHECK(text_language::From_Utf8("\xD0\x81\xD1\x91", &bytes)); // Её
    DOCTEST_CHECK(bytes == "\xF0\xF1");
    DOCTEST_CHECK(text_language::From_Utf8("\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82 1", &bytes)); // Привет 1
    DOCTEST_CHECK(bytes == "\x8F\xE0\xA8\xA2\xA5\xE2 1");

    // Pseudographics: box drawing and block elements.
    DOCTEST_CHECK(text_language::From_Utf8("\xE2\x94\x80\xE2\x95\x94\xE2\x96\x88", &bytes)); // ─ ╔ █
    DOCTEST_CHECK(bytes == "\xC4\xC9\xDB");

    // Unknown characters (an accent, a Chinese character, a bare continuation byte).
    DOCTEST_CHECK_FALSE(text_language::From_Utf8("a\xC3\xA9" "b", &bytes));
    DOCTEST_CHECK(bytes == "a?b");
    DOCTEST_CHECK_FALSE(text_language::From_Utf8("\xE4\xB8\xAD", &bytes));
    DOCTEST_CHECK(bytes == "?");
    DOCTEST_CHECK_FALSE(text_language::From_Utf8("x\x80y", &bytes));
    DOCTEST_CHECK(bytes == "x?y");
}

DOCTEST_TEST_CASE("Cp866_From_Codepoint covers the full Russian alphabet") {
    uint8_t byte = 0;
    int mapped = 0;
    for (uint32_t cp = 0x0410; cp <= 0x044F; ++cp) {
        DOCTEST_CHECK(text_language::Cp866_From_Codepoint(cp, &byte));
        ++mapped;
    }
    DOCTEST_CHECK(mapped == 64);
    DOCTEST_CHECK_FALSE(text_language::Cp866_From_Codepoint(0x0402, &byte));
    DOCTEST_CHECK_FALSE(text_language::Cp866_From_Codepoint(0x00E9, &byte));
}

DOCTEST_TEST_CASE("placeholders: 0x80 + n in the original texts, 0xB0 + n in the Russian twins; letters stay letters") {
    // The original rule: 0x80..0x9F are codes.
    DOCTEST_CHECK(text_language::Placeholder_Code(0x80, false) == 0x80);
    DOCTEST_CHECK(text_language::Placeholder_Code(0x95, false) == 0x95);
    DOCTEST_CHECK(text_language::Placeholder_Code(0xB2, false) == 0);
    DOCTEST_CHECK(text_language::Placeholder_Code('A', false) == 0);
    // The twins: the same codes moved by 0x30; the Cyrillic capitals A..Ja (0x80..0x9F) are letters.
    DOCTEST_CHECK(text_language::Placeholder_Code(0xB0, true) == 0x80);
    DOCTEST_CHECK(text_language::Placeholder_Code(0xB2, true) == 0x82);
    DOCTEST_CHECK(text_language::Placeholder_Code(0xC5, true) == 0x95);
    DOCTEST_CHECK(text_language::Placeholder_Code(0xCF, true) == 0x9F);
    DOCTEST_CHECK(text_language::Placeholder_Code(0x8C, true) == 0);  // the letter M of "Mogushchestvennaja"
    DOCTEST_CHECK(text_language::Placeholder_Code(0x80, true) == 0);
    DOCTEST_CHECK(text_language::Placeholder_Code(0xAE, true) == 0);
    DOCTEST_CHECK(text_language::Placeholder_Code(0xD0, true) == 0);
    // Before any twin is opened the texts are the originals.
    text_language::Reset();
    DOCTEST_CHECK_FALSE(text_language::Russian_Codes());
    DOCTEST_CHECK(text_language::Placeholder(0x80) == 0x80);
}

DOCTEST_TEST_CASE("Capital: ASCII always, CP866 Cyrillic only with the Russian rule") {
    DOCTEST_CHECK(text_language::Capital('t', false) == 'T');
    DOCTEST_CHECK(text_language::Capital('T', false) == 'T');
    DOCTEST_CHECK(text_language::Capital(static_cast<char>(0xA8), false) == static_cast<char>(0xA8));
    DOCTEST_CHECK(text_language::Capital(static_cast<char>(0xA0), true) == static_cast<char>(0x80));  // a
    DOCTEST_CHECK(text_language::Capital(static_cast<char>(0xAF), true) == static_cast<char>(0x8F));  // p
    DOCTEST_CHECK(text_language::Capital(static_cast<char>(0xE0), true) == static_cast<char>(0x90));  // r
    DOCTEST_CHECK(text_language::Capital(static_cast<char>(0xEF), true) == static_cast<char>(0x9F));  // ja
    DOCTEST_CHECK(text_language::Capital(static_cast<char>(0xF1), true) == static_cast<char>(0xF0));  // jo
    DOCTEST_CHECK(text_language::Capital(static_cast<char>(0x8C), true) == static_cast<char>(0x8C));  // already capital
    DOCTEST_CHECK(text_language::Capital(' ', true) == ' ');
}
