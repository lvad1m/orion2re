#include "pch.h"

#include <charconv>

#include "startup_options.h"

namespace startup {
    bool Parse_Startup_Options(int argc, const char* const* argv, s_startup_options* options, std::string* error, char prefix) {
        if (options == nullptr || error == nullptr) {
            return false;
        }
        *options = {};
        const command_line::s_option_definition definitions[] = {
            {"config", true},
            {"skip-intro", false},
            {"load-save", true},
            {"game-dir", true},
            {"log", false},
            {"seed", true},
#if defined(ORION2RE_DEBUG_BUILD)
            {"oracle-record", true},
            {"oracle-replay", true},
            {"oracle-turns", true},
            {"oracle-seed", true},
            {"oracle-difficulty", true},
            {"oracle-tactical", false},
            {"oracle-players", true},
            {"oracle-human-save", true},
            {"ui-script", true},
            {"oracle-mentat", true},
            {"oracle-duels", false},
            {"oracle-devices", false},
#endif
        };
        std::vector<command_line::s_option> parsed;
        if (!command_line::Parse_Options(argc, argv, prefix, definitions, std::size(definitions), &parsed, error)) {
            return false;
        }
        for (const command_line::s_option& option : parsed) {
            switch (option.definition_index) {
                case 0:
                    options->config_path = option.value;
                    options->config_selected = true;
                    break;
                case 1:
                    options->skip_intro = true;
                    break;
                case 2: {
                    const char* begin = option.value.data();
                    const char* end = begin + option.value.size();
                    int32_t slot = 0;
                    const auto result = std::from_chars(begin, end, slot);
                    if (result.ec != std::errc() || result.ptr != end || slot < 1 || slot > 10) {
                        *error = std::string(1, prefix) + "load-save expects a save number from 1 to 10";
                        return false;
                    }
                    options->load_save = slot;
                    break;
                }
                case 3: options->game_directory = option.value; break;
                case 4: options->log_requested = true; break;
                case 5: {
                    const char* begin = option.value.data();
                    const char* end = begin + option.value.size();
                    const auto result = std::from_chars(begin, end, options->seed);
                    if (result.ec != std::errc() || result.ptr != end || options->seed == 0) {
                        *error = std::string(1, prefix) + "seed expects a whole number from 1 to 4294967295";
                        return false;
                    }
                    break;
                }
                case 6: options->oracle_record = option.value; break;
                case 7: options->oracle_replay = option.value; break;
                case 8: {
                    const char* begin = option.value.data();
                    const char* end = begin + option.value.size();
                    const auto result = std::from_chars(begin, end, options->oracle_turns);
                    if (result.ec != std::errc() || result.ptr != end || options->oracle_turns < 1 || options->oracle_turns > 100000) {
                        *error = "oracle-turns expects a whole number from 1 to 100000";
                        return false;
                    }
                    break;
                }
                case 9: {
                    const char* begin = option.value.data();
                    const char* end = begin + option.value.size();
                    const auto result = std::from_chars(begin, end, options->oracle_seed);
                    if (result.ec != std::errc() || result.ptr != end || options->oracle_seed < 1 || options->oracle_seed > 2147483647u) {
                        *error = "oracle-seed expects a whole number from 1 to 2147483647";
                        return false;
                    }
                    break;
                }
                case 10: {
                    const char* begin = option.value.data();
                    const char* end = begin + option.value.size();
                    const auto result = std::from_chars(begin, end, options->oracle_difficulty);
                    if (result.ec != std::errc() || result.ptr != end || options->oracle_difficulty < 0 || options->oracle_difficulty > 4) {
                        *error = "oracle-difficulty expects 0 (tutor) to 4 (impossible)";
                        return false;
                    }
                    break;
                }
                case 11:
                    options->oracle_tactical = true;
                    break;
                case 12: {
                    const char* begin = option.value.data();
                    const char* end = begin + option.value.size();
                    const auto result = std::from_chars(begin, end, options->oracle_players);
                    if (result.ec != std::errc() || result.ptr != end || options->oracle_players < 2 || options->oracle_players > 8) {
                        *error = "oracle-players expects 2 to 8 empires";
                        return false;
                    }
                    break;
                }
                case 13:
                    options->oracle_human_save = option.value;
                    break;
                case 14:
                    options->ui_script = option.value;
                    break;
                case 15: {
                    const char* begin = option.value.data();
                    const char* end = begin + option.value.size();
                    const auto result = std::from_chars(begin, end, options->oracle_mentat);
                    if (result.ec != std::errc() || result.ptr != end || options->oracle_mentat < 0 || options->oracle_mentat > 4095) {
                        *error = "oracle-mentat expects the empires that follow the mentat as bits, 0 to 4095";
                        return false;
                    }
                    break;
                }
                case 16:
                    options->oracle_duels = true;
                    break;
                case 17:
                    options->oracle_duels = options->oracle_devices = true;
                    break;
            }
        }
        if ((!options->oracle_record.empty() && !options->oracle_replay.empty()) ||
            (options->load_save != 0 && (!options->oracle_record.empty() || !options->oracle_replay.empty()))) {
            *error = "oracle-record, oracle-replay and load-save are mutually exclusive";
            return false;
        }
        if (!options->ui_script.empty() && (!options->oracle_record.empty() || !options->oracle_replay.empty())) {
            *error = "ui-script runs the game with its screens; it cannot be combined with the oracle";
            return false;
        }
        for (const command_line::s_option& option : parsed) {
            if (option.definition_index == 8 && options->oracle_record.empty()) {
                *error = "oracle-turns requires oracle-record; replay uses the recorded turn count";
                return false;
            }
            if ((option.definition_index == 9 || option.definition_index == 10 || option.definition_index == 11 ||
                    option.definition_index == 12 || option.definition_index == 13 || option.definition_index == 15 || option.definition_index == 16 || option.definition_index == 17) &&
                options->oracle_record.empty()) {
                *error = "oracle-seed, oracle-difficulty, oracle-tactical, oracle-players, oracle-human-save, oracle-mentat, oracle-duels and oracle-devices require oracle-record; replay uses the recorded game";
                return false;
            }
        }
        return true;
    }
} // namespace startup
