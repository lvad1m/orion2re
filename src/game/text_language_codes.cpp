#include "pch.h"

#include <atomic>

#include "text_language.h"

// The placeholder codes of the game's texts and the Russian capitals (text_language.h), apart from the twin
// mapping so a test of a text decoder links them alone.
namespace text_language {
    namespace {
        std::atomic<bool> russian_codes{false};
    } // namespace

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

    char Capital(char c, bool russian) {
        const uint8_t b = static_cast<uint8_t>(c);
        if (b >= 'a' && b <= 'z') return static_cast<char>(b - 0x20);
        if (!russian) return c;
        if (b >= 0xA0 && b <= 0xAF) return static_cast<char>(b - 0x20);
        if (b >= 0xE0 && b <= 0xEF) return static_cast<char>(b - 0x50);
        if (b == 0xF1) return static_cast<char>(0xF0);
        return c;
    }
} // namespace text_language
