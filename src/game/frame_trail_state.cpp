#include "pch.h"

#include "game/frame_trail.h"

#include "game/serialization.h"

// The state of the frame-ups under inquiry and its save section; the behaviour is in frame_trail.cpp. Kept apart so the save code needs no
// spy code. Nothing here draws from game_random.
namespace frame_trail {

    namespace {
        constexpr uint16_t SAVE_PAYLOAD_VERSION = 1;
        constexpr uint32_t HEAD_SIZE = sizeof(uint16_t) + 1;
        constexpr uint32_t FRAME_SIZE = 3 + 1 + 2 + 2 + 1 + 3 + 4;

        s_state state;
        s_state pending;
        bool has_pending = false;

        bool Player_(int8_t player) {
            return player >= 0 && player < MAX_PLAYERS;
        }
    } // namespace

    s_state* State() {
        return &state;
    }

    void Clear() {
        state = s_state{};
        Discard_Save();
    }

    bool Empty() {
        return state.count == 0;
    }

    uint32_t Save_Size() {
        return HEAD_SIZE + static_cast<uint32_t>(state.count) * FRAME_SIZE;
    }

    void Write_Save(SERIAL::Writer_* writer) {
        writer->Write_Uint16(SAVE_PAYLOAD_VERSION);
        writer->Write_Uint8(static_cast<uint8_t>(state.count));
        for (int32_t i = 0; i < state.count; ++i) {
            const s_frame& f = state.frame[i];
            writer->Write_Int8(f.culprit);
            writer->Write_Int8(f.victim);
            writer->Write_Int8(f.framed);
            writer->Write_Uint8(f.deed);
            writer->Write_Int16(f.what);
            writer->Write_Int16(f.planet);
            writer->Write_Int8(f.before);
            writer->Write_Uint8(f.taken);
            writer->Write_Uint8(f.penalty);
            writer->Write_Uint8(f.found);
            writer->Write_Int32(f.turn);
        }
    }

    bool Parse_Save(SERIAL::Reader_* reader, std::string* error) {
        const auto fail = [&](const char* text) {
            if (error != nullptr) *error = text;
            has_pending = false;
            return false;
        };
        if (reader == nullptr || reader->Remaining() < HEAD_SIZE) return fail("frame trail save is truncated");
        if (reader->Read_Uint16() != SAVE_PAYLOAD_VERSION) return fail("unsupported frame trail payload version");
        const uint32_t count = reader->Read_Uint8();
        if (count > MAX_FRAMES) return fail("frame trail save has too many frames");
        if (reader->Remaining() != count * FRAME_SIZE) return fail("frame trail save has the wrong size");
        pending = s_state{};
        for (uint32_t i = 0; i < count; ++i) {
            s_frame& f = pending.frame[i];
            f.culprit = reader->Read_Int8();
            f.victim = reader->Read_Int8();
            f.framed = reader->Read_Int8();
            f.deed = reader->Read_Uint8();
            f.what = reader->Read_Int16();
            f.planet = reader->Read_Int16();
            f.before = reader->Read_Int8();
            f.taken = reader->Read_Uint8();
            f.penalty = reader->Read_Uint8();
            f.found = reader->Read_Uint8();
            f.turn = reader->Read_Int32();
            if (!Player_(f.culprit) || !Player_(f.victim) || !Player_(f.framed) || f.culprit == f.victim || f.culprit == f.framed || f.victim == f.framed) {
                return fail("frame trail save has a bad player");
            }
            if (f.deed >= DEED_COUNT || f.found > 1 || f.turn < 0) return fail("frame trail save has a bad deed");
            if (f.what < 0 || f.what >= (f.deed == DEED_THEFT ? static_cast<int>(TECH_APP_COUNT) : static_cast<int>(BUILDING_COUNT))) return fail("frame trail save has a bad deed");
        }
        pending.count = static_cast<int32_t>(count);
        if (reader->Failed()) return fail("frame trail save is truncated");
        has_pending = true;
        return true;
    }

    void Commit_Save() {
        if (!has_pending) return;
        state = pending;
        has_pending = false;
    }

    void Discard_Save() {
        has_pending = false;
    }

} // namespace frame_trail
