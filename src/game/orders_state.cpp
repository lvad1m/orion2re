#include "pch.h"

#include "game/orders.h"

#include "game/consts.h"
#include "game/serialization.h"

// The queue of the human's orders and its save section; the behaviour is in orders.cpp. Nothing here draws from
// game_random.
namespace orders {

    namespace {
        constexpr uint16_t SAVE_PAYLOAD_VERSION = 2;
        constexpr uint32_t RECORD_BYTES_V1 = 1 + 1 + 1 + 1 + 1 + 4;
        constexpr uint32_t RECORD_BYTES = RECORD_BYTES_V1 + 4;
        constexpr int32_t SMEAR_SLOTS = 8;

        s_state state;
        s_state pending;
        bool has_pending = false;
    } // namespace

    s_state* State() {
        return &state;
    }

    void Clear() {
        state = s_state{};
        Discard_Save();
    }

    bool Empty() {
        if (state.count != 0) return false;
        for (int32_t i = 0; i < SMEAR_SLOTS; ++i) {
            if (state.last_smear[i] != 0) return false;
        }
        return true;
    }

    int32_t Count(int16_t player) {
        int32_t n = 0;
        for (int32_t i = 0; i < state.count; ++i) {
            if (state.order[i].player == player) ++n;
        }
        return n;
    }

    const s_order* Nth(int16_t player, int32_t n) {
        if (n < 0) return nullptr;
        for (int32_t i = 0; i < state.count; ++i) {
            if (state.order[i].player != player) continue;
            if (n-- == 0) return &state.order[i];
        }
        return nullptr;
    }

    uint32_t Save_Size() {
        return sizeof(uint16_t) + 1 + static_cast<uint32_t>(state.count) * RECORD_BYTES + SMEAR_SLOTS * sizeof(int32_t);
    }

    void Write_Save(SERIAL::Writer_* writer) {
        writer->Write_Uint16(SAVE_PAYLOAD_VERSION);
        writer->Write_Uint8(static_cast<uint8_t>(state.count));
        for (int32_t i = 0; i < state.count; ++i) {
            const s_order& o = state.order[i];
            writer->Write_Uint8(o.kind);
            writer->Write_Int8(o.player);
            writer->Write_Int8(o.target);
            writer->Write_Uint8(o.op);
            writer->Write_Int8(o.third);
            writer->Write_Int32(o.issued);
            writer->Write_Int32(o.value);
        }
        for (int32_t i = 0; i < SMEAR_SLOTS; ++i) writer->Write_Int32(state.last_smear[i]);
    }

    bool Parse_Save(SERIAL::Reader_* reader, std::string* error) {
        const auto fail = [&](const char* text) {
            if (error != nullptr) *error = text;
            has_pending = false;
            return false;
        };
        if (reader == nullptr || reader->Remaining() < sizeof(uint16_t) + 1) return fail("orders save is truncated");
        const uint16_t version = reader->Read_Uint16();
        if (version != 1 && version != SAVE_PAYLOAD_VERSION) return fail("unsupported orders payload version");
        const uint32_t record_bytes = version == 1 ? RECORD_BYTES_V1 : RECORD_BYTES;
        const uint8_t count = reader->Read_Uint8();
        if (count > MAX_ORDERS) return fail("orders save has too many records");
        if (reader->Remaining() != count * record_bytes + SMEAR_SLOTS * sizeof(int32_t)) return fail("orders save has the wrong size");
        pending = s_state{};
        pending.count = count;
        for (int32_t i = 0; i < count; ++i) {
            s_order& o = pending.order[i];
            o.kind = reader->Read_Uint8();
            o.player = reader->Read_Int8();
            o.target = reader->Read_Int8();
            o.op = reader->Read_Uint8();
            o.third = reader->Read_Int8();
            o.issued = reader->Read_Int32();
            o.value = version >= 2 ? reader->Read_Int32() : 0;
            if (o.kind < KIND_SPY_OP || o.kind > KIND_LAST) return fail("orders save has a bad kind");
            if (o.player < 0 || o.player >= MAX_PLAYERS) return fail("orders save has a bad empire");
            if (o.kind == KIND_SECRET) {
                if (o.target < 0 || o.target >= SECRET_SLOTS) return fail("orders save has a bad secret");
                if (o.op >= SECRET_OP_COUNT) return fail("orders save has a bad secret action");
            } else if (o.kind == KIND_MOLE_HUNT) {
                if (o.target != o.player || o.op != 0) return fail("orders save has a bad mole hunt");  // aimed at its own empire
            } else if (o.target < 0 || o.target >= MAX_PLAYERS || o.target == o.player) {
                return fail("orders save has a bad target");
            }
            if (o.third < -1 || o.third >= MAX_PLAYERS) return fail("orders save has a bad third empire");
            if (o.issued < 0 || o.value < 0) return fail("orders save has a bad stardate");
            if (o.kind == KIND_SPY_OP && o.op >= 14) return fail("orders save has a bad operation");  // spy_ops::OP_COUNT
            if (o.kind == KIND_HIRE && o.op > 1) return fail("orders save has a bad hire");  // world_events::e_hire
        }
        for (int32_t i = 0; i < SMEAR_SLOTS; ++i) {
            pending.last_smear[i] = reader->Read_Int32();
            if (pending.last_smear[i] < 0) return fail("orders save has a bad stardate");
        }
        if (reader->Failed()) return fail("orders save is truncated");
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

} // namespace orders
