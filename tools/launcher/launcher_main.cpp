// orion2re-launcher: choose the language (original data folder), a rules preset and the advisor
// mechanics, then start the game. Writes only <exe dir>/data/user.cfg (read by the game after its
// main config) and <exe dir>/launcher.ini (the launcher's own settings). docs/LocalLLM/launcher.md.

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlrenderer3.h"
#include "launcher_config.h"

namespace {
    namespace fs = std::filesystem;
    using launcher::e_language;
    using launcher::e_preset;

    struct s_text {
        const char* en;
        const char* ru;
    };

    const s_text TEXT_TITLE = {"Orion2 Redone - Launcher", "Orion2 Redone - запуск"};
    const s_text TEXT_LANGUAGE = {"Language of the game", "Язык игры"};
    const s_text TEXT_FOLDER = {"Original game data folder", "Папка с данными оригинальной игры"};
    const s_text TEXT_FOLDER_HINT = {"for example E:\\Games\\MOO2\\v1_31eng", "например E:\\Games\\MOO2\\v1_31rus"};
    const s_text TEXT_RULES = {"Rules", "Правила"};
    const s_text TEXT_PRESETS[launcher::PRESET_COUNT] = {
        {"Classic: the original game", "Классика: оригинальная игра"},
        {"1.50: the community patch", "1.50: патч сообщества"},
        {"Living rivals: computer empires that adapt", "Живые соперники: компьютерные империи, которые приспосабливаются"},
        {"All new mechanics: Living rivals plus every new switch (playtest)",
            "Все новые механики: Живые соперники и все новые переключатели (проверка игрой)"},
        {"Custom", "Своя настройка"},
    };
    const s_text TEXT_ADVISOR = {"Advisor for computer empires", "Советник компьютерных империй"};
    const s_text TEXT_ESPIONAGE = {"Espionage", "Шпионаж"};
    const s_text TEXT_ESPIONAGE_LEVELS[3] = {
        {"off", "выкл."}, {"spy missions", "задания шпионов"}, {"strong: spies cost 60 PP", "сильный: шпион за 60 PP"}};
    const s_text TEXT_EXPANSION = {"Expansion", "Экспансия"};
    const s_text TEXT_EXPANSION_LEVELS[3] = {
        {"off", "выкл."}, {"colony ships", "колонизаторы"}, {"also outposts (weaker in long games)", "и аванпосты (слабее в долгих партиях)"}};
    const s_text TEXT_ADAPT = {"Rivals adapt: objectives, range research, Lanchester, counter-design",
        "Соперники приспосабливаются: цели, дальность, Ланчестер, контр-дизайн"};
    const s_text TEXT_DIPLOMACY = {"Diplomacy: coalition against the leader, Byzantine doctrine",
        "Дипломатия: коалиция против лидера, византийская доктрина"};
    const s_text TEXT_PHASES = {"Play for victory: a leader conquers, everyone resists a would-be winner",
        "Игра на победу: лидер завоёвывает, все поднимаются против претендента"};
    const s_text TEXT_RESEARCH_FIX = {"Fix the original AI research estimate", "Исправить ошибку оригинала в выборе исследований ИИ"};
    const s_text TEXT_MEMORY = {"Diplomatic memory: trust heals, grievances fade, empires tire of costly wars",
        "Дипломатическая память: доверие восстанавливается, обиды забываются, дорогие войны утомляют"};
    const s_text TEXT_DEFENCE = {"Stubborn defence: computer empires hold their systems instead of fleeing early",
        "Упорная оборона: компьютерные империи держат свои системы, а не бегут при первой угрозе"};
    const s_text TEXT_MECHANICS = {"New mechanics", "Новые механики"};
    const s_text TEXT_ALL_ON = {"all on", "все вкл."};
    const s_text TEXT_ALL_OFF = {"all off", "все выкл."};
    const s_text TEXT_NO_CATALOG = {
        "settings_catalog.json is not next to the launcher: the titles and descriptions of the new mechanics are missing.",
        "Рядом с лаунчером нет settings_catalog.json: названий и описаний новых механик нет."};
    const s_text TEXT_NO_LIST = {"mechanics.json5 is not next to the launcher: the list of new mechanics is missing.",
        "Рядом с лаунчером нет mechanics.json5: списка новых механик нет."};
    const s_text TEXT_ALL_NEW_NOTE = {"%d new switches are turned on besides what Living rivals sets.",
        "Включено %d новых переключателей сверх того, что ставят Живые соперники."};
    const s_text TEXT_MODS = {"Mods", "Моды"};
    const s_text TEXT_PREVIEW = {"user.cfg that will be written", "Будущий user.cfg"};
    const s_text TEXT_START = {"Start", "Старт"};
    const s_text TEXT_SAVE = {"Save", "Сохранить"};
    const s_text TEXT_RESET = {"Reset to the main config", "Сбросить к основному конфигу"};
    const s_text TEXT_FOREIGN = {"data/user.cfg was written by hand; it is kept as user.cfg.bak when you save.",
        "data/user.cfg написан вручную; при сохранении он останется как user.cfg.bak."};
    const s_text TEXT_MENTAT = {"Mentat (the advisor panel, F11 in the game)", "Ментат (панель советника, F11 в игре)"};
    const s_text TEXT_MENTAT_MODE = {"Mode", "Режим"};
    const s_text TEXT_MENTAT_DETAIL = {"Detail", "Подробность"};
    const s_text TEXT_MENTAT_OPEN = {"Opens by itself", "Открывается сам"};
    const s_text TEXT_MENTAT_PERIOD = {"Every N turns", "Раз в N ходов"};
    const s_text TEXT_MENTAT_FONT = {"Text size (11: as the game's text)", "Размер текста (11: как текст игры)"};
    const s_text TEXT_MENTAT_MODES[launcher::MENTAT_MODE_COUNT] = {
        {"Off", "Выключен"}, {"Turn summary", "Сводка хода"}, {"Summary and advice", "Сводка и советы"}};
    const s_text TEXT_MENTAT_DETAILS[launcher::MENTAT_DETAIL_COUNT] = {
        {"Brief", "Кратко"}, {"Medium", "Средне"}, {"Detailed (with other empires' reckoning)", "Подробно (с расчетами других империй)"}};
    const s_text TEXT_MENTAT_OPENS[launcher::MENTAT_OPEN_COUNT] = {{"Every turn", "Каждый ход"}, {"Every N turns", "Раз в N ходов"},
        {"On a critical situation", "При критической ситуации"}, {"Never: only the F11 key", "Никогда: только по клавише F11"}};
    const s_text TEXT_NO_GAME = {"The game executable is not next to the launcher.", "Рядом с лаунчером нет исполняемого файла игры."};
    const s_text TEXT_STARTED = {"The game has been started.", "Игра запущена."};
    const s_text TEXT_SAVED = {"Saved.", "Сохранено."};
    const s_text TEXT_RESET_DONE = {"user.cfg removed: the game uses its main config.", "user.cfg удалён: игра использует основной конфиг."};
    const s_text TEXT_WRITE_FAILED = {"Could not write data/user.cfg.", "Не удалось записать data/user.cfg."};

    struct s_app {
        launcher::s_settings settings;
        fs::path base;
        fs::path user_cfg;
        fs::path launcher_ini;
        fs::path game_exe;
        bool foreign_user_cfg = false;
        std::vector<std::string> available_mods;
        launcher::s_catalog catalog;          // settings_catalog.json: titles and descriptions
        launcher::s_mechanics_list list;      // mechanics.json5: the boxes of the mechanics page
        bool have_catalog = false;
        bool have_list = false;
        char folder[launcher::LANGUAGE_COUNT][1024] = {};
        std::string status;
    };

    // SDL hands out UTF-8; std::filesystem would read a plain char string in the ANSI code page.
    fs::path Path_From_Utf8_(const char* text) {
        return fs::path(std::u8string(reinterpret_cast<const char8_t*>(text != nullptr ? text : "")));
    }

    std::string Utf8_From_Path_(const fs::path& path) {
        const std::u8string text = path.u8string();
        return std::string(reinterpret_cast<const char*>(text.data()), text.size());
    }

    const char* T(const s_app& app, const s_text& text) {
        return app.settings.language == launcher::LANGUAGE_RUSSIAN ? text.ru : text.en;
    }

    std::string Read_File_(const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        if (!in) return {};
        std::ostringstream buffer;
        buffer << in.rdbuf();
        return buffer.str();
    }

    bool Write_File_(const fs::path& path, const std::string& text) {
        std::error_code code;
        fs::create_directories(path.parent_path(), code);
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out << text;
        return static_cast<bool>(out);
    }

    void Load_(s_app* app) {
        app->base = Path_From_Utf8_(SDL_GetBasePath());
        app->user_cfg = app->base / "data" / "user.cfg";
        app->launcher_ini = app->base / "launcher.ini";
#if defined(_WIN32)
        app->game_exe = app->base / "orion2re.exe";
#else
        app->game_exe = app->base / "orion2re";
#endif
        app->settings.mechanics = launcher::Preset_Mechanics(launcher::PRESET_CUSTOM);
        launcher::Read_Launcher_Ini(Read_File_(app->launcher_ini), &app->settings);
        const std::string user_cfg = Read_File_(app->user_cfg);
        if (!user_cfg.empty()) {
            if (launcher::Is_Launcher_User_Cfg(user_cfg)) {
                launcher::Read_User_Cfg(user_cfg, &app->settings);
            } else {
                app->foreign_user_cfg = true;
            }
        }
        app->have_catalog = launcher::Parse_Catalog(Read_File_(app->base / "settings_catalog.json"), &app->catalog);
        app->have_list = launcher::Parse_Mechanics_List(Read_File_(app->base / "mechanics.json5"), &app->list);
        for (int i = 0; i < launcher::LANGUAGE_COUNT; ++i) {
            std::strncpy(app->folder[i], app->settings.game_dir[i].c_str(), sizeof(app->folder[i]) - 1);
        }
        std::error_code code;
        for (const auto& entry : fs::directory_iterator(app->base / "data" / "mods", code)) {
            if (entry.path().extension() == ".zip") app->available_mods.push_back(Utf8_From_Path_(entry.path().stem()));
        }
    }

    bool Save_(s_app* app) {
        for (int i = 0; i < launcher::LANGUAGE_COUNT; ++i) app->settings.game_dir[i] = app->folder[i];
        if (app->foreign_user_cfg) {
            std::error_code code;
            fs::copy_file(app->user_cfg, app->base / "data" / "user.cfg.bak", fs::copy_options::overwrite_existing, code);
            app->foreign_user_cfg = false;
        }
        const bool cfg = Write_File_(app->user_cfg, launcher::Build_User_Cfg(app->settings, app->have_list ? &app->list : nullptr));
        Write_File_(app->launcher_ini, launcher::Build_Launcher_Ini(app->settings));
        app->status = cfg ? T(*app, TEXT_SAVED) : T(*app, TEXT_WRITE_FAILED);
        return cfg;
    }

    bool Start_(s_app* app) {
        if (!Save_(app)) return false;
        std::error_code code;
        if (!fs::exists(app->game_exe, code)) {
            app->status = T(*app, TEXT_NO_GAME);
            return false;
        }
        const std::vector<std::string> args = launcher::Game_Arguments(Utf8_From_Path_(app->game_exe), app->settings);
        std::vector<const char*> argv;
        for (const std::string& arg : args) argv.push_back(arg.c_str());
        argv.push_back(nullptr);
        SDL_Process* process = SDL_CreateProcess(argv.data(), false);
        if (process == nullptr) {
            app->status = SDL_GetError();
            return false;
        }
        SDL_DestroyProcess(process);  // frees the handle; the game keeps running
        app->status = T(*app, TEXT_STARTED);
        return true;
    }

    void Load_Font_(ImGuiIO& io) {
        const char* candidates[] = {
#if defined(_WIN32)
            "C:\\Windows\\Fonts\\segoeui.ttf",
            "C:\\Windows\\Fonts\\arial.ttf",
#else
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
            "/usr/share/fonts/TTF/DejaVuSans.ttf",
            "/usr/share/fonts/dejavu/DejaVuSans.ttf",
#endif
        };
        for (const char* path : candidates) {
            std::error_code code;
            if (fs::exists(path, code) && io.Fonts->AddFontFromFileTTF(path, 18.0f, nullptr, io.Fonts->GetGlyphRangesCyrillic()) != nullptr) {
                return;
            }
        }
        io.Fonts->AddFontDefault();  // no Cyrillic glyphs: Russian labels show as '?'
    }

    // The mechanics page: one collapsing header per category, one checkbox per setting.
    void Draw_Mechanics_(s_app* app) {
        if (!app->have_list) {
            ImGui::TextWrapped("%s", T(*app, TEXT_NO_LIST));
            return;
        }
        if (!app->have_catalog) ImGui::TextWrapped("%s", T(*app, TEXT_NO_CATALOG));
        for (const launcher::s_mechanic_category& category : app->list.categories) {
            int on = 0;
            for (const launcher::s_mechanic_ref& ref : category.settings) {
                if (launcher::Mechanic_On(app->settings, ref.name_space, ref.name)) ++on;
            }
            char label[256];
            std::snprintf(label, sizeof(label), "%s (%d/%d)###%s", category.title.c_str(), on,
                static_cast<int>(category.settings.size()), category.id.c_str());
            if (!ImGui::CollapsingHeader(label)) continue;
            ImGui::PushID(category.id.c_str());
            if (ImGui::SmallButton(T(*app, TEXT_ALL_ON))) {
                for (const launcher::s_mechanic_ref& ref : category.settings) launcher::Set_Mechanic(&app->settings, ref.name_space, ref.name, true);
            }
            ImGui::SameLine();
            if (ImGui::SmallButton(T(*app, TEXT_ALL_OFF))) {
                for (const launcher::s_mechanic_ref& ref : category.settings) launcher::Set_Mechanic(&app->settings, ref.name_space, ref.name, false);
            }
            for (const launcher::s_mechanic_ref& ref : category.settings) {
                const launcher::s_catalog_entry* entry = app->catalog.Find(ref.name_space, ref.name);
                const std::string title = entry != nullptr && !entry->title.empty() ? entry->title : ref.name_space + " " + ref.name;
                const std::string id = "##" + ref.name_space + "." + ref.name;
                bool checked = launcher::Mechanic_On(app->settings, ref.name_space, ref.name);
                if (ImGui::Checkbox((title + id).c_str(), &checked)) launcher::Set_Mechanic(&app->settings, ref.name_space, ref.name, checked);
                if (entry != nullptr && !entry->description.empty() && ImGui::BeginItemTooltip()) {
                    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 36.0f);
                    ImGui::TextUnformatted(entry->description.c_str());
                    if (!entry->remarks.empty()) {
                        ImGui::Separator();
                        ImGui::TextUnformatted(entry->remarks.c_str());
                    }
                    ImGui::PopTextWrapPos();
                    ImGui::EndTooltip();
                }
            }
            ImGui::PopID();
        }
    }

    // Returns true when the launcher should close (the game was started).
    bool Draw_(s_app* app) {
        bool close = false;
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(viewport->WorkPos);
        ImGui::SetNextWindowSize(viewport->WorkSize);
        ImGui::Begin("##launcher", nullptr,
            ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);

        ImGui::TextUnformatted(T(*app, TEXT_LANGUAGE));
        int language = app->settings.language;
        ImGui::RadioButton("English", &language, launcher::LANGUAGE_ENGLISH);
        ImGui::SameLine();
        ImGui::RadioButton("Русский", &language, launcher::LANGUAGE_RUSSIAN);
        app->settings.language = static_cast<e_language>(language);
        ImGui::TextUnformatted(T(*app, TEXT_FOLDER));
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputTextWithHint("##folder", T(*app, TEXT_FOLDER_HINT), app->folder[language], sizeof(app->folder[language]));

        ImGui::Separator();
        ImGui::TextUnformatted(T(*app, TEXT_MENTAT));
        {
            launcher::s_mentat& mentat = app->settings.mentat;
            const float combo_width = ImGui::GetFontSize() * 18.0f;
            const auto Combo = [&](const char* label, int* value, const s_text* items, int count) {
                ImGui::SetNextItemWidth(combo_width);
                if (ImGui::BeginCombo(label, T(*app, items[*value]))) {
                    for (int i = 0; i < count; ++i) {
                        if (ImGui::Selectable(T(*app, items[i]), *value == i)) *value = i;
                    }
                    ImGui::EndCombo();
                }
            };
            int mode = mentat.mode;
            Combo(T(*app, TEXT_MENTAT_MODE), &mode, TEXT_MENTAT_MODES, launcher::MENTAT_MODE_COUNT);
            mentat.mode = static_cast<launcher::e_mentat_mode>(mode);
            ImGui::BeginDisabled(mentat.mode == launcher::MENTAT_OFF);
            int detail = mentat.detail;
            Combo(T(*app, TEXT_MENTAT_DETAIL), &detail, TEXT_MENTAT_DETAILS, launcher::MENTAT_DETAIL_COUNT);
            mentat.detail = static_cast<launcher::e_mentat_detail>(detail);
            int open = mentat.open;
            Combo(T(*app, TEXT_MENTAT_OPEN), &open, TEXT_MENTAT_OPENS, launcher::MENTAT_OPEN_COUNT);
            mentat.open = static_cast<launcher::e_mentat_open>(open);
            if (mentat.open == launcher::MENTAT_OPEN_PERIOD) {
                ImGui::SetNextItemWidth(combo_width);
                ImGui::SliderInt(T(*app, TEXT_MENTAT_PERIOD), &mentat.period, launcher::MENTAT_PERIOD_MIN, launcher::MENTAT_PERIOD_MAX,
                    "%d", ImGuiSliderFlags_AlwaysClamp);
            }
            ImGui::SetNextItemWidth(combo_width);
            ImGui::SliderInt(T(*app, TEXT_MENTAT_FONT), &mentat.font_size, launcher::MENTAT_FONT_MIN, launcher::MENTAT_FONT_MAX, "%d",
                ImGuiSliderFlags_AlwaysClamp);
            ImGui::EndDisabled();
        }

        ImGui::Separator();
        ImGui::TextUnformatted(T(*app, TEXT_RULES));
        int preset = app->settings.preset;
        for (int i = 0; i < launcher::PRESET_COUNT; ++i) {
            ImGui::RadioButton(T(*app, TEXT_PRESETS[i]), &preset, i);
        }
        app->settings.preset = static_cast<e_preset>(preset);

        launcher::s_mechanics& m = app->settings.mechanics;
        if (app->settings.preset == launcher::PRESET_CUSTOM) {
            ImGui::Indent();
            ImGui::Checkbox(T(*app, TEXT_ADVISOR), &m.advisor);
            ImGui::BeginDisabled(!m.advisor);
            const float slider_width = ImGui::GetFontSize() * 16.0f;
            ImGui::SetNextItemWidth(slider_width);
            ImGui::SliderInt(T(*app, TEXT_ESPIONAGE), &m.espionage, 0, 2, T(*app, TEXT_ESPIONAGE_LEVELS[m.espionage]),
                ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_NoInput);
            ImGui::SetNextItemWidth(slider_width);
            ImGui::SliderInt(T(*app, TEXT_EXPANSION), &m.expansion, 0, 2, T(*app, TEXT_EXPANSION_LEVELS[m.expansion]),
                ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_NoInput);
            ImGui::Checkbox(T(*app, TEXT_ADAPT), &m.rivals_adapt);
            ImGui::Checkbox(T(*app, TEXT_DIPLOMACY), &m.diplomacy);
            ImGui::Checkbox(T(*app, TEXT_PHASES), &m.phases);
            ImGui::EndDisabled();
            ImGui::Checkbox(T(*app, TEXT_RESEARCH_FIX), &m.research_fix);
            ImGui::Checkbox(T(*app, TEXT_MEMORY), &m.memory);
            ImGui::Checkbox(T(*app, TEXT_DEFENCE), &m.stubborn_defence);
            if (ImGui::CollapsingHeader(T(*app, TEXT_MECHANICS))) Draw_Mechanics_(app);
            if (!app->available_mods.empty()) {
                ImGui::TextUnformatted(T(*app, TEXT_MODS));
                if (ImGui::BeginTable("##mods", 4)) {
                    for (const std::string& id : app->available_mods) {
                        ImGui::TableNextColumn();
                        auto it = std::find(app->settings.mods.begin(), app->settings.mods.end(), id);
                        bool on = it != app->settings.mods.end();
                        if (ImGui::Checkbox(id.c_str(), &on)) {
                            if (on) app->settings.mods.push_back(id);
                            else app->settings.mods.erase(it);
                        }
                    }
                    ImGui::EndTable();
                }
            }
            ImGui::Unindent();
        }

        if (app->settings.preset == launcher::PRESET_ALL_NEW && app->have_list) {
            ImGui::Indent();
            ImGui::TextWrapped(T(*app, TEXT_ALL_NEW_NOTE), static_cast<int>(app->list.Count()));
            ImGui::Unindent();
        }
        if (app->foreign_user_cfg) ImGui::TextWrapped("%s", T(*app, TEXT_FOREIGN));
        if (ImGui::CollapsingHeader(T(*app, TEXT_PREVIEW))) {
            const std::string preview = launcher::Build_User_Cfg(app->settings, app->have_list ? &app->list : nullptr);
            ImGui::TextUnformatted(preview.c_str());
        }

        ImGui::Separator();
        if (ImGui::Button(T(*app, TEXT_START), ImVec2(160, 0))) close = Start_(app);
        ImGui::SameLine();
        if (ImGui::Button(T(*app, TEXT_SAVE), ImVec2(160, 0))) Save_(app);
        ImGui::SameLine();
        if (ImGui::Button(T(*app, TEXT_RESET))) {
            std::error_code code;
            fs::remove(app->user_cfg, code);
            app->foreign_user_cfg = false;
            app->status = T(*app, TEXT_RESET_DONE);
        }
        if (!app->status.empty()) ImGui::TextWrapped("%s", app->status.c_str());
        ImGui::End();
        return close;
    }
} // namespace

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "orion2re-launcher", SDL_GetError(), nullptr);
        return 1;
    }
    s_app app;
    Load_(&app);

    SDL_Window* window = SDL_CreateWindow(T(app, TEXT_TITLE), 760, 700, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    SDL_Renderer* renderer = window != nullptr ? SDL_CreateRenderer(window, nullptr) : nullptr;
    if (renderer == nullptr) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "orion2re-launcher", SDL_GetError(), nullptr);
        SDL_Quit();
        return 1;
    }
    SDL_SetRenderVSync(renderer, 1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    ImGui::StyleColorsDark();
    Load_Font_(io);
    ImGui_ImplSDL3_InitForSDLRenderer(window, renderer);
    ImGui_ImplSDLRenderer3_Init(renderer);

    bool running = true;
    while (running) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            ImGui_ImplSDL3_ProcessEvent(&event);
            if (event.type == SDL_EVENT_QUIT) running = false;
            if (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && event.window.windowID == SDL_GetWindowID(window)) running = false;
        }
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        if (Draw_(&app)) running = false;
        ImGui::Render();
        SDL_SetRenderDrawColor(renderer, 24, 24, 32, 255);
        SDL_RenderClear(renderer);
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
        SDL_RenderPresent(renderer);
    }

    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
