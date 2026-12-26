#include "pch.h"

#include <SDL3/SDL_main.h>
#if defined(ORION2RE_ASAN_BUILD)
#include <sanitizer/common_interface_defs.h>
#endif

#include "config/config_loader.h"
#include "game/text_language.h"
#include "game/texts.h"
#include "game/user_paths.h"
#include "game/turn_oracle.h"
#include "game/ui_script.h"
#include "lua/lua_mod_runtime.h"
#include "startup_directory.h"
#include "startup_options.h"

#if defined(_WIN32)
#include <io.h>
#include <process.h>
#include "windows_crash_dump.h"
#else
#include <unistd.h>
#endif

#if defined(_WIN32) && defined(_DEBUG)
#include <crtdbg.h>
#include <cstdarg>
#include <rtcapi.h>

extern "C" __declspec(dllimport) unsigned int __stdcall SetErrorMode(unsigned int mode);

// Unattended debug runs (turn oracle, self-play bench, or ORION2RE_SILENT_CRASH set): C runtime
// assertions and run-time check failures go to stderr and the process exits with code 3, instead
// of a modal "Debug Error" dialog that blocks the run until someone clicks it.
static int __cdecl Silent_Rtc_Error_(int error_type, const wchar_t* file, int line, const wchar_t* module,
    const wchar_t* format, ...) {
    wchar_t message[1024] = {};
    va_list args;
    va_start(args, format);
    _vsnwprintf_s(message, _countof(message), _TRUNCATE, format, args);
    va_end(args);
    fwprintf(stderr, L"run-time check failure %d at %ls(%d), module %ls: %ls\n", error_type,
        file != nullptr ? file : L"?", line, module != nullptr ? module : L"?", message);
    fflush(stderr);
    printf("run-time check failure (details on stderr)\n");
    fflush(stdout);
    _exit(3);
}

static void Install_Silent_Crash_Handlers_() {
    for (int type : {_CRT_WARN, _CRT_ERROR, _CRT_ASSERT}) {
        _CrtSetReportMode(type, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
        _CrtSetReportFile(type, _CRTDBG_FILE_STDERR);
    }
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    _RTC_SetErrorFuncW(Silent_Rtc_Error_);
    SetErrorMode(0x0001u /* SEM_FAILCRITICALERRORS */ | 0x0002u /* SEM_NOGPFAULTERRORBOX */ |
        0x8000u /* SEM_NOOPENFILEERRORBOX */);
}
#endif

static FILE* _game_log_file;
static SDL_LogOutputFunction _console_log_output;
static void* _console_log_userdata;

static const char* Log_Priority_Name_(SDL_LogPriority priority) {
    switch (priority) {
        case SDL_LOG_PRIORITY_TRACE: return "TRACE";
        case SDL_LOG_PRIORITY_VERBOSE: return "VERBOSE";
        case SDL_LOG_PRIORITY_DEBUG: return "DEBUG";
        case SDL_LOG_PRIORITY_INFO: return "INFO";
        case SDL_LOG_PRIORITY_WARN: return "WARN";
        case SDL_LOG_PRIORITY_ERROR: return "ERROR";
        case SDL_LOG_PRIORITY_CRITICAL: return "CRITICAL";
        default: return "UNKNOWN";
    }
}

static void SDLCALL Game_Log_Output_(void* userdata, int category, SDL_LogPriority priority, const char* message) {
    if (_console_log_output != nullptr) {
        _console_log_output(_console_log_userdata, category, priority, message);
    }

    FILE* log_file = static_cast<FILE*>(userdata);
    if (log_file != nullptr) {
        fprintf(log_file, "%s: %s\n", Log_Priority_Name_(priority), message);
        fflush(log_file);
    }
}

static const char* Logs_Parent_Path_() {
    return user_paths::Is_Enabled() ? user_paths::Get_Directory(user_paths::USER_DIRECTORY_STATE) : SDL_GetBasePath();
}

static void Configure_Game_Log_() {
    const char* base_path = Logs_Parent_Path_();
    const std::string logs_path = std::string(base_path != nullptr ? base_path : "") + "logs";
    if (!SDL_CreateDirectory(logs_path.c_str())) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "unable to create log directory '%s': %s", logs_path.c_str(), SDL_GetError());
        return;
    }

#if defined(_WIN32)
    const int process_id = _getpid();
    const char path_separator = '\\';
#else
    const int process_id = getpid();
    const char path_separator = '/';
#endif

    const std::string log_file_path = logs_path + path_separator + "game." + std::to_string(process_id) + ".log";
    _game_log_file = fopen(log_file_path.c_str(), "w");
    if (_game_log_file == nullptr) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "unable to open log file '%s': %s", log_file_path.c_str(), strerror(errno));
        return;
    }
    SDL_GetLogOutputFunction(&_console_log_output, &_console_log_userdata);
    SDL_SetLogOutputFunction(Game_Log_Output_, _game_log_file);
}

static void Shutdown_Game_Log_() {
    if (_game_log_file == nullptr) {
        return;
    }

    SDL_SetLogOutputFunction(_console_log_output, _console_log_userdata);
    fclose(_game_log_file);
    _game_log_file = nullptr;
}

#if defined(ORION2RE_ASAN_BUILD)
extern "C" const char* __asan_default_options() {
    return "disable_coredump=1";
}

#if defined(__linux__)
extern "C" const char* __lsan_default_suppressions() {
    // Work around SDL error-buffer TLS leaks on PulseAudio-owned discovery threads.
    return "leak:AddPulseAudioDevice\n";
}
#endif

static void Configure_Sanitizer_Runtime_() {
    const char* base_path = Logs_Parent_Path_();
    if (base_path == nullptr) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "ASAN: unable to resolve game directory: %s", SDL_GetError());
        return;
    }

    char* logs_path = nullptr;
    if (SDL_asprintf(&logs_path, "%slogs", base_path) < 0) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "ASAN: unable to allocate logs path");
        return;
    }
    if (!SDL_CreateDirectory(logs_path)) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "ASAN: unable to create '%s': %s", logs_path, SDL_GetError());
        SDL_free(logs_path);
        return;
    }

    char* report_path = nullptr;
    if (SDL_asprintf(&report_path, "%s/asan", logs_path) >= 0) {
        // Set the runtime path directly; environment options were read before main.
        __sanitizer_set_report_path(report_path);
        SDL_free(report_path);
    } else {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "ASAN: unable to allocate report path");
    }

#if defined(_WIN32)
    const int process_id = _getpid();
#else
    const int process_id = getpid();
#endif
    char* stderr_path = nullptr;
    if (SDL_asprintf(&stderr_path, "%s/sanitizer-stderr.%d.log", logs_path, process_id) >= 0) {
        // GCC's separate UBSan runtime does not use ASan's report path. Redirect
        // the descriptor too, since sanitizer diagnostics bypass C stdio.
        FILE* stderr_log = fopen(stderr_path, "a");
        if (stderr_log != nullptr) {
            fflush(stderr);
#if defined(_WIN32)
            const int result = _dup2(_fileno(stderr_log), _fileno(stderr));
#else
            const int result = dup2(fileno(stderr_log), STDERR_FILENO);
#endif
            if (result < 0) {
                SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Sanitizers: unable to redirect stderr to '%s': %s", stderr_path, strerror(errno));
            }
            fclose(stderr_log);
        } else {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Sanitizers: unable to open '%s': %s", stderr_path, strerror(errno));
        }
        SDL_free(stderr_path);
    } else {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Sanitizers: unable to allocate stderr path");
    }
    SDL_free(logs_path);
}
#endif

int main(int argc, char** argv) {
#if defined(_WIN32) && !defined(ORION2RE_ASAN_BUILD)
    const bool crash_handler_installed = crash_dump::Install_Windows_Handler();
#endif
    // Read before the options are checked: a wrong option of such a run must not open a window either.
    for (int i = 1; i < argc; ++i) {
        unattended_run = unattended_run || strstr(argv[i], "oracle-") != nullptr || strstr(argv[i], "ui-script") != nullptr;
    }
    startup::s_startup_options startup_options;
    std::string startup_error;
    const bool startup_options_valid = startup::Parse_Startup_Options(argc, argv, &startup_options, &startup_error);
#if defined(ORION2RE_DEBUG_BUILD)
    const bool logging_enabled = true;
#else
    const bool logging_enabled = startup_options_valid && startup_options.log_requested;
#endif
    if (!logging_enabled) {
        SDL_SetLogOutputFunction(nullptr, nullptr);
    }

#if defined(ORION2RE_DATADIR)
    const char* installed_datadir = ORION2RE_DATADIR;
#else
    const char* installed_datadir = nullptr;
#endif
    user_paths::Init(SDL_GetBasePath(), user_paths::PLATFORM_USES_XDG, installed_datadir);
    if (logging_enabled) {
        Configure_Game_Log_();
    }
#if defined(_WIN32) && !defined(ORION2RE_ASAN_BUILD)
    if (!crash_handler_installed) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "unable to initialize Windows crash dumps");
    }
#endif

#if defined(ORION2RE_ASAN_BUILD)
    Configure_Sanitizer_Runtime_();
#endif

    if (!startup_options_valid) {
        SDL_LogCritical(SDL_LOG_CATEGORY_APPLICATION, "main: %s", startup_error.c_str());
        Show_Message_Box(nullptr, startup_error.c_str(), "Orion2 Redone", true);
        Shutdown_Game_Log_();
        return EXIT_FAILURE;
    }
    MOX2::skip_intro = startup_options.skip_intro ? 1 : 0;
    MOX::cmd_line_seed = startup_options.seed;
    MAINMENU::autoload_save_slot = static_cast<int16_t>(startup_options.load_save - 1);

    std::string original_game_directory;
    if (!startup::Resolve_Game_Asset_Directory(startup_options.game_directory, &original_game_directory, &startup_error)) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "main: %s", startup_error.c_str());
        printf("%s\n", startup_error.c_str());
        Shutdown_Game_Log_();
        return EXIT_FAILURE;
    }

#if defined(ORION2RE_DEBUG_BUILD)
    if (!turn_oracle::Prepare(&startup_options, &startup_error)) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "main: %s", startup_error.c_str());
        printf("%s\n", startup_error.c_str());
        Shutdown_Game_Log_();
        return EXIT_FAILURE;
    }
    if (turn_oracle::Is_Enabled()) MOX2::skip_intro = 1;
    if (!ui_script::Prepare(&startup_options, &startup_error)) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "main: %s", startup_error.c_str());
        printf("%s\n", startup_error.c_str());
        Shutdown_Game_Log_();
        return EXIT_FAILURE;
    }
    if (ui_script::Is_Enabled()) MOX2::skip_intro = 1;
#endif
#if defined(_WIN32) && defined(_DEBUG) && defined(ORION2RE_DEBUG_BUILD)
    if (turn_oracle::Is_Enabled() || std::getenv("ORION2RE_SILENT_CRASH") != nullptr) {
        Install_Silent_Crash_Handlers_();
    }
#endif

    std::string game_directory;
    if (!startup::Set_Game_Directory(&game_directory, &startup_error)) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "main: %s", startup_error.c_str());
        Shutdown_Game_Log_();
        return -1;
    }

    std::string data_directory;
    if (!startup::Resolve_Data_Directory(game_directory, installed_datadir, &data_directory) ||
        vfs::Init(data_directory.c_str()) == 0) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "main: unable to initialize data directory '%s'", data_directory.c_str());
        Shutdown_Game_Log_();
        return -1;
    }
    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "data directory: %s", data_directory.c_str());

    if (!original_game_directory.empty()) {
        if (vfs::Add_Raw_Search_Path(original_game_directory.c_str()) == 0) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "main: game-dir exceeds the supported path length");
            vfs::Shutdown();
            Shutdown_Game_Log_();
            return EXIT_FAILURE;
        }
        MOX2::use_explicit_game_directory = true;
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "original game directory: %s", original_game_directory.c_str());
    }

    if (user_paths::Is_Enabled()) {
        const std::string user_mods_path = std::string(user_paths::Get_Directory(user_paths::USER_DIRECTORY_DATA)) + "mods/";
        bool paths_valid = vfs::Set_User_Config_Path(user_paths::Get_Directory(user_paths::USER_DIRECTORY_CONFIG)) != 0 &&
            vfs::Set_User_Mods_Path(user_mods_path.c_str()) != 0 &&
            vfs::Add_Raw_Search_Path(game_directory.c_str()) != 0;
        for (const std::string& directory : user_paths::Get_Game_Asset_Directories()) {
            paths_valid = vfs::Add_Raw_Search_Path(directory.c_str()) != 0 && paths_valid;
        }
        if (!paths_valid) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "main: XDG search path exceeds the supported path length");
            vfs::Shutdown();
            Shutdown_Game_Log_();
            user_paths::Shutdown();
            return -1;
        }
    }

    config::s_effective_config effective_config;
    config::s_cfg_diagnostic config_diagnostic;
    bool config_loaded = false;
    const char* startup_config_path = startup_options.config_path.c_str();
    if (!config::Load_Startup_Config(startup_config_path, "base_game", &effective_config, &config_loaded, &config_diagnostic, startup_options.config_selected)) {
        char config_error[2048];
        snprintf(config_error, sizeof(config_error), "Failed to load configuration:\n%s:%u:%u: %s", config_diagnostic.location.source.empty() ? startup_config_path : config_diagnostic.location.source.c_str(), config_diagnostic.location.line, config_diagnostic.location.column, config_diagnostic.message.c_str());
        SDL_LogCritical(SDL_LOG_CATEGORY_APPLICATION, "%s", config_error);
        Show_Message_Box(nullptr, config_error, "Orion2 Redone", true);
        orion2re::lua::Shutdown_Lua();
        config::Shutdown_Config_Loader();
        config::Shutdown_Runtime();
        vfs::Shutdown();
        Shutdown_Game_Log_();
        return -1;
    }
    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
        config_loaded ? "configuration: loaded %s" : "configuration: %s not found; using defaults", startup_config_path);
    text_language::Install(text_language::language);
    texts::Load();

    int result = platform::Run_Main_Loop(nullptr);
#if defined(ORION2RE_DEBUG_BUILD)
    if (turn_oracle::Is_Enabled()) {
        if (result == 0) result = turn_oracle::Exit_Status();
        turn_oracle::Shutdown();
    }
#endif

    orion2re::lua::Shutdown_Lua();
    AIDATA::Reset(&AIDATA::state);
    config::Shutdown_Config_Loader();
    config::Shutdown_Runtime();
    vfs::Shutdown();
    Shutdown_Game_Log_();
    user_paths::Shutdown();

    return result;
}