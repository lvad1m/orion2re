#pragma once

#include <cstdint>
#include <string>

#include "command_line.h"

namespace startup {
    struct s_startup_options {
        std::string config_path = "orion2re.cfg";
        bool config_selected = false;
        bool skip_intro = false;
        bool log_requested = false;
        int32_t load_save = 0; // SAVE<n>.GAM, 1-10; zero means no request.
        uint32_t seed = 0; // Zero means randomize instead of overriding the seed.
        std::string game_directory;
        std::string oracle_record;
        std::string oracle_replay;
        int32_t oracle_turns = 100;
        uint32_t oracle_seed = 0;        // game seed for oracle-record (self-play bench); 0: use -seed, else 1
        int32_t oracle_difficulty = -1;  // 0..4 for oracle-record; -1 keeps the configured difficulty
        bool oracle_tactical = false;    // oracle-record with tactical-combat settings (AI ship designs for
                                         // tactical combat; battles between computer players stay strategic)
        int32_t oracle_players = -1;     // 2..8 empires for oracle-record; -1 keeps the configured number
        std::string oracle_human_save;   // oracle-record: after the last turn, empire 0 becomes the human and the
                                         // game is written to this save file (a mid-game save for UI checks)
        bool oracle_duels = false;       // oracle-record: after the last turn the kinds of ship designs fight duels (proving_ground.h)
        bool oracle_devices = false;     // and so does every special device by itself
        int32_t oracle_mentat = -1;      // oracle-record: the empires (bits) whose economy follows the mentat's advice, with a
                                         // record of every turn in <history>.pilot.jsonl (mentat_pilot.h); 0: the record only
        std::string ui_script;           // a script of key presses, clicks and screenshots run in an offscreen
                                         // window without sound (ui_script.h), for checking screens unattended
    };

    bool Parse_Startup_Options(int argc, const char* const* argv, s_startup_options* options, std::string* error, char prefix = command_line::OPTION_PREFIX);
} // namespace startup
