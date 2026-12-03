#include "pch.h"

#include "game/chronicle.h"

#include "game/serialization.h"

#include <deque>

// The chronicle's lines (chronicle.h) and its save section; the behaviour is in chronicle.cpp.
// Nothing here draws from game_random or reads the game.
namespace chronicle {

    namespace {
        constexpr uint16_t SAVE_PAYLOAD_VERSION = 1;
        constexpr uint32_t HEADER_BYTES = 2 + 2;            // version, count
        constexpr uint32_t ENTRY_FIXED_BYTES = 4 + 1 + 1 + 1 + 1;  // stardate, player, group, shown, value count

        std::deque<s_entry> lines;
        std::deque<s_entry> pending;
        bool has_pending = false;
        uint32_t revision = 0;

        std::string Cut_(const std::string& text) {
            return text.size() > static_cast<size_t>(MAX_STRING) ? text.substr(0, MAX_STRING) : text;
        }

        uint32_t String_Bytes_(const std::string& text) {
            return 1 + static_cast<uint32_t>(text.size());
        }

        void Write_String_(SERIAL::Writer_* writer, const std::string& text) {
            writer->Write_Uint8(static_cast<uint8_t>(text.size()));
            if (!text.empty()) writer->Write_Bytes(text.data(), text.size());
        }

        bool Read_String_(SERIAL::Reader_* reader, std::string* out) {
            if (reader->Remaining() < 1) return false;
            const uint8_t size = reader->Read_Uint8();
            if (size > MAX_STRING || reader->Remaining() < size) return false;
            out->assign(size, '\0');
            if (size > 0) reader->Read_Bytes(out->data(), size);
            return true;
        }
    } // namespace

    void Push(const s_entry& entry) {
        s_entry kept;
        kept.stardate = entry.stardate;
        kept.player = entry.player;
        kept.group = entry.group < GROUP_COUNT ? entry.group : GROUP_YOU;
        kept.shown = entry.shown;
        kept.key = Cut_(entry.key);
        for (const auto& arg : entry.args) {
            if (static_cast<int32_t>(kept.args.size()) >= MAX_ARGS) break;
            kept.args.emplace_back(Cut_(arg.first), Cut_(arg.second));
        }
        lines.push_back(std::move(kept));
        while (static_cast<int32_t>(lines.size()) > MAX_ENTRIES) lines.pop_front();
        ++revision;
    }

    int32_t Count() {
        return static_cast<int32_t>(lines.size());
    }

    const s_entry* Nth(int32_t index) {
        if (index < 0 || index >= Count()) return nullptr;
        return &lines[static_cast<size_t>(index)];
    }

    int32_t Unshown(int16_t player) {
        int32_t count = 0;
        for (const s_entry& e : lines) {
            if (e.player == player && !e.shown) ++count;
        }
        return count;
    }

    void Mark_Shown(int16_t player) {
        bool changed = false;
        for (s_entry& e : lines) {
            if (e.player == player && !e.shown) {
                e.shown = true;
                changed = true;
            }
        }
        if (changed) ++revision;
    }

    uint32_t Revision() {
        return revision;
    }

    void Clear() {
        lines.clear();
        Discard_Save();
        ++revision;
    }

    bool Empty() {
        return lines.empty();
    }

    uint32_t Save_Size() {
        uint32_t size = HEADER_BYTES;
        for (const s_entry& e : lines) {
            size += ENTRY_FIXED_BYTES + String_Bytes_(e.key);
            for (const auto& arg : e.args) size += String_Bytes_(arg.first) + String_Bytes_(arg.second);
        }
        return size;
    }

    void Write_Save(SERIAL::Writer_* writer) {
        writer->Write_Uint16(SAVE_PAYLOAD_VERSION);
        writer->Write_Uint16(static_cast<uint16_t>(lines.size()));
        for (const s_entry& e : lines) {
            writer->Write_Int32(e.stardate);
            writer->Write_Int8(e.player);
            writer->Write_Uint8(e.group);
            writer->Write_Uint8(e.shown ? 1 : 0);
            Write_String_(writer, e.key);
            writer->Write_Uint8(static_cast<uint8_t>(e.args.size()));
            for (const auto& arg : e.args) {
                Write_String_(writer, arg.first);
                Write_String_(writer, arg.second);
            }
        }
    }

    bool Parse_Save(SERIAL::Reader_* reader, std::string* error) {
        const auto fail = [&](const char* text) {
            if (error != nullptr) *error = text;
            pending.clear();
            has_pending = false;
            return false;
        };
        if (reader == nullptr || reader->Remaining() < HEADER_BYTES) return fail("chronicle is truncated");
        if (reader->Read_Uint16() != SAVE_PAYLOAD_VERSION) return fail("unsupported chronicle payload version");
        const uint16_t count = reader->Read_Uint16();
        if (count > MAX_ENTRIES) return fail("chronicle has too many lines");
        pending.clear();
        for (uint16_t i = 0; i < count; ++i) {
            if (reader->Remaining() < ENTRY_FIXED_BYTES - 1) return fail("chronicle is truncated");
            s_entry e;
            e.stardate = reader->Read_Int32();
            e.player = reader->Read_Int8();
            e.group = reader->Read_Uint8();
            const uint8_t shown = reader->Read_Uint8();
            if (e.player < 0 || e.group >= GROUP_COUNT || shown > 1) return fail("chronicle has a bad line");
            e.shown = shown != 0;
            if (!Read_String_(reader, &e.key)) return fail("chronicle has a bad key");
            if (reader->Remaining() < 1) return fail("chronicle is truncated");
            const uint8_t values = reader->Read_Uint8();
            if (values > MAX_ARGS) return fail("chronicle has too many values");
            for (uint8_t k = 0; k < values; ++k) {
                std::string name;
                std::string text;
                if (!Read_String_(reader, &name) || !Read_String_(reader, &text)) return fail("chronicle has a bad value");
                e.args.emplace_back(std::move(name), std::move(text));
            }
            pending.push_back(std::move(e));
        }
        if (reader->Failed()) return fail("chronicle is truncated");
        if (reader->Remaining() != 0) return fail("chronicle has trailing bytes");
        has_pending = true;
        return true;
    }

    void Commit_Save() {
        if (!has_pending) return;
        lines = std::move(pending);
        pending.clear();
        has_pending = false;
        ++revision;
    }

    void Discard_Save() {
        pending.clear();
        has_pending = false;
    }

} // namespace chronicle
