#include "pch.h"

#include "game/mentat_review.h"

#include "game/serialization.h"

#include <algorithm>

// The mentat's history of the human's turns (mentat_review.h) and its save section; the behaviour is in mentat_review.cpp.
// Nothing here draws from game_random or reads the game.
namespace mentat::review {

    static_assert(SLOTS == MAX_PLAYERS, "the history keeps one strength per empire");

    namespace {
        constexpr uint16_t SAVE_PAYLOAD_VERSION = 1;
        constexpr uint32_t HEADER_BYTES = 2 + 1 + 1 + 2;
        constexpr uint32_t RECORD_BYTES = 4 + RATINGS + 2 + 2 + 4 + 2 + 2 + 2 + SLOTS * 2 + 2 + 1 + 1 + 1 + 2;

        struct s_history {
            std::vector<s_record> records;
            int8_t player = -1;
            uint8_t ended = END_NONE;
        };

        s_history state;
        s_history pending;
        bool has_pending = false;
        int32_t revision = 0;
        bool request = false;

        // The council result a record may keep.
        bool Council_Ok_(int32_t council) {
            return council == COUNCIL_NONE || council == COUNCIL_NOBODY || (council >= 0 && council < SLOTS);
        }
    } // namespace

    const std::vector<s_record>& History() {
        return state.records;
    }

    int16_t Player() {
        return state.player;
    }

    uint8_t Ended() {
        return state.ended;
    }

    int32_t Revision() {
        return revision;
    }

    bool Append(int16_t player, const s_record& record, uint16_t previous_notes) {
        if (player < 0 || player >= SLOTS) return false;
        if (!state.records.empty() && record.stardate <= state.records.back().stardate) return false;
        if (!state.records.empty()) state.records.back().notes |= static_cast<uint16_t>(previous_notes & NOTE_ALL);
        if (static_cast<int32_t>(state.records.size()) >= MAX_RECORDS) {
            // The bound: the oldest record goes, its notes pass to the next one.
            const uint16_t notes = state.records.front().notes;
            state.records.erase(state.records.begin());
            state.records.front().notes |= notes;
        }
        state.records.push_back(record);
        state.player = static_cast<int8_t>(player);
        ++revision;
        return true;
    }

    void Add_Notes(int16_t player, uint16_t notes, int8_t council) {
        if (state.records.empty() || state.player != player) return;
        s_record& last = state.records.back();
        last.notes |= static_cast<uint16_t>(notes & NOTE_ALL);
        if (last.council == COUNCIL_NONE && Council_Ok_(council)) last.council = council;
        ++revision;
    }

    void Set_Ended(uint8_t how) {
        state.ended = how <= END_LOST ? how : END_NONE;
        ++revision;
    }

    bool Empty() {
        return state.records.empty() && state.ended == END_NONE;
    }

    void Clear() {
        state = s_history{};
        Discard_Save();
        request = false;
        ++revision;
    }

    bool Take_Request() {
        const bool was = request;
        request = false;
        return was;
    }

    void Request() {
        request = true;
    }

    uint32_t Save_Size() {
        return HEADER_BYTES + static_cast<uint32_t>(state.records.size()) * RECORD_BYTES;
    }

    void Write_Save(SERIAL::Writer_* writer) {
        writer->Write_Uint16(SAVE_PAYLOAD_VERSION);
        writer->Write_Int8(state.player);
        writer->Write_Uint8(state.ended);
        writer->Write_Uint16(static_cast<uint16_t>(state.records.size()));
        for (const s_record& r : state.records) {
            writer->Write_Int32(r.stardate);
            for (int32_t i = 0; i < RATINGS; ++i) writer->Write_Uint8(r.rank[i]);
            writer->Write_Int16(r.colonies);
            writer->Write_Int16(r.population);
            writer->Write_Int32(r.bc);
            writer->Write_Int16(r.income);
            writer->Write_Int16(r.research);
            writer->Write_Uint16(r.fleet);
            for (int32_t i = 0; i < SLOTS; ++i) writer->Write_Uint16(r.neighbour[i]);
            writer->Write_Int16(r.votes);
            writer->Write_Uint8(r.wars);
            writer->Write_Uint8(r.treaties);
            writer->Write_Int8(r.council);
            writer->Write_Uint16(r.notes);
        }
    }

    bool Parse_Save(SERIAL::Reader_* reader, std::string* error) {
        const auto fail = [&](const char* text) {
            if (error != nullptr) *error = text;
            has_pending = false;
            return false;
        };
        if (reader == nullptr || reader->Remaining() < HEADER_BYTES) return fail("mentat history is truncated");
        if (reader->Read_Uint16() != SAVE_PAYLOAD_VERSION) return fail("unsupported mentat history payload version");
        pending = s_history{};
        pending.player = reader->Read_Int8();
        pending.ended = reader->Read_Uint8();
        const uint16_t count = reader->Read_Uint16();
        if (pending.player < -1 || pending.player >= SLOTS) return fail("mentat history has a bad player");
        if (pending.ended > END_LOST) return fail("mentat history has a bad end");
        if (count > MAX_RECORDS) return fail("mentat history has too many records");
        if (count > 0 && pending.player < 0) return fail("mentat history has records and no player");
        if (reader->Remaining() != static_cast<uint32_t>(count) * RECORD_BYTES) return fail("mentat history has the wrong size");
        pending.records.reserve(count);
        for (int32_t n = 0; n < count; ++n) {
            s_record r;
            r.stardate = reader->Read_Int32();
            for (int32_t i = 0; i < RATINGS; ++i) r.rank[i] = reader->Read_Uint8();
            r.colonies = reader->Read_Int16();
            r.population = reader->Read_Int16();
            r.bc = reader->Read_Int32();
            r.income = reader->Read_Int16();
            r.research = reader->Read_Int16();
            r.fleet = reader->Read_Uint16();
            for (int32_t i = 0; i < SLOTS; ++i) r.neighbour[i] = reader->Read_Uint16();
            r.votes = reader->Read_Int16();
            r.wars = reader->Read_Uint8();
            r.treaties = reader->Read_Uint8();
            r.council = reader->Read_Int8();
            r.notes = reader->Read_Uint16();
            if (r.stardate <= 0 || (!pending.records.empty() && r.stardate <= pending.records.back().stardate)) return fail("mentat history has a bad stardate");
            for (int32_t i = 0; i < RATINGS; ++i) {
                if (r.rank[i] > SLOTS) return fail("mentat history has a bad rank");
            }
            if (r.colonies < 0 || r.population < 0 || r.votes < 0) return fail("mentat history has a negative figure");
            if (!Council_Ok_(r.council)) return fail("mentat history has a bad council result");
            if ((r.notes & ~static_cast<uint16_t>(NOTE_ALL)) != 0) return fail("mentat history has a bad note");
            pending.records.push_back(r);
        }
        if (reader->Failed()) return fail("mentat history is truncated");
        has_pending = true;
        return true;
    }

    void Commit_Save() {
        if (!has_pending) return;
        state = pending;
        pending = s_history{};
        has_pending = false;
        ++revision;
    }

    void Discard_Save() {
        pending = s_history{};
        has_pending = false;
    }

} // namespace mentat::review
