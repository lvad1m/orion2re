#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "game/mentat.h"

namespace SERIAL {
    class Reader_;
    class Writer_;
} // namespace SERIAL

// The mentat's game review (docs/LocalLLM/mentat.md, M3). At the start of each human turn, while the mentat is on, one compact
// record of what the human knows: the 25-turn ranking, colonies, population, treasury and income, research, own fleet and the
// detected strength of each empire in contact, council votes, wars, treaties, the council's last result, and a note of what
// the human did (orders, answered choices, wars, peace, treaties, colonies). The records live in the save section 'MHST' so
// the review outlives a load. The turning points are a pure function of the records; the review (the "Razbor" tab) names the
// top ones with what changed and what was done in the five turns before.
//
// Only the history section is written. The game state and game_random are never touched: the record reads the empire's own
// numbers, the news it may read (news.h Recent_For) and the ships it detects (SHIPSTAK::Is_Ship_Detected_By), as the summary does.
// The history is kept in this module (mentat_review_state.cpp: state, queries, save; mentat_review.cpp: behaviour).
namespace mentat::review {

    constexpr int32_t SLOTS = 8;  // the engine's MAX_PLAYERS (checked in mentat_review_state.cpp)
    constexpr int32_t RATINGS = 3;
    constexpr int32_t FIRST_STARDATE = 35000;

    // Programming choices (tuned by the author's play).
    constexpr int32_t FULL_TURNS = 300;    // every turn is kept this long, then every other turn
    constexpr int32_t MAX_RECORDS = 1024;  // the hard bound; at it the oldest record goes (its notes pass to the next)
    constexpr int32_t DONE_TURNS = 5;      // what was done: the notes of this many turns before a turning point
    constexpr int32_t MAX_POINTS = 10;     // the review names at most this many turning points
    constexpr int32_t MIN_SCORE = 30;      // ... none below this score
    constexpr int32_t BALANCE_MARGIN = 10; // a fleet balance crosses even when the new lead is at least this many percent
    constexpr int32_t POPULATION_FALL_PERCENT = 10;  // a sharp fall in population: at least this many percent, and
    constexpr int32_t POPULATION_FALL_MIN = 4;       // ... at least this many people
    constexpr int32_t INCOME_FALL_PERCENT = 40;      // a sharp fall in income: at least this many percent, and
    constexpr int32_t INCOME_FALL_MIN = 15;          // ... at least this many BC

    // What the human did (bits of s_record::notes).
    enum e_note : uint16_t {
        NOTE_ORDER_SPY = 1,    // an order of the Espionage tab (an operation, a smear campaign, a secret)
        NOTE_ORDER_DIP = 2,    // an act of the Diplomacy tab (a rival, a pact, an embargo, a marriage, hired pirates ...)
        NOTE_CHOICE = 4,       // a decision of the choice window answered
        NOTE_WAR = 8,          // the human declared war
        NOTE_PEACE = 16,       // a peace was made with the human
        NOTE_ALLIANCE = 32,    // an alliance was made with the human
        NOTE_TREATY = 64,      // the number of treaties rose
        NOTE_COLONY = 128,     // the human founded a colony
        NOTE_TAKEN = 256,      // the human took a colony by invasion
        NOTE_ALL = 511,
    };
    constexpr int32_t NOTE_COUNT = 9;

    constexpr int8_t COUNCIL_NONE = -1;    // no session since the previous record
    constexpr int8_t COUNCIL_NOBODY = -2;  // a session elected nobody; 0..7 the elected empire

    struct s_record {
        int32_t stardate = 0;
        uint8_t rank[RATINGS] = {};        // the place in the last ranking (population, fleet, technologies), 1 best, 0 none
        int16_t colonies = 0;
        int16_t population = 0;
        int32_t bc = 0;
        int16_t income = 0;
        int16_t research = 0;              // research points a turn
        uint16_t fleet = 0;                // own warship strength (saturating)
        uint16_t neighbour[SLOTS] = {};    // the detected warship strength of each empire in contact (0: none seen or no contact)
        int16_t votes = 0;                 // the human's council votes
        uint8_t wars = 0;                  // bit k: at war with empire k
        uint8_t treaties = 0;
        int8_t council = COUNCIL_NONE;     // the council's last result since the previous record
        uint16_t notes = 0;                // e_note bits: what was done during this turn
    };

    // ---- state (mentat_review_state.cpp: no game logic, no RNG) ----
    enum e_end : uint8_t { END_NONE = 0, END_WON = 1, END_LOST = 2 };
    const std::vector<s_record>& History();
    int16_t Player();       // the human the history belongs to, -1 none
    uint8_t Ended();        // e_end
    int32_t Revision();     // grows with every change (the panel rebuilds its text when it moves)
    // Appends a record. `previous_notes` are ORed into the last record first. The thinning of FULL_TURNS is the caller's
    // (Record_Turn); the bound MAX_RECORDS is held here. Returns false when the stardate does not rise.
    bool Append(int16_t player, const s_record& record, uint16_t previous_notes);
    // ORs notes into the last record (the human's act of this turn); the council result into the last record when it has none.
    void Add_Notes(int16_t player, uint16_t notes, int8_t council = COUNCIL_NONE);
    void Set_Ended(uint8_t how);
    bool Empty();
    void Clear();
    // A request for the panel to open on the review tab (the game ended); taken once.
    bool Take_Request();
    void Request();

    // Save section 'MHST' (game/rules_sections.h): version 1, the human (int8), the end (uint8), the count (uint16), then per
    // record, oldest first: stardate int32, rank[3] uint8, colonies int16, population int16, bc int32, income int16,
    // research int16, fleet uint16, neighbour[8] uint16, votes int16, wars uint8, treaties uint8, council int8, notes uint16.
    uint32_t Save_Size();
    void Write_Save(SERIAL::Writer_* writer);
    bool Parse_Save(SERIAL::Reader_* reader, std::string* error);
    void Commit_Save();
    void Discard_Save();

    // ---- behaviour (mentat_review.cpp) ----
    // The start of a human turn (mentat.cpp Turn_Start, the mentat on): one record of `player`. Reads only; the history is the
    // only thing written. Nothing for a player other than the first human recorded, or twice for one stardate.
    void Record_Turn(int16_t player);
    // The human acted (orders.cpp, orders_diplomacy.cpp, choices.cpp): a note on the turn's record. Nothing with the mentat off.
    void Note(int16_t player, uint16_t bits);
    // The game ends (nextturn_runtime.cpp Next_Turn: the human is eliminated (winner -1), one empire is left, the council elects,
    // Antares is taken; `winner` is the empire that won): a last record when the human lives, the result kept (won when the
    // winner is the human of the history), the panel asked to open on the review.
    void Game_Over(int16_t winner);

    enum e_point : uint8_t {
        POINT_RANK_UP = 0,
        POINT_RANK_DOWN = 1,
        POINT_COLONIES_GAIN = 2,
        POINT_COLONIES_LOSS = 3,
        POINT_BALANCE_WON = 4,   // the lead in fleet strength over a neighbour passed to the human
        POINT_BALANCE_LOST = 5,  // ... to the neighbour
        POINT_COUNCIL = 6,
        POINT_WAR_BEGIN = 7,
        POINT_WAR_END = 8,
        POINT_POPULATION_FALL = 9,
        POINT_INCOME_FALL = 10,
        POINT_COUNT = 11,
    };

    struct s_point {
        uint8_t kind = POINT_COUNT;
        int32_t stardate = 0;   // the record where the change shows
        int32_t score = 0;
        int16_t who = -1;       // the rating (rank) or the empire (balance, council, war)
        int32_t from = 0;       // the figure before and after (rank, colonies, population, income, war count; balance: own strength)
        int32_t to = 0;
        int32_t mine = 0;       // balance: own strength before / now, and theirs before / now
        int32_t mine_was = 0;
        int32_t theirs = 0;
        int32_t theirs_was = 0;
        uint16_t done = 0;      // e_note bits of the DONE_TURNS turns before
        int32_t done_turns = 0; // how many turns of them the history holds
    };
    // The turning points of `history` of the empire `human`: pure. Every change scored by its size, the largest MAX_POINTS of at least MIN_SCORE, in
    // the order of the turns. The "done before" notes are attached.
    void Find_Points(const std::vector<s_record>& history, int16_t human, std::vector<s_point>* out);

    // The review as text (keys mentat.review.*; the names in the game's bytes, as mentat.h s_text).
    struct s_entry {
        int32_t turn = 0;  // stardate - 35000
        int32_t score = 0;
        s_text what;
        s_text changed;
        s_text done;
    };
    struct s_review {
        int32_t records = 0;
        int32_t first_turn = 0;
        int32_t last_turn = 0;
        uint8_t ended = END_NONE;
        std::vector<s_entry> entries;
    };
    // Builds the review of the history now: what a click on the tab shows. Reads the history and the empires' names only.
    void Build_Review(s_review* out);
    s_entry Describe_Point(const s_point& point);

} // namespace mentat::review
