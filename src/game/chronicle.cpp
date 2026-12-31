#include "pch.h"

#include "game/chronicle.h"

#include "game/news.h"
#include "game/text_language.h"
#include "game/race_habit.h"
#include "game/race_taste.h"
#include "game/texts.h"

#include <algorithm>
#include <cstring>

// The chronicle's behaviour (chronicle.h): who keeps one, writing a line, the galaxy's news, the window at the start of the
// turn. It reads the game (names, who is human) and writes only the chronicle's lines; never game_random.
namespace chronicle {

    namespace {
        constexpr int32_t ANTARAN_OWNER = 8;  // the Antarans' ships (report.cpp, combfind.cpp)

        bool Network_Game_() {
            return MOX::game_type == 2 || MOX::game_type == 3 || NETMOX::net.is_network_active != 0;
        }

        int32_t Players_() {
            return std::clamp<int32_t>(MOX::NUM_PLAYERS, 0, MAX_PLAYERS);
        }

        // Fills `out` with the item as `viewer` reads it; false when it has no words here.
        bool News_Of_(int16_t viewer, const news::s_item& item, s_entry* out) {
            out->key.clear();
            const auto News_Line_ = [&](int16_t, bool about_you, const char* key, t_args args) {
                out->stardate = item.stardate;
                out->player = static_cast<int8_t>(viewer);
                out->group = about_you ? GROUP_YOU : GROUP_GALAXY;
                out->key = key;
                out->args = std::move(args);
            };
            const int16_t a = item.subject;
            const int16_t b = item.object;
            switch (item.kind) {
                case news::KIND_WAR:
                    if (a == viewer) {
                        News_Line_(viewer, true, "chronicle.news.war_by_you", {{"name", Empire(b)}});
                    } else {
                        const int32_t gain = item.value / race_habit::ODDS_UNIT;  // Meklar names its odds
                        const std::string motive = gain > 0 ? "odds" : race_taste::Name(static_cast<race_taste::e_foe>(item.value));
                        const std::string key = std::string("chronicle.news.war") + (b == viewer ? "_on_you" : "") + (motive.empty() ? "" : "_for");
                        t_args args = {{"name", Empire(a)}, {"other", Empire(b)}};
                        if (!motive.empty()) args.emplace_back("motive", texts::Expand(("mentat.foe." + motive).c_str(), {{"gain", Num(gain)}}, false));
                        News_Line_(viewer, b == viewer, key.c_str(), std::move(args));
                    }
                    break;
                case news::KIND_PEACE:
                case news::KIND_ALLIANCE: {
                    const bool peace = item.kind == news::KIND_PEACE;
                    if (peace && item.value > 0) {  // the mediator tells the two sides itself (overtures.cpp)
                        if (a != viewer && b != viewer) {
                            News_Line_(viewer, false, "chronicle.news.peace_by", {{"name", Empire(a)}, {"other", Empire(b)}, {"broker", Empire(item.value - 1)}});
                        }
                    } else if (a == viewer || b == viewer) {
                        News_Line_(viewer, true, peace ? "chronicle.news.peace_you" : "chronicle.news.alliance_you",
                            {{"name", Empire(a == viewer ? b : a)}});
                    } else {
                        News_Line_(viewer, false, peace ? "chronicle.news.peace" : "chronicle.news.alliance",
                            {{"name", Empire(a)}, {"other", Empire(b)}});
                    }
                    break;
                }
                case news::KIND_COLONY_TAKEN:
                    if (a == viewer) {
                        News_Line_(viewer, true, "chronicle.news.colony_taken_by_you", {{"name", Empire(b)}, {"star", Colony(item.value)}});
                    } else if (b == viewer) {
                        News_Line_(viewer, true, "chronicle.news.colony_taken_from_you", {{"name", Empire(a)}, {"star", Colony(item.value)}});
                    } else {
                        News_Line_(viewer, false, "chronicle.news.colony_taken",
                            {{"name", Empire(a)}, {"other", Empire(b)}, {"star", Colony(item.value)}});
                    }
                    break;
                case news::KIND_ELIMINATED:
                    if (a != viewer) News_Line_(viewer, false, "chronicle.news.eliminated", {{"name", Empire(a)}});
                    break;
                case news::KIND_COUNCIL:
                    if (a < 0) {
                        News_Line_(viewer, false, "chronicle.news.council_none", {});
                    } else if (a == viewer) {
                        News_Line_(viewer, true, "chronicle.news.council_you", {});
                    } else {
                        News_Line_(viewer, false, "chronicle.news.council", {{"name", Empire(a)}});
                    }
                    break;
                case news::KIND_RATINGS:
                    News_Line_(viewer, false, "chronicle.news.ratings",
                        {{"population", Empire(a)}, {"fleet", Empire(b)}, {"technology", Empire(item.value)}});
                    break;
                case news::KIND_FLEETS_GATHER:
                    News_Line_(viewer, false, "chronicle.news.fleets_gather", {{"name", Empire(a)}, {"star", Star(item.value)}});
                    break;
                case news::KIND_EYES_ON:
                    if (b == viewer) {
                        News_Line_(viewer, true, "chronicle.news.eyes_on_you", {{"name", Empire(a)}});
                    } else {
                        News_Line_(viewer, false, "chronicle.news.eyes_on", {{"name", Empire(a)}, {"other", Empire(b)}});
                    }
                    break;
                case news::KIND_WORMHOLE:
                    News_Line_(viewer, false, "chronicle.news.wormhole", {{"name", Empire(a)}, {"star", Star(item.value)}});
                    break;
                default:
                    // Founded colonies are many and dull; new events and crises are written by their modules.
                    break;
            }
            return !out->key.empty();
        }
    } // namespace

    bool Keeps(int16_t player) {
        if (!enabled || MOX::player == nullptr || player < 0 || player >= Players_()) return false;
        const s_player& p = MOX::player[player];
        return p.eliminated == 0 && p.objectives == PLAYER_OBJECTIVE_HUMAN && !Network_Game_();
    }

    bool Panel_Available() {
        for (int16_t p = 0; p < Players_(); ++p) {
            if (Keeps(p)) return true;
        }
        return false;
    }

    void Add(int16_t player, e_group group, const char* key, t_args args) {
        if (key == nullptr || !Keeps(player)) return;
        s_entry entry;
        entry.stardate = MOX::stardate;
        entry.player = static_cast<int8_t>(player);
        entry.group = group;
        entry.key = key;
        entry.args = std::move(args);
        Push(entry);
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "chronicle: stardate %d, player %d: %s", (int)MOX::stardate, (int)player, key);
    }

    void Add_All(e_group group, const char* key, t_args args) {
        for (int16_t p = 0; p < Players_(); ++p) {
            if (Keeps(p)) Add(p, group, key, args);
        }
    }

    std::string Empire(int32_t player) {
        if (player == ANTARAN_OWNER) return texts::Get("chronicle.antarans");
        if (MOX::player == nullptr || player < 0 || player >= Players_()) return "?";
        const s_player& p = MOX::player[player];
        return std::string(p.race_name, strnlen(p.race_name, sizeof(p.race_name)));
    }

    std::string Star(int32_t star) {
        if (MOX::star == nullptr || star < 0 || star >= MAX_STARS || star >= MOX::NUM_STARS) return "?";
        const s_star_data& data = MOX::star[star];
        return std::string(data.name, strnlen(data.name, sizeof(data.name)));
    }

    std::string Colony(int32_t colony) {
        if (MOX::colony == nullptr || MOX::planet == nullptr || colony < 0 || colony >= MOX::NUM_COLONIES) return "?";
        const int32_t planet = MOX::colony[colony].planet;
        if (planet < 0 || planet >= MAX_PLANETS) return "?";
        return Star(MOX::planet[planet].star_index);
    }

    std::string Leader(int32_t leader) {
        if (MOX::leaders == nullptr || leader < 0 || leader >= MAX_LEADERS) return "?";
        const s_leader_data& data = MOX::leaders[leader];
        return std::string(data.name, strnlen(data.name, sizeof(data.name)));
    }

    std::string Num(int64_t value) {
        return std::to_string(value);
    }

    void On_News(const news::s_item& item) {
        if (!enabled) return;
        for (int16_t viewer = 0; viewer < Players_(); ++viewer) {
            if (!Keeps(viewer)) continue;
            if (item.reader >= 0 && item.reader != viewer) continue;
            if (!news::Visible_To(item, viewer)) continue;
            s_entry entry;
            if (News_Of_(viewer, item, &entry)) Add(viewer, static_cast<e_group>(entry.group), entry.key.c_str(), std::move(entry.args));
        }
    }

    bool Of_News(int16_t viewer, const news::s_item& item, s_entry* out) {
        return News_Of_(viewer, item, out);
    }

    std::string Game(const s_entry& entry) {
        return texts::Expand(entry.key.c_str(), entry.args, false);
    }

    std::string Utf8(const s_entry& entry) {
        texts::t_args args;
        for (const auto& arg : entry.args) args.emplace_back(arg.first, text_language::To_Utf8(arg.second));
        return texts::Expand(entry.key.c_str(), args, true);
    }

    int8_t Has_New(int16_t player, bool show_ui) {
        if (!Keeps(player) || Unshown(player) == 0) return 0;
        if (!show_ui) return 1;
        std::vector<std::pair<uint8_t, std::string>> lines;
        int32_t total = 0;
        for (uint8_t group = 0; group < GROUP_COUNT; ++group) {
            for (int32_t i = 0; i < Count(); ++i) {
                const s_entry* e = Nth(i);
                if (e == nullptr || e->player != player || e->shown || e->group != group) continue;
                ++total;
                if (static_cast<int32_t>(lines.size()) < WINDOW_LINES) lines.emplace_back(group, Game(*e));
            }
        }
        if (total > static_cast<int32_t>(lines.size())) {
            char more[160];
            texts::Format(more, sizeof(more), "chronicle.window.more", {{"count", Num(total - static_cast<int32_t>(lines.size()))}});
            lines.emplace_back(lines.back().first, more);
        }
        char title[120];
        texts::Format(title, sizeof(title), "chronicle.window.title", {{"turn", Num(MOX::stardate - 35000)}});
        const char* const headings[GROUP_COUNT] = {texts::Get("chronicle.group.you"), texts::Get("chronicle.group.colonies"),
            texts::Get("chronicle.group.galaxy")};
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "chronicle: stardate %d, player %d: the window shows %d lines",
            (int)MOX::stardate, (int)player, (int)total);
        GENDRAW::Chronicle_Box(title, lines, headings, texts::Get("chronicle.window.hint"));
        Mark_Shown(player);
        return 1;
    }

} // namespace chronicle
