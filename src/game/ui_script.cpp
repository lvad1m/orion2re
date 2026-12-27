#include "pch.h"

#include "game/ui_script.h"
#include "game/advisor_view.h"

#include "game/choices.h"
#include "game/legacy_world.h"
#include "game/mentat.h"
#include "game/mentat_economy.h"
#include "game/mox.h"
#include "game/techdata.h"
#include "game/text_language.h"

#if defined(ORION2RE_DEBUG_BUILD)
#include <atomic>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>

namespace ui_script {
    namespace {
        enum e_kind { WAIT, KEY, CLICK, RCLICK, MOVE, WHEEL, DRAG, SHOT, LOG, QUIT, WAIT_DATE, MENTAT, COPY };

        struct s_step {
            e_kind kind = WAIT;
            int32_t a = 0;  // ms, x
            int32_t b = 0;  // y
            int32_t c = 0;  // wheel notches; 2 for a double click; a drag's end x
            int32_t d = 0;  // a drag's end y
            SDL_Keycode key = SDLK_UNKNOWN;
            bool alt = false;
            std::string text;  // shot path, log text, the file to write
            std::string from;  // copy: the game's file
            int32_t line = 0;
        };

        // Between moving the mouse and pressing a button: the F11 panel learns that the mouse is over it only when
        // the game draws its next frame, so a press right after a jump onto the panel would reach the game.
        constexpr Uint64 MOVE_SETTLE_MS = 250;
        constexpr Uint64 BUTTON_HOLD_MS = 90;   // a button stays down this long; polling screens see the press
        constexpr Uint64 AFTER_INPUT_MS = 60;   // after a key or a click, before the next command
        constexpr int32_t DRAG_STEPS = 12;      // a drag moves the held mouse in this many steps, one per DRAG_STEP_MS
        constexpr Uint64 DRAG_STEP_MS = 50;

        std::vector<s_step> steps;
        size_t next_step = 0;
        bool enabled = false;
        Uint64 resume_at = 0;
        // A click in progress: 1 = moved, press next; 2 = pressed, release next; 3 = moved, turn the wheel next;
        // 4 = a drag's button is down, move it on (the release follows the last step).
        int32_t click_phase = 0;
        uint8_t click_button = 0;
        int32_t click_button_notches = 0;
        float click_x = 0.0f;
        float click_y = 0.0f;
        uint8_t click_count = 1;   // the press's click count (SDL's `clicks`): 2 for the second press of a "dclick"
        bool click_again = false;  // a "dclick": press once more after the release
        bool click_drag = false;   // a "drag": after the press, move to drag_x drag_y in steps
        float drag_from_x = 0.0f;
        float drag_from_y = 0.0f;
        float drag_x = 0.0f;
        float drag_y = 0.0f;
        int32_t drag_step = 0;
        std::string pending_shot;
        // The mentat's text is asked for on the main thread and written on the game's: its file is set before the asking.
        constexpr int MENTAT_IDLE = 0, MENTAT_ASKED = 1, MENTAT_WRITING = 2;
        constexpr Uint64 MENTAT_WAIT_MS = 15000;  // a turn being reckoned draws no frame
        std::atomic<int> mentat_state{MENTAT_IDLE};
        std::string mentat_file;
        Uint64 mentat_deadline = 0;
        bool finished_logged = false;
        int32_t clicked_date = 0;    // the stardate at the last click
        Uint64 date_deadline = 0;    // a waitdate in progress ends here at the latest; 0 none

        bool Parse_Line_(const std::string& line, const std::filesystem::path& directory, int32_t number, s_step* step, std::string* error) {
            std::istringstream in(line);
            std::string word;
            in >> word;
            step->line = number;
            const auto fail = [&](const char* what) {
                *error = "ui-script line " + std::to_string(number) + ": " + what;
                return false;
            };
            if (word == "wait") {
                step->kind = WAIT;
                if (!(in >> step->a) || step->a < 0) return fail("wait expects milliseconds");
            } else if (word == "key") {
                step->kind = KEY;
                std::string name;
                if (!(in >> name)) return fail("key expects a key name");
                step->alt = name.starts_with("Alt+");
                step->key = SDL_GetKeyFromName(name.c_str() + (step->alt ? 4 : 0));
                if (step->key == SDLK_UNKNOWN) return fail("unknown key name");
                step->text = name;
            } else if (word == "click" || word == "dclick" || word == "rclick" || word == "move") {
                step->kind = word == "click" || word == "dclick" ? CLICK : (word == "rclick" ? RCLICK : MOVE);
                step->c = word == "dclick" ? 2 : 0;
                if (!(in >> step->a >> step->b) || step->a < 0 || step->b < 0) return fail("expects x y in window pixels");
            } else if (word == "drag") {
                step->kind = DRAG;
                if (!(in >> step->a >> step->b >> step->c >> step->d) || step->a < 0 || step->b < 0 || step->c < 0 || step->d < 0) {
                    return fail("drag expects x1 y1 x2 y2 in window pixels");
                }
            } else if (word == "wheel") {
                step->kind = WHEEL;
                if (!(in >> step->a >> step->b >> step->c) || step->a < 0 || step->b < 0 || step->c == 0) return fail("wheel expects x y notches");
            } else if (word == "shot") {
                step->kind = SHOT;
                std::string name;
                if (!(in >> name)) return fail("shot expects a file name");
                step->text = (directory / std::filesystem::path(std::u8string(name.begin(), name.end()))).string();
            } else if (word == "log") {
                step->kind = LOG;
                std::getline(in >> std::ws, step->text);
            } else if (word == "waitdate") {
                step->kind = WAIT_DATE;
                step->text = (directory / "stuck.bmp").string();
                if (!(in >> step->a) || step->a < 0) return fail("waitdate expects milliseconds");
                if (!(in >> step->b) || step->b < 0) step->b = 0;
            } else if (word == "mentat" || word == "copy") {
                step->kind = word == "mentat" ? MENTAT : COPY;
                if (step->kind == COPY && !(in >> step->from)) return fail("copy expects a game file and a name");
                std::string name;
                if (!(in >> name)) return fail("expects a file name");
                step->text = (directory / std::filesystem::path(std::u8string(name.begin(), name.end()))).string();
            } else if (word == "quit") {
                step->kind = QUIT;
            } else {
                return fail("unknown command");
            }
            return true;
        }

        void Push_Key_(SDL_Window* window, SDL_Keycode key, bool alt, bool down) {
            SDL_Event event = {};
            event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
            event.key.timestamp = SDL_GetTicksNS();
            event.key.windowID = SDL_GetWindowID(window);
            event.key.key = key;
            event.key.scancode = SDL_GetScancodeFromKey(key, nullptr);
            event.key.down = down;
            if (alt) event.key.mod = SDL_KMOD_LALT;
            SDL_PushEvent(&event);
        }

        void Push_Motion_(SDL_Window* window, float x, float y) {
            SDL_Event event = {};
            event.type = SDL_EVENT_MOUSE_MOTION;
            event.motion.timestamp = SDL_GetTicksNS();
            event.motion.windowID = SDL_GetWindowID(window);
            event.motion.x = x;
            event.motion.y = y;
            SDL_PushEvent(&event);
        }

        // `clicks` is SDL's click count. The script's own steps follow the game's frames, so two presses of a script
        // can be further apart than a double-click time; a "dclick" gives its second press the count 2 instead.
        void Push_Button_(SDL_Window* window, uint8_t button, bool down, float x, float y, uint8_t clicks) {
            SDL_Event event = {};
            event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
            event.button.timestamp = SDL_GetTicksNS();
            event.button.windowID = SDL_GetWindowID(window);
            event.button.button = button;
            event.button.down = down;
            event.button.clicks = clicks;
            event.button.x = x;
            event.button.y = y;
            SDL_PushEvent(&event);
        }

        std::string Product_(int16_t product) {
            if (product > 0 && product < static_cast<int16_t>(std::size(TECHDATA::buildings)) && TECHDATA::buildings[product].name != nullptr) {
                return text_language::To_Utf8(TECHDATA::buildings[product].name);
            }
            return "#" + std::to_string(product);
        }

        // What the F11 panel shows at the player's level, then the player's own colonies and ships as the game holds them.
        void Write_Mentat_(const std::string& path) {
            std::ofstream file(path, std::ios::app | std::ios::binary);
            const int16_t player = MOX::PLAYER_NUM;
            if (!file || MOX::player == nullptr || player < 0 || player >= MOX::NUM_PLAYERS) return;
            const s_player& me = MOX::player[player];
            file << "== stardate " << MOX::stardate << " treasury " << me.bc << " income " << me.surplus_bc << " food " << me.surplus_food
                 << " research " << me.research_produced << " choices " << choices::Count(player) << "\n";
            mentat::s_recommendations recommend;
            mentat::Build_Recommendations(player, mentat::detail, &recommend);
            for (const mentat::s_recommendation& line : recommend.lines) {
                file << (line.none ? "   - " : "   * ") << mentat::Utf8(line.text) << "\n";
                if (!line.why.key.empty()) file << "       (" << mentat::Utf8(line.why) << ")\n";
            }
            mentat::s_summary summary;
            mentat::Build_Summary(player, mentat::detail, &summary);
            for (const mentat::s_alert& alert : summary.alerts) file << "   ! " << mentat::Utf8(alert.text) << " (" << mentat::Utf8(alert.why) << ")\n";
            for (const mentat::s_advice& advice : summary.advice) file << "   > " << mentat::Utf8(advice.text) << " (" << mentat::Utf8(advice.why) << ")\n";
            for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                const s_colony& colony = MOX::colony[i];
                if (colony.owner != player || colony.planet < 0) continue;
                file << "   colony " << text_language::To_Utf8(mentat::Planet_Name(colony.planet));
                if (colony.outpost_flag != 0) {
                    file << " outpost\n";
                    continue;
                }
                file << " pop " << static_cast<int>(colony.n_pops) << " morale " << static_cast<int>(colony.morale) << " net industry "
                     << colony.production[ECON_INDUSTRY] - colony.maintenance[ECON_INDUSTRY] << " spent " << colony.production_spent << " queue";
                for (const int16_t product : colony.producing) {
                    if (product != COLONY_PRODUCTION_NONE) file << " [" << Product_(product) << "]";
                }
                file << "\n";
            }
            // The free worlds of the explored stars; `reach` 1: counted by the advice.
            const game::s_view world = legacy_world::World();
            int32_t free_sites = 0;
            for (int32_t i = 0; i < world.Planet_Count(); ++i) {
                const s_planet_data& planet = MOX::planet[i];
                if (planet.colony_index != -1 || planet.star_index < 0 || (((MOX::star[planet.star_index].visited | MOX::star[planet.star_index].has_colony) >> player) & 1) == 0) continue;
                const bool site = planet.planet_type != PLANET_TYPE_PLANET;
                const bool reach = advisor::Free_World_In_Reach(&world, static_cast<uint8_t>(player), i, site);
                free_sites += site && reach ? 1 : 0;
                file << "   world " << text_language::To_Utf8(mentat::Planet_Name(i)) << " type " << static_cast<int>(planet.planet_type) << " reach "
                     << (reach ? 1 : 0) << "\n";
            }
            file << "   world covered " << mentat::Planets_Covered(player, free_sites) << "\n";
            for (int32_t i = 0; i < MOX::NUM_PLAYERS && i < MAX_PLAYERS; ++i) {
                if (i == player || me.contact[i] == 0) continue;
                file << "   contact " << text_language::To_Utf8(MOX::player[i].race_name) << " treaty " << static_cast<int>(me.treaty[i])
                     << " relations " << static_cast<int>(me.relations[i]) << " in range " << static_cast<int>(me.within_range[i]) << "\n";
            }
            for (int32_t field = 1; field < TECH_FIELD_COUNT; ++field) {
                if (me.tech_fields[field] != 2) continue;  // offered on the science screen
                const s_tech_field_data& data = TECHDATA::technology_fields[field];
                file << "   field " << text_language::To_Utf8(data.name != nullptr ? data.name : "?") << " cost " << data.cost;
                for (const int16_t app : data.tech) {
                    if (app <= 0 || app >= TECH_APP_COUNT || me.tech_applications[app] != TECH_RESEARCH_STATUS_AVAILABLE) continue;
                    const char* name = TECHDATA::technology_applications[app].name;
                    file << " [" << text_language::To_Utf8(name != nullptr ? name : "?") << "]";
                }
                file << "\n";
            }
            for (int32_t i = 0; i < MOX::NUM_SHIPS; ++i) {
                const s_ship_data& ship = MOX::ship[i];
                if (ship.owner != player || ship.status > 2) continue;
                file << "   ship " << i << " type " << static_cast<int>(ship.d.ship_type) << " status " << static_cast<int>(ship.status) << " at "
                     << text_language::To_Utf8(mentat::Star_Name(ship.location)) << " " << ship.x << "," << ship.y << " turns "
                     << static_cast<int>(ship.turns_left) << "\n";
            }
        }
    } // namespace

    bool Prepare(const startup::s_startup_options* options, std::string* error) {
        enabled = false;
        steps.clear();
        next_step = 0;
        if (options->ui_script.empty()) return true;
        const std::string& name = options->ui_script;
        const std::filesystem::path path(std::u8string(name.begin(), name.end()));
        std::ifstream file(path);
        if (!file) {
            *error = "cannot read ui-script " + path.string();
            return false;
        }
        std::error_code code;
        const std::filesystem::path directory = std::filesystem::absolute(path, code).parent_path();
        std::string line;
        int32_t number = 0;
        while (std::getline(file, line)) {
            ++number;
            const size_t comment = line.find('#');
            if (comment != std::string::npos) line.resize(comment);
            if (line.find_first_not_of(" \t\r") == std::string::npos) continue;
            s_step step;
            if (!Parse_Line_(line, directory, number, &step, error)) return false;
            steps.push_back(step);
        }
        // No window on the desktop and no sound: the run must not disturb whoever sits at the computer.
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
        SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
        enabled = true;
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "ui-script: %d commands from %s", (int)steps.size(), path.string().c_str());
        return true;
    }

    bool Is_Enabled() {
        return enabled;
    }

    bool Step(SDL_Window* window) {
        if (!enabled || window == nullptr) return false;
        if (!pending_shot.empty()) return true;  // keep presenting until On_Present saves it
        const Uint64 now = SDL_GetTicks();
        if (now < resume_at) return false;
        if (mentat_state != MENTAT_IDLE) {  // until On_Game_Frame has written it
            int asked = MENTAT_ASKED;
            if (now >= mentat_deadline && mentat_state.compare_exchange_strong(asked, MENTAT_IDLE)) {
                SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "ui-script: no frame of the game to write the mentat's text in");
            }
            return false;
        }
        if (date_deadline != 0) {
            const bool passed = MOX::stardate != clicked_date;
            if (!passed && now < date_deadline) return false;
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "ui-script: %s, stardate %d", passed ? "new turn" : "NO new turn", (int)MOX::stardate);
            date_deadline = 0;
            const s_step& waited = steps[next_step - 1];
            if (passed) {
                next_step = std::min(next_step + static_cast<size_t>(waited.b), steps.size());
            } else if (waited.b == 0) {
                pending_shot = waited.text;
                next_step = steps.size() - 1;
                return true;
            }
        }
        if (click_phase == 1) {
            Push_Button_(window, click_button, true, click_x, click_y, click_count);
            click_phase = click_drag ? 4 : 2;
            drag_step = 0;
            resume_at = now + BUTTON_HOLD_MS;
            return true;
        }
        if (click_phase == 4) {
            ++drag_step;
            const float f = (float)drag_step / (float)DRAG_STEPS;
            click_x = drag_from_x + (drag_x - drag_from_x) * f;
            click_y = drag_from_y + (drag_y - drag_from_y) * f;
            Push_Motion_(window, click_x, click_y);
            if (drag_step >= DRAG_STEPS) {
                click_drag = false;
                click_phase = 2;
                resume_at = now + MOVE_SETTLE_MS;  // the held mouse rests at the end before the release
            } else {
                resume_at = now + DRAG_STEP_MS;
            }
            return true;
        }
        if (click_phase == 3) {
            SDL_Event event = {};
            event.type = SDL_EVENT_MOUSE_WHEEL;
            event.wheel.timestamp = SDL_GetTicksNS();
            event.wheel.windowID = SDL_GetWindowID(window);
            event.wheel.y = (float)click_button_notches;
            event.wheel.direction = SDL_MOUSEWHEEL_NORMAL;
            event.wheel.mouse_x = click_x;
            event.wheel.mouse_y = click_y;
            SDL_PushEvent(&event);
            click_phase = 0;
            resume_at = now + AFTER_INPUT_MS;
            return true;
        }
        if (click_phase == 2) {
            Push_Button_(window, click_button, false, click_x, click_y, click_count);
            click_phase = 0;
            if (click_again) {
                click_again = false;
                click_count = 2;
                click_phase = 1;
            }
            resume_at = now + AFTER_INPUT_MS;
            return true;
        }
        if (next_step >= steps.size()) {
            if (!finished_logged) {
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "ui-script: finished");
                finished_logged = true;
            }
            return false;
        }
        const s_step& step = steps[next_step++];
        switch (step.kind) {
            case WAIT:
                resume_at = now + (Uint64)step.a;
                return false;
            case KEY:
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "ui-script: line %d key %s", (int)step.line, step.text.c_str());
                Push_Key_(window, step.key, step.alt, true);
                Push_Key_(window, step.key, step.alt, false);
                resume_at = now + AFTER_INPUT_MS;
                return true;
            case CLICK:
            case RCLICK:
            case MOVE:
            case WHEEL:
            case DRAG:
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "ui-script: line %d %s %d %d", (int)step.line,
                    step.kind == CLICK ? (step.c == 2 ? "dclick" : "click")
                                       : (step.kind == RCLICK ? "rclick" : (step.kind == WHEEL ? "wheel" : (step.kind == DRAG ? "drag" : "move"))),
                    (int)step.a, (int)step.b);
                click_x = (float)step.a;
                click_y = (float)step.b;
                if (step.kind == CLICK) clicked_date = MOX::stardate;
                Push_Motion_(window, click_x, click_y);
                if (step.kind == WHEEL) {
                    click_button_notches = step.c;
                    click_phase = 3;
                } else if (step.kind != MOVE) {
                    click_button = step.kind == RCLICK ? SDL_BUTTON_RIGHT : SDL_BUTTON_LEFT;
                    click_count = 1;
                    click_again = step.kind == CLICK && step.c == 2;
                    click_drag = step.kind == DRAG;
                    if (click_drag) {
                        drag_from_x = click_x;
                        drag_from_y = click_y;
                        drag_x = (float)step.c;
                        drag_y = (float)step.d;
                    }
                    click_phase = 1;
                }
                resume_at = now + MOVE_SETTLE_MS;
                return true;
            case SHOT:
                pending_shot = step.text;
                return true;
            case LOG:
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "ui-script: %s", step.text.c_str());
                return false;
            case WAIT_DATE:
                date_deadline = now + (Uint64)step.a;
                return false;
            case MENTAT:
                mentat_file = step.text;
                mentat_deadline = now + MENTAT_WAIT_MS;
                mentat_state = MENTAT_ASKED;
                return true;
            case COPY: {
                std::error_code code;
                std::filesystem::copy_file(step.from, step.text, std::filesystem::copy_options::overwrite_existing, code);
                if (code) SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "ui-script: cannot copy %s: %s", step.from.c_str(), code.message().c_str());
                return false;
            }
            case QUIT: {
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "ui-script: line %d quit", (int)step.line);
                SDL_Event event = {};
                event.type = SDL_EVENT_QUIT;
                event.quit.timestamp = SDL_GetTicksNS();
                SDL_PushEvent(&event);
                return false;
            }
        }
        return false;
    }

    void On_Game_Frame() {
        int asked = MENTAT_ASKED;
        if (!enabled || !mentat_state.compare_exchange_strong(asked, MENTAT_WRITING)) return;
        Write_Mentat_(mentat_file);
        mentat_state = MENTAT_IDLE;
    }

    void On_Present(SDL_Renderer* renderer) {
        if (!enabled || pending_shot.empty() || renderer == nullptr) return;
        // The whole window: the game's letterbox presentation would limit the read to the 4:3 picture and leave out
        // the bars at its sides, where the F11 panel may stand in a wide window.
        int logical_w = 0;
        int logical_h = 0;
        SDL_RendererLogicalPresentation logical_mode = SDL_LOGICAL_PRESENTATION_DISABLED;
        const bool logical = SDL_GetRenderLogicalPresentation(renderer, &logical_w, &logical_h, &logical_mode);
        if (logical) (void)SDL_SetRenderLogicalPresentation(renderer, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
        SDL_Surface* surface = SDL_RenderReadPixels(renderer, nullptr);
        if (logical) (void)SDL_SetRenderLogicalPresentation(renderer, logical_w, logical_h, logical_mode);
        if (surface == nullptr) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "ui-script: cannot read pixels for %s: %s", pending_shot.c_str(), SDL_GetError());
        } else {
            if (SDL_SaveBMP(surface, pending_shot.c_str())) {
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "ui-script: shot %s (%dx%d)", pending_shot.c_str(), surface->w, surface->h);
            } else {
                SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "ui-script: cannot save %s: %s", pending_shot.c_str(), SDL_GetError());
            }
            SDL_DestroySurface(surface);
        }
        pending_shot.clear();
        resume_at = SDL_GetTicks() + AFTER_INPUT_MS;
    }
} // namespace ui_script
#endif
