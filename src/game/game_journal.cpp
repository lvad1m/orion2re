#include "pch.h"

#include "game/game_journal.h"

#include "game/chronicle.h"
#include "game/colbldg.h"
#include "game/decision_log.h"
#include "game/legacy_location.h"
#include "game/mentat.h"
#include "game/mentat_advice.h"
#include "game/mentat_economy.h"
#include "game/mentat_pilot.h"
#include "game/news.h"
#include "game/orders.h"
#include "game/spy_ops.h"
#include "game/string_overrides.h"
#include "game/text_language.h"
#include "game/texts.h"
#include "game/user_paths.h"
#include "game/war_odds.h"
#include "version.h"

#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_log.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <tuple>

namespace game_journal {

    namespace {
        constexpr int32_t KEEP = 10;  // a line that stands is not repeated while it was true within this many turns
        constexpr int32_t FIRST_DATE = 35000;
        constexpr size_t MAX_BODY = 300;       // of a window's words, in bytes
        constexpr const char* MAP_MARK = "# map-code: ";

        using t_args = std::vector<std::pair<std::string, std::string>>;

        // The words of data/base/texts: in the game's bytes, and in UTF-8 as the files have them. The values are in the game's bytes.
        std::string Bytes_(const std::string& key, const t_args& args = {}) {
            return texts::Expand(key.c_str(), args, false);
        }
        std::string Say_(const std::string& key, const t_args& args = {}) {
            return mentat::Utf8(mentat::s_text{key, args, {}});
        }
        std::string Num_(int64_t value) {
            return std::to_string(value);
        }
        std::string Signed_(int64_t value) {
            return (value >= 0 ? "+" : "") + std::to_string(value);
        }

        bool Network_() {
            return MOX::game_type == 2 || MOX::game_type == 3;
        }
        int16_t Players_() {
            return std::min<int16_t>(MAX_PLAYERS, MOX::NUM_PLAYERS);
        }
        bool Alive_(int32_t player) {
            return player >= 0 && player < Players_() && MOX::player[player].eliminated == 0;
        }
        bool Human_(int32_t player) {
            return Alive_(player) && MOX::player[player].objectives == PLAYER_OBJECTIVE_HUMAN;
        }

        // ---- the files ----

        enum e_kind : uint8_t { YOURS, RIVALS };
        struct s_file {
            std::filesystem::path path;
            int32_t written = -1;  // the stardate of the last turn in it, -1: none
        };
        std::map<std::pair<int16_t, uint8_t>, s_file> g_files;
        uint32_t g_map = 0;
        int32_t g_failed = -1;  // the stardate of the failure
        bool g_off = false;

        uint32_t Map_Code_() {
            uint32_t code = 2166136261u;
            const auto mix = [&code](int32_t value) {
                for (int32_t i = 0; i < 4; ++i) code = (code ^ ((static_cast<uint32_t>(value) >> (8 * i)) & 0xFF)) * 16777619u;
            };
            mix(MOX::NUM_STARS);
            mix(MOX::NUM_PLAYERS);
            for (int32_t i = 0; i < MOX::NUM_STARS; ++i) {
                mix(MOX::star[i].x);
                mix(MOX::star[i].y);
            }
            for (int32_t i = 0; i < Players_(); ++i) mix(MOX::player[i].race);
            return code;
        }
        std::string Hex_(uint32_t value) {
            char text[16];
            snprintf(text, sizeof(text), "%08x", (unsigned)value);
            return text;
        }

        std::filesystem::path Folder_() {
            const std::string own = folder == nullptr ? "" : folder;
            const char* const base = user_paths::Is_Enabled() ? user_paths::Get_Directory(user_paths::USER_DIRECTORY_STATE) : SDL_GetBasePath();
            const std::filesystem::path beside = std::filesystem::path(reinterpret_cast<const char8_t*>(base == nullptr ? "" : base));
            if (own.empty()) return beside / "game_journal";
            const std::filesystem::path wanted = std::filesystem::path(reinterpret_cast<const char8_t*>(own.c_str()));
            return wanted.is_absolute() ? wanted : beside / wanted;
        }

        void Fail_(const char* what) {
            g_off = true;
            g_failed = MOX::stardate;
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "game journal: %s; it is off until the game is started again", what);
        }

        // Whether a file is of the game in hand, and the last turn in it.
        bool Of_This_Game_(const std::filesystem::path& path, int32_t* last) {
            std::ifstream file(path, std::ios::binary);
            const std::string mark = MAP_MARK + Hex_(g_map);
            bool ours = false;
            *last = -1;
            for (std::string line; std::getline(file, line);) {
                if (line.starts_with(mark)) ours = true;
                if (!ours && !line.starts_with("#")) return false;
                if (!line.starts_with("=== ")) continue;
                const size_t digit = line.find_first_of("0123456789");
                if (digit != std::string::npos) *last = FIRST_DATE + std::atoi(line.c_str() + digit);
            }
            return ours;
        }

        // Races for the files' names: Latin letters, whatever the language of the game.
        std::string Slug_(int16_t player) {
            constexpr std::array<const char*, 13> RACES = {"alkari", "bulrathi", "darlok", "elerian", "gnolam", "human", "klackon", "meklar", "mrrshan",
                "psilon", "sakkra", "silicoid", "trilarian"};
            const uint8_t race = MOX::player[player].race;
            return race < RACES.size() ? RACES[race] : "own";
        }

        std::string Head_(int16_t player, e_kind kind);

        // The player's file: the one this game already has, else a new number.
        s_file* File_(int16_t player, e_kind kind) {
            if (g_off || player < 0 || player >= Players_()) return nullptr;
            const auto found = g_files.find({player, kind});
            if (found != g_files.end()) return &found->second;
            const std::filesystem::path dir = Folder_();
            std::error_code error;
            std::filesystem::create_directories(dir, error);
            if (error) {
                Fail_("its folder cannot be made");
                return nullptr;
            }
            for (int32_t number = 1; number < 10000; ++number) {
                char tail[16];
                snprintf(tail, sizeof(tail), "-%03d", (int)number);
                const std::filesystem::path yours = dir / (Slug_(player) + tail + "-you.txt"), rivals = dir / (Slug_(player) + tail + "-rivals.txt");
                const bool have_yours = std::filesystem::exists(yours, error), have_rivals = std::filesystem::exists(rivals, error);
                int32_t last[2] = {-1, -1};
                if (have_yours && !Of_This_Game_(yours, &last[YOURS])) continue;
                if (have_rivals && !Of_This_Game_(rivals, &last[RIVALS])) continue;
                // The first turn again on a map that was played before: another game.
                if (MOX::stardate <= FIRST_DATE && std::max(last[YOURS], last[RIVALS]) > FIRST_DATE) continue;
                s_file& file = g_files[{player, kind}];
                file = {kind == YOURS ? yours : rivals, last[kind]};
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "game journal: %s", reinterpret_cast<const char*>(file.path.filename().u8string().c_str()));
                if (!(kind == YOURS ? have_yours : have_rivals)) {
                    std::ofstream out(file.path, std::ios::binary | std::ios::app);
                    out << Head_(player, kind);
                    if (!out.good()) {
                        Fail_("its file cannot be written");
                        return nullptr;
                    }
                }
                return &file;
            }
            Fail_("no number is free for its file");
            return nullptr;
        }

        void Write_(int16_t player, e_kind kind, const std::string& text) {
            s_file* const file = File_(player, kind);
            if (file == nullptr || text.empty()) return;
            std::ofstream out(file->path, std::ios::binary | std::ios::app);
            out << text;
            out.flush();
            if (!out.good()) Fail_("its file cannot be written");
        }

        // The turn's line. A saved game loaded again goes back: said, so that the reader takes the later lines for the ones that count.
        std::string Turn_Line_(int16_t player, e_kind kind, int32_t stardate, const std::string& line) {
            s_file* const file = File_(player, kind);
            if (file == nullptr) return {};
            std::string text;
            if (file->written >= stardate) text = "\n--- " + Say_("journal.back", {{"turn", Num_(stardate - FIRST_DATE)}}) + " ---\n";
            file->written = stardate;
            return text + "\n=== " + line + " ===\n";
        }

        std::string Date_(int32_t stardate) {
            return std::to_string(stardate / 10) + "." + std::to_string(stardate % 10);
        }

        // One record: who | what about | what | why. The columns hold no line break and no bar of their own.
        std::string Cell_(std::string text) {
            for (char& c : text) {
                if (c == '\n' || c == '\r' || c == '\t') c = ' ';
                if (c == '|') c = '/';
            }
            while (!text.empty() && text.back() == ' ') text.pop_back();
            return text;
        }
        std::string Record_(const std::string& who, const char* topic, const std::string& what, const std::string& why = {}) {
            return who + " | " + Say_(std::string("journal.topic.") + topic) + " | " + Cell_(what) + (why.empty() ? "" : " | " + Cell_(why)) + "\n";
        }
        std::string Who_(const char* who) {
            return Say_(std::string("journal.who.") + who);
        }

        // ---- names ----

        std::string Race_(int32_t player) {
            const std::string name = chronicle::Empire(player);  // the Antarans too
            return name == "?" && player >= MAX_PLAYERS ? Bytes_("journal.monsters") : name;
        }
        std::string Field_(char* const name) {
            return name == nullptr ? "?" : std::string(name);
        }
        std::string Tech_(int32_t application) {
            return application > 0 && application < TECH_APP_COUNT ? Field_(TECHDATA::technology_applications[application].name) : "?";
        }
        std::string Tech_Field_(int32_t field) {
            return field > 0 && field < TECH_FIELD_COUNT ? Field_(TECHDATA::technology_fields[field].name) : Bytes_("journal.nothing");
        }
        std::string Planet_(int32_t colony) {
            return colony >= 0 && colony < MOX::NUM_COLONIES ? mentat::Planet_Name(MOX::colony[colony].planet) : "?";
        }
        // The order as the engine would name it: a ship laid down is a hull of its own (COLONY_PRODUCTION_QUEUED_SHIP_BASE), whatever its kind.
        int32_t Form_(int16_t player, int32_t product) {
            const s_ship_data* ship = mentat::Queued_Ship(static_cast<int16_t>(product));
            if (ship == nullptr) return product;
            if (ship->d.ship_type == SHIP_TYPE_COLONY) return COLONY_PRODUCTION_COLONY_SHIP;
            if (ship->d.ship_type == SHIP_TYPE_OUTPOST) return COLONY_PRODUCTION_OUTPOST_SHIP;
            if (ship->d.ship_type == SHIP_TYPE_TRANSPORT) return COLONY_PRODUCTION_TRANSPORT_SHIP;
            const auto& designs = MOX::player[player].ship_designs;
            for (int32_t slot = 0; slot < static_cast<int32_t>(std::size(designs)); ++slot) {
                if (decision_log::Same_Design(designs[slot], ship->d)) return COLBLDG::Colony_Production_From_Ship_Design_Index(static_cast<int16_t>(slot));
            }
            return product;
        }
        std::string Product_(int16_t player, int32_t product) {
            product = Form_(player, product);
            if (product == COLONY_PRODUCTION_NONE || product == COLONY_PRODUCTION_AI_UNASSIGNED) return Bytes_("journal.nothing");
            return mentat::Product_Name(player, static_cast<int16_t>(product));
        }
        std::string Treaty_(int32_t treaty) {
            return Bytes_("journal.treaty." + Num_(std::clamp<int32_t>(treaty, 0, 4)));
        }
        std::string Mission_(int32_t mission) {
            return Bytes_("journal.mission." + Num_(std::clamp<int32_t>(mission, 0, 2)));
        }

        // The names the game itself gives to stars (starname.lbx, with the ones of its translation), for telling a typed one.
        std::set<std::string> g_star_names;
        const std::set<std::string>& Star_Names_() {
            std::set<std::string>& names = g_star_names;
            if (!names.empty()) return names;
            constexpr int32_t HOMES = 13;
            constexpr size_t SIZE = 15;
            std::vector<char> table(static_cast<size_t>(MAPGEN::STAR_NAME_COUNT) * SIZE);
            const auto take = [&](int32_t entry, int32_t count, size_t first) {
                farload::Farload_Data_Static("starname.lbx", entry, table.data(), 0, count, static_cast<int32_t>(SIZE));
                for (int32_t i = 0; i < count; ++i) {
                    char* const name = table.data() + static_cast<size_t>(i) * SIZE;
                    string_overrides::Apply_String("starname.lbx", first + static_cast<size_t>(i) + 1, name, SIZE);
                    names.emplace(name, strnlen(name, SIZE));
                }
            };
            take(0, HOMES, 0);
            take(1, MAPGEN::STAR_NAME_COUNT, HOMES);
            return names;
        }
        bool Star_Name_Of_The_Game_(const std::string& name) {
            const std::set<std::string>& names = Star_Names_();
            if (names.contains(name)) return true;
            // Orion, and a name used a second time with its numeral.
            if (name == "Orion") return true;
            const size_t space = name.rfind(' ');
            return space != std::string::npos && name.find_first_not_of("IVX", space + 1) == std::string::npos &&
                std::any_of(names.begin(), names.end(), [&](const std::string& known) { return known.compare(0, space, name, 0, space) == 0; });
        }

        int32_t g_plain = 0;         // the scopes alive: the names are already plain inside the first
        int16_t g_seat_player = -1;  // a computer's seat written as a player's: its designs are the player's
    } // namespace

    void s_plain_names::Swap_(char* at, size_t size, const std::string& plain) {
        const std::string was(at, strnlen(at, size));
        if (was.empty() || was == plain) return;
        names_.push_back({at, size, was});
        pairs_.emplace_back(was, plain);
        std::memset(at, 0, size);
        std::memcpy(at, plain.data(), std::min(size - 1, plain.size()));
    }

    s_plain_names::s_plain_names() {
        if (g_plain++ > 0 || MOX::player == nullptr) return;
        for (int16_t p = 0; p < Players_(); ++p) {
            s_player& player = MOX::player[p];
            if (player.objectives != PLAYER_OBJECTIVE_HUMAN && p != g_seat_player) continue;
            Swap_(player.name, sizeof(player.name), Bytes_("journal.plain.ruler"));
            const std::string race(player.race_name, strnlen(player.race_name, sizeof(player.race_name)));
            const bool known = std::any_of(std::begin(MOX::race_names), std::end(MOX::race_names),
                [&](const char* name) { return name != nullptr && race == std::string(name).substr(0, sizeof(player.race_name) - 1); });
            if (!known) Swap_(player.race_name, sizeof(player.race_name), Bytes_("journal.plain.race"));
            std::vector<std::string> names;  // of the present designs: a ship of one has its name
            for (size_t slot = 0; slot < std::size(player.ship_designs); ++slot) {
                char(&name)[16] = player.ship_designs[slot].name;
                names.emplace_back(name, strnlen(name, sizeof(name)));
                Swap_(name, sizeof(name), Bytes_("journal.plain.design", {{"number", Num_(static_cast<int64_t>(slot) + 1)}}));
            }
            for (int32_t i = 0; i < MOX::NUM_SHIPS; ++i) {
                s_ship_data& ship = MOX::ship[i];
                if (ship.owner != p || ship.d.ship_type != SHIP_TYPE_COMBAT) continue;
                const std::string name(ship.d.name, strnlen(ship.d.name, sizeof(ship.d.name)));
                auto slot = std::find(names.begin(), names.end(), name);
                for (size_t k = 0; slot == names.end() && k < names.size(); ++k) {
                    if (decision_log::Same_Design(player.ship_designs[k], ship.d)) slot = names.begin() + static_cast<std::ptrdiff_t>(k);
                }
                Swap_(ship.d.name, sizeof(ship.d.name), slot == names.end() ? Bytes_("journal.plain.design_old")
                                                                           : Bytes_("journal.plain.design", {{"number", Num_(slot - names.begin() + 1)}}));
            }
        }
        for (int32_t i = 0; i < MOX::NUM_STARS; ++i) {
            char(&name)[15] = MOX::star[i].name;
            const std::string was(name, strnlen(name, sizeof(name)));
            if (!was.empty() && !Star_Name_Of_The_Game_(was)) Swap_(name, sizeof(name), Bytes_("journal.plain.star", {{"number", Num_(i)}}));
        }
        std::stable_sort(pairs_.begin(), pairs_.end(), [](const auto& a, const auto& b) { return a.first.size() > b.first.size(); });
        pairs_.erase(std::unique(pairs_.begin(), pairs_.end()), pairs_.end());
    }

    s_plain_names::~s_plain_names() {
        --g_plain;
        for (auto name = names_.rbegin(); name != names_.rend(); ++name) {
            std::memset(name->at, 0, name->size);
            std::memcpy(name->at, name->was.data(), name->was.size());
        }
    }

    // A name of one or two letters is only taken as a word of its own: it would tear up the text otherwise.
    std::string s_plain_names::Clean(std::string text) const {
        const auto letter = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || static_cast<unsigned char>(c) >= 0x80; };
        for (const auto& [typed, plain] : pairs_) {
            for (size_t at = text.find(typed); at != std::string::npos; at = text.find(typed, at)) {
                const size_t end = at + typed.size();
                const bool word = (at == 0 || !letter(text[at - 1])) && (end >= text.size() || !letter(text[end]));
                if (typed.size() > 2 || word) {
                    text.replace(at, typed.size(), plain);
                    at += plain.size();
                } else {
                    at = end;
                }
            }
        }
        return text;
    }

    namespace {
        // ---- the rivals: their orders (decision_log.h) and the words of the modules that act for them ----

        // The lines of the game's log that are taken: those of a module on this list, the empires' acts behind the scenes. Their words are the
        // game's own and their values are numbers, so nothing typed can be in them; the numbers get names here. Any other line is not heard.
        struct s_module {
            const char* prefix;
            const char* topic;
        };
        constexpr s_module MODULES[] = {
            {"advisor", "diplomacy"}, {"ambition", "council"}, {"beasts", "events"}, {"beliefs", "spies"}, {"council", "council"},
            {"counterspy", "spies"}, {"covenants", "diplomacy"}, {"crises", "crises"}, {"diplomacy", "diplomacy"}, {"discoveries", "events"},
            {"embargo", "diplomacy"}, {"espionage", "spies"}, {"frame", "secrets"}, {"habit", "diplomacy"}, {"heroes", "leaders"},
            {"hostages", "leaders"}, {"incidents", "events"}, {"intrigue", "diplomacy"}, {"landing", "battle"}, {"loyalty", "leaders"}, {"moo_world", "events"},
            {"news", "news"}, {"overtures", "diplomacy"}, {"pacts", "diplomacy"}, {"pirate_world", "events"}, {"projects", "events"},
            {"reputation", "diplomacy"}, {"resolutions", "council"}, {"rivalry", "diplomacy"}, {"secrets", "secrets"}, {"siege", "battle"}, {"spy_ops", "spies"},
            {"spy_ranks", "spies"}, {"stability", "crises"}, {"troops", "battle"}, {"ultimatums", "diplomacy"}, {"vassals", "diplomacy"}, {"wanderers", "events"},
            {"war choice", "diplomacy"}, {"war worth", "diplomacy"}, {"world_events", "events"},
        };

        struct s_told {
            int32_t stardate = 0;
            std::string record;  // ready, in UTF-8
        };
        std::vector<s_told> g_rivals;
        std::map<std::string, int32_t> g_rivals_said;
        std::map<std::string, int32_t> g_rivals_why;
        SDL_LogOutputFunction g_log = nullptr;
        void* g_log_data = nullptr;
        bool g_listens = false;

        // "player 2" becomes the empire's name, "star 5" "star 5 (Sol)" and so on. A number that has its name behind it already keeps it.
        // The text is in the game's bytes, or plain ASCII.
        std::string Named_(const std::string& text) {
            std::string out;
            bool several = false;  // "players 2 and 3"
            size_t at = 0;
            const auto number = [&](size_t from, size_t* end) {
                size_t i = from;
                if (i < text.size() && text[i] == '-') ++i;
                const size_t digits = i;
                while (i < text.size() && std::isdigit(static_cast<unsigned char>(text[i])) != 0) ++i;
                *end = i;
                return i > digits;
            };
            while (at < text.size()) {
                if (std::isalpha(static_cast<unsigned char>(text[at])) == 0) {
                    out += text[at++];
                    continue;
                }
                size_t end = at;
                while (end < text.size() && (std::isalpha(static_cast<unsigned char>(text[end])) != 0 || text[end] == '_')) ++end;
                const std::string word = text.substr(at, end - at);
                size_t after = 0;
                const bool numbered = end < text.size() && text[end] == ' ' && number(end + 1, &after);
                const bool empire = word == "player" || word == "players" || word == "member" || word == "nominees" || word == "elected" || (word == "and" && several);
                if (numbered && empire) {
                    const int32_t p = std::atoi(text.c_str() + end + 1);
                    if (word == "and" || word == "nominees" || word == "elected") out += word + " ";
                    out += p < 0 ? "nobody" : Race_(p);
                    several = word == "players" || word == "nominees";
                    at = after;
                    continue;
                }
                if (word == "and") several = false;
                out += word;
                at = end;
                if (!numbered) continue;
                const int32_t value = std::atoi(text.c_str() + end + 1);
                std::string name;
                if (word == "star" && value >= 0 && value < MOX::NUM_STARS) name = mentat::Star_Name(value);
                else if (word == "colony" && value >= 0 && value < MOX::NUM_COLONIES) name = Planet_(value);
                else if ((word == "leader" || word == "governor" || word == "scientist" || word == "general") && value >= 0 && value < MAX_LEADERS) name = chronicle::Leader(value);
                else if (word == "application") name = value > 0 ? Tech_(value) : "";
                else if (word == "field") name = value > 0 ? Tech_Field_(value) : "";
                else if (word == "treaty") name = Treaty_(value);
                else if (word == "mission") name = Mission_(value);
                else if (word == "weapon" && value > 0 && value < WEAPON_COUNT) name = Field_(TECHDATA::weapons[value].name);
                out += text.substr(end, after - end);
                if (!name.empty() && name != "?" && text.compare(after, 2, " (") != 0) out += " (" + name + ")";
                at = after;
            }
            return out;
        }

        void Tell_(int32_t player, const char* topic, const std::string& text, const std::string& why, int32_t stardate, bool dice = false) {
            const std::string who = player >= 0 && player < Players_() ? text_language::To_Utf8(Race_(player)) : Who_("galaxy");
            const std::string what = text_language::To_Utf8(Named_(text));
            // Dice thrown again are another event, though the words are the same.
            const std::string id = who + "|" + topic + "|" + what + (dice ? "|" + why : "");
            const auto said = g_rivals_said.find(id);
            if (said != g_rivals_said.end() && stardate >= said->second && stardate - said->second < KEEP) return;
            g_rivals_said[id] = stardate;
            // One reason for many ships or colonies of an empire: once a turn.
            std::string reason = text_language::To_Utf8(Named_(why));
            if (!reason.empty()) {
                const auto told = g_rivals_why.try_emplace(who + "|" + topic + "|" + reason, -1).first;
                if (told->second == stardate) reason.clear();
                else told->second = stardate;
            }
            g_rivals.push_back({stardate, Record_(who, topic, what, reason)});
        }

        void Hear_(const char* message) {
            const char* const mark = std::strstr(message, ": stardate ");
            if (mark == nullptr || MOX::player == nullptr) return;
            const size_t length = static_cast<size_t>(mark - message);
            const auto module = std::find_if(std::begin(MODULES), std::end(MODULES),
                [&](const s_module& m) { return std::strlen(m.prefix) == length && std::strncmp(m.prefix, message, length) == 0; });
            if (module == std::end(MODULES)) return;
            const char* rest = mark + std::strlen(": stardate ");
            const int32_t stardate = std::atoi(rest);
            while (std::isdigit(static_cast<unsigned char>(*rest)) != 0) ++rest;
            while (*rest == ',' || *rest == ':' || *rest == ' ') ++rest;
            // Who acts comes first, "player 2 ..." or "player 2: ...": the first column says it.
            int32_t player = -1;
            std::string text = rest;
            if (text.starts_with("player ") && std::isdigit(static_cast<unsigned char>(text[7])) != 0) {
                player = std::atoi(text.c_str() + 7);
                size_t end = 7;
                while (end < text.size() && std::isdigit(static_cast<unsigned char>(text[end])) != 0) ++end;
                if (end < text.size() && text[end] != '\'') {
                    while (end < text.size() && (text[end] == ',' || text[end] == ':' || text[end] == ' ')) ++end;
                    text.erase(0, end);
                }
            }
            // The dice are the reason of how it went: "...: 2d10 = 12 (5+7) + 2 (spies) = 14 vs 11 - success (+3)".
            std::string why;
            for (size_t i = text.find(": "); i != std::string::npos; i = text.find(": ", i + 1)) {
                size_t d = i + 2;
                while (d < text.size() && std::isdigit(static_cast<unsigned char>(text[d])) != 0) ++d;
                if (d > i + 2 && d + 1 < text.size() && text[d] == 'd' && std::isdigit(static_cast<unsigned char>(text[d + 1])) != 0) {
                    why = text.substr(i + 2);
                    text.erase(i);
                    break;
                }
            }
            const s_plain_names plain;
            Tell_(player, module->topic, text, why, stardate, !why.empty());
        }

        void SDLCALL Log_(void*, int category, SDL_LogPriority priority, const char* message) {
            if (g_log != nullptr) g_log(g_log_data, category, priority, message);
            if (Wants_Rivals() && message != nullptr) Hear_(message);
        }

        void Listen_() {
            if (g_listens) return;
            SDL_GetLogOutputFunction(&g_log, &g_log_data);
            SDL_SetLogOutputFunction(Log_, nullptr);
            g_listens = true;
        }

        std::string Battle_(const s_battle& b) {
            const auto left = [&](int32_t side) {
                return Bytes_(b.retreated[side] > 0 ? "journal.battle.side_fled" : "journal.battle.side",
                    {{"name", Race_(b.side[side])}, {"ships", Num_(b.ships[side])}, {"left", Num_(b.left[side])}, {"fled", Num_(b.retreated[side])}});
            };
            return Say_(b.won ? "journal.battle.won" : "journal.battle.held", {{"place", b.colony >= 0 ? Planet_(b.colony) : mentat::Star_Name(b.star)},
                {"attacker", left(0)}, {"defender", left(1)}, {"rounds", Num_(b.rounds)}});
        }
        std::string Battle_Why_(const s_battle& b) {
            // Monsters have no price: nothing to reckon the chance from.
            if (b.ships[0] <= 0 || b.cost[0] <= 0 || (b.ships[1] > 0 && b.cost[1] <= 0) || (b.ships[1] <= 0 && b.colony < 0)) return {};
            const int32_t percent = war_odds::Battle_Percent({b.ships[0], b.cost[0]}, {b.ships[1], b.cost[1]}, b.tactical, b.colony >= 0);
            return Say_("journal.battle.chance", {{"percent", Num_(percent)}});
        }

        // The rivals' file is kept under the race of the first human, of the seat, or of the first empire.
        int16_t Rivals_Owner_() {
            for (int16_t p = 0; p < Players_(); ++p) {
                if (MOX::player[p].objectives == PLAYER_OBJECTIVE_HUMAN) return p;
            }
            return std::max<int16_t>(0, g_seat_player);
        }

        void Flush_Rivals_() {
            if (mode != ALL) return;
            {
                const s_plain_names plain;
                for (s_battle& battle : battles) {
                    if (battle.told) continue;
                    battle.told = true;
                    g_rivals.push_back({battle.stardate, Record_(Who_("galaxy"), "battle", Battle_(battle), Battle_Why_(battle))});
                }
            }
            if (g_rivals.empty()) return;
            std::stable_sort(g_rivals.begin(), g_rivals.end(), [](const s_told& a, const s_told& b) { return a.stardate < b.stardate; });
            const int16_t owner = Rivals_Owner_();
            std::string text;
            int32_t now = -1;
            for (const s_told& told : g_rivals) {
                if (told.stardate != now) {
                    now = told.stardate;
                    s_file* const file = File_(owner, RIVALS);
                    if (file != nullptr && file->written != now) {
                        text += Turn_Line_(owner, RIVALS, now, Say_("journal.turn_short", {{"turn", Num_(now - FIRST_DATE)}, {"date", Date_(now)}}));
                    }
                }
                text += told.record;
            }
            g_rivals.clear();
            Write_(owner, RIVALS, text);
        }

        // ---- the player's own turn ----

        struct s_seat {
            int32_t opened = -1;  // the stardate of Turn_Starts
            int32_t loads = 0;
            mentat::s_computer_turn turn;
            std::vector<mentat::s_order> orders;  // of the engine's lines
            std::vector<s_colony> colonies;
            std::vector<s_ship_data> ships;
            std::vector<s_leader_data> leaders;
            s_player me = {};
            std::map<std::string, int32_t> said;
            std::map<std::string, int32_t> differs;  // a topic: how often the player did otherwise
        };
        std::map<int16_t, s_seat> g_seats;

        // Whether a line is new: one that stood within the last KEEP turns is not written again.
        bool New_(s_seat* seat, const std::string& id) {
            const auto found = seat->said.find(id);
            const bool stands = found != seat->said.end() && MOX::stardate >= found->second && MOX::stardate - found->second <= KEEP;
            seat->said[id] = MOX::stardate;
            return !stands;
        }

        // What a line is about, without its figures: they change every turn while the advice stands.
        std::string Id_(const mentat::s_text& text, const std::vector<mentat::s_order>& orders) {
            std::string id = text.key;
            for (const mentat::s_order& o : orders) {
                id += "|" + Num_(o.kind) + "," + Num_(o.colony) + "," + Num_(o.product) + "," + Num_(o.leader) + "," + Num_(o.target);
            }
            if (!orders.empty()) return id;
            for (const auto& [name, value] : text.args) {
                if (value.find_first_of("0123456789") == std::string::npos) id += "|" + value;
            }
            return id;
        }

        const char* Topic_(const mentat::s_recommendation& line) {
            for (const mentat::s_order& order : line.orders) {
                switch (order.kind) {
                    case mentat::ORDER_BUY: return "buy";
                    case mentat::ORDER_FARMERS:
                    case mentat::ORDER_WORKERS:
                    case mentat::ORDER_JOBS: return "people";
                    case mentat::ORDER_TAX: return "tax";
                    case mentat::ORDER_FLEET:
                    case mentat::ORDER_GARRISON: return "fleet";
                    default: break;
                }
            }
            switch (line.area) {
                case mentat::AREA_THREATS: return "threat";
                case mentat::AREA_BUILD: return "build";
                case mentat::AREA_SHIPS: return line.text.key.find("design") != std::string::npos ? "designs" : line.orders.empty() ? "fleet" : "build";
                case mentat::AREA_RESEARCH: return "science";
                case mentat::AREA_SPIES: return "spies";
                case mentat::AREA_LEADERS: return "leaders";
                default: return "diplomacy";
            }
        }

        std::string Head_Turn_(int16_t player) {
            const s_player& me = MOX::player[player];
            // Counted from the colonies: the empire's own totals lack one that was taken since they were made.
            int32_t colonies = 0, outposts = 0, people = 0, industry = 0, warships = 0;
            for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                const s_colony& colony = MOX::colony[i];
                if (colony.owner != player) continue;
                ++(colony.outpost_flag != 0 ? outposts : colonies);
                if (colony.outpost_flag != 0) continue;
                people += colony.n_pops;
                industry += colony.production[ECON_INDUSTRY] - colony.maintenance[ECON_INDUSTRY];
            }
            for (int32_t i = 0; i < MOX::NUM_SHIPS; ++i) {
                const s_ship_data& ship = MOX::ship[i];
                if (ship.owner == player && ship.d.ship_type == SHIP_TYPE_COMBAT && ship.status <= 2) ++warships;
            }
            return Say_("journal.turn", {{"turn", Num_(MOX::stardate - FIRST_DATE)}, {"date", Date_(MOX::stardate)}, {"colonies", Num_(colonies)},
                {"outposts", Num_(outposts)}, {"population", Num_(people)}, {"industry", Num_(industry)}, {"research", Num_(me.research_produced)},
                {"treasury", Num_(me.bc)}, {"income", Signed_(me.surplus_bc)}, {"tax", me.tax_rate > 0 ? Bytes_("journal.turn_tax", {{"rate", Num_(me.tax_rate)}}) : ""}, {"food", Signed_(me.surplus_food)}, {"warships", Num_(warships)},
                {"used", Num_(me.command_points_used)}, {"command", Num_(me.command_points)}});
        }

        // What happened since the player's last turn, as far as the player may know it.
        std::string Happened_(int16_t player, s_seat* seat, const s_plain_names& plain) {
            std::string text;
            const std::string game = Who_("game");
            for (const s_battle& battle : battles) {
                if (battle.stardate < MOX::stardate - 1 || (battle.side[0] != player && battle.side[1] != player)) continue;
                const std::string id = "battle|" + Num_(battle.stardate) + "|" + Num_(battle.star) + "|" + Num_(battle.side[0]) + "|" + Num_(battle.side[1]) + "|" + Num_(battle.ships[0]);
                if (New_(seat, id)) text += Record_(game, "battle", Battle_(battle), Battle_Why_(battle));
            }
            for (const s_broke& what : broke) {
                if (what.stardate < MOX::stardate - 1 || what.player != player || !New_(seat, "broke|" + Num_(what.stardate))) continue;
                text += Record_(game, "tax", Say_("journal.broke", {{"ships", Num_(what.ships)}, {"ship_cost", Num_(what.ship_cost)}, {"buildings", Num_(what.buildings)},
                    {"build_cost", Num_(what.build_cost)}}));
            }
            std::array<news::s_item, news::NEWS_ITEMS> items;
            const int32_t count = news::Recent_For(player, items.data(), static_cast<int32_t>(items.size()));
            for (int32_t i = 0; i < count; ++i) {
                const news::s_item& item = items[i];
                if (item.stardate < MOX::stardate - 1) continue;
                chronicle::s_entry entry;
                if (!chronicle::Of_News(player, item, &entry)) continue;
                const std::string line = chronicle::Utf8(entry);
                if (New_(seat, "news|" + line)) text += Record_(game, "news", line);
            }
            for (int32_t i = 0; i < chronicle::Count(); ++i) {
                const chronicle::s_entry* const entry = chronicle::Nth(i);
                if (entry == nullptr || entry->player != player || entry->stardate < MOX::stardate - 1 || entry->key.starts_with("chronicle.news.")) continue;
                const std::string line = text_language::To_Utf8(plain.Clean(chronicle::Game(*entry)));
                if (New_(seat, "news|" + line)) text += Record_(game, "news", line);
            }
            return text;
        }

        // A reason without the sentences that stand in the turn already: what holds for the whole empire is said of each of its colonies.
        std::string Fresh_(std::set<std::string>* said, const std::string& why) {
            std::string out;
            for (size_t at = 0; at < why.size();) {
                size_t end = why.find(". ", at);
                end = end == std::string::npos ? why.size() : end + 1;
                const std::string sentence = why.substr(at, end - at);
                if (said->insert(sentence).second) out += (out.empty() ? "" : " ") + sentence;
                at = end;
                while (at < why.size() && why[at] == ' ') ++at;
            }
            return out;
        }

        // The engine's turn in the player's place, in the mentat's words.
        std::string Engine_(int16_t player, s_seat* seat) {
            std::string text;
            const std::string engine = Who_("engine");
            seat->orders.clear();
            std::set<std::string> said;
            const mentat::s_read_only_scope read_only;
            for (const mentat::s_alert& alert : mentat::Find_Alerts(player, mentat::DETAIL_DETAILED)) {
                if (New_(seat, "alert|" + Num_(alert.kind) + "|" + Id_(alert.text, {}))) {
                    text += Record_(engine, "threat", mentat::Utf8(alert.text), alert.why.key.empty() ? "" : Fresh_(&said, mentat::Utf8(alert.why)));
                }
            }
            mentat::s_advice_input in;
            if (!mentat::Advice_Input(player, &in)) {
                seat->turn = {};
                return text;
            }
            mentat::s_recommendations lines;
            mentat::Every_Recommendation(player, in, &lines);
            for (const mentat::s_recommendation& line : lines.lines) {
                seat->orders.insert(seat->orders.end(), line.orders.begin(), line.orders.end());
                if (!New_(seat, Id_(line.text, line.orders))) continue;
                text += Record_(engine, Topic_(line), mentat::Utf8(line.text), line.why.key.empty() ? "" : Fresh_(&said, mentat::Utf8(line.why)));
            }
            // A rate that stays is no advice; the journal tells it.
            const tax_worth::s_choice& tax = in.turn.tax;
            const int32_t rate = MOX::player[player].tax_rate;
            if (tax.made && rate > 0 && tax.rate == rate && New_(seat, "tax_stays|" + Num_(rate))) {
                text += Record_(engine, "tax", Say_("journal.tax_stays", {{"rate", Num_(rate)}}),
                    Say_("journal.tax_stays_why", {{"without", Num_(tax.without)}, {"left", Num_(tax.left)}}));
            }
            seat->turn = std::move(in.turn);
            return text;
        }

        // ---- what the player did, and where the engine would have done otherwise ----

        struct s_hands {
            std::array<int32_t, 3> of = {};  // farmers, workers, scientists
            bool operator==(const s_hands&) const = default;
        };
        s_hands Hands_(const s_colony& colony) {
            s_hands hands;
            for (int32_t i = 0; i < colony.n_pops; ++i) {
                const uint32_t pop = colony.pop[i];
                if (POP::Is_Farmer(pop)) ++hands.of[0];
                else if (POP::Is_Worker(pop)) ++hands.of[1];
                else if (POP::Is_Scientist(pop)) ++hands.of[2];
            }
            return hands;
        }
        std::string Hands_Text_(const s_hands& hands) {
            return Bytes_("journal.hands", {{"farmers", Num_(hands.of[0])}, {"workers", Num_(hands.of[1])}, {"scientists", Num_(hands.of[2])}});
        }

        // The same in the same order, behind the words of the first.
        std::string Hands_Short_(const s_hands& hands) { return Num_(hands.of[0]) + "/" + Num_(hands.of[1]) + "/" + Num_(hands.of[2]); }

        // The star a ship is at or flies to; `orbits`: it stays.
        int32_t Star_Of_(const s_ship_data& ship, bool* orbits) {
            const auto location = legacy_world::Read_Ship_Location(&ship);
            *orbits = location && location->kind == game::e_ship_location::at_star;
            return location ? static_cast<int32_t>(legacy_world::Slot(location->star_id)) : -1;
        }

        struct s_writer {
            int16_t player;
            s_seat* seat;
            std::string text;
            std::string you = Who_("you");
            std::string otherwise = Who_("otherwise");

            // The engine proposed an order of these kinds this turn, by what the player had done until then.
            template <typename F>
            bool Proposed(std::initializer_list<int32_t> kinds, F&& fits) const {
                return std::any_of(shown.begin(), shown.end(), [&](const s_shown& o) {
                    return o.player == player && std::find(kinds.begin(), kinds.end(), o.kind) != kinds.end() && fits(o);
                });
            }
            void Did(const char* topic, const std::string& what, const std::string& why = {}) {
                text += Record_(you, topic, what, why);
            }
            // `id`: what it is about, without figures.
            void Differs(const char* topic, const std::string& id, const std::string& what) {
                if (!New_(seat, "otherwise|" + std::string(topic) + "|" + id)) return;
                ++seat->differs[topic];
                text += Record_(otherwise, topic, what);
            }
        };

        void Colonies_(s_writer* out) {
            const s_seat& was = *out->seat;
            const int16_t player = out->player;
            for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                const s_colony& colony = MOX::colony[i];
                if (colony.owner != player || colony.outpost_flag != 0) continue;
                const bool known = static_cast<size_t>(i) < was.colonies.size() && was.colonies[i].owner == player && was.colonies[i].planet == colony.planet;
                if (!known) continue;
                const s_colony& before = was.colonies[i];
                const std::string planet = Planet_(i);
                const int16_t head = colony.producing[0];
                const bool changed = head != before.producing[0];
                if (changed) {
                    out->Did("build", Say_("journal.you.build", {{"planet", planet}, {"item", Product_(player, head)}, {"before", Product_(player, before.producing[0])}}));
                }
                const auto plan = std::find_if(was.turn.queues.begin(), was.turn.queues.end(), [i](const mentat::s_queue_plan& p) { return p.colony == i; });
                if (was.turn.valid) {
                    const int16_t wanted = plan == was.turn.queues.end() ? before.producing[0] : plan->product;
                    const bool proposed = changed && out->Proposed({mentat::ORDER_BUILD, mentat::ORDER_BUILD_FIRST, mentat::ORDER_BUILD_INSTEAD, mentat::ORDER_BUILD_AFTER, mentat::ORDER_REFIT},
                                                         [&](const s_shown& o) { return o.colony == i && (Form_(player, o.product) == Form_(player, head) || o.kind == mentat::ORDER_REFIT); });
                    if (wanted != COLONY_PRODUCTION_NONE && Form_(player, head) != Form_(player, wanted) && !proposed && (changed || plan != was.turn.queues.end())) {
                        out->Differs("build", Num_(i) + "|" + Num_(wanted) + "|" + Num_(head),
                            Say_(plan == was.turn.queues.end() ? "journal.otherwise.build_keep" : "journal.otherwise.build",
                                {{"planet", planet}, {"item", Product_(player, wanted)}, {"now", Product_(player, head)}}));
                    }
                }
                const bool bought = before.bought_outright == 0 && colony.bought_outright != 0;
                if (bought) out->Did("buy", Say_("journal.you.buy", {{"planet", planet}, {"item", Product_(player, head)}}));
                if (was.turn.valid) {
                    const auto purchase = std::find_if(was.turn.purchases.begin(), was.turn.purchases.end(), [i](const mentat::s_purchase_plan& p) { return p.colony == i; });
                    if (purchase != was.turn.purchases.end() && !bought) {
                        out->Differs("buy", Num_(i), Say_("journal.otherwise.buy", {{"planet", planet}, {"price", Num_(purchase->price)}}));
                    } else if (purchase == was.turn.purchases.end() && bought && !out->Proposed({mentat::ORDER_BUY}, [&](const s_shown& o) { return o.colony == i; })) {
                        out->Differs("buy", Num_(i), Say_("journal.otherwise.buy_not", {{"planet", planet}}));
                    }
                }
                const s_hands now = Hands_(colony), had = Hands_(before);
                if (now != had) out->Did("people", Say_("journal.you.people", {{"planet", planet}, {"now", Hands_Text_(now)}, {"before", Hands_Short_(had)}}));
                if (was.turn.valid) {
                    const auto jobs = std::find_if(was.turn.jobs.begin(), was.turn.jobs.end(), [i](const mentat::s_job_plan& p) { return p.colony == i; });
                    s_hands wanted = had;
                    if (jobs != was.turn.jobs.end()) wanted.of = {jobs->wanted[0], jobs->wanted[1], jobs->wanted[2]};
                    // Some of the advice followed, or followed as it stood later in the turn: the engine's own way of sharing the hands.
                    const bool proposed = now != had && out->Proposed({mentat::ORDER_JOBS, mentat::ORDER_FARMERS, mentat::ORDER_WORKERS}, [&](const s_shown& o) { return o.colony == i; });
                    if (now != wanted && !proposed) {
                        out->Differs("people", Num_(i), Say_("journal.otherwise.people", {{"planet", planet}, {"wanted", Hands_Text_(wanted)}, {"now", Hands_Short_(now)}}));
                    }
                }
            }
        }

        void Science_(s_writer* out) {
            const s_seat& was = *out->seat;
            const s_player& me = MOX::player[out->player];
            const auto name = [](int32_t field, int32_t application) {
                return application > 0 ? Bytes_("journal.science", {{"field", Tech_Field_(field)}, {"tech", Tech_(application)}}) : Tech_Field_(field);
            };
            const bool changed = me.current_research_field != was.me.current_research_field || me.current_research_application != was.me.current_research_application;
            if (changed) {
                out->Did("science", Say_("journal.you.science", {{"field", name(me.current_research_field, me.current_research_application)},
                    {"before", name(was.me.current_research_field, was.me.current_research_application)}}));
            }
            if (!was.turn.valid) return;
            // The engine's choice when it has one to make, else the field in hand.
            const auto choice = std::find_if(was.orders.begin(), was.orders.end(), [](const mentat::s_order& o) { return o.kind == mentat::ORDER_RESEARCH; });
            const int32_t field = choice == was.orders.end() ? was.me.current_research_field : choice->target;
            const int32_t application = choice == was.orders.end() ? was.me.current_research_application : choice->product;
            if (field <= 0) return;
            if (me.current_research_field == field && (application <= 0 || me.current_research_application <= 0 || me.current_research_application == application)) return;
            if (choice == was.orders.end() && !changed) return;
            if (changed && out->Proposed({mentat::ORDER_RESEARCH}, [&](const s_shown& o) { return o.target == me.current_research_field; })) return;
            out->Differs("science", Num_(field) + "|" + Num_(application) + "|" + Num_(me.current_research_field) + "|" + Num_(me.current_research_application),
                Say_("journal.otherwise.science", {{"field", name(field, application)}, {"now", name(me.current_research_field, me.current_research_application)}}));
        }

        const char* Ship_Key_(int32_t type) {
            return type == SHIP_TYPE_COMBAT ? "journal.ships.war" : type == SHIP_TYPE_COLONY ? "journal.ships.colony"
                : type == SHIP_TYPE_OUTPOST ? "journal.ships.outpost" : type == SHIP_TYPE_TRANSPORT ? "journal.ships.transport" : "journal.ships.other";
        }

        void Fleet_(s_writer* out) {
            const s_seat& was = *out->seat;
            // The orders the player gave: ships of one kind from one star to another.
            std::map<std::tuple<int32_t, int32_t, int32_t>, int32_t> sent;
            std::set<int32_t> planned;
            const auto now_at = [&](int32_t ship, bool* orbits) {
                *orbits = false;
                if (ship < 0 || ship >= MOX::NUM_SHIPS || static_cast<size_t>(ship) >= was.ships.size()) return -1;
                if (MOX::ship[ship].owner != out->player || MOX::ship[ship].status > 2) return -1;
                return Star_Of_(MOX::ship[ship], orbits);
            };
            std::map<int32_t, std::pair<int32_t, int32_t>> moved;  // a ship: from, to
            for (int32_t i = 0; i < static_cast<int32_t>(was.ships.size()); ++i) {
                const s_ship_data& before = was.ships[i];
                if (before.owner != out->player || before.status > 2) continue;
                bool orbited = false, orbits = false;
                const int32_t from = Star_Of_(before, &orbited);
                const int32_t to = now_at(i, &orbits);
                if (!orbited || to < 0 || (orbits && to == from) || to == from) continue;
                moved[i] = {from, to};
                ++sent[{from, to, before.d.ship_type}];
            }
            for (const auto& [errand, count] : sent) {
                const auto [from, to, type] = errand;
                out->Did("fleet", Say_("journal.you.fleet", {{"ships", Bytes_(Ship_Key_(type), {{"count", Num_(count)}})}, {"from", mentat::Star_Name(from)}, {"to", mentat::Star_Name(to)}}));
            }
            if (!was.turn.valid) return;
            const auto compare = [&](const std::vector<mentat::s_fleet_plan>& plans) {
                for (const mentat::s_fleet_plan& plan : plans) {
                    if (plan.to < 0 || plan.to == plan.from || plan.ships.empty()) continue;
                    int32_t follow = 0;
                    for (const int16_t ship : plan.ships) {
                        planned.insert(ship);
                        const auto m = moved.find(ship);
                        if (m != moved.end() && m->second.second == plan.to) ++follow;
                    }
                    if (follow > 0) continue;
                    const int32_t type = plan.ships[0] >= 0 && static_cast<size_t>(plan.ships[0]) < was.ships.size() ? was.ships[plan.ships[0]].d.ship_type : SHIP_TYPE_COMBAT;
                    out->Differs("fleet", Num_(plan.from) + "|" + Num_(plan.to) + "|" + Num_(plan.mission),
                        Say_("journal.otherwise.fleet", {{"ships", Bytes_(Ship_Key_(type), {{"count", Num_(static_cast<int64_t>(plan.ships.size()))}})},
                            {"from", mentat::Star_Name(plan.from)}, {"to", mentat::Star_Name(plan.to)}, {"errand", Bytes_("journal.errand." + Num_(plan.mission))}}));
                }
            };
            compare(was.turn.fleets);
            compare(was.turn.scouts);
            for (const mentat::s_settler_plan& plan : was.turn.settlers) {
                planned.insert(plan.ship);
                if (plan.star < 0 || plan.star == plan.from) continue;
                const auto m = moved.find(plan.ship);
                if (m != moved.end() && m->second.second == plan.star) continue;
                out->Differs("fleet", "settle|" + Num_(plan.from) + "|" + Num_(plan.star),
                    Say_("journal.otherwise.settle", {{"ships", Bytes_(plan.outpost ? "journal.ships.outpost" : "journal.ships.colony", {{"count", "1"}})},
                        {"from", mentat::Star_Name(plan.from)}, {"planet", mentat::Planet_Name(plan.planet)}}));
            }
            std::map<std::tuple<int32_t, int32_t, int32_t>, int32_t> alone;
            for (const auto& [ship, way] : moved) {
                if (planned.contains(ship)) continue;
                if (out->Proposed({mentat::ORDER_FLEET}, [&, to = way.second, s = ship](const s_shown& o) { return o.product == s && o.target == to; })) continue;
                ++alone[{way.first, way.second, was.ships[ship].d.ship_type}];
            }
            for (const auto& [errand, count] : alone) {
                const auto [from, to, type] = errand;
                out->Differs("fleet", "stay|" + Num_(from) + "|" + Num_(to) + "|" + Num_(type),
                    Say_("journal.otherwise.fleet_stay", {{"ships", Bytes_(Ship_Key_(type), {{"count", Num_(count)}})}, {"from", mentat::Star_Name(from)}}));
            }
        }

        void Spies_(s_writer* out) {
            const s_seat& was = *out->seat;
            const s_player& me = MOX::player[out->player];
            const auto words = [&](int32_t target, uint8_t spies) {
                if (target == out->player) return Bytes_("journal.spies_home", {{"count", Num_(spies & 0x3F)}});
                return Bytes_("journal.spies", {{"count", Num_(spies & 0x3F)}, {"mission", Mission_(spies >> 6)}});
            };
            const auto place = [&](int32_t target) { return target == out->player ? Bytes_("journal.home") : Race_(target); };
            for (int16_t t = 0; t < Players_(); ++t) {
                if (me.spies[t] == was.me.spies[t]) continue;
                out->Did("spies", Say_("journal.you.spies", {{"place", place(t)}, {"now", words(t, me.spies[t])}, {"before", words(t, was.me.spies[t])}}));
            }
            for (const mentat::s_spy_plan& plan : was.turn.spies) {
                if (plan.target < 0 || plan.target >= Players_()) continue;
                const int32_t count = me.spies[plan.target] & 0x3F, mission = me.spies[plan.target] >> 6;
                if (count == plan.wanted && (count == 0 || plan.target == out->player || mission == plan.mission)) continue;
                const uint8_t wanted = static_cast<uint8_t>((plan.wanted & 0x3F) | (plan.mission << 6));
                out->Differs("spies", Num_(plan.target), Say_("journal.otherwise.spies", {{"place", place(plan.target)}, {"wanted", words(plan.target, wanted)}, {"now", words(plan.target, me.spies[plan.target])}}));
            }
        }

        // In the player's service, not one who only waits for hire (officer.cpp Set_Officer_To_Player).
        bool Serves_(const s_leader_data& leader, int32_t player) {
            constexpr int8_t WAITS = 4;
            return leader.player_index == player && leader.status >= 0 && leader.status != WAITS;
        }

        void Leaders_(s_writer* out) {
            const s_seat& was = *out->seat;
            for (size_t i = 0; i < was.leaders.size(); ++i) {
                const s_leader_data& now = MOX::leaders[i];
                const s_leader_data& before = was.leaders[i];
                const std::string name = chronicle::Leader(static_cast<int32_t>(i));
                const bool mine = Serves_(now, out->player), was_mine = Serves_(before, out->player);
                if (mine && !was_mine) out->Did("leaders", Say_("journal.you.hire", {{"leader", name}}));
                if (!mine && was_mine) out->Did("leaders", Say_("journal.you.dismiss", {{"leader", name}}));
                if (!mine || (now.location == before.location && now.status == before.status) || now.location < 0) continue;
                if (now.type == LEADER_TYPE_SHIP) {
                    if (now.location < MOX::NUM_SHIPS && MOX::ship[now.location].officer_index == static_cast<int16_t>(i)) {
                        out->Did("leaders", Say_("journal.you.captain", {{"leader", name}}));
                    }
                } else if (now.location < MOX::NUM_STARS) {
                    out->Did("leaders", Say_("journal.you.govern", {{"leader", name}, {"star", mentat::Star_Name(now.location)}}));
                }
            }
            if (was.me.officer_for_hire >= 0 && was.me.officer_for_hire < MAX_LEADERS && MOX::player[out->player].officer_for_hire < 0 &&
                !Serves_(MOX::leaders[was.me.officer_for_hire], out->player)) {
                out->Did("leaders", Say_("journal.you.refuse", {{"leader", chronicle::Leader(was.me.officer_for_hire)}}));
            }
            for (const mentat::s_order& order : was.orders) {
                if (order.leader < 0 || order.leader >= MAX_LEADERS) continue;
                const s_leader_data& leader = MOX::leaders[order.leader];
                const bool mine = Serves_(leader, out->player);
                const char* key = nullptr;
                if (order.kind == mentat::ORDER_HIRE && !mine) key = "journal.otherwise.hire";
                if (order.kind == mentat::ORDER_REJECT && mine) key = "journal.otherwise.refuse";
                if (order.kind == mentat::ORDER_GOVERN && leader.location != order.target) key = "journal.otherwise.govern";
                if (order.kind == mentat::ORDER_CAPTAIN && order.target >= 0 && order.target < MOX::NUM_SHIPS && MOX::ship[order.target].officer_index != order.leader) {
                    key = "journal.otherwise.captain";
                }
                if (key == nullptr) continue;
                t_args args = {{"leader", chronicle::Leader(order.leader)}};
                if (order.kind == mentat::ORDER_GOVERN) args.emplace_back("star", mentat::Star_Name(order.target));
                out->Differs("leaders", Num_(order.kind) + "|" + Num_(order.leader) + "|" + Num_(order.target), Say_(key, args));
            }
        }

        // An act by its name in the game's texts: "Secret clause against X", "sabotage of the shipyards".
        std::string Act_(const std::string& key, int32_t third) {
            return Bytes_(key, {{"third", third >= 0 ? Race_(third) : "?"}, {"name", third >= 0 ? Race_(third) : "?"}});
        }

        void Diplomacy_(s_writer* out) {
            const s_seat& was = *out->seat;
            const s_player& me = MOX::player[out->player];
            for (const s_act& act : acts) {
                if (act.player != out->player) continue;
                const char* const topic = act.key.starts_with("actions.spy") || act.key.starts_with("actions.secrets") ? "spies" : "diplomacy";
                out->Did(topic, Say_(act.target >= 0 && act.target != out->player ? "journal.you.act" : "journal.you.act_alone",
                                    {{"act", Act_(act.key, act.third)}, {"name", act.target >= 0 ? Race_(act.target) : "?"}}),
                    act.answer.empty() ? "" : Say_(act.answer));
            }
            for (int16_t t = 0; t < Players_(); ++t) {
                if (t == out->player || MOX::player[t].eliminated != 0) continue;
                const auto line = [&](const std::string& now, const std::string& before) {
                    out->Did("diplomacy", Say_("journal.you.treaty", {{"name", Race_(t)}, {"now", now}, {"before", before}}));
                };
                if (me.treaty[t] != was.me.treaty[t]) line(Treaty_(me.treaty[t]), Treaty_(was.me.treaty[t]));
                const auto kind = [](const char* what, bool on) { return Bytes_(std::string("journal.treaty.") + what + (on ? "" : "_none")); };
                if (me.trade_treaty[t] != was.me.trade_treaty[t]) line(kind("trade", me.trade_treaty[t] != 0), kind("trade", was.me.trade_treaty[t] != 0));
                if (me.research_treaty[t] != was.me.research_treaty[t]) line(kind("research", me.research_treaty[t] != 0), kind("research", was.me.research_treaty[t] != 0));
                if (me.tribute_treaty[t] != was.me.tribute_treaty[t]) line(kind("tribute", me.tribute_treaty[t] != 0), kind("tribute", was.me.tribute_treaty[t] != 0));
            }
            if (!was.turn.valid) return;
            const mentat::s_diplomacy_plan& plan = was.turn.diplomacy;
            const auto want = [&](const std::string& key, int32_t target, int32_t third = -1) {
                if (!Alive_(target)) return;
                if (std::any_of(acts.begin(), acts.end(), [&](const s_act& a) { return a.player == out->player && a.key == key && a.target == target; })) return;
                out->Differs(key.starts_with("actions.spy") ? "spies" : "diplomacy", key + "|" + Num_(target) + "|" + Num_(third),
                    Say_("journal.otherwise.act", {{"act", Act_(key, third)}, {"name", Race_(target)}}));
            };
            const auto dip = [](orders::e_dip_act act) { return std::string("actions.diplomacy.") + orders::DIP_NAMES[act] + ".name"; };
            if (plan.rival >= 0) want(dip(orders::DIP_RIVAL), plan.rival);
            if (plan.embargo >= 0) want(dip(orders::DIP_EMBARGO), plan.embargo);
            for (int16_t t = 0; t < Players_(); ++t) {
                const mentat::s_neighbour_plan& with = plan.with[t];
                if (with.offer == mentat::OFFER_PACT) want("journal.act.pact", t);
                if (with.offer == mentat::OFFER_ALLIANCE) want("journal.act.alliance", t);
                if (with.offer == mentat::OFFER_TRADE) want("journal.act.trade", t);
                if (with.offer == mentat::OFFER_RESEARCH) want("journal.act.research", t);
                if (with.peace && me.treaty[t] >= 4) want("journal.act.peace", t);
                if (with.embargo_join) want(dip(orders::DIP_EMBARGO_JOIN), t);
                if (with.defence >= 0) want(dip(orders::DIP_PACT), t, with.defence);
                if (with.guarantee >= 0) want(dip(orders::DIP_GUARANTEE), t, with.guarantee);
                if (with.culprit >= 0 && with.proof != 0) want(dip(orders::DIP_PROOF), t, with.culprit);
                if (with.operation >= 0 && with.operation < spy_ops::OP_COUNT) want(std::string("actions.spy.op.") + orders::OP_NAMES[with.operation] + ".name", t, with.scapegoat);
                const bool war = me.treaty[t] >= 4 && was.me.treaty[t] < 4;
                const bool would = plan.foe == t && !plan.foe_waits;
                if (would && me.treaty[t] < 4) out->Differs("diplomacy", "war|" + Num_(t), Say_("journal.otherwise.war", {{"name", Race_(t)}}));
                if (war && !would) out->Differs("diplomacy", "war_not|" + Num_(t), Say_("journal.otherwise.war_not", {{"name", Race_(t)}}));
            }
        }

        void Rest_(s_writer* out, const s_plain_names& plain) {
            const s_seat& was = *out->seat;
            const s_player& me = MOX::player[out->player];
            if (me.tax_rate != was.me.tax_rate) out->Did("tax", Say_("journal.you.tax", {{"now", Num_(me.tax_rate)}, {"before", Num_(was.me.tax_rate)}}));
            if (was.turn.tax.made && was.turn.tax.rate != me.tax_rate) {
                out->Differs("tax", "tax", Say_("journal.otherwise.tax", {{"wanted", Num_(was.turn.tax.rate)}, {"now", Num_(me.tax_rate)}}));
            }
            for (size_t slot = 0; slot < std::size(me.ship_designs); ++slot) {
                s_ship_design now = me.ship_designs[slot], before = was.me.ship_designs[slot];
                std::memset(now.name, 0, sizeof(now.name));
                std::memset(before.name, 0, sizeof(before.name));
                if (std::memcmp(now.ship_weapon, before.ship_weapon, sizeof(now.ship_weapon)) == 0 && now.size == before.size && now.armor_type == before.armor_type &&
                    now.shield_type == before.shield_type && now.computer_type == before.computer_type &&
                    std::memcmp(now.special_device_flags, before.special_device_flags, sizeof(now.special_device_flags)) == 0) {
                    continue;
                }
                std::string arms;
                for (const s_ship_weapons& weapon : now.ship_weapon) {
                    if (weapon.type > 0 && weapon.type < WEAPON_COUNT && weapon.count > 0) {
                        arms += (arms.empty() ? "" : ", ") + Num_(weapon.count) + " x " + Field_(TECHDATA::weapons[weapon.type].name);
                    }
                }
                out->Did("designs", Say_("journal.you.design", {{"number", Num_(static_cast<int64_t>(slot) + 1)}, {"cost", Num_(now.cost)}, {"arms", arms.empty() ? Bytes_("journal.nothing") : arms}}));
            }
            for (const s_answer& answer : answers) {
                if (answer.player != out->player) continue;
                std::string body = text_language::To_Utf8(plain.Clean(answer.body));
                if (body.size() > MAX_BODY) {
                    size_t end = MAX_BODY;
                    while (end > 0 && (static_cast<unsigned char>(body[end]) & 0xC0) == 0x80) --end;
                    body = body.substr(0, end) + "...";
                }
                out->Did("choice", text_language::To_Utf8(plain.Clean(answer.title)) + ": " + text_language::To_Utf8(plain.Clean(answer.option)), body);
            }
        }

        // ---- the head: what the file is, how to read it, what is not in it ----

        std::string Head_(int16_t player, e_kind kind) {
            const s_plain_names plain;
            std::string text;
            const auto line = [&](const std::string& words) { text += "# " + Cell_(words) + "\n"; };
            line(Say_(kind == YOURS ? "journal.head.you" : "journal.head.rivals", {{"version", orion2re::ENGINE_VERSION}}));
            text += MAP_MARK + Hex_(g_map) + "\n";
            line(Say_("journal.head.game", {{"race", Race_(player)}, {"difficulty", Num_(MOX::settings.game_difficulty + 1)}, {"empires", Num_(Players_())}, {"stars", Num_(MOX::NUM_STARS)}}));
            if (kind == RIVALS) {
                std::string empires;
                for (int16_t p = 0; p < Players_(); ++p) empires += (p == 0 ? "" : ", ") + Num_(p) + " " + Race_(p);
                line(Say_("journal.head.empires", {{"list", empires}}));
            }
            line(Say_("journal.head.columns"));
            line(Say_(kind == YOURS ? "journal.head.who" : "journal.head.who_rivals"));
            line(Say_("journal.head.repeats", {{"turns", Num_(KEEP)}}));
            line(Say_("journal.head.private"));
            line(Say_("journal.head.local"));
            std::string mechanics;
            for (const mentat::s_help_group& group : mentat::Enabled_Mechanics()) {
                for (const std::string& mechanic : group.mechanics) mechanics += (mechanics.empty() ? "" : "; ") + std::string(texts::Get_Utf8(("mechanics." + mechanic + ".title").c_str()));
            }
            line(Say_("journal.head.mechanics") + " " + (mechanics.empty() ? "-" : mechanics));
            return text;
        }

        // Whether anything is written now; another game than the one before starts its own files.
        bool Ready_() {
            if (mode == OFF || g_off || Network_() || MOX::player == nullptr || MOX::star == nullptr || MOX::NUM_PLAYERS <= 0 || MOX::NUM_STARS <= 0) return false;
            const uint32_t code = Map_Code_();
            if (code != g_map) {
                g_map = code;
                g_files.clear();
                g_seats.clear();
                g_rivals_said.clear();
            }
            if (mode == ALL) Listen_();
            return true;
        }
    } // namespace

    void Turn_Starts(int16_t player, bool seat) {
        if (mode == OFF || !Ready_() || !(seat ? Alive_(player) : Human_(player))) return;
        s_seat& s = g_seats[player];
        if (s.opened == MOX::stardate && s.loads == loads) return;
        g_seat_player = seat ? player : -1;
        std::string text;
        {
            const s_plain_names plain;
            if (s.loads != loads) s.said.clear();  // the reader sees the state of the turn gone back to
            text = Turn_Line_(player, YOURS, MOX::stardate, Head_Turn_(player));
            if (g_off) return;
            text += Happened_(player, &s, plain);
            text += Engine_(player, &s);
        }
        Write_(player, YOURS, text);
        Flush_Rivals_();
        std::erase_if(battles, [](const s_battle& battle) { return battle.stardate < MOX::stardate - 1; });
        std::erase_if(broke, [](const s_broke& what) { return what.stardate < MOX::stardate - 1; });
        std::erase_if(acts, [player](const s_act& act) { return act.player == player; });
        std::erase_if(answers, [player](const s_answer& answer) { return answer.player == player; });
        std::erase_if(shown, [player](const s_shown& order) { return order.player == player; });
        s.opened = MOX::stardate;
        s.loads = loads;
        s.colonies.assign(MOX::colony, MOX::colony + std::max<int32_t>(0, MOX::NUM_COLONIES));
        s.ships.assign(MOX::ship, MOX::ship + std::max<int32_t>(0, MOX::NUM_SHIPS));
        s.leaders.clear();
        if (MOX::leaders != nullptr) s.leaders.assign(MOX::leaders, MOX::leaders + MAX_LEADERS);
        s.me = MOX::player[player];
    }

    void Turn_Ends(int16_t player, bool seat) {
        if (mode == OFF || !Ready_() || !(seat ? Alive_(player) : Human_(player))) return;
        const auto found = g_seats.find(player);
        if (found == g_seats.end() || found->second.opened != MOX::stardate || found->second.loads != loads) return;
        s_writer out{player, &found->second};
        {
            const s_plain_names plain;
            Colonies_(&out);
            Science_(&out);
            Fleet_(&out);
            Spies_(&out);
            Leaders_(&out);
            Diplomacy_(&out);
            Rest_(&out, plain);
        }
        Write_(player, YOURS, out.text);
        std::erase_if(acts, [player](const s_act& act) { return act.player == player; });
        std::erase_if(answers, [player](const s_answer& answer) { return answer.player == player; });
        found->second.opened = -1;
    }

    void Turn_Ends_For_Humans() {
        if (mode == OFF || !Ready_()) return;
        for (int16_t p = 0; p < Players_(); ++p) {
            if (Human_(p)) Turn_Ends(p);
        }
    }

    void Seats_Start() {
        if (mode == OFF) return;
        for (int16_t p = 0; p < Players_(); ++p) {
            if (!Human_(p) && mentat_pilot::Follows(p)) Turn_Starts(p, true);
        }
    }

    void Seats_End() {
        if (mode == OFF) return;
        for (int16_t p = 0; p < Players_(); ++p) {
            if (!Human_(p) && mentat_pilot::Follows(p)) Turn_Ends(p, true);
        }
    }

    bool Wants_Rivals() {
        return mode == ALL && !g_off && !Network_();
    }

    void Broke(const s_broke& what) {
        if (mode == OFF) return;
        broke.push_back(what);
        if (!Wants_Rivals() || !Ready_() || Human_(what.player)) return;
        const s_plain_names plain;
        Tell_(what.player, "tax", decision_log::Print("the treasury is empty: scrapped ships %d (worth %d), buildings %d (worth %d)", (int)what.ships, (int)what.ship_cost,
            (int)what.buildings, (int)what.build_cost), "", what.stardate, true);
    }

    void Rivals(const std::vector<s_rival_line>& lines) {
        if (!Wants_Rivals() || !Ready_()) return;
        constexpr std::array<std::pair<const char*, const char*>, 9> TOPICS = {{{"queue", "build"}, {"purchase", "buy"}, {"empire", "strategy"}, {"research", "science"},
            {"taxes", "tax"}, {"spies", "spies"}, {"diplomacy", "diplomacy"}, {"fleet", "fleet"}, {"leaders", "leaders"}}};
        {
            const s_plain_names plain;
            for (const s_rival_line& line : lines) {
                const auto topic = std::find_if(TOPICS.begin(), TOPICS.end(), [&](const auto& t) { return line.topic == t.first; });
                Tell_(line.player, topic == TOPICS.end() ? "designs" : topic->second, line.text, line.why, MOX::stardate);
            }
        }
        Flush_Rivals_();
    }

    void Flush() {
        if (mode == ALL && Ready_()) Flush_Rivals_();
    }

    void Game_Ends(int16_t winner) {
        if (mode == OFF || !Ready_()) return;
        for (auto& [player, seat] : g_seats) {
            std::string text;
            {
                const s_plain_names plain;
                text = Turn_Line_(player, YOURS, MOX::stardate, Head_Turn_(player)) + Happened_(player, &seat, plain);
                text += Record_(Who_("game"), "end", winner < 0 ? Say_("journal.end.lost") : Say_(winner == player ? "journal.end.you" : "journal.end.won", {{"name", Race_(winner)}}));
                std::string differs;
                for (const auto& [topic, count] : seat.differs) differs += (differs.empty() ? "" : ", ") + Bytes_("journal.topic." + topic) + " " + Num_(count);
                text += Record_(Who_("game"), "end", Say_("journal.end.differs", {{"list", differs.empty() ? "0" : differs}}));
            }
            Write_(player, YOURS, text);
        }
        Flush_Rivals_();
        g_seats.clear();
    }

    bool Failed(int32_t stardate) {
        return g_failed >= 0 && stardate - g_failed <= 1;
    }

    void Set_Star_Names(std::vector<std::string> names) {
        g_star_names = std::set<std::string>(names.begin(), names.end());
    }

    void Clear() {
        if (g_listens) SDL_SetLogOutputFunction(g_log, g_log_data);
        g_listens = false;
        g_files.clear();
        g_seats.clear();
        g_rivals.clear();
        g_rivals_said.clear();
        g_rivals_why.clear();
        g_map = 0;
        g_failed = -1;
        g_off = false;
        g_seat_player = -1;
        battles.clear();
        broke.clear();
        acts.clear();
        answers.clear();
        shown.clear();
    }

} // namespace game_journal
