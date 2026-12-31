#pragma once

// Launcher logic without any UI (docs/LocalLLM/launcher.md): presets and sliders to `user.cfg`
// statements, reading a launcher-written `user.cfg` back, the launcher's own settings file, and the
// game's command line. The game reads `<exe dir>/data/user.cfg` after its main config, so the
// launcher never touches `orion2re.cfg`.

#include <map>
#include <string>
#include <vector>

namespace launcher {

    enum e_preset : int {
        PRESET_CLASSIC = 0,        // the original game, advisor off
        PRESET_V150 = 1,           // the 1.50 mod, advisor off
        PRESET_LIVING_RIVALS = 2,  // advisor on with every measured mechanic
        PRESET_ALL_NEW = 3,        // Living rivals plus every box of mechanics.json5 (the playtest setup)
        PRESET_CUSTOM = 4,         // whatever the sliders and boxes say
        PRESET_COUNT = 5,
    };

    // The interface language (setting "interface language": en, ru, de, fr) and the launcher's own language.
    enum e_language : int {
        LANGUAGE_ENGLISH = 0,
        LANGUAGE_RUSSIAN = 1,
        LANGUAGE_GERMAN = 2,
        LANGUAGE_FRENCH = 3,
        LANGUAGE_COUNT = 4,
    };

    // "en", "ru", "de", "fr" (an unknown value: "en"), and back (an unknown id: English).
    // The journal's folder as user.cfg can hold it: forward slashes, no quotes, at most 200 bytes.
    std::string Journal_Folder(const std::string& typed);
    const char* Language_Id(e_language language);
    e_language Language_From_Id(const std::string& id);

    // Slider positions: 0 = off, 1 = normal, 2 = strong.
    struct s_mechanics {
        bool advisor = true;
        int espionage = 1;         // 1: rules_spies; 2: also 60 PP spies and a doubled spy-target weight
        int expansion = 1;         // 1: colony ships; 2: also outposts (cost long games, see README 10.4.2)
        bool rivals_adapt = true;  // objectives, exploration, Lanchester and decisive force
        bool diplomacy = true;     // coalition against the leader and the Byzantine doctrine
        bool phases = true;        // advisor rules_phases: leaders conquer, everyone resists a would-be winner
        bool research_fix = true;  // ai research_uses_own_output
        bool memory = true;        // diplomacy memory: trust heals, grievances fade, war weariness (every empire)
        bool stubborn_defence = true;  // combat ai_retreat_ratio 20 for a defending computer side (tactical.md 6)
    };

    // The mentat panel (interface mentat, mentat_detail, mentat_open, mentat_period; docs/LocalLLM/mentat.md),
    // chosen with the launcher's combos for any preset (the author, 30.11.2026: "в ланчере ... в комбоксе выбрать
    // уровень ментата"). The defaults are the author's playtest choice of 30.11.2026: advice at the medium level.
    enum e_mentat_mode : int { MENTAT_OFF = 0, MENTAT_SUMMARY = 1, MENTAT_ADVICE = 2, MENTAT_MODE_COUNT = 3 };
    enum e_mentat_detail : int { MENTAT_BRIEF = 0, MENTAT_MEDIUM = 1, MENTAT_DETAILED = 2, MENTAT_DETAIL_COUNT = 3 };
    enum e_mentat_open : int {
        MENTAT_OPEN_TURN = 0,
        MENTAT_OPEN_PERIOD = 1,
        MENTAT_OPEN_CRITICAL = 2,
        MENTAT_OPEN_KEY = 3,
        MENTAT_OPEN_COUNT = 4,
    };
    constexpr int MENTAT_PERIOD_MIN = 1;
    constexpr int MENTAT_PERIOD_MAX = 50;
    constexpr int MENTAT_FONT_MIN = 6;   // interface mentat_font_size: pixels per 480 lines of the window
    constexpr int MENTAT_FONT_MAX = 40;
    constexpr int MENTAT_FONT_DEFAULT = 11;
    // Where the taste of the player's race and the sums differ (interface mentat_taste; docs/LocalLLM/mentat.md 12.16).
    enum e_mentat_taste : int { MENTAT_TASTE_BOTH = 0, MENTAT_TASTE_RACE = 1, MENTAT_TASTE_SUMS = 2, MENTAT_TASTE_COUNT = 3 };
    struct s_mentat {
        e_mentat_mode mode = MENTAT_ADVICE;
        e_mentat_detail detail = MENTAT_MEDIUM;
        e_mentat_taste taste = MENTAT_TASTE_BOTH;
        e_mentat_open open = MENTAT_OPEN_CRITICAL;
        int period = 5;  // turns, used with MENTAT_OPEN_PERIOD
        int font_size = MENTAT_FONT_DEFAULT;  // the panel's text height (grows with the window)
        bool shown = true;  // interface mentat_shown: folded to its bar from the start of a game (the author, 28.12.2026)
    };

    struct s_settings {
        e_preset preset = PRESET_LIVING_RIVALS;
        e_language language = LANGUAGE_ENGLISH;
        std::string game_dir[LANGUAGE_COUNT];  // original data folder per language (v1_31eng, v1_31rus, ...)
        s_mechanics mechanics;                 // used by PRESET_CUSTOM
        std::vector<std::string> mods;         // extra `enable <id>;` for PRESET_CUSTOM
        std::vector<std::string> new_mechanics;  // checked boxes of the mechanics page, "namespace.name"
        s_mentat mentat;                         // the mentat's combos (every preset)
        // The rivals play without the tastes and leanings of their races (advisor rules_race_taste, rules_race_habits, rules_race): always the best by the sums.
        // Not a difficulty level. For every preset whose rivals adapt (the author, 28.12.2026).
        bool full_strength = false;
        // The journal of the game (interface game_journal, docs/LocalLLM/game-journal.md), for every preset.
        bool journal = false;
        bool journal_rivals = false;  // the second file, with the rivals' decisions
        std::string journal_folder;   // UTF-8; empty: game_journal beside the game
        // Settings of the former user.cfg that no control of the launcher stands for ("spy operations = 16383;"): written back for
        // PRESET_ALL_NEW and PRESET_CUSTOM, only remembered in a comment for the presets that stand for fixed rules.
        std::vector<std::string> kept;
    };

    // One setting of the settings catalog (settings_catalog.json, written by `config-tool catalog`).
    struct s_catalog_entry {
        std::string name_space, name, group, category, title, description, remarks, type;
        std::string default_text;  // "true", "false", a number, or an enum symbol
        bool default_bool = false;
    };

    struct s_catalog {
        std::vector<s_catalog_entry> entries;
        const s_catalog_entry* Find(const std::string& name_space, const std::string& name) const;
    };

    // The "new mechanics" list (mechanics.json5): bool settings grouped by documentation category.
    struct s_mechanic_ref {
        std::string name_space, name;
    };
    struct s_mechanic_category {
        std::string id, title;
        std::vector<s_mechanic_ref> settings;
    };
    struct s_mechanics_list {
        std::vector<s_mechanic_category> categories;
        size_t Count() const;
    };

    // The title and the explanation of a mechanic in the game's own texts (texts/<lang>.json5, "mechanics.<namespace>.<name>").
    struct s_mechanic_text {
        std::string title, body;
    };
    using t_mechanic_texts = std::map<std::string, s_mechanic_text>;  // "namespace.name" -> its texts

    // False (and the output cleared) when the text is not the expected JSON / JSON5.
    bool Parse_Catalog(const std::string& json, s_catalog* catalog);
    bool Parse_Mechanics_List(const std::string& json5, s_mechanics_list* list);
    // The "mechanics" object of a texts/<lang>.json5 file: every entry with a title.
    bool Parse_Mechanic_Texts(const std::string& json5, t_mechanic_texts* texts);

    // The boxes of the mechanics page: keys are "namespace.name".
    bool Mechanic_On(const s_settings& settings, const std::string& name_space, const std::string& name);
    void Set_Mechanic(s_settings* settings, const std::string& name_space, const std::string& name, bool on);

    // First line of every launcher-written user.cfg; a file without it was written by hand.
    extern const char* const USER_CFG_MARKER;

    // The mechanics a preset stands for (PRESET_CUSTOM: the defaults).
    s_mechanics Preset_Mechanics(e_preset preset);

    // The complete user.cfg text for `settings` (marker line, comments, statements). `list` is the
    // mechanics list: PRESET_ALL_NEW turns every box of it on; for PRESET_CUSTOM only boxes in it are
    // written. Without a list (nullptr) PRESET_ALL_NEW is Living rivals and custom boxes are written as is.
    // The text language is written as `interface language = ru;` (de, fr; nothing for English).
    std::string Build_User_Cfg(const s_settings& settings, const s_mechanics_list* list = nullptr);

    // True when `text` was written by the launcher (starts with USER_CFG_MARKER).
    bool Is_Launcher_User_Cfg(const std::string& text);

    // Reads the preset, mechanics and mods back from a launcher-written user.cfg. False (and
    // `settings` unchanged) when the text does not parse or was not written by the launcher.
    bool Read_User_Cfg(const std::string& text, s_settings* settings);

    // The language whose texts a data folder holds: Russian when its name contains "rus", German for "germ" or "deut",
    // French for "fren" or "fran", else English.
    e_language Language_For_Game_Dir(const std::string& game_dir);

    // The launcher's own settings file (launcher.ini next to the executable), key=value lines.
    std::string Build_Launcher_Ini(const s_settings& settings);
    void Read_Launcher_Ini(const std::string& text, s_settings* settings);

    // Arguments to start the game: executable path, then /game-dir <folder of the chosen language>
    // when that folder is set. German and French without a folder of their own use the English one (the
    // original releases put every language's data in one folder).
    std::vector<std::string> Game_Arguments(const std::string& game_exe, const s_settings& settings);

} // namespace launcher
