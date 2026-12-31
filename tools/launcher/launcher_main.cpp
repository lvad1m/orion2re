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
        const char* de;
        const char* fr;
    };

    const s_text TEXT_TITLE = {"Orion2 Redone - Launcher", "Orion2 Redone - запуск", "Orion2 Redone - Starter", "Orion2 Redone - Lanceur"};
    const s_text TEXT_LANGUAGE = {"Language of the game", "Язык игры", "Sprache des Spiels", "Langue du jeu"};
    const s_text TEXT_FOLDER = {"Original game data folder", "Папка с данными оригинальной игры", "Ordner mit den Daten des Originalspiels", "Dossier des données du jeu original"};
    const s_text TEXT_FOLDER_HINT = {"for example E:\\Games\\MOO2\\v1_31eng", "например E:\\Games\\MOO2\\v1_31rus", "zum Beispiel E:\\Games\\MOO2\\v1_31german", "par exemple E:\\Games\\MOO2\\v1_31french"};
    const s_text TEXT_RULES = {"Rules", "Правила", "Regeln", "Règles"};
    const s_text TEXT_PRESETS[launcher::PRESET_COUNT] = {
        {"Classic: the original game", "Классика: оригинальная игра", "Klassisch: das Originalspiel", "Classique: le jeu original"},
        {"1.50: the community patch", "1.50: патч сообщества", "1.50: der Community-Patch", "1.50: le patch de la communauté"},
        {"Living rivals: computer empires that adapt", "Живые соперники: компьютерные империи, которые приспосабливаются", "Lebendige Rivalen: Computerimperien, die sich anpassen", "Rivaux vivants: des empires de l'ordinateur qui s'adaptent"},
        {"All new mechanics: Living rivals plus every new switch (playtest)",
            "Все новые механики: Живые соперники и все новые переключатели (проверка игрой)", "Alle neuen Mechaniken: Lebendige Rivalen und jeder neue Schalter (Testspiel)", "Toutes les nouvelles mécaniques: Rivaux vivants et chaque nouvel interrupteur (test de jeu)"},
        {"Custom", "Своя настройка", "Eigene Einstellung", "Personnalisé"},
    };
    const s_text TEXT_ADVISOR = {"Advisor for computer empires", "Советник компьютерных империй", "Berater der Computerimperien", "Conseiller des empires de l'ordinateur"};
    const s_text TEXT_ESPIONAGE = {"Espionage", "Шпионаж", "Spionage", "Espionnage"};
    const s_text TEXT_ESPIONAGE_LEVELS[3] = {
        {"off", "выкл.", "aus", "désactivé"}, {"spy missions", "задания шпионов", "Spionagemissionen", "missions d'espions"}, {"strong: spies cost 60 PP", "сильный: шпион за 60 PP", "stark: ein Spion kostet 60 PP", "fort: un espion coûte 60 PP"}};
    const s_text TEXT_EXPANSION = {"Expansion", "Экспансия", "Expansion", "Expansion"};
    const s_text TEXT_EXPANSION_LEVELS[3] = {
        {"off", "выкл.", "aus", "désactivé"}, {"colony ships", "колонизаторы", "Kolonieschiffe", "vaisseaux coloniaux"}, {"also outposts (weaker in long games)", "и аванпосты (слабее в долгих партиях)", "auch Außenposten (schwächer in langen Partien)", "aussi les avant-postes (plus faible en partie longue)"}};
    const s_text TEXT_ADAPT = {"Rivals adapt: objectives, range research, Lanchester, counter-design",
        "Соперники приспосабливаются: цели, дальность, Ланчестер, контр-дизайн", "Rivalen passen sich an: Ziele, Reichweitenforschung, Lanchester, Gegenkonstruktion", "Les rivaux s'adaptent: objectifs, recherche de portée, Lanchester, contre-conception"};
    const s_text TEXT_DIPLOMACY = {"Diplomacy: coalition against the leader, Byzantine doctrine",
        "Дипломатия: коалиция против лидера, византийская доктрина", "Diplomatie: Koalition gegen den Führenden, byzantinische Doktrin", "Diplomatie: coalition contre le meneur, doctrine byzantine"};
    const s_text TEXT_PHASES = {"Play for victory: a leader conquers, everyone resists a would-be winner",
        "Игра на победу: лидер завоёвывает, все поднимаются против претендента", "Spiel auf Sieg: der Führende erobert, alle wehren sich gegen den Anwärter", "Jouer pour gagner: le meneur conquiert, tous résistent au prétendant"};
    const s_text TEXT_RESEARCH_FIX = {"Fix the original AI research estimate", "Исправить ошибку оригинала в выборе исследований ИИ", "Fehler des Originals in der Forschungswahl der KI beheben", "Corriger l'erreur de l'original dans le choix des recherches de l'IA"};
    const s_text TEXT_MEMORY = {"Diplomatic memory: trust heals, grievances fade, empires tire of costly wars",
        "Дипломатическая память: доверие восстанавливается, обиды забываются, дорогие войны утомляют", "Diplomatisches Gedächtnis: Vertrauen heilt, Groll verblasst, teure Kriege ermüden", "Mémoire diplomatique: la confiance revient, les griefs s'effacent, les guerres coûteuses lassent"};
    const s_text TEXT_DEFENCE = {"Stubborn defence: computer empires hold their systems instead of fleeing early",
        "Упорная оборона: компьютерные империи держат свои системы, а не бегут при первой угрозе", "Zähe Verteidigung: Computerimperien halten ihre Systeme, statt früh zu fliehen", "Défense obstinée: les empires de l'ordinateur tiennent leurs systèmes au lieu de fuir tôt"};
    const s_text TEXT_MECHANICS = {"New mechanics", "Новые механики", "Neue Mechaniken", "Nouvelles mécaniques"};
    const s_text TEXT_ALL_ON = {"all on", "все вкл.", "alle an", "tout activer"};
    const s_text TEXT_ALL_OFF = {"all off", "все выкл.", "alle aus", "tout désactiver"};
    const s_text TEXT_NO_CATALOG = {
        "settings_catalog.json is not next to the launcher: the titles and descriptions of the new mechanics are missing.",
        "Рядом с лаунчером нет settings_catalog.json: названий и описаний новых механик нет.", "settings_catalog.json liegt nicht neben dem Starter: Titel und Beschreibungen der neuen Mechaniken fehlen.", "settings_catalog.json n'est pas à côté du lanceur: les titres et descriptions des nouvelles mécaniques manquent."};
    const s_text TEXT_NO_LIST = {"mechanics.json5 is not next to the launcher: the list of new mechanics is missing.",
        "Рядом с лаунчером нет mechanics.json5: списка новых механик нет.", "mechanics.json5 liegt nicht neben dem Starter: die Liste der neuen Mechaniken fehlt.", "mechanics.json5 n'est pas à côté du lanceur: la liste des nouvelles mécaniques manque."};
    const s_text TEXT_ALL_NEW_NOTE = {"%d new switches are turned on besides what Living rivals sets.",
        "Включено %d новых переключателей сверх того, что ставят Живые соперники.", "%d neue Schalter sind zusätzlich zu Lebendige Rivalen eingeschaltet.", "%d nouveaux interrupteurs sont activés en plus de Rivaux vivants."};
    const s_text TEXT_MODS = {"Mods", "Моды", "Mods", "Mods"};
    const s_text TEXT_PREVIEW = {"user.cfg that will be written", "Будущий user.cfg", "user.cfg, die geschrieben wird", "user.cfg qui sera écrit"};
    const s_text TEXT_START = {"Start", "Старт", "Start", "Lancer"};
    const s_text TEXT_SAVE = {"Save", "Сохранить", "Speichern", "Enregistrer"};
    const s_text TEXT_RESET = {"Reset to the main config", "Сбросить к основному конфигу", "Auf die Hauptkonfiguration zurücksetzen", "Revenir à la configuration principale"};
    const s_text TEXT_FOREIGN = {"data/user.cfg was written by hand; it is kept as user.cfg.bak when you save.",
        "data/user.cfg написан вручную; при сохранении он останется как user.cfg.bak.", "data/user.cfg wurde von Hand geschrieben; beim Speichern bleibt sie als user.cfg.bak erhalten.", "data/user.cfg a été écrit à la main; il est conservé en user.cfg.bak à l'enregistrement."};
    const s_text TEXT_MENTAT = {"Mentat (the advisor panel, F11 in the game)", "Ментат (панель советника, F11 в игре)", "Mentat (das Beraterfenster, F11 im Spiel)", "Mentat (le panneau du conseiller, F11 dans le jeu)"};
    const s_text TEXT_MENTAT_MODE = {"Mode", "Режим", "Modus", "Mode"};
    const s_text TEXT_MENTAT_DETAIL = {"Detail", "Подробность", "Ausführlichkeit", "Détail"};
    const s_text TEXT_MENTAT_OPEN = {"Opens by itself", "Открывается сам", "Öffnet sich selbst", "S'ouvre tout seul"};
    const s_text TEXT_MENTAT_TASTE = {"Where your race's taste and the sums differ", "Если вкус расы и расчет расходятся", "Wenn Volksgeschmack und Rechnung abweichen",
        "Si le goût de la race et le calcul diffèrent"};
    const s_text TEXT_MENTAT_TASTES[launcher::MENTAT_TASTE_COUNT] = {{"Give both advices", "Давать оба совета", "Beide Ratschläge geben", "Donner les deux conseils"},
        {"Only the race's", "Только выбор расы", "Nur den des Volkes", "Seulement celui de la race"}, {"Only the sums'", "Только расчет", "Nur den der Rechnung", "Seulement celui du calcul"}};
    const s_text TEXT_RIVALS = {"Rivals", "Соперники", "Rivalen", "Rivaux"};
    const s_text TEXT_RIVALS_PLAY[2] = {{"By the character of their race", "По характеру своей расы", "Nach dem Charakter ihres Volkes", "Selon le caractère de leur race"},
        {"At full strength", "В полную силу", "Mit voller Stärke", "A pleine puissance"}};
    const s_text TEXT_RIVALS_NOTE = {
        "Not a difficulty level. By character: each race has its favourite foe and works, and may take a good choice instead of the best one. "
        "At full strength: every race always takes the best by the sums, and the races differ less.",
        "Это не уровень сложности. По характеру: у каждой расы свой любимый противник и любимое дело, и она может взять хороший вариант вместо лучшего. "
        "В полную силу: любая раса всегда берет лучшее по расчету, и расы меньше отличаются друг от друга.",
        "Keine Schwierigkeitsstufe. Nach Charakter: Jedes Volk hat seinen liebsten Gegner und seine Vorlieben und nimmt manchmal eine gute Wahl statt der besten. "
        "Mit voller Stärke: Jedes Volk nimmt immer das rechnerisch Beste, und die Völker unterscheiden sich weniger.",
        "Ce n'est pas un niveau de difficulté. Selon le caractère: chaque race a son ennemi et ses travaux préférés, et peut prendre un bon choix au lieu du meilleur. "
        "A pleine puissance: chaque race prend toujours le meilleur selon le calcul, et les races diffèrent moins."};
    const s_text TEXT_MENTAT_SHOWN = {"Shown from the start of the game (folded)", "Показывать со старта игры (свернутым)", "Von Spielbeginn an zeigen (eingeklappt)", "Visible dès le début de la partie (replié)"};
    const s_text TEXT_JOURNAL = {"Journal of the game", "Журнал партии", "Protokoll des Spiels", "Journal de la partie"};
    const s_text TEXT_JOURNAL_ON = {"Keep a journal of the game for a review", "Вести журнал партии для разбора", "Ein Protokoll des Spiels zur Auswertung führen", "Tenir un journal de la partie pour l'analyser"};
    const s_text TEXT_JOURNAL_RIVALS = {"With the decisions of the rivals (gives their plans away)", "С решениями соперников (выдает их планы)", "Mit den Entscheidungen der Rivalen (verrät ihre Pläne)",
        "Avec les décisions des rivaux (révèle leurs plans)"};
    const s_text TEXT_JOURNAL_FOLDER = {"Folder (empty: game_journal beside the game)", "Папка (пусто: game_journal рядом с игрой)", "Ordner (leer: game_journal neben dem Spiel)", "Dossier (vide: game_journal à côté du jeu)"};
    const s_text TEXT_JOURNAL_OPEN = {"Open the folder", "Открыть папку", "Ordner öffnen", "Ouvrir le dossier"};
    const s_text TEXT_JOURNAL_NOTE = {
        "Plain text: every turn what the engine would do in your place and why, what you did, and where the two differ. Read it yourself or hand it to an AI. "
        "There are no names you typed, no folders, dates or data of your computer in it, and the game sends it nowhere.",
        "Обычный текст: каждый ход, что сделал бы движок игры на вашем месте и почему, что сделали вы и где это расходится. Его можно прочитать самому или отдать на разбор ИИ. "
        "В нем нет введенных вами имен, папок, дат и сведений о компьютере, и игра его никуда не отправляет.",
        "Einfacher Text: jeden Spielzug, was die Engine an Ihrer Stelle tun würde und warum, was Sie getan haben und wo sich beides unterscheidet. Lesen Sie ihn selbst oder geben Sie ihn einer KI. "
        "Er enthält keine von Ihnen eingegebenen Namen, keine Ordner, Daten oder Angaben zu Ihrem Computer, und das Spiel sendet ihn nirgendwohin.",
        "Du texte simple: à chaque tour, ce que le moteur ferait à votre place et pourquoi, ce que vous avez fait et là où les deux diffèrent. Lisez-le vous-même ou confiez-le à une IA. "
        "Il ne contient ni les noms que vous avez saisis, ni dossiers, ni dates, ni données de votre ordinateur, et le jeu ne l'envoie nulle part."};
    const s_text TEXT_MENTAT_PERIOD = {"Every N turns", "Раз в N ходов", "Alle N Spielzüge", "Tous les N tours"};
    const s_text TEXT_MENTAT_FONT = {"Text size (11: as the game's text)", "Размер текста (11: как текст игры)", "Textgröße (11: wie der Text des Spiels)", "Taille du texte (11: comme le texte du jeu)"};
    const s_text TEXT_MENTAT_MODES[launcher::MENTAT_MODE_COUNT] = {
        {"Off", "Выключен", "Aus", "Désactivé"}, {"Turn summary", "Сводка хода", "Spielzugübersicht", "Résumé du tour"}, {"Summary and advice", "Сводка и советы", "Übersicht und Ratschläge", "Résumé et conseils"}};
    const s_text TEXT_MENTAT_DETAILS[launcher::MENTAT_DETAIL_COUNT] = {
        {"Brief", "Кратко", "Knapp", "Bref"}, {"Medium", "Средне", "Mittel", "Moyen"}, {"Detailed (with other empires' reckoning)", "Подробно (с расчетами других империй)", "Ausführlich (mit den Rechnungen der anderen Imperien)", "Détaillé (avec les calculs des autres empires)"}};
    const s_text TEXT_MENTAT_OPENS[launcher::MENTAT_OPEN_COUNT] = {{"Every turn", "Каждый ход", "Jeden Spielzug", "A chaque tour"}, {"Every N turns", "Раз в N ходов", "Alle N Spielzüge", "Tous les N tours"},
        {"On a critical situation", "При критической ситуации", "Bei einer kritischen Lage", "En cas de situation critique"}, {"Never: only the F11 key", "Никогда: только по клавише F11", "Nie: nur mit der Taste F11", "Jamais: seulement avec la touche F11"}};
    const s_text TEXT_NO_GAME = {"The game executable is not next to the launcher.", "Рядом с лаунчером нет исполняемого файла игры.", "Die ausführbare Datei des Spiels liegt nicht neben dem Starter.", "L'exécutable du jeu n'est pas à côté du lanceur."};
    const s_text TEXT_STARTED = {"The game has been started.", "Игра запущена.", "Das Spiel wurde gestartet.", "Le jeu a été lancé."};
    const s_text TEXT_SAVED = {"Saved.", "Сохранено.", "Gespeichert.", "Enregistré."};
    const s_text TEXT_RESET_DONE = {"user.cfg removed: the game uses its main config.", "user.cfg удалён: игра использует основной конфиг.", "user.cfg entfernt: das Spiel nutzt seine Hauptkonfiguration.", "user.cfg supprimé: le jeu utilise sa configuration principale."};
    // The categories of mechanics.json5 (written in English there), by id.
    struct s_category_title {
        const char* id;
        s_text title;
    };
    const s_category_title CATEGORY_TITLES[] = {
        {"interface_and_presentation", {"Interface and presentation", "Интерфейс и оформление", "Oberfläche und Darstellung", "Interface et présentation"}},
        {"colonies_and_economy", {"Colonies and economy", "Колонии и экономика", "Kolonien und Wirtschaft", "Colonies et économie"}},
        {"tactical_combat", {"Tactical combat", "Тактический бой", "Taktischer Kampf", "Combat tactique"}},
        {"ai_and_diplomacy", {"AI and diplomacy", "ИИ и дипломатия", "KI und Diplomatie", "IA et diplomatie"}},
        {"espionage", {"Espionage", "Шпионаж", "Spionage", "Espionnage"}},
        {"galaxy_and_events", {"Galaxy and events", "Галактика и события", "Galaxie und Ereignisse", "Galaxie et événements"}},
        {"government_and_victory", {"Government and victory", "Правление и победа", "Regierung und Sieg", "Gouvernement et victoire"}},
    };
    const s_text TEXT_WRITE_FAILED = {"Could not write data/user.cfg.", "Не удалось записать data/user.cfg.", "data/user.cfg konnte nicht geschrieben werden.", "Impossible d'écrire data/user.cfg."};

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
        // texts/<lang>.json5 next to the launcher (the game's own texts): the mechanics' titles and explanations in
        // Russian, German and French; English keeps the catalog's.
        launcher::t_mechanic_texts mechanic_texts[launcher::LANGUAGE_COUNT];
        bool have_catalog = false;
        bool have_list = false;
        char folder[launcher::LANGUAGE_COUNT][1024] = {};
        char journal_folder[201] = {};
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
        switch (app.settings.language) {
            case launcher::LANGUAGE_RUSSIAN: return text.ru;
            case launcher::LANGUAGE_GERMAN: return text.de;
            case launcher::LANGUAGE_FRENCH: return text.fr;
            default: return text.en;
        }
    }

    std::string Category_Title_(const s_app& app, const launcher::s_mechanic_category& category) {
        for (const s_category_title& entry : CATEGORY_TITLES) {
            if (category.id == entry.id) return T(app, entry.title);
        }
        return category.title;
    }

    // The mechanic's texts in the launcher's language, nullptr for English and when texts/<lang>.json5 has none.
    const launcher::s_mechanic_text* Mechanic_Text_(const s_app& app, const launcher::s_mechanic_ref& ref) {
        const int language = app.settings.language;
        if (language <= launcher::LANGUAGE_ENGLISH || language >= launcher::LANGUAGE_COUNT) return nullptr;
        const auto found = app.mechanic_texts[language].find(ref.name_space + "." + ref.name);
        return found == app.mechanic_texts[language].end() ? nullptr : &found->second;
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
        for (int i = launcher::LANGUAGE_RUSSIAN; i < launcher::LANGUAGE_COUNT; ++i) {
            const std::string file = std::string(launcher::Language_Id(static_cast<e_language>(i))) + ".json5";
            launcher::Parse_Mechanic_Texts(Read_File_(app->base / "texts" / file), &app->mechanic_texts[i]);
        }
        for (int i = 0; i < launcher::LANGUAGE_COUNT; ++i) {
            std::strncpy(app->folder[i], app->settings.game_dir[i].c_str(), sizeof(app->folder[i]) - 1);
        }
        std::strncpy(app->journal_folder, app->settings.journal_folder.c_str(), sizeof(app->journal_folder) - 1);
        std::error_code code;
        for (const auto& entry : fs::directory_iterator(app->base / "data" / "mods", code)) {
            if (entry.path().extension() == ".zip") app->available_mods.push_back(Utf8_From_Path_(entry.path().stem()));
        }
    }

    bool Save_(s_app* app) {
        for (int i = 0; i < launcher::LANGUAGE_COUNT; ++i) app->settings.game_dir[i] = app->folder[i];
        app->settings.journal_folder = launcher::Journal_Folder(app->journal_folder);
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

    // The journal's folder in the system's file window; made first, so that it can be looked at before the first game.
    void Open_Journal_(s_app* app) {
        const fs::path wanted = Path_From_Utf8_(launcher::Journal_Folder(app->journal_folder).c_str());
        const fs::path folder = wanted.empty() ? app->base / "game_journal" : wanted.is_absolute() ? wanted : app->base / wanted;
        std::error_code code;
        fs::create_directories(folder, code);
        std::string url = Utf8_From_Path_(folder);
        std::replace(url.begin(), url.end(), '\\', '/');
        if (code || !SDL_OpenURL((std::string(url.starts_with("/") ? "file://" : "file:///") + url).c_str())) app->status = code ? code.message() : SDL_GetError();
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
        io.Fonts->AddFontDefault();  // Latin-1 only: German and French show, Russian labels show as '?'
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
            std::snprintf(label, sizeof(label), "%s (%d/%d)###%s", Category_Title_(*app, category).c_str(), on,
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
                const launcher::s_mechanic_text* own = Mechanic_Text_(*app, ref);
                const std::string title = own != nullptr ? own->title
                    : entry != nullptr && !entry->title.empty() ? entry->title : ref.name_space + " " + ref.name;
                const std::string id = "##" + ref.name_space + "." + ref.name;
                bool checked = launcher::Mechanic_On(app->settings, ref.name_space, ref.name);
                if (ImGui::Checkbox((title + id).c_str(), &checked)) launcher::Set_Mechanic(&app->settings, ref.name_space, ref.name, checked);
                if (own != nullptr && !own->body.empty() && ImGui::BeginItemTooltip()) {
                    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 36.0f);
                    ImGui::TextUnformatted(own->body.c_str());
                    ImGui::PopTextWrapPos();
                    ImGui::EndTooltip();
                } else if (own == nullptr && entry != nullptr && !entry->description.empty() && ImGui::BeginItemTooltip()) {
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

        // The buttons stand still at the top; only the settings below them scroll (the author, 28.12.2026).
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
        if (app->foreign_user_cfg) ImGui::TextWrapped("%s", T(*app, TEXT_FOREIGN));
        ImGui::Separator();
        ImGui::BeginChild("##settings");

        ImGui::TextUnformatted(T(*app, TEXT_LANGUAGE));
        int language = app->settings.language;
        ImGui::RadioButton("English", &language, launcher::LANGUAGE_ENGLISH);
        ImGui::SameLine();
        ImGui::RadioButton("Русский", &language, launcher::LANGUAGE_RUSSIAN);
        ImGui::SameLine();
        ImGui::RadioButton("Deutsch", &language, launcher::LANGUAGE_GERMAN);
        ImGui::SameLine();
        ImGui::RadioButton("Français", &language, launcher::LANGUAGE_FRENCH);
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
            ImGui::Checkbox(T(*app, TEXT_MENTAT_SHOWN), &mentat.shown);
            int detail = mentat.detail;
            Combo(T(*app, TEXT_MENTAT_DETAIL), &detail, TEXT_MENTAT_DETAILS, launcher::MENTAT_DETAIL_COUNT);
            mentat.detail = static_cast<launcher::e_mentat_detail>(detail);
            int taste = mentat.taste;
            Combo(T(*app, TEXT_MENTAT_TASTE), &taste, TEXT_MENTAT_TASTES, launcher::MENTAT_TASTE_COUNT);
            mentat.taste = static_cast<launcher::e_mentat_taste>(taste);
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
        ImGui::TextUnformatted(T(*app, TEXT_JOURNAL));
        ImGui::Checkbox(T(*app, TEXT_JOURNAL_ON), &app->settings.journal);
        ImGui::BeginDisabled(!app->settings.journal);
        ImGui::Checkbox(T(*app, TEXT_JOURNAL_RIVALS), &app->settings.journal_rivals);
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 18.0f);
        ImGui::InputText(T(*app, TEXT_JOURNAL_FOLDER), app->journal_folder, sizeof(app->journal_folder));
        ImGui::EndDisabled();
        if (ImGui::Button(T(*app, TEXT_JOURNAL_OPEN))) Open_Journal_(app);
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("%s", T(*app, TEXT_JOURNAL_NOTE));
        ImGui::PopTextWrapPos();

        ImGui::Separator();
        ImGui::TextUnformatted(T(*app, TEXT_RULES));
        int preset = app->settings.preset;
        for (int i = 0; i < launcher::PRESET_COUNT; ++i) {
            ImGui::RadioButton(T(*app, TEXT_PRESETS[i]), &preset, i);
        }
        app->settings.preset = static_cast<e_preset>(preset);

        launcher::s_mechanics& m = app->settings.mechanics;
        const launcher::s_mechanics rules = app->settings.preset == launcher::PRESET_CUSTOM ? m : launcher::Preset_Mechanics(app->settings.preset);
        if (rules.advisor && rules.rivals_adapt) {
            ImGui::TextUnformatted(T(*app, TEXT_RIVALS));
            for (int i = 0; i < 2; ++i) {
                ImGui::SameLine();
                if (ImGui::RadioButton(T(*app, TEXT_RIVALS_PLAY[i]), app->settings.full_strength == (i == 1))) app->settings.full_strength = i == 1;
            }
            ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.75f);
            ImGui::TextWrapped("%s", T(*app, TEXT_RIVALS_NOTE));
            ImGui::PopStyleVar();
        }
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
        if (ImGui::CollapsingHeader(T(*app, TEXT_PREVIEW))) {
            const std::string preview = launcher::Build_User_Cfg(app->settings, app->have_list ? &app->list : nullptr);
            ImGui::TextUnformatted(preview.c_str());
        }

        ImGui::EndChild();
        ImGui::End();
        return close;
    }
} // namespace

// --shot <file.bmp> draws the window without showing it, writes its picture and ends: for checks of the layout.
int main(int argc, char** argv) {
    const std::string shot = argc == 3 && std::string(argv[1]) == "--shot" ? argv[2] : "";
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "orion2re-launcher", SDL_GetError(), nullptr);
        return 1;
    }
    s_app app;
    Load_(&app);

    SDL_Window* window = SDL_CreateWindow(T(app, TEXT_TITLE), 760, 700,
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | (shot.empty() ? 0 : SDL_WINDOW_HIDDEN));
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
        if (!shot.empty() && ImGui::GetFrameCount() > 2) {  // the first frames only measure the text
            SDL_Surface* picture = SDL_RenderReadPixels(renderer, nullptr);
            if (picture != nullptr) SDL_SaveBMP(picture, shot.c_str());
            SDL_DestroySurface(picture);
            running = false;
        }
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
