#include "pch.h"

#include <atomic>

#include "text_language.h"

// The placeholder codes of the game's texts, the capitals and the letters of the German and French fonts
// (text_language.h), apart from the twin mapping so a test of a text decoder links them alone.
namespace text_language {
    namespace {
        std::atomic<bool> russian_codes{false};
        std::atomic<uint8_t> font_language{0};

        struct s_font_letter {
            uint32_t letter;
            uint8_t byte;
        };
        // The accented letters of the original German and French fonts and the ASCII positions they are drawn on, as the
        // original German and French texts write them (estrGERM "n[chste", EVENTMSF "l& o}"). French capitals have none.
        constexpr s_font_letter GERMAN_LETTERS[] = {
            {0xE4, '['}, {0xF6, '}'}, {0xFC, '#'}, {0xC4, ']'}, {0xD6, '{'}, {0xDC, '$'}, {0xDF, '|'},
        };
        constexpr s_font_letter FRENCH_LETTERS[] = {
            {0xE9, '#'}, {0xE8, '>'}, {0xEA, '='}, {0xE0, '&'}, {0xE2, '$'}, {0xE7, '<'},
            {0xEF, '['}, {0xEE, ']'}, {0xF4, '{'}, {0xFB, '|'}, {0xF9, '}'},
        };

        template <size_t N>
        bool Find_Letter_(const s_font_letter (&table)[N], uint32_t letter, uint8_t* byte) {
            for (const s_font_letter& entry : table) {
                if (entry.letter == letter) {
                    *byte = entry.byte;
                    return true;
                }
            }
            return false;
        }

        template <size_t N>
        uint32_t Find_Byte_(const s_font_letter (&table)[N], uint8_t byte) {
            for (const s_font_letter& entry : table) {
                if (entry.byte == byte) return entry.letter;
            }
            return 0;
        }
    } // namespace

    uint8_t Font_Language() {
        return font_language;
    }

    void Set_Font_Language(uint8_t original_language) {
        font_language = original_language;
    }

    bool Font_From_Codepoint(uint8_t original_language, uint32_t codepoint, uint8_t* byte) {
        if (original_language == 1) return Find_Letter_(GERMAN_LETTERS, codepoint, byte);
        if (original_language == 2) return Find_Letter_(FRENCH_LETTERS, codepoint, byte);
        return false;
    }

    uint32_t Font_Letter(uint8_t original_language, uint8_t byte) {
        if (original_language == 1) return Find_Byte_(GERMAN_LETTERS, byte);
        if (original_language == 2) return Find_Byte_(FRENCH_LETTERS, byte);
        return 0;
    }

    uint8_t Placeholder_Code(uint8_t byte, bool russian) {
        if (russian) return byte >= 0xB0 && byte <= 0xCF ? static_cast<uint8_t>(byte - 0x30) : 0;
        return byte >= 0x80 && byte <= 0x9F ? byte : 0;
    }

    bool Russian_Codes() {
        return russian_codes;
    }

    void Set_Russian_Codes(bool russian) {
        russian_codes = russian;
    }

    uint8_t Placeholder(uint8_t byte) {
        return Placeholder_Code(byte, russian_codes);
    }

    char Capital(char c, bool russian, uint8_t font) {
        const uint8_t b = static_cast<uint8_t>(c);
        if (b >= 'a' && b <= 'z') return static_cast<char>(b - 0x20);
        if (font == 1) {
            if (b == '[') return ']';  // ä -> Ä
            if (b == '}') return '{';  // ö -> Ö
            if (b == '#') return '$';  // ü -> Ü
            return c;
        }
        if (font == 2) {
            switch (Font_Letter(2, b)) {
                case 0xE9: case 0xE8: case 0xEA: return 'E';
                case 0xE0: case 0xE2: return 'A';
                case 0xE7: return 'C';
                case 0xEF: case 0xEE: return 'I';
                case 0xF4: return 'O';
                case 0xFB: case 0xF9: return 'U';
                default: return c;
            }
        }
        if (!russian) return c;
        if (b >= 0xA0 && b <= 0xAF) return static_cast<char>(b - 0x20);
        if (b >= 0xE0 && b <= 0xEF) return static_cast<char>(b - 0x50);
        if (b == 0xF1) return static_cast<char>(0xF0);
        return c;
    }
} // namespace text_language
