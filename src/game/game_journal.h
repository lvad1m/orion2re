#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

// The journal of a game (interface game_journal; docs/LocalLLM/game-journal.md, approved by the author on 31.12.2026): plain text a player can
// read, check and hand to an AI for a review. One file for the player's own game: what the engine would do in their place and why, what they
// did, and where the two differ; if asked for, a second one with what the rivals ordered and why.
//
// Only what is on the list of the design is written: figures and the game's own names. Whatever a player types - the ruler, the race, the ship
// designs, stars given a new name - is replaced (s_plain_names); of the game's log only the lines of the modules on a list are heard, which hold
// numbers and fixed words (game_journal.cpp MODULES); there is no path, clock or machine in it. There is no journal of a network game. It reads only: no dice, nothing in saves, the game is the same with and without it.
//
// This header is bound to the configuration: only standard headers.
namespace game_journal {

    enum e_mode : uint8_t {
        OFF = 0,
        YOU = 1,
        ALL = 2,  // the rivals' file too
    };
    inline uint8_t mode = OFF;       // interface game_journal
    inline char* folder = nullptr;   // interface game_journal_folder; empty: game_journal beside the game

    // What the modules leave here in passing; the journal takes it at the next turn's start or end. Inline, so that they need nothing else of it.
    struct s_battle {
        int32_t stardate = 0;
        int32_t star = -1;
        int32_t colony = -1;
        int32_t side[2] = {-1, -1};  // the attacker, the defender
        int32_t ships[2] = {};
        int32_t left[2] = {};
        int32_t retreated[2] = {};
        int32_t cost[2] = {};        // of the warships before the battle: the chance of victory is reckoned from them (war_odds.h)
        bool tactical = false;
        int32_t rounds = 0;
        bool won = false;            // by the attacker
        bool told = false;           // in the rivals' file
    };
    // An empty treasury took these, in units of industry (decision_log.cpp Treasury_After).
    struct s_broke {
        int16_t player = -1;
        int32_t stardate = 0;
        int32_t ships = 0;
        int32_t ship_cost = 0;
        int32_t buildings = 0;
        int32_t build_cost = 0;
    };
    struct s_act {
        int16_t player = -1;
        std::string key;  // the name of the act, of data/base/texts
        int16_t target = -1;
        int16_t third = -1;
        std::string answer;  // a key as well: why it came to nothing; empty when it was done
    };
    struct s_answer {
        int16_t player = -1;
        std::string title;  // in the game's bytes, as the window showed them
        std::string body;
        std::string option;
    };
    inline std::vector<s_battle> battles;
    inline std::vector<s_broke> broke;
    inline std::vector<s_act> acts;
    inline std::vector<s_answer> answers;
    // The orders behind every piece of advice the player was shown this turn (mentat.h s_order): the advice follows what the player has done already,
    // so what the engine proposes late in the turn is no difference either.
    struct s_shown {
        int16_t player = -1;
        int32_t kind = 0;
        int32_t colony = -1;
        int32_t product = -1;
        int32_t leader = -1;
        int32_t target = -1;
        bool operator==(const s_shown&) const = default;
    };
    inline std::vector<s_shown> shown;
    inline int32_t loads = 0;  // saved games loaded: the turn is written anew after each
    inline void Battle(const s_battle& battle) {
        if (mode != OFF) battles.push_back(battle);
    }
    void Broke(const s_broke& what);
    inline void Act(s_act act) {
        if (mode != OFF) acts.push_back(std::move(act));
    }
    inline void Answer(s_answer answer) {
        if (mode != OFF) answers.push_back(std::move(answer));
    }

    inline void Shown(const s_shown& order) {
        if (mode == OFF) return;
        for (const s_shown& known : shown) {
            if (known == order) return;
        }
        shown.push_back(order);
    }

    // The start of the player's turn, before anything is shown (report.cpp Display_Report_Aux; more than once a turn is harmless): the turn's
    // line, what has happened since the last one, what the engine would do now. `seat`: a computer's seat that is played by the engine's words
    // (mentat_pilot.h, debug builds), written as a player's.
    void Turn_Starts(int16_t player, bool seat = false);
    // TURN is pressed: what the player has changed since Turn_Starts, and where the engine would have done otherwise.
    void Turn_Ends(int16_t player, bool seat = false);
    void Turn_Ends_For_Humans();
    // The same for the seats that are played by the engine's words, around the computer's part of the turn (decision_log.h).
    void Seats_Start();
    void Seats_End();

    // The rivals' orders with their reasons are wanted (decision_log.h).
    bool Wants_Rivals();
    struct s_rival_line {
        int16_t player = -1;
        std::string topic;
        std::string text;
        std::string why;
    };
    void Rivals(const std::vector<s_rival_line>& lines);

    // The game is over: `winner` -1 when nobody won (the human fell).
    // What the rivals' file still waits for: it is written with the player's next turn otherwise.
    void Flush();
    void Game_Ends(int16_t winner);
    // The files could not be written: the journal is off until the game is started again. The mentat says so on that turn.
    bool Failed(int32_t stardate);

    // While it lives, every name a player has typed is another one in the game's tables: the ruler, a race the game does not know, the ship
    // designs, stars the game did not name. All is put back at its end.
    class s_plain_names {
      public:
        s_plain_names();
        ~s_plain_names();
        s_plain_names(const s_plain_names&) = delete;
        s_plain_names& operator=(const s_plain_names&) = delete;
        // A finished text of the game's (a window's words) with those names replaced.
        std::string Clean(std::string text) const;

      private:
        struct s_name {
            char* at = nullptr;
            size_t size = 0;
            std::string was;
        };
        void Swap_(char* at, size_t size, const std::string& plain);
        std::vector<s_name> names_;
        std::vector<std::pair<std::string, std::string>> pairs_;  // typed, plain; the longest first
    };

    void Clear();  // forgets the game in hand (tests)
    // Tests, which have no game files: the names the game gives to stars (starname.lbx).
    void Set_Star_Names(std::vector<std::string> names);

} // namespace game_journal
