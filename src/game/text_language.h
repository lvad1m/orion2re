#pragma once

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <string_view>

// Interface text language (setting "interface language"). The game's own texts can come from the
// Russian twin of each original LBX file (the fan translation of the 1.31 Russian release), when the
// twin is in the game folder. Buttons and pictures stay English; only text files and fonts are mapped.
namespace text_language {
    enum e_language : uint8_t {
        LANGUAGE_EN = 0, // the original files, nothing is mapped
        LANGUAGE_RU = 1, // the Russian twin of each original file when it exists
        LANGUAGE_DE = 2, // texts/de.json5; the original game's German data when the game folder holds all of it
        LANGUAGE_FR = 3, // texts/fr.json5; the original game's French data the same way
        LANGUAGE_COUNT = 4,
    };

    // Configuration global (bound from specs/config/main.json5).
    extern uint8_t language;

    // The original game's language (MOX::settings.language: 0 English, 1 German, 2 French, 3 Spanish, 4 Italian)
    // that carries an interface language: 1 for LANGUAGE_DE, 2 for LANGUAGE_FR, 0 for any other. Pure.
    uint8_t Original_Language(uint8_t language_value);

    // The first file of the original game's German (1) or French (2) data that the VFS does not have, nullptr when
    // all of it is there and for any other language: the font, the strings, help, technology and skill descriptions,
    // officers, credits, diplomacy and event messages. MOX2::Set_Mox_Language switches the original game to that
    // language only when nothing is missing.
    const char* Missing_Original_File(uint8_t original_language);

    // The original language whose font the game loaded (MOX::settings.language when the fonts are loaded). The German
    // and French fonts draw their accented letters on ASCII positions ('[' is ä in German, '#' is é in French), which
    // From_Utf8_Font, To_Utf8 and Capital follow. Set_Font_Language records it. In text_language_codes.cpp.
    uint8_t Font_Language();
    void Set_Font_Language(uint8_t original_language);

    // The byte with which the original German (1) or French (2) font draws a letter ('[' for ä, '#' for é); false for
    // any other code point and any other font. Font_Letter is the reverse: the letter a byte draws in that font, 0 for
    // a byte that is not one of its letters. French capitals have no accented glyphs. Pure.
    bool Font_From_Codepoint(uint8_t original_language, uint32_t codepoint, uint8_t* byte);
    uint32_t Font_Letter(uint8_t original_language, uint8_t byte);

    // UTF-8 to the bytes of the font of `original_language`: ASCII as is, the font's accented letters on their
    // positions, any other Latin letter spelled out in ASCII (ä -> ae, ß -> ss, É -> E), anything else (and malformed
    // input) to '?'. With the English font (0) every accented letter is spelled out. False when something became '?'.
    bool From_Utf8_Font(std::string_view utf8, uint8_t original_language, std::string* bytes);

    // The Russian twin of an original LBX name ("estrings.lbx" -> "estrruss.lbx"), case-insensitive,
    // nullptr when the file has none. Original_Name is the reverse lookup. Pure table queries.
    const char* Twin_Name(const char* original);
    const char* Original_Name(const char* twin);

    // Hooks the name mapping into the VFS: with LANGUAGE_RU every table name whose twin exists through
    // the VFS opens the twin (logged once per file); anything else opens the original silently. With
    // LANGUAGE_EN the hook is removed, so nothing changes at all. Call at startup after the config.
    void Install(uint8_t language_value);

    // Stops using the twin of `original` for the rest of the run (a twin whose table is unusable).
    void Disable_Twin(const char* original);

    // Forgets what Install logged and Disable_Twin switched off (tests).
    void Reset();

    // Placeholders in the game's texts (a name, a number, a star...) are bytes 0x80 + n in the original files. In
    // the Russian twins those bytes are Cyrillic letters (CP866 0x80..0xAF), so the 1.31 release moved every
    // placeholder by 0x30, to 0xB0 + n (CP866 pseudographics, never in a text). Placeholder_Code gives the code
    // (0x80 + n, up to 0x9F) of a placeholder byte and 0 for a plain character: `russian` picks the twins' rule.
    // Pure. Russian_Codes is true once a twin was opened through the mapping (the texts in use are the twins'),
    // which Set_Russian_Codes records. These four live in text_language_codes.cpp (no dependencies).
    uint8_t Placeholder_Code(uint8_t byte, bool russian);
    bool Russian_Codes();
    void Set_Russian_Codes(bool russian);
    // Placeholder_Code(byte, Russian_Codes()).
    uint8_t Placeholder(uint8_t byte);
    // The capital of a lowercase letter: ASCII, and with `russian` the CP866 Cyrillic (a..p 0xA0..0xAF -> 0x80..0x8F,
    // r..ja 0xE0..0xEF -> 0x90..0x9F, jo 0xF1 -> 0xF0); with the German font (font_language 1) ä ö ü ('[' '}' '#')
    // become Ä Ö Ü (']' '{' '$'), with the French one (2) an accented small letter becomes its plain capital
    // ('#' é -> 'E'), as the French release writes capitals; any other byte stays. Pure.
    char Capital(char c, bool russian, uint8_t font_language = 0);

    // CP866 byte of a Unicode code point: Cyrillic (U+0410-U+044F, U+0401, U+0451) and the CP866
    // pseudographics (box drawing and block elements). False for everything else.
    bool Cp866_From_Codepoint(uint32_t codepoint, uint8_t* byte);

    // Decodes the UTF-8 character at text[index]. Returns its length in bytes, 0 when it is malformed.
    size_t Decode_Utf8(std::string_view text, size_t index, uint32_t* codepoint);

    // The game's bytes to UTF-8, for a window that draws UTF-8 (the mentat panel): with LANGUAGE_RU the CP866
    // bytes of Cyrillic (and the pseudographics) become their characters, anything else above 0x7F becomes '?';
    // with the German or French font loaded (Font_Language) its letter positions become the letters it draws
    // ('[' -> ä in German); otherwise ASCII stays as it is and other bytes become '?'.
    std::string To_Utf8(std::string_view bytes);

    // UTF-8 to the CP866 bytes of the Russian text files: ASCII as is, Cyrillic and pseudographics to
    // CP866, anything else (and malformed input) to '?'. Returns false when something became '?'.
    bool From_Utf8(std::string_view utf8, std::string* bytes);
} // namespace text_language
