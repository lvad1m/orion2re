#include "pch.h"

#include "game/turn_oracle.h"

#include "game/game_journal.h"

#if defined(ORION2RE_DEBUG_BUILD)
#include <chrono>
#include <filesystem>
#include <fstream>

#include "game/config_refresh.h"
#include "game/council_ai.h"
#include "game/mentat_pilot.h"
#include "game/proving_ground.h"
#include "game/savegame.h"
#include "game/turn_oracle_history.h"
#include "game/user_paths.h"

namespace turn_oracle {
    namespace {
        std::filesystem::path history_directory;
        std::filesystem::path temporary_directory;
        bool recording;
        bool duels = false;
        bool devices = false;
        int32_t turns;
        uint32_t record_seed = 1;
        int32_t record_difficulty = -1;
        bool record_tactical = false;
        int32_t record_players = -1;
        std::filesystem::path human_save;  // oracle-human-save: empty = none
        int exit_status = EXIT_FAILURE;

        bool Capture_(const std::filesystem::path& path, std::string* error) {
            std::vector<uint8_t> bytes(SAVEGAME::BUFFER_CAPACITY);
            const char description[sizeof(SAVEGAME::s_metadata::description)] = "Turn oracle";
            SERIAL::Writer_ writer(bytes.data(), static_cast<uint32_t>(bytes.size()), "oracle save overflow");
            if (!SAVEGAME::Write_Game(&writer, description, game_random::Get_Random_Seed(), error)) return false;
            bytes.resize(writer.Length());
            return Write_File(path, bytes, error);
        }

        bool Load_Initial_(std::string* error) {
            std::vector<uint8_t> bytes;
            if (!Read_File(Turn_Path(history_directory, 0), &bytes, error)) return false;
            MOX2::Init_Map_Defaults();
            KEN::Ken_Init();
            HAROLD::Harold_Init();
            ERIC::Eric_Init();
            BILL::Bill_Init();
            SERIAL::Reader_ reader(bytes.data(), static_cast<uint32_t>(bytes.size()), "invalid oracle save", true);
            SAVEGAME::s_metadata metadata = {};
            s_settings settings = {};
            uint32_t seed = 0;
            if (!SAVEGAME::Read_Game(&reader, &metadata, &settings, &seed, error) || reader.Remaining() != 0) {
                if (error->empty()) *error = "invalid initial oracle save";
                return false;
            }
            if (metadata.game_type != 0 || metadata.version != SAVEGAME::CURRENT_VERSION) {
                *error = "oracle requires a current-version single-player save";
                return false;
            }
            MOX::settings = settings;
            MOX::stardate = metadata.stardate;
            MOX::game_type = metadata.game_type;
            // As FILEDEF does after a load: a settling ship that lands on the first turn needs its colony's slot, or it is lost for nothing. The
            // recorded games of the original were played without, so only where an empire plays by the mentat.
            if (mentat_pilot::Anyone_Follows()) COLONIZE::Restore_Colony_Slot_Reservations();
            SHIPMOVE::Allocate_New_Ship_Slots();
            RUSS::all_ai_game = 1;
            BILL::Cache_Player_Scientist_Anim();
            if (MOX::NUM_NEBULAS != 0) MAPGEN::Load_Nebula_Pictures();
            HAROLD::Load_Leader_Titles();
            CONFIG_REFRESH::Reload_Resources_Between_Screens();
            game_random::Set_Random_Seed(seed);
            return true;
        }

        bool Run_(std::string* error) {
            MOX::game_type = 0;
            RUSS::all_ai_game = 1;
            if (recording) {
                // Every player is generated as AI, without race-selection UI.
                memset(MOX::player, 0, MAX_PLAYERS * sizeof(*MOX::player));
                // Tactical settings change how computer players design ships (aidesign.cpp);
                // battles between computer players are strategic either way (combfind.cpp).
                MOX::settings.strategic_combat_flag = record_tactical ? 0 : 1;
                MOX::settings.auto_saves = 0;
                MOX::cmd_line_seed = record_seed;
                if (record_difficulty >= GAME_DIFFICULTY_TUTOR && record_difficulty < GAME_DIFFICULTY_COUNT) {
                    MOX::settings.game_difficulty = static_cast<int8_t>(record_difficulty);
                }
                if (record_players >= 2 && record_players <= MAX_PLAYERS) {
                    MOX::settings.number_of_players = static_cast<int8_t>(record_players);
                }
                if (!INITGAME::Init_New_Game(MOX::settings.game_difficulty, MOX::settings.galaxy_size, MOX::settings.galaxy_age, MOX::settings.number_of_players, 1, MOX::settings.starting_civilization_level)) {
                    *error = "oracle new-game initialization failed";
                    return false;
                }
                if (!Capture_(Turn_Path(history_directory, 0), error)) return false;
            }
            // Recording and playback must start at the same load boundary.
            if (!Load_Initial_(error)) return false;
            for (int32_t turn = 1; turn <= turns; ++turn) {
                MOX::return_screen = SCREEN_MAIN;
                NEXTTURN::Next_Turn();
                mentat_pilot::Write_Turn(turn);
                const auto canonical = Turn_Path(history_directory, turn);
                const auto actual = Turn_Path(temporary_directory, turn);
                if (!Capture_(recording ? canonical : actual, error)) return false;
                if (!recording && !Compare_Files(canonical, actual, error)) {
                    *error = "oracle mismatch at turn " + std::to_string(turn) + ", stardate " + std::to_string(MOX::stardate) + "\n" + *error;
                    return false;
                }
                if (!recording) {
                    std::error_code ignored;
                    std::filesystem::remove(actual, ignored);
                }
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "oracle: %s turn %d/%d", recording ? "recorded" : "matched", turn, turns);
                // Games without humans play to a winner when the council meets without them
                // (gameplay council_without_humans): an elected council, the last empire standing
                // or Antares captured end the game, and the history ends with it.
                if (council::meetings_without_humans) {
                    const char* kind = nullptr;
                    int16_t winner = -1;
                    if (diplodef::council_winner != -1) {
                        kind = "council";
                        winner = diplodef::council_winner;
                    } else if (COLCALC::N_Living_Players() < 2) {
                        kind = "conquest";
                        winner = NEXTTURN::Get_Winner();
                    } else {
                        for (int16_t i = 0; i < MOX::NUM_PLAYERS; ++i) {
                            if (MOX::player[i].captured_antares != 0) {
                                kind = "antares";
                                winner = i;
                                break;
                            }
                        }
                    }
                    if (kind != nullptr) {
                        game_journal::Game_Ends(winner);
                        printf("oracle: victory %s player %d at stardate %d (turn %d)\n", kind, (int)winner, (int)MOX::stardate, turn);
                        fflush(stdout);
                        turns = turn;
                        break;
                    }
                }
            }
            game_journal::Flush();
            if (recording) {
                std::ofstream manifest(history_directory / "history.txt");
                manifest << "orion2re-turn-oracle 1\n"
                         << turns << '\n';
                manifest.close();
                if (!manifest) {
                    *error = "cannot write oracle history manifest";
                    return false;
                }
            }
            if (!human_save.empty()) {
                // A mid-game save for checking the human's screens (ui_script.h): empire 0, played by the
                // computer so far, becomes the local human player. After the history, so it never changes it.
                MOX::PLAYER_NUM = 0;
                MOX::player[0].objectives = PLAYER_OBJECTIVE_HUMAN;
                // Only a human's first contact is ever marked: without the mark the next turn would hold the first meeting
                // with every known empire and drop the wars and treaties (diplomac::Determine_First_Contacts).
                for (int32_t i = 0; i < MOX::NUM_PLAYERS; ++i) {
                    if (MOX::player[0].contact[i] != 0) MOX::player[0].first_contact[i] = 1;
                }
                RUSS::all_ai_game = 0;
                if (!Capture_(human_save, error)) return false;
                printf("oracle: human save written to %s\n", human_save.string().c_str());
            }
            return true;
        }
    } // namespace

    bool Prepare(const startup::s_startup_options* options, std::string* error) {
        if (options->oracle_record.empty() && options->oracle_replay.empty()) return true;
        recording = !options->oracle_record.empty();
        record_seed = options->oracle_seed != 0 ? options->oracle_seed : (options->seed != 0 ? options->seed : 1);
        record_difficulty = options->oracle_difficulty;
        record_tactical = options->oracle_tactical;
        record_players = options->oracle_players;
        human_save.clear();
        if (!options->oracle_human_save.empty()) {
            std::error_code save_code;
            const std::string& save = options->oracle_human_save;
            human_save = std::filesystem::absolute(std::filesystem::path(std::u8string(save.begin(), save.end())), save_code).lexically_normal();
            if (save_code) {
                *error = "cannot resolve oracle-human-save: " + save_code.message();
                return false;
            }
        }
        std::error_code code;
        const std::string& directory = recording ? options->oracle_record : options->oracle_replay;
        history_directory = std::filesystem::absolute(std::filesystem::path(std::u8string(directory.begin(), directory.end())), code).lexically_normal();
        if (history_directory.filename().empty()) history_directory = history_directory.parent_path();
        if (!code && recording) {
            std::filesystem::create_directories(history_directory.parent_path(), code);
            if (!code && !std::filesystem::create_directory(history_directory, code)) {
                *error = "oracle record directory must not already exist: " + history_directory.string();
                return false;
            }
        }
        if (!code && !recording) {
            std::ifstream manifest(history_directory / "history.txt");
            std::string header;
            std::getline(manifest, header);
            if (header != "orion2re-turn-oracle 1" || !(manifest >> turns) || turns < 1 || turns > 100000) {
                *error = "invalid or incomplete oracle history: " + history_directory.string();
                return false;
            }
            manifest >> std::ws;
            if (!manifest.eof()) {
                *error = "unexpected trailing data in oracle history manifest";
                return false;
            }
        } else {
            turns = options->oracle_turns;
        }
        if (code) {
            *error = "cannot prepare oracle history: " + code.message();
            return false;
        }
        const auto temp_root = std::filesystem::temp_directory_path(code);
        if (!code) {
            for (int attempt = 0; attempt < 100; ++attempt) {
                const auto candidate = temp_root / ("orion2re-oracle-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" + std::to_string(attempt));
                if (std::filesystem::create_directory(candidate, code)) {
                    temporary_directory = candidate;
                    break;
                }
                if (code) break;
            }
        }
        if (code || temporary_directory.empty()) {
            *error = "cannot prepare oracle directories: " + code.message();
            return false;
        }
        user_paths::Set_Session_Directory(temporary_directory.string());
        duels = options->oracle_duels;
        devices = options->oracle_devices;
        if (options->oracle_mentat >= 0) {
            mentat_pilot::Prepare(static_cast<uint32_t>(options->oracle_mentat), std::filesystem::path(history_directory) += ".pilot.jsonl");
        }
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "oracle history: %s; temporary files: %s", history_directory.string().c_str(), temporary_directory.string().c_str());
        return true;
    }

    bool Is_Enabled() {
        return !history_directory.empty();
    }

    void Run() {
        std::string error;
        printf("oracle: %s %s\n", recording ? "recording" : "replaying", history_directory.string().c_str());
        fflush(stdout);
        if (Run_(&error)) {
            exit_status = EXIT_SUCCESS;
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "oracle: %s %d turns successfully", recording ? "recorded" : "verified", turns);
            printf("oracle: %s %d turns successfully\n", recording ? "recorded" : "verified", turns);
            if (duels) proving_ground::Run(devices);
        } else {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s", error.c_str());
            // Sanitizer builds redirect stderr to a log; keep CLI diagnostics visible.
            printf("%s\ntemporary files retained: %s\n", error.c_str(), temporary_directory.string().c_str());
        }
    }

    int Exit_Status() {
        return exit_status;
    }

    void Shutdown() {
        user_paths::Set_Session_Directory("");
        // Keep failed output available for inspection, but never modify history.
        if (exit_status == EXIT_SUCCESS && !temporary_directory.empty()) {
            std::error_code ignored;
            std::filesystem::remove_all(temporary_directory, ignored);
        }
    }
} // namespace turn_oracle
#endif
