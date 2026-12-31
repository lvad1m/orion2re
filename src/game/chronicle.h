#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace SERIAL {
    class Reader_;
    class Writer_;
} // namespace SERIAL

namespace news {
    struct s_item;
} // namespace news

// The chronicle: the human knows what happens (docs/LocalLLM/human-ui.md, stage 1, «Хроника»). The modules write a line
// for a human empire where they act on it or on its colonies (Add, next to their log line); the galaxy's news (news.h) is
// copied for each human that may read it (On_News). At the start of the human's turn a window shows every line not yet
// shown, in three groups: what was done to the human, the human's colonies, the galaxy. The F11 panel keeps the lines of
// the last turns on its «Хроника» tab.
//
// It only records text: it never draws from game_random and never changes the game. A line is a key of data/base/texts
// (chronicle.*) and its named values in the game's bytes (CP866 in a Russian game, as the game's own names are). The lines
// are kept in the save section 'CHRN' (written only when there is one), so the panel's history outlives a load.
// The setting is "interface chronicle" (off by default; local, not synchronized); there is no chronicle in a network game.
//
// The state (chronicle_state.cpp: no game logic) and the behaviour (chronicle.cpp) are apart, so a test of a module that
// writes lines links the state and a stub of the rest.
namespace chronicle {

    extern bool enabled;  // interface chronicle

    // Programming choices (tuned by the author's play).
    constexpr int32_t MAX_ENTRIES = 240;    // lines held; the oldest go first
    constexpr int32_t MAX_ARGS = 8;         // named values of a line
    constexpr int32_t MAX_STRING = 200;     // bytes of a key, a name or a value (longer ones are cut)
    constexpr int32_t WINDOW_LINES = 40;    // lines in the window at the start of the turn; the rest only on the tab
    constexpr int32_t PANEL_TURNS = 30;     // the tab shows the lines of this many last turns

    enum e_group : uint8_t {
        GROUP_YOU = 0,       // what was done to the human (and by whom, when the human may know)
        GROUP_COLONIES = 1,  // what happened in the human's colonies and to the human's ships
        GROUP_GALAXY = 2,    // the galaxy's news the human may read
        GROUP_COUNT = 3,
    };

    // texts::t_args, spelled out: this header is a config bind header and must build on its own.
    using t_args = std::vector<std::pair<std::string, std::string>>;

    struct s_entry {
        int32_t stardate = 0;
        int8_t player = -1;
        uint8_t group = GROUP_YOU;
        bool shown = false;  // the window at the start of the turn showed it
        std::string key;
        t_args args;
    };

    // ---- state (chronicle_state.cpp: no game logic, no RNG) ----

    // Appends a line, dropping the oldest when MAX_ENTRIES are held; keys, names and values are cut to MAX_STRING bytes
    // and the values to MAX_ARGS. Raises the revision.
    void Push(const s_entry& entry);
    int32_t Count();
    // The line `index` places from the oldest (0 = oldest); nullptr out of range.
    const s_entry* Nth(int32_t index);
    // Lines of `player` the window has not shown; and marking them shown (raises the revision when one was).
    int32_t Unshown(int16_t player);
    void Mark_Shown(int16_t player);
    // A number that changes whenever the lines change (the panel rebuilds its text then).
    uint32_t Revision();
    void Clear();
    bool Empty();

    // Save section 'CHRN' (game/rules_sections.h): payload version 1, the count (uint16), then per line, oldest first:
    // stardate int32, player int8, group uint8, shown uint8, the key, the number of values (uint8) and per value its name
    // and its text; every string is a length (uint8) and its bytes.
    uint32_t Save_Size();
    void Write_Save(SERIAL::Writer_* writer);
    bool Parse_Save(SERIAL::Reader_* reader, std::string* error);
    void Commit_Save();
    void Discard_Save();

    // ---- behaviour (chronicle.cpp) ----

    // Whether `player` keeps a chronicle: the setting is on, the player is a human empire still in the game, and the game
    // is not a network game.
    bool Keeps(int16_t player);
    // Whether some empire keeps one (the panel's tab is there).
    bool Panel_Available();

    // Writes a line for `player` at the present stardate when Keeps(player); nothing otherwise. `key` is a texts key
    // (chronicle.<module>.<what>), the values are in the game's bytes (the names below give them).
    void Add(int16_t player, e_group group, const char* key, t_args args = {});
    // The same line for every empire that keeps a chronicle (a galaxy-wide event).
    void Add_All(e_group group, const char* key, t_args args = {});

    // Names and numbers for the values, in the game's bytes: an empire (the race name, the Antarans for their owner
    // number, "?" out of range), a star, the star of a colony, a leader, a number.
    std::string Empire(int32_t player);
    std::string Star(int32_t star);
    std::string Colony(int32_t colony);
    std::string Leader(int32_t leader);
    std::string Num(int64_t value);

    // A fact of the news ring (news.h Add): a line of GROUP_GALAXY for every empire that keeps a chronicle and may read
    // it (news::Visible_To). Facts another module writes itself (new events, crises) are not copied.
    void On_News(const news::s_item& item);
    // The same fact as `viewer` reads it, whether or not a chronicle is kept; false: it has no line (whether they may know it is not asked).
    bool Of_News(int16_t viewer, const news::s_item& item, s_entry* out);

    // A line's text: the game's bytes (the window) or UTF-8 (the panel).
    std::string Game(const s_entry& entry);
    std::string Utf8(const s_entry& entry);

    // The step of the start-of-turn chain (report.cpp Display_Report_Aux): 0 when `player` has no line to show; else, with
    // `show_ui`, shows the window (GENDRAW::Chronicle_Box), marks the lines shown and returns 1.
    int8_t Has_New(int16_t player, bool show_ui);

} // namespace chronicle

namespace GENDRAW {
    // The chronicle's window (chronicle_box.cpp): a dimmed screen and a panel with the title, then the lines under the
    // heading of their group (`lines`: group and text in the game's bytes, grouped already), in pages; a click or Esc
    // turns the page and closes the window after the last one. `hint` is the line at the bottom ("{page}/{pages}" in
    // it is replaced).
    void Chronicle_Box(const char* title, const std::vector<std::pair<uint8_t, std::string>>& lines,
        const char* const headings[chronicle::GROUP_COUNT], const char* hint);

    // Darkens the screen under a window of the start-of-turn chain (the chronicle's, a choice's) after making the text
    // box colours (TEXTBOX::Get_Mox_Text_Box_Base_Colors) mean what they mean on the main screen (chronicle_box.cpp).
    void Darken_For_Report_Window();
} // namespace GENDRAW
