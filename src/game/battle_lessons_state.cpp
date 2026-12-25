#include "pch.h"

#include "game/battle_lessons.h"

#include "game/serialization.h"

// The memory of the lessons and its save section; the counting is in battle_lessons.cpp.
namespace lessons {

    namespace {
        constexpr uint16_t SAVE_PAYLOAD_VERSION = 1;
        constexpr int32_t FIELDS = WEAPON_CLASSES * 2 + 5;

        s_record memory[MAX_PLAYERS][MAX_PLAYERS];
        s_record pending[MAX_PLAYERS][MAX_PLAYERS];
        bool has_pending = false;
        const s_record no_record;

        void Fields_(s_record* r, uint32_t* fields[FIELDS]) {
            int32_t n = 0;
            for (uint32_t& v : r->possible) fields[n++] = &v;
            for (uint32_t& v : r->dealt) fields[n++] = &v;
            fields[n++] = &r->ship_rounds;
            fields[n++] = &r->ships;
            fields[n++] = &r->shield_rounds;
            fields[n++] = &r->rounds;
            fields[n++] = &r->battles;
        }

        bool Valid_(int32_t shooter, int32_t target) {
            return shooter >= 0 && shooter < MAX_PLAYERS && target >= 0 && target < MAX_PLAYERS && shooter != target;
        }
    } // namespace

    const s_record& Record(int32_t shooter, int32_t target) {
        return Valid_(shooter, target) ? memory[shooter][target] : no_record;
    }

    void Add(int32_t shooter, int32_t target, const s_record& battle) {
        if (!Valid_(shooter, target)) return;
        s_record add = battle;
        uint32_t* to[FIELDS];
        uint32_t* from[FIELDS];
        Fields_(&memory[shooter][target], to);
        Fields_(&add, from);
        bool full = false;
        for (int32_t i = 0; i < FIELDS; ++i) {
            *from[i] = std::min(*from[i], LIMIT / 2);
            full = full || *to[i] + *from[i] > LIMIT;
        }
        for (int32_t i = 0; i < FIELDS; ++i) *to[i] = (full ? *to[i] / 2 : *to[i]) + *from[i];
    }

    void Fade(int32_t stardate) {
        if (stardate % FADE_PERIOD != 0) return;
        for (auto& row : memory) {
            for (s_record& r : row) {
                uint32_t* fields[FIELDS];
                Fields_(&r, fields);
                for (uint32_t* f : fields) *f = *f / 4 * 3 + *f % 4 * 3 / 4;
            }
        }
    }

    bool Empty() {
        for (auto& row : memory) {
            for (s_record& r : row) {
                uint32_t* fields[FIELDS];
                Fields_(&r, fields);
                for (const uint32_t* f : fields) {
                    if (*f != 0) return false;
                }
            }
        }
        return true;
    }

    void Clear() {
        for (auto& row : memory) {
            for (s_record& r : row) r = s_record{};
        }
        Discard_Save();
    }

    int32_t Yield(int32_t weapon_class, int32_t shooter, int32_t target) {
        if (weapon_class < 0 || weapon_class >= WEAPON_CLASSES) return 0;
        // A step of the estimate: `usual` counts as USUAL_BATTLES battles beside those of the records.
        const auto learn = [weapon_class](int32_t usual, uint64_t dealt, uint64_t possible, uint64_t battles) {
            if (possible == 0 || battles == 0) return usual;
            const int64_t own = static_cast<int64_t>(std::min<uint64_t>(dealt * 1000 / possible, 2000));
            return static_cast<int32_t>((static_cast<int64_t>(usual) * USUAL_BATTLES + own * static_cast<int64_t>(battles)) /
                (USUAL_BATTLES + static_cast<int64_t>(battles)));
        };
        uint64_t dealt = 0;
        uint64_t possible = 0;
        uint64_t battles = 0;
        for (int32_t other = 0; other < MAX_PLAYERS; ++other) {
            const s_record& r = Record(shooter, other);
            if (r.possible[weapon_class] == 0) continue;
            dealt += r.dealt[weapon_class];
            possible += r.possible[weapon_class];
            battles += r.battles;
        }
        const int32_t general = learn(USUAL_YIELD[weapon_class], dealt, possible, battles);
        const s_record& own = Record(shooter, target);
        return learn(general, own.dealt[weapon_class], own.possible[weapon_class], own.battles);
    }

    int32_t Rival(int32_t shooter) {
        int32_t rival = -1;
        for (int32_t other = 0; other < MAX_PLAYERS; ++other) {
            const uint32_t battles = Record(shooter, other).battles;
            if (battles > (rival < 0 ? 0 : Record(shooter, rival).battles)) rival = other;
        }
        return rival;
    }

    int32_t Battles(int32_t shooter) {
        uint32_t battles = 0;
        for (int32_t other = 0; other < MAX_PLAYERS; ++other) battles += Record(shooter, other).battles;
        return static_cast<int32_t>(battles);
    }

    int32_t Seen_Shield(int32_t shooter, int32_t target) {
        const s_record& r = Record(shooter, target);
        return r.rounds == 0 ? -1 : static_cast<int32_t>((r.shield_rounds + r.rounds / 2) / r.rounds);
    }

    uint32_t Save_Size() {
        return sizeof(uint16_t) + MAX_PLAYERS * MAX_PLAYERS * FIELDS * sizeof(uint32_t);
    }

    void Write_Save(SERIAL::Writer_* writer) {
        writer->Write_Uint16(SAVE_PAYLOAD_VERSION);
        for (auto& row : memory) {
            for (s_record& r : row) {
                uint32_t* fields[FIELDS];
                Fields_(&r, fields);
                for (const uint32_t* f : fields) writer->Write_Uint32(*f);
            }
        }
    }

    bool Parse_Save(SERIAL::Reader_* reader, std::string* error) {
        const auto fail = [&](const char* text) {
            if (error != nullptr) *error = text;
            Discard_Save();
            return false;
        };
        if (reader == nullptr || reader->Remaining() != Save_Size()) return fail("battle lessons have the wrong size");
        if (reader->Read_Uint16() != SAVE_PAYLOAD_VERSION) return fail("unsupported battle lessons payload version");
        for (auto& row : pending) {
            for (s_record& r : row) {
                uint32_t* fields[FIELDS];
                Fields_(&r, fields);
                for (uint32_t* f : fields) {
                    *f = reader->Read_Uint32();
                    if (*f > LIMIT) return fail("battle lessons have an out-of-range value");
                }
            }
        }
        if (reader->Failed()) return fail("battle lessons are truncated");
        has_pending = true;
        return true;
    }

    void Commit_Save() {
        if (has_pending) {
            for (int32_t a = 0; a < MAX_PLAYERS; ++a) {
                for (int32_t b = 0; b < MAX_PLAYERS; ++b) memory[a][b] = pending[a][b];
            }
        }
        Discard_Save();
    }

    void Discard_Save() {
        for (auto& row : pending) {
            for (s_record& r : row) r = s_record{};
        }
        has_pending = false;
    }

} // namespace lessons
