#include "pch.h"

#include "doctest/doctest.h"
#include "../fixtures/game_state.h"
#include "../fixtures/texts_fixture.h"
#include "game/choices.h"
#include "game/mentat.h"
#include "game/orders.h"
#include "yyjson.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <map>
#include <set>
#include <vector>
#include <string>

namespace {
    struct s_texts_scope {
        test::s_saved_value<uint8_t> language{text_language::language};
        s_texts_scope() { texts::Reset(); }
        ~s_texts_scope() { texts::Reset(); }
    };

    void Flatten_(yyjson_val* value, const std::string& prefix, std::map<std::string, std::string>* out) {
        if (yyjson_is_obj(value)) {
            size_t i, count;
            yyjson_val *key, *child;
            yyjson_obj_foreach(value, i, count, key, child) {
                Flatten_(child, prefix.empty() ? std::string(yyjson_get_str(key)) : prefix + "." + yyjson_get_str(key), out);
            }
        } else if (yyjson_is_str(value)) {
            (*out)[prefix] = std::string(yyjson_get_str(value), yyjson_get_len(value));
        } else {
            DOCTEST_FAIL("a text value that is not a string: " << prefix);
        }
    }

    std::map<std::string, std::string> Read_Flat_(const char* name) {
        const std::string source = test::Read_Base_Text_File(name);
        DOCTEST_REQUIRE_MESSAGE(!source.empty(), test::Base_Texts_Dir().string() << "/" << name);
        yyjson_read_err error{};
        yyjson_doc* doc = yyjson_read_opts(const_cast<char*>(source.data()), source.size(), YYJSON_READ_JSON5, nullptr, &error);
        DOCTEST_REQUIRE_MESSAGE(doc != nullptr, name << ": " << error.msg << " at " << error.pos);
        std::map<std::string, std::string> flat;
        Flatten_(yyjson_doc_get_root(doc), std::string(), &flat);
        yyjson_doc_free(doc);
        return flat;
    }

    std::set<std::string> Placeholders_(const std::string& text) {
        std::set<std::string> names;
        for (size_t i = text.find('{'); i != std::string::npos; i = text.find('{', i + 1)) {
            const size_t close = text.find('}', i);
            if (close == std::string::npos) break;
            names.insert(text.substr(i + 1, close - i - 1).substr(0, text.substr(i + 1, close - i - 1).find('|')));
        }
        return names;
    }

    // The forms of every plural placeholder {name|a|b|...} in the text: the number of forms of each.
    std::vector<size_t> Plural_Form_Counts_(const std::string& text) {
        std::vector<size_t> counts;
        for (size_t i = text.find('{'); i != std::string::npos; i = text.find('{', i + 1)) {
            const size_t close = text.find('}', i);
            if (close == std::string::npos) break;
            const std::string body = text.substr(i + 1, close - i - 1);
            if (body.find('|') != std::string::npos) counts.push_back(static_cast<size_t>(std::count(body.begin(), body.end(), '|')));
        }
        return counts;
    }

    // The text with every placeholder replaced by its worst-case value: names 14 characters, numbers 5 digits.
    std::string Worst_Case_(const std::string& text) {
        static const std::set<std::string> long_names = {"place", "name", "race"};
        std::string result;
        for (size_t i = 0; i < text.size();) {
            const size_t close = text[i] == '{' ? text.find('}', i) : std::string::npos;
            if (close == std::string::npos) {
                result += text[i++];
                continue;
            }
            const std::string body = text.substr(i + 1, close - i - 1);
            const size_t bar = body.find('|');
            if (bar != std::string::npos) {
                // a plural placeholder: five digits, a space and the longest form
                size_t longest = 0;
                for (size_t from = bar + 1; from <= body.size();) {
                    size_t next = body.find('|', from);
                    if (next == std::string::npos) next = body.size();
                    longest = std::max(longest, next - from);
                    from = next + 1;
                }
                result += std::string(5, '9') + ' ' + std::string(longest, 'W');
            } else {
                result += long_names.count(body) ? std::string(14, 'W') : std::string(5, '9');
            }
            i = close + 1;
        }
        return result;
    }
} // namespace

DOCTEST_TEST_SUITE("texts") {

DOCTEST_TEST_CASE("Get: the current language, else English, else the key")
{
    s_texts_scope scope;
    DOCTEST_REQUIRE(texts::Load_Source(text_language::LANGUAGE_EN, R"({a: {b: "Hello {x}"}, only_en: "English only"})"));
    DOCTEST_REQUIRE(texts::Load_Source(text_language::LANGUAGE_RU, R"({a: {b: "Привет {x}"}})"));
    text_language::language = text_language::LANGUAGE_EN;
    DOCTEST_CHECK(std::string(texts::Get("a.b")) == "Hello {x}");
    DOCTEST_CHECK(std::string(texts::Get("only_en")) == "English only");
    text_language::language = text_language::LANGUAGE_RU;
    DOCTEST_CHECK(std::string(texts::Get("a.b")) == "\x8F\xE0\xA8\xA2\xA5\xE2 {x}");  // CP866
    DOCTEST_CHECK(std::string(texts::Get("only_en")) == "English only");  // a missing Russian key falls back to English
    DOCTEST_CHECK(std::string(texts::Get("no.such.key")) == "no.such.key");
    DOCTEST_CHECK(std::string(texts::Get("no.such.key")) == "no.such.key");
}

DOCTEST_TEST_CASE("Load_Source: a later text replaces the same keys; a broken text changes nothing")
{
    s_texts_scope scope;
    text_language::language = text_language::LANGUAGE_EN;
    DOCTEST_REQUIRE(texts::Load_Source(text_language::LANGUAGE_EN, R"({a: "base", b: "kept"})"));
    DOCTEST_REQUIRE(texts::Load_Source(text_language::LANGUAGE_EN, R"({a: "mod"})"));
    DOCTEST_CHECK(std::string(texts::Get("a")) == "mod");
    DOCTEST_CHECK(std::string(texts::Get("b")) == "kept");
    DOCTEST_CHECK_FALSE(texts::Load_Source(text_language::LANGUAGE_EN, R"({a: "broken", )"));
    DOCTEST_CHECK_FALSE(texts::Load_Source(text_language::LANGUAGE_EN, R"(["not", "an object"])"));
    DOCTEST_CHECK(std::string(texts::Get("a")) == "mod");
    // A broken Russian file leaves English in force.
    DOCTEST_CHECK_FALSE(texts::Load_Source(text_language::LANGUAGE_RU, "{ nonsense"));
    text_language::language = text_language::LANGUAGE_RU;
    DOCTEST_CHECK(std::string(texts::Get("a")) == "mod");
}

DOCTEST_TEST_CASE("Format: named placeholders, reordered, unknown ones kept, no printf")
{
    s_texts_scope scope;
    DOCTEST_REQUIRE(texts::Load_Source(text_language::LANGUAGE_EN, R"({t: "{a} then {b} and {a} again {c} 100% %d %s {", u: "{b}-{a}", v: "x{e}y"})"));
    char out[128];
    texts::Format(out, sizeof(out), "t", {{"a", "1"}, {"b", "two"}});
    DOCTEST_CHECK(std::string(out) == "1 then two and 1 again {c} 100% %d %s {");  // unknown {c} stays as written
    texts::Format(out, sizeof(out), "u", {{"a", "1"}, {"b", "2"}, {"unused", "3"}});
    DOCTEST_CHECK(std::string(out) == "2-1");
    texts::Format(out, sizeof(out), "v", {{"e", ""}});
    DOCTEST_CHECK(std::string(out) == "xy");  // an empty value leaves the placeholder empty
    char small[6];
    texts::Format(small, sizeof(small), "t", {{"a", "1"}, {"b", "two"}});
    DOCTEST_CHECK(std::string(small) == "1 the");  // cut, terminated
    texts::Format(out, sizeof(out), "missing.key", {{"a", "1"}});
    DOCTEST_CHECK(std::string(out) == "missing.key");
}

DOCTEST_TEST_CASE("Format: the plural placeholder {name|form1|form2|form3}")
{
    s_texts_scope scope;
    DOCTEST_REQUIRE(texts::Load_Source(text_language::LANGUAGE_EN, R"({t: "in {n|turn|turns}", u: "{n|a|b|c}", f: "{n|only}", x: "{n|a|b} {n}", odd: "{n|a|b", odd2: "{ {n|a|b}", unk: "{k|a|b}"})"));
    char out[128];
    auto format = [&](const char* key, const char* value) {
        texts::Format(out, sizeof(out), key, {{"n", value}});
        return std::string(out);
    };
    text_language::language = text_language::LANGUAGE_RU;
    const struct { const char* n; const char* form; } ru[] = {{"0", "c"}, {"1", "a"}, {"2", "b"}, {"4", "b"}, {"5", "c"}, {"11", "c"}, {"12", "c"}, {"14", "c"},
        {"21", "a"}, {"22", "b"}, {"25", "c"}, {"101", "a"}, {"111", "c"}, {"-1", "a"}, {"-2", "b"}};
    for (const auto& row : ru) {
        DOCTEST_CAPTURE(row.n);
        DOCTEST_CHECK(format("u", row.n) == std::string(row.n) + " " + row.form);
    }
    text_language::language = text_language::LANGUAGE_EN;
    DOCTEST_CHECK(format("t", "0") == "in 0 turns");
    DOCTEST_CHECK(format("t", "1") == "in 1 turn");
    DOCTEST_CHECK(format("t", "2") == "in 2 turns");
    DOCTEST_CHECK(format("t", "-1") == "in -1 turn");
    DOCTEST_CHECK(format("u", "5") == "5 b");  // English uses the first two forms
    DOCTEST_CHECK(format("u", "1") == "1 a");
    text_language::language = text_language::LANGUAGE_RU;
    DOCTEST_CHECK(format("f", "2") == "2 only");  // fewer forms: the last one given
    DOCTEST_CHECK(format("u", "many") == "many c");  // not an integer: the value and the last form
    DOCTEST_CHECK(format("u", "") == " c");
    DOCTEST_CHECK(format("x", "3") == "3 b 3");  // a plain {n} stays plain
    DOCTEST_CHECK(format("odd", "3") == "{n|a|b");  // unclosed: left as written
    DOCTEST_CHECK(format("odd2", "3") == "{ 3 b");  // no nesting: the inner placeholder works, the stray brace stays
    DOCTEST_CHECK(format("unk", "3") == "{k|a|b}");  // an unknown name stays as written
    // Expand and Format_Utf8 share the rule.
    char utf8[64];
    texts::Format_Utf8(utf8, sizeof(utf8), "u", {{"n", "3"}});
    DOCTEST_CHECK(std::string(utf8) == "3 b");
    DOCTEST_CHECK(texts::Expand("u", {{"n", "5"}}, false) == "5 c");
}

DOCTEST_TEST_CASE("the shipped text files: Russian keys and placeholders match English, CP866 clean, every choice text fits")
{
    s_texts_scope scope;
    const std::map<std::string, std::string> en = Read_Flat_("en.json5");
    const std::map<std::string, std::string> ru = Read_Flat_("ru.json5");
    DOCTEST_CHECK(en.size() > 20);
    for (const auto& [key, text] : ru) {
        DOCTEST_CAPTURE(key);
        const auto english = en.find(key);
        DOCTEST_REQUIRE(english != en.end());
        const std::set<std::string> allowed = Placeholders_(english->second);
        for (const std::string& name : Placeholders_(text)) {
            DOCTEST_CAPTURE(name);
            DOCTEST_CHECK(allowed.count(name) == 1);
        }
        std::string bytes;
        DOCTEST_CHECK(text_language::From_Utf8(text, &bytes));
        DOCTEST_CHECK(bytes.find('?') == std::string::npos);
        for (const size_t bars : Plural_Form_Counts_(text)) DOCTEST_CHECK(bars == 3);  // three forms in Russian
    }
    for (const auto& [key, text] : en) {
        DOCTEST_CAPTURE(key);
        for (const size_t bars : Plural_Form_Counts_(text)) DOCTEST_CHECK(bars == 2);  // two forms in English
    }
    // Every English key has a Russian one, so the Russian window is whole.
    for (const auto& [key, text] : en) {
        DOCTEST_CAPTURE(key);
        DOCTEST_CHECK(ru.count(key) == 1);
    }
    choices::s_text sizes;
    for (const std::map<std::string, std::string>* table : {&en, &ru}) {
        for (const auto& [key, text] : *table) {
            if (key.rfind("choices.", 0) != 0) continue;
            std::string bytes;
            text_language::From_Utf8(Worst_Case_(text), &bytes);
            size_t capacity = 0;
            if (key.size() >= 6 && key.compare(key.size() - 6, 6, ".title") == 0) capacity = sizeof(sizes.title);
            else if (key.size() >= 5 && key.compare(key.size() - 5, 5, ".body") == 0) capacity = sizeof(sizes.body);
            else if (key.find(".option") != std::string::npos) capacity = sizeof(sizes.option[0]);
            else continue;  // the colony fallback and other small pieces are checked through their users
            DOCTEST_CAPTURE(key);
            DOCTEST_CAPTURE(bytes.size());
            DOCTEST_CHECK(bytes.size() < capacity);
        }
    }
}


DOCTEST_TEST_CASE("the mentat's names of what a colony builds: no two orders share one")
{
    // The Russian mentat called the plain spy by the name of the Resident, an agent of another kind and price.
    for (const char* name : {"en.json5", "ru.json5", "de.json5", "fr.json5"}) {
        std::map<std::string, std::string> seen;
        for (const auto& [key, text] : Read_Flat_(name)) {
            const bool agent = key.rfind("spy_units.", 0) == 0 && key.size() > 5 && key.compare(key.size() - 5, 5, ".name") == 0;
            if (!agent && key.rfind("mentat.item.", 0) != 0) continue;
            const auto [first, fresh] = seen.emplace(text, key);
            DOCTEST_CHECK_MESSAGE(fresh, name << ": " << key << " and " << first->second << " are both \"" << text << "\"");
        }
        DOCTEST_CHECK(seen.size() >= 11);
    }
}

DOCTEST_TEST_CASE("the action texts (actions.*): the panel's keys exist in both languages, natural Russian marks only")
{
    s_texts_scope scope;
    const std::map<std::string, std::string> en = Read_Flat_("en.json5");
    const std::map<std::string, std::string> ru = Read_Flat_("ru.json5");
    std::vector<std::string> keys = {"actions.tab.mentat", "actions.tab.spy", "actions.tab.diplomacy", "actions.mentat_off",
        "actions.no_human", "actions.diplomacy.help", "actions.diplomacy.none", "actions.diplomacy.empire_line", "actions.diplomacy.button_do",
        "actions.diplomacy.yes", "actions.diplomacy.no", "actions.diplomacy.answer.ok", "actions.diplomacy.answer.refused",
        "actions.diplomacy.answer.done", "actions.spy.none", "actions.spy.own_header", "actions.spy.own_help",
        "actions.spy.mode.normal", "actions.spy.mode.heightened", "actions.spy.mode.witch_hunt", "actions.spy.mode_detail", "actions.show_unavailable", "actions.hidden_count",
        "actions.spy.empire_line", "actions.spy.network_line", "actions.spy.ops_header", "actions.spy.op_line",
        "actions.spy.estimate_note", "actions.spy.button_order", "actions.spy.blame", "actions.spy.blame_none",
        "actions.spy.smear_name", "actions.spy.smear_desc", "actions.spy.orders_header", "actions.spy.orders_none",
        "actions.spy.orders_note", "actions.spy.order_line", "actions.spy.order_left", "actions.spy.button_cancel"};
    for (const char* op : {"unrest", "kill_scientist", "bribery", "frame_leader", "data", "false_flag", "assassination",
             "poison_feast", "sabotage_shipyard", "sabotage_research", "sabotage_food", "sabotage_trade", "strike", "poison_water"}) {
        keys.push_back(std::string("actions.spy.op.") + op + ".name");
        keys.push_back(std::string("actions.spy.op.") + op + ".desc");
    }
    for (const char* status : {"rival_is", "rival_of_us", "pact", "guard_yours", "guard_theirs", "embargo_on", "embargo_by_council",
             "embargo_you", "treaties"}) {
        keys.push_back(std::string("actions.diplomacy.status.") + status);
    }
    for (const char* act : {"rival", "rival_drop", "pact", "pact_end", "guarantee", "guarantee_end", "embargo", "embargo_join",
             "embargo_leave"}) {
        keys.push_back(std::string("actions.diplomacy.") + act + ".name");
        keys.push_back(std::string("actions.diplomacy.") + act + ".desc");
    }
    for (int32_t why = orders::DIP_OFF; why <= orders::DIP_REFUSE_FAITH; ++why) {
        keys.push_back(orders::Dip_Key(static_cast<orders::e_dip_why>(why)));
    }
    for (int32_t why = orders::WHY_OFF; why <= orders::WHY_SMEAR_WAIT; ++why) {
        keys.push_back(orders::Why_Key(static_cast<orders::e_why>(why)));
    }
    for (const std::string& key : keys) {
        DOCTEST_CAPTURE(key);
        DOCTEST_CHECK(en.count(key) == 1);
        DOCTEST_CHECK(ru.count(key) == 1);
    }
    for (const auto& [key, text] : ru) {
        if (key.rfind("actions.", 0) != 0) continue;
        DOCTEST_CAPTURE(key);
        for (const char* bad : {"\xD1\x91", "\xD0\x81", "\xC2\xAB", "\xC2\xBB", "\xE2\x80\x94"}) {  // yo, Yo, guillemets, em dash (UTF-8 bytes)
            DOCTEST_CHECK(text.find(bad) == std::string::npos);
        }
    }
    for (const auto& [key, text] : en) {
        if (key.rfind("actions.", 0) != 0) continue;
        DOCTEST_CAPTURE(key);
        DOCTEST_CHECK(text.find("\xE2\x80\x94") == std::string::npos);  // em dash
    }
}

}


DOCTEST_TEST_CASE("the mechanics texts (mechanics.*): every mechanic of the launcher's list has a title and a body in both languages")
{
    s_texts_scope scope;
    const std::map<std::string, std::string> en = Read_Flat_("en.json5");
    const std::map<std::string, std::string> ru = Read_Flat_("ru.json5");
    // The launcher's list (tools/launcher/mechanics.json5), in its order, is the table of the Help tab.
    const std::filesystem::path list_path = test::Base_Texts_Dir().parent_path().parent_path().parent_path() / "tools" / "launcher" / "mechanics.json5";
    std::ifstream in(list_path, std::ios::binary);
    DOCTEST_REQUIRE_MESSAGE(in.good(), list_path.string());
    std::ostringstream buffer;
    buffer << in.rdbuf();
    const std::string source = buffer.str();
    yyjson_read_err error{};
    yyjson_doc* doc = yyjson_read_opts(const_cast<char*>(source.data()), source.size(), YYJSON_READ_JSON5, nullptr, &error);
    DOCTEST_REQUIRE_MESSAGE(doc != nullptr, error.msg);
    std::vector<std::string> listed;
    std::set<std::string> categories;
    yyjson_val* category_list = yyjson_obj_get(yyjson_doc_get_root(doc), "categories");
    size_t ci, cn;
    yyjson_val* category;
    yyjson_arr_foreach(category_list, ci, cn, category) {
        categories.insert(yyjson_get_str(yyjson_obj_get(category, "id")));
        size_t si, sn;
        yyjson_val* setting;
        yyjson_arr_foreach(yyjson_obj_get(category, "settings"), si, sn, setting) {
            listed.push_back(std::string(yyjson_get_str(yyjson_obj_get(setting, "namespace"))) + "." + yyjson_get_str(yyjson_obj_get(setting, "name")));
        }
    }
    yyjson_doc_free(doc);
    DOCTEST_CHECK(listed.size() > 60);
    DOCTEST_CHECK(listed == mentat::All_Mechanics());
    for (const std::string& mechanic : listed) {
        DOCTEST_CAPTURE(mechanic);
        DOCTEST_CHECK(categories.count(mentat::Mechanic_Category(mechanic)) == 1);
        for (const std::map<std::string, std::string>* table : {&en, &ru}) {
            for (const char* part : {".title", ".body"}) {
                const std::string key = "mechanics." + mechanic + part;
                DOCTEST_CAPTURE(key);
                const auto found = table->find(key);
                DOCTEST_REQUIRE(found != table->end());
                const std::string& text = found->second;
                DOCTEST_CHECK(text.size() > 3);
                DOCTEST_CHECK(text.find('{') == std::string::npos);  // no placeholders: these are plain explanations
                DOCTEST_CHECK(text.find("\xE2\x80\x94") == std::string::npos);  // no em dash
                if (table == &ru) {
                    for (const char* bad : {"\xD1\x91", "\xD0\x81", "\xC2\xAB", "\xC2\xBB"}) DOCTEST_CHECK(text.find(bad) == std::string::npos);
                    std::string bytes;
                    DOCTEST_CHECK(text_language::From_Utf8(text, &bytes));  // CP866 clean
                    DOCTEST_CHECK(bytes.find('?') == std::string::npos);
                }
            }
        }
    }
    for (const std::string& category_id : categories) {
        DOCTEST_CAPTURE(category_id);
        DOCTEST_CHECK(en.count("mechanics.category." + category_id) == 1);
        DOCTEST_CHECK(ru.count("mechanics.category." + category_id) == 1);
    }
    for (const char* ui : {"tab", "count", "search", "none", "no_match", "intro", "what_tip"}) {
        DOCTEST_CAPTURE(ui);
        DOCTEST_CHECK(en.count(std::string("mechanics.ui.") + ui) == 1);
        DOCTEST_CHECK(ru.count(std::string("mechanics.ui.") + ui) == 1);
    }
}

namespace {
    // The letters the German and French game fonts draw besides ASCII letters and digits: the original releases put
    // them on ASCII positions (estrGERM.lbx writes "n[chste" for "nächste", EVENTMSF.lbx "o}" for "où"), so the ASCII punctuation on those
    // positions is not drawable either. The same tables as tools/texts_l10n.py (LANGUAGES, PUNCTUATION).
    const std::set<uint32_t>& Font_Letters_(const std::string& language) {
        static const std::set<uint32_t> german = {0xE4, 0xF6, 0xFC, 0xC4, 0xD6, 0xDC, 0xDF};                 // ä ö ü Ä Ö Ü ß
        static const std::set<uint32_t> french = {0xE9, 0xE8, 0xEA, 0xE0, 0xE2, 0xE7, 0xEF, 0xEE, 0xF4, 0xFB, 0xF9};  // é è ê à â ç ï î ô û ù
        return language == "de" ? german : french;
    }

    // The drawn part of a text: the placeholder names removed (their plural forms stay), and the setting names with
    // underscores that the English text has (diplomacy council_bribery) removed.
    std::string Drawn_Part_(const std::string& text, const std::string& english) {
        std::string drawn;
        for (size_t i = 0; i < text.size();) {
            const size_t close = text[i] == '{' ? text.find('}', i) : std::string::npos;
            if (close == std::string::npos) {
                drawn += text[i++];
                continue;
            }
            const std::string body = text.substr(i + 1, close - i - 1);
            const size_t bar = body.find('|');
            if (bar != std::string::npos) {
                std::string forms = body.substr(bar + 1);
                std::replace(forms.begin(), forms.end(), '|', ' ');  // the bar between the forms is not drawn
                drawn += forms;
            }
            i = close + 1;
        }
        for (size_t start = 0; start < english.size();) {
            const size_t under = english.find('_', start);
            if (under == std::string::npos) break;
            size_t from = under, to = under;
            while (from > 0 && (std::isalnum((unsigned char)english[from - 1]) || english[from - 1] == '_')) --from;
            while (to < english.size() && (std::isalnum((unsigned char)english[to]) || english[to] == '_')) ++to;
            const std::string identifier = english.substr(from, to - from);
            for (size_t at = drawn.find(identifier); at != std::string::npos; at = drawn.find(identifier)) drawn.erase(at, identifier.size());
            start = to;
        }
        return drawn;
    }

    // The characters of a UTF-8 text the language's font cannot draw (empty when all are drawable).
    std::string Undrawable_(const std::string& drawn, const std::string& language) {
        static const std::string punctuation = " !\"%'()+,-./:;?\n";
        std::string bad;
        for (size_t i = 0; i < drawn.size();) {
            uint32_t codepoint = 0;
            const size_t length = text_language::Decode_Utf8(drawn, i, &codepoint);
            if (length == 0) return "malformed UTF-8";
            const bool ascii_ok = codepoint < 0x80 && (std::isalnum((int)codepoint) || punctuation.find((char)codepoint) != std::string::npos);
            if (!ascii_ok && Font_Letters_(language).count(codepoint) == 0) bad += drawn.substr(i, length);
            i += length;
        }
        return bad;
    }

    // Characters of a UTF-8 text, the bytes it takes in the game (one per drawable letter).
    size_t Game_Length_(const std::string& utf8) {
        size_t count = 0;
        for (size_t i = 0; i < utf8.size(); ++count) {
            uint32_t codepoint = 0;
            const size_t length = text_language::Decode_Utf8(utf8, i, &codepoint);
            i += length == 0 ? 1 : length;
        }
        return count;
    }
} // namespace

DOCTEST_TEST_CASE("the German and French text files: every English key, the same placeholders, two plural forms, drawable characters")
{
    s_texts_scope scope;
    const std::map<std::string, std::string> en = Read_Flat_("en.json5");
    choices::s_text sizes;
    for (const std::string language : {"de", "fr"}) {
        DOCTEST_CAPTURE(language);
        const std::map<std::string, std::string> table = Read_Flat_((std::string(language) + ".json5").c_str());
        for (const auto& [key, text] : table) {
            DOCTEST_CAPTURE(key);
            DOCTEST_CHECK(en.count(key) == 1);  // no key English does not have
        }
        for (const auto& [key, english] : en) {
            DOCTEST_CAPTURE(key);
            const auto found = table.find(key);
            DOCTEST_REQUIRE(found != table.end());  // the window is whole in this language
            const std::string& text = found->second;
            DOCTEST_CHECK(Placeholders_(text) == Placeholders_(english));
            DOCTEST_CHECK(Plural_Form_Counts_(text).size() == Plural_Form_Counts_(english).size());
            for (const size_t bars : Plural_Form_Counts_(text)) DOCTEST_CHECK(bars == 2);  // two forms, as in English
            DOCTEST_CHECK(std::count(text.begin(), text.end(), '\n') == std::count(english.begin(), english.end(), '\n'));
            DOCTEST_CHECK(Undrawable_(Drawn_Part_(text, english), language) == "");
            if (!english.empty()) DOCTEST_CHECK(!text.empty());
            if (key.rfind("choices.", 0) != 0) continue;
            size_t capacity = 0;
            if (key.size() >= 6 && key.compare(key.size() - 6, 6, ".title") == 0) capacity = sizeof(sizes.title);
            else if (key.size() >= 5 && key.compare(key.size() - 5, 5, ".body") == 0) capacity = sizeof(sizes.body);
            else if (key.find(".option") != std::string::npos) capacity = sizeof(sizes.option[0]);
            else continue;
            DOCTEST_CHECK(Game_Length_(Worst_Case_(text)) < capacity);
        }
    }
}

namespace {
    struct s_font_scope {
        ~s_font_scope() { text_language::Set_Font_Language(0); }
    };
} // namespace

DOCTEST_TEST_CASE("German and French texts: in their own font's letters while it is loaded, else spelled out; UTF-8 as written")
{
    const s_texts_scope scope;
    const s_font_scope restore;
    DOCTEST_REQUIRE(texts::Load_Source(text_language::LANGUAGE_EN, R"({a: "Size", only_en: "English only"})"));
    DOCTEST_REQUIRE(texts::Load_Source(text_language::LANGUAGE_DE, R"({a: "Größe für {x}"})"));
    DOCTEST_REQUIRE(texts::Load_Source(text_language::LANGUAGE_FR, R"({a: "Élève à {x}"})"));

    text_language::language = text_language::LANGUAGE_DE;
    text_language::Set_Font_Language(0);  // the English font
    DOCTEST_CHECK(std::string(texts::Get("a")) == "Groesse fuer {x}");
    text_language::Set_Font_Language(1);  // the original German font
    DOCTEST_CHECK(std::string(texts::Get("a")) == "Gr}|e f#r {x}");
    text_language::Set_Font_Language(2);  // the French font: German letters are spelled out
    DOCTEST_CHECK(std::string(texts::Get("a")) == "Groesse fuer {x}");
    DOCTEST_CHECK(std::string(texts::Get_Utf8("a")) == "Größe für {x}");
    DOCTEST_CHECK(std::string(texts::Get("only_en")) == "English only");
    DOCTEST_CHECK(std::string(texts::Get_Utf8("only_en")) == "English only");

    text_language::language = text_language::LANGUAGE_FR;
    DOCTEST_CHECK(std::string(texts::Get("a")) == "El>ve & {x}");
    text_language::Set_Font_Language(0);
    DOCTEST_CHECK(std::string(texts::Get("a")) == "Eleve a {x}");
    DOCTEST_CHECK(std::string(texts::Get_Utf8("a")) == "Élève à {x}");

    text_language::language = text_language::LANGUAGE_EN;
    DOCTEST_CHECK(std::string(texts::Get("a")) == "Size");
}

DOCTEST_TEST_CASE("German and French placeholders are filled before the conversion: ß, ö, ô, ù draw with the marks { } |")
{
    const s_texts_scope scope;
    const s_font_scope restore;
    DOCTEST_REQUIRE(texts::Load_Source(text_language::LANGUAGE_DE, R"({t: "Öl für {n|Fuß|Füße} bei {who}"})"));
    DOCTEST_REQUIRE(texts::Load_Source(text_language::LANGUAGE_FR, R"({t: "{n|côte|côtes} où {who}"})"));
    char out[64];
    text_language::language = text_language::LANGUAGE_DE;
    text_language::Set_Font_Language(1);
    texts::Format(out, sizeof(out), "t", {{"n", "1"}, {"who", "Kr[mer"}});
    DOCTEST_CHECK(std::string(out) == "{l f#r 1 Fu| bei Kr[mer");
    texts::Format(out, sizeof(out), "t", {{"n", "2"}, {"who", "x"}});
    DOCTEST_CHECK(std::string(out) == "{l f#r 2 F#|e bei x");
    text_language::Set_Font_Language(0);
    texts::Format(out, sizeof(out), "t", {{"n", "2"}, {"who", "x"}});
    DOCTEST_CHECK(std::string(out) == "Oel fuer 2 Fuesse bei x");
    texts::Format_Utf8(out, sizeof(out), "t", {{"n", "1"}, {"who", "x"}});
    DOCTEST_CHECK(std::string(out) == "Öl für 1 Fuß bei x");
    text_language::language = text_language::LANGUAGE_FR;
    text_language::Set_Font_Language(2);
    texts::Format(out, sizeof(out), "t", {{"n", "0"}, {"who", "y"}});
    DOCTEST_CHECK(std::string(out) == "0 c{te o} y");
    texts::Format(out, sizeof(out), "t", {{"n", "3"}, {"who", "y"}});
    DOCTEST_CHECK(std::string(out) == "3 c{tes o} y");
}

DOCTEST_TEST_CASE("plural forms: German one for 1 only, French one for 0 and 1")
{
    const s_texts_scope scope;
    DOCTEST_REQUIRE(texts::Load_Source(text_language::LANGUAGE_DE, R"({t: "in {n|Spielzug|Spielzuegen}"})"));
    DOCTEST_REQUIRE(texts::Load_Source(text_language::LANGUAGE_FR, R"({t: "dans {n|tour|tours}"})"));
    char out[64];
    text_language::language = text_language::LANGUAGE_DE;
    texts::Format(out, sizeof(out), "t", {{"n", "0"}});
    DOCTEST_CHECK(std::string(out) == "in 0 Spielzuegen");
    texts::Format(out, sizeof(out), "t", {{"n", "1"}});
    DOCTEST_CHECK(std::string(out) == "in 1 Spielzug");
    texts::Format(out, sizeof(out), "t", {{"n", "2"}});
    DOCTEST_CHECK(std::string(out) == "in 2 Spielzuegen");
    text_language::language = text_language::LANGUAGE_FR;
    texts::Format(out, sizeof(out), "t", {{"n", "0"}});
    DOCTEST_CHECK(std::string(out) == "dans 0 tour");
    texts::Format(out, sizeof(out), "t", {{"n", "1"}});
    DOCTEST_CHECK(std::string(out) == "dans 1 tour");
    texts::Format(out, sizeof(out), "t", {{"n", "2"}});
    DOCTEST_CHECK(std::string(out) == "dans 2 tours");
    texts::Format(out, sizeof(out), "t", {{"n", "-1"}});
    DOCTEST_CHECK(std::string(out) == "dans -1 tour");
}

DOCTEST_TEST_CASE("the shipped German and French files load whole, in both byte forms, without a character the font cannot draw")
{
    const s_texts_scope scope;
    const s_font_scope restore;
    for (const auto& file : {std::pair{text_language::LANGUAGE_DE, "de.json5"}, std::pair{text_language::LANGUAGE_FR, "fr.json5"}}) {
        DOCTEST_CAPTURE(file.second);
        const std::string source = test::Read_Base_Text_File(file.second);
        DOCTEST_REQUIRE(texts::Load_Source(file.first, source, file.second));
        text_language::language = file.first;
        const uint8_t own_font = text_language::Original_Language(file.first);
        for (const auto& [key, utf8] : Read_Flat_(file.second)) {
            text_language::Set_Font_Language(own_font);
            std::string expected;
            DOCTEST_CHECK_MESSAGE(text_language::From_Utf8_Font(utf8, own_font, &expected), key);
            DOCTEST_CHECK_MESSAGE(std::string(texts::Get(key.c_str())) == expected, key);
            if (utf8.find_first_of("{}|") == std::string::npos) {  // the braces and bars of placeholders are letters in the font
                DOCTEST_CHECK_MESSAGE(text_language::To_Utf8(texts::Get(key.c_str())) == utf8, key);  // the panel reads the letters back
            }
            text_language::Set_Font_Language(0);
            const std::string spelled = texts::Get(key.c_str());
            DOCTEST_CHECK_MESSAGE(std::all_of(spelled.begin(), spelled.end(), [](char c) { return static_cast<uint8_t>(c) < 0x80; }), key);
        }
    }
}
