#include "pch.h"

#include "game/mentat.h"
#include "game/mentat_advice.h"
#include "game/mentat_economy.h"
#include "game/texts.h"

#include "game/advisor_apply.h"
#include "game/advisor_directive.h"
#include "game/advisor_view.h"
#include "game/colcalc.h"
#include "game/embargo.h"
#include "game/mox.h"
#include "game/techdata.h"

// "Recommend" (docs/LocalLLM/mentat.md section 10): the next step in every area, worked out when the human asks. It reads
// what the advice reads (mentat_advice.h: the same view and directive, every advice line before the cut) and adds:
// - the research ranker: the fields the science screen offers now (TECH::Init_Entry_Data's rule: in each of the eight groups
//   the first field in progress, status 2, that is not the current one) and their applications not yet known (status 1),
//   ranked by the empire's needs; the computer's own choice (aitech::AI_Tech_Select) is not used: it draws from game_random
//   and writes the player;
// - the treaty ranking: the best partner for a trade and for a research treaty;
// - the counter-spies at home (s_player::spies of the player itself, the low six bits).
// Engine functions called, each read for writes and draws while writing this module: COLCALC::Player_Research_Cost (the
// field's cost in the table, the hyper-advanced increment) and Player_N_Turns_Until_Research_Complete (arithmetic over the
// player's research fields; called only with research points and a cost above zero, where its loop ends);
// embargo::Blocks_Treaty (the embargo table); advisor::Is_Range_Application (a switch). The rest are the TECHDATA tables.
namespace mentat {

    namespace {
        using t_args = std::vector<std::pair<std::string, std::string>>;

        constexpr int32_t TREATY_NONE = 0;
        constexpr int32_t TREATY_PACT = 1;
        constexpr int32_t TREATY_PEACE = 3;
        constexpr int32_t TREATY_WAR_FIRST = 4;
        constexpr int32_t TREATY_WAR_LAST = 6;
        constexpr uint8_t AREA_LEFT_OUT = AREA_COUNT;  // advice the areas rank themselves
        constexpr int32_t SCIENCE_GROUPS = 8;          // the science screen's groups: MOX::first_field_in_group[1..8]
        constexpr int32_t RESEARCH_DONE = 3;           // a field researched (s_player::tech_fields)
        constexpr int32_t RESEARCH_FRONTIER = 2;       // the field of its group being worked on, offered on the science screen

        int16_t Players_() {
            return static_cast<int16_t>(std::min<int32_t>(MOX::NUM_PLAYERS, MAX_PLAYERS));
        }

        std::string Num_(int64_t value) {
            return std::to_string(value);
        }

        std::string Name_(int32_t p) {
            if (p < 0 || p >= Players_()) return "?";
            const s_player& player = MOX::player[p];
            return std::string(player.race_name, strnlen(player.race_name, sizeof(player.race_name)));
        }

        std::string Screen_(const char* screen) {
            return texts::Get((std::string("mentat.screen.") + screen).c_str());
        }

        std::string Table_Name_(const char* name) {
            return name != nullptr ? std::string(name) : std::string("?");
        }

        bool At_War_(const advisor::s_view_contact& c) {
            return c.treaty.value >= TREATY_WAR_FIRST && c.treaty.value <= TREATY_WAR_LAST;
        }

        s_recommendation Line_(uint8_t area, const std::string& key, t_args args, const std::string& why_key, t_args why_args) {
            s_recommendation line;
            line.area = area;
            line.text.key = key;
            line.text.args = std::move(args);
            line.why.key = why_key;
            line.why.args = std::move(why_args);
            return line;
        }

        s_recommendation None_(uint8_t area, const char* name, t_args args = {}) {
            s_recommendation line = Line_(area, std::string("mentat.recommend.none.") + name, std::move(args), std::string(), {});
            line.none = true;
            return line;
        }

        // The area of each advice kind; the treaty proposals and the research advice are left to the areas' own ranking.
        uint8_t Area_Of_(uint8_t kind) {
            switch (kind) {
                case ADVICE_DEFEND:
                case ADVICE_UNREST:
                case ADVICE_PEACE:
                case ADVICE_CHOICES:
                case ADVICE_FAMINE:
                case ADVICE_BANKRUPT:
                    return AREA_THREATS;
                case ADVICE_ECON_FOOD:
                case ADVICE_ECON_FOOD_SURPLUS:
                case ADVICE_ECON_IDLE:
                case ADVICE_ECON_BUILD:
                case ADVICE_ECON_POLLUTION:
                case ADVICE_ECON_MORALE:
                case ADVICE_ECON_BUY:
                    return AREA_BUILD;
                case ADVICE_COLONIZE:
                case ADVICE_ECON_EXPAND:
                    return AREA_SHIPS;
                case ADVICE_SPY_SEND:
                case ADVICE_SPY_STEAL:
                case ADVICE_SPY_SABOTAGE:
                case ADVICE_COUNTER_AGENT:
                case ADVICE_RESIDENT:
                case ADVICE_NET_SABOTAGE:
                case ADVICE_NET_UNREST:
                case ADVICE_NET_DATA:
                case ADVICE_COUNTER_HEIGHTEN:
                case ADVICE_COUNTER_NORMAL:
                case ADVICE_SMEAR:
                case ADVICE_SECRET_PUBLIC:
                case ADVICE_SECRET_BLACKMAIL:
                case ADVICE_SECRET_STALE:
                case ADVICE_SECRET_SELL:
                    return AREA_SPIES;
                case ADVICE_FOCUS:
                case ADVICE_ECON_NO_RESEARCH:
                case ADVICE_ECON_RESEARCH:
                case ADVICE_ECON_FOCUS:
                case ADVICE_PACT:
                case ADVICE_TRADE:
                case ADVICE_RESEARCH_TREATY:
                case ADVICE_ALLIANCE:
                    return AREA_LEFT_OUT;
                default:
                    return AREA_TREATIES;  // the other acts of diplomacy: rivals, pacts, embargoes, marriages, pirates
            }
        }

        // ---- research ----

        enum e_app_kind : uint8_t { KIND_OTHER, KIND_WEAPON, KIND_ARMOR, KIND_SHIELD, KIND_RANGE };

        // A ship weapon (beams, missiles, torpedoes, fighters; not bombs, which hit planets, nor the special devices), armour,
        // shields, or range (drives, fuel cells, the advisor's range applications).
        e_app_kind App_Kind_(int16_t app) {
            for (const s_tech_weapon_data& w : TECHDATA::weapons) {
                if (w.tech_app_id != app) continue;
                if (w.type == WEAPON_TYPE_BEAM || w.type == WEAPON_TYPE_MISSILE || w.type == WEAPON_TYPE_TORPEDO || w.type == WEAPON_TYPE_FIGHTER) {
                    return KIND_WEAPON;
                }
            }
            for (const s_tech_armor_data& a : TECHDATA::armor) {
                if (a.tech_app_id == app) return KIND_ARMOR;
            }
            for (const s_tech_shield_data& s : TECHDATA::shields) {
                if (s.tech_app_id == app) return KIND_SHIELD;
            }
            for (const s_tech_drive_data& d : TECHDATA::drives) {
                if (d.tech_app_id == app) return KIND_RANGE;
            }
            for (const s_tech_fuel_data& f : TECHDATA::fuel) {
                if (f.tech_app_id == app) return KIND_RANGE;
            }
            return advisor::Is_Range_Application(app) ? KIND_RANGE : KIND_OTHER;
        }

        struct s_research_pick {
            int16_t field = 0;
            int16_t app = 0;
            int32_t rank = 0;  // lower first: a needed building (by need), war (weapons, armour, shields), range, the cheapest
            int32_t cost = 0;
            std::string why_key;
            t_args why_args;
        };

        // The field of `group` the science screen offers now; 0 when none.
        int16_t Frontier_Field_(const s_player& me, int32_t group) {
            int32_t field = MOX::first_field_in_group[group];
            for (int32_t steps = 0; field > 0 && field < TECH_FIELD_COUNT && steps < TECH_FIELD_COUNT; ++steps) {
                if (me.tech_fields[field] == RESEARCH_FRONTIER && field != static_cast<uint8_t>(me.current_research_field)) {
                    return static_cast<int16_t>(field);
                }
                field = TECHDATA::technology_fields[field].next_field_id;
            }
            return 0;
        }

        std::vector<s_research_pick> Research_Picks_(int16_t player, const advisor::s_empire_view& view, const advisor::s_directive& d,
            bool has_directive) {
            s_player& me = MOX::player[player];
            const std::vector<s_building_need> needs = Building_Needs(player);
            std::string enemy;
            for (int32_t i = 0; i < view.contact_count && i < MAX_PLAYERS && enemy.empty(); ++i) {
                if (At_War_(view.contacts[i])) enemy = Name_(view.contacts[i].player);
            }
            const bool explore = 2 * view.self.stars_explored < view.self.stars_total ||
                (has_directive && d.research_focus == advisor::RESEARCH_PROPULSION);

            std::vector<s_research_pick> picks;
            for (int32_t group = 1; group <= SCIENCE_GROUPS; ++group) {
                const int16_t field = Frontier_Field_(me, group);
                if (field <= 0) continue;
                const s_tech_field_data& data = TECHDATA::technology_fields[field];
                const int32_t cost = COLCALC::Player_Research_Cost(&me, field);
                for (const int16_t app : data.tech) {
                    if (app <= 0 || app >= TECH_APP_COUNT || me.tech_applications[app] != TECH_RESEARCH_STATUS_AVAILABLE) continue;
                    s_research_pick pick;
                    pick.field = field;
                    pick.app = app;
                    pick.cost = cost;
                    pick.rank = -1;
                    // A building the empire needs: its own application when its field is offered, any application of the
                    // field offered on the way to it otherwise.
                    for (size_t n = 0; n < needs.size() && pick.rank < 0; ++n) {
                        for (const int16_t building : needs[n].buildings) {
                            const uint16_t building_app = TECHDATA::buildings[building].tech_app;
                            if (building_app == 0 || building_app >= TECH_APP_COUNT ||
                                me.tech_applications[building_app] != TECH_RESEARCH_STATUS_AVAILABLE) continue;
                            const int32_t target = TECHDATA::technology_applications[building_app].tech_field_id;
                            if (Research_Path_Field(me, target) != field) continue;
                            if (target == field && building_app != static_cast<uint16_t>(app)) continue;
                            pick.rank = static_cast<int32_t>(n);
                            const std::string building_name = Table_Name_(TECHDATA::buildings[building].name);
                            const std::string target_name = Table_Name_(TECHDATA::technology_fields[target].name);
                            if (target == field) {
                                pick.why_key = std::string("mentat.advice_why.economy.") + needs[n].why;
                                pick.why_args = {{"field", target_name}, {"building", building_name}};
                            } else {
                                // research_need_food -> mentat.recommend_why.research.path_food
                                pick.why_key = std::string("mentat.recommend_why.research.path_") + (needs[n].why + std::strlen("research_need_"));
                                pick.why_args = {{"target", target_name}, {"building", building_name}, {"field", Table_Name_(data.name)}};
                            }
                            break;
                        }
                    }
                    const e_app_kind kind = App_Kind_(app);
                    if (pick.rank < 0 && !enemy.empty() && (kind == KIND_WEAPON || kind == KIND_ARMOR || kind == KIND_SHIELD)) {
                        pick.rank = 3 + (kind == KIND_WEAPON ? 0 : kind == KIND_ARMOR ? 1 : 2);
                        const char* what = kind == KIND_WEAPON ? "weapon" : kind == KIND_ARMOR ? "armor" : "shield";
                        pick.why_key = std::string("mentat.recommend_why.research.war_") + what;
                        pick.why_args = {{"name", enemy}};
                    }
                    if (pick.rank < 0 && explore && kind == KIND_RANGE) {
                        pick.rank = 6;
                        pick.why_key = "mentat.advice_why.focus";
                        pick.why_args = {{"explored", Num_(view.self.stars_explored)}, {"total", Num_(view.self.stars_total)}};
                    }
                    if (pick.rank < 0) {
                        pick.rank = 7;
                        pick.why_key = "mentat.recommend_why.research.cheapest";
                        pick.why_args = {{"cost", Num_(cost)}};
                    }
                    picks.push_back(std::move(pick));
                }
            }
            std::stable_sort(picks.begin(), picks.end(), [](const s_research_pick& a, const s_research_pick& b) {
                if (a.rank != b.rank) return a.rank < b.rank;
                return a.cost < b.cost;
            });
            // One line a field: the player picks one application in it.
            std::vector<s_research_pick> distinct;
            for (s_research_pick& pick : picks) {
                bool seen = false;
                for (const s_research_pick& kept : distinct) seen = seen || kept.field == pick.field;
                if (!seen) distinct.push_back(std::move(pick));
            }
            return distinct;
        }

        // Turns until the current field is done (the science screen's estimate); 0 when no field is in progress, -1 when it
        // gets no research points.
        int32_t Turns_Left_(s_player& me) {
            const int32_t field = static_cast<uint8_t>(me.current_research_field);
            if (field <= 0 || field >= TECH_FIELD_COUNT || me.tech_fields[field] == RESEARCH_DONE) return 0;
            if (me.research_produced <= 0 || me.research_produced == 0x7FFF) return -1;
            if (COLCALC::Player_Research_Cost(&me, static_cast<int16_t>(field)) <= 0) return -1;
            return COLCALC::Player_N_Turns_Until_Research_Complete(&me);
        }

        std::vector<s_recommendation> Research_Lines_(int16_t player, const advisor::s_empire_view& view, const advisor::s_directive& d,
            bool has_directive) {
            s_player& me = MOX::player[player];
            const std::vector<s_research_pick> picks = Research_Picks_(player, view, d, has_directive);
            const int32_t turns = Turns_Left_(me);
            const int32_t current = static_cast<uint8_t>(me.current_research_field);
            const std::string current_name = current > 0 && current < TECH_FIELD_COUNT ? Table_Name_(TECHDATA::technology_fields[current].name) : "";
            const std::string screen = Screen_("science");
            std::vector<s_recommendation> lines;
            if (picks.empty()) {
                if (turns > 0) {
                    lines.push_back(None_(AREA_RESEARCH, "research_running", {{"screen", screen}, {"field", current_name}, {"turns", Num_(turns)}}));
                } else {
                    lines.push_back(None_(AREA_RESEARCH, "research", {{"screen", screen}}));
                }
                return lines;
            }
            for (size_t i = 0; i < picks.size(); ++i) {
                const s_research_pick& pick = picks[i];
                t_args args = {{"screen", screen}, {"field", Table_Name_(TECHDATA::technology_fields[pick.field].name)},
                    {"tech", Table_Name_(TECHDATA::technology_applications[pick.app].name)}};
                const char* name = "research.also";
                bool urgent = false;
                if (i == 0) {
                    if (turns == 0) {
                        name = "research.choose";
                        urgent = true;
                    } else if (turns < 0) {
                        name = "research.next_stalled";
                        args.emplace_back("current", current_name);
                    } else {
                        name = "research.next";
                        urgent = turns <= RESEARCH_SOON_TURNS;
                        args.emplace_back("current", current_name);
                        args.emplace_back("turns", Num_(turns));
                    }
                }
                s_recommendation line = Line_(AREA_RESEARCH, std::string("mentat.recommend.") + name, std::move(args), pick.why_key, pick.why_args);
                line.urgent = urgent;
                lines.push_back(std::move(line));
            }
            return lines;
        }

        // ---- treaties ----

        // The best partner for each treaty: the highest relations among the empires that would take it from you by the
        // classic thresholds; none at war with you, your rival, under an embargo between you, or one the advisor is wary of.
        std::vector<s_recommendation> Treaty_Lines_(int16_t player, const advisor::s_empire_view& view, const advisor::s_directive& d,
            bool has_directive) {
            const advisor::s_view_contact* trade = nullptr;
            const advisor::s_view_contact* research = nullptr;
            const advisor::s_view_contact* alliance = nullptr;
            const advisor::s_view_contact* pact = nullptr;
            const auto better = [](const advisor::s_view_contact* best, const advisor::s_view_contact& c) {
                return best == nullptr || c.relations.value > best->relations.value;
            };
            for (int32_t i = 0; i < view.contact_count && i < MAX_PLAYERS; ++i) {
                const advisor::s_view_contact& c = view.contacts[i];
                if (At_War_(c) || c.our_rival != 0) continue;
                if (has_directive) {
                    const uint8_t attitude = d.attitude[c.player];
                    if (attitude == advisor::ATTITUDE_WARY || attitude == advisor::ATTITUDE_HOSTILE || attitude == advisor::ATTITUDE_WAR) continue;
                }
                const int32_t relations = c.relations.value;
                const int32_t treaty = c.treaty.value;
                const bool blocked = embargo::Blocks_Treaty(player, c.player);
                if (!blocked && treaty != TREATY_NONE && c.trade_treaty.value == 0 && relations >= TRADE_RELATIONS && better(trade, c)) trade = &c;
                if (!blocked && treaty != TREATY_NONE && c.research_treaty.value == 0 && relations >= RESEARCH_RELATIONS && better(research, c)) research = &c;
                if ((treaty == TREATY_PACT || treaty == TREATY_PEACE) && relations >= ALLIANCE_RELATIONS && better(alliance, c)) alliance = &c;
                if (treaty == TREATY_NONE && relations >= PACT_RELATIONS && better(pact, c)) pact = &c;
            }
            const std::string screen = Screen_("diplomacy");
            const auto proposal = [&screen](const char* kind, const advisor::s_view_contact& c) {
                return Line_(AREA_TREATIES, std::string("mentat.advice.") + kind, {{"screen", screen}, {"name", Name_(c.player)}},
                    std::string("mentat.advice_why.") + kind, {{"name", Name_(c.player)}, {"relations", Num_(c.relations.value)}});
            };
            std::vector<s_recommendation> lines;
            if (trade != nullptr && research != nullptr) {
                lines.push_back(Line_(AREA_TREATIES, "mentat.recommend.treaties.both",
                    {{"screen", screen}, {"trade", Name_(trade->player)}, {"research", Name_(research->player)}},
                    "mentat.recommend_why.treaties.both",
                    {{"trade", Name_(trade->player)}, {"trade_relations", Num_(trade->relations.value)},
                        {"research", Name_(research->player)}, {"research_relations", Num_(research->relations.value)}}));
            } else if (trade != nullptr) {
                lines.push_back(proposal("trade", *trade));
            } else if (research != nullptr) {
                lines.push_back(proposal("research_treaty", *research));
            }
            if (alliance != nullptr) lines.push_back(proposal("alliance", *alliance));
            if (pact != nullptr) lines.push_back(proposal("pact", *pact));
            return lines;
        }

        s_recommendation Treaty_None_(const advisor::s_empire_view& view) {
            const advisor::s_view_contact* best = nullptr;
            for (int32_t i = 0; i < view.contact_count && i < MAX_PLAYERS; ++i) {
                const advisor::s_view_contact& c = view.contacts[i];
                if (At_War_(c)) continue;
                if (best == nullptr || c.relations.value > best->relations.value) best = &c;
            }
            if (view.contact_count <= 0) return None_(AREA_TREATIES, "treaties_nobody");
            if (best == nullptr) return None_(AREA_TREATIES, "treaties_war");
            return None_(AREA_TREATIES, "treaties",
                {{"name", Name_(best->player)}, {"relations", Num_(best->relations.value)}, {"need", Num_(TRADE_RELATIONS)}});
        }

        // ---- spies ----

        int32_t Spies_At_(int16_t player, int32_t target) {
            return MOX::player[player].spies[target] & 0x3F;
        }

        // No counter-spy at home while at war or with a declared rival: build a spy in the colony with the most industry
        // (a new spy stays at home and guards the empire).
        void Counter_Spy_Line_(int16_t player, const advisor::s_empire_view& view, std::vector<s_recommendation>* lines) {
            if (Spies_At_(player, player) > 0) return;
            std::string threat;
            for (int32_t i = 0; i < view.contact_count && i < MAX_PLAYERS && threat.empty(); ++i) {
                const advisor::s_view_contact& c = view.contacts[i];
                if (At_War_(c) || c.our_rival != 0) threat = Name_(c.player);
            }
            if (threat.empty()) return;
            int32_t best = -1;
            int32_t best_net = 0;
            for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                const s_colony& colony = MOX::colony[i];
                if (colony.owner != player || colony.outpost_flag != 0 || colony.n_pops <= 0) continue;
                const int32_t net = colony.production[ECON_INDUSTRY] - colony.maintenance[ECON_INDUSTRY];
                if (best < 0 || net > best_net) {
                    best = i;
                    best_net = net;
                }
            }
            if (best < 0) return;
            const int32_t planet = MOX::colony[best].planet;
            const int32_t star = planet >= 0 && planet < MAX_PLANETS ? MOX::planet[planet].star_index : -1;
            const std::string star_name = star >= 0 && star < MAX_STARS
                ? std::string(MOX::star[star].name, strnlen(MOX::star[star].name, sizeof(MOX::star[star].name))) : std::string("?");
            lines->push_back(Line_(AREA_SPIES, "mentat.recommend.spies.counter", {{"screen", Screen_("colony")}, {"star", star_name}},
                "mentat.recommend_why.spies.counter", {{"name", threat}}));
        }
    } // namespace

    void Build_Recommendations(int16_t player, uint8_t detail_level, s_recommendations* out) {
        if (out == nullptr) return;
        *out = s_recommendations{};
        out->stardate = MOX::stardate;
        out->player = player;
        out->detail = detail_level;
        if (player < 0 || player >= Players_() || MOX::player == nullptr) return;
        const s_read_only_scope read_only;
        s_advice_input in;
        if (!Advice_Input(player, &in)) return;
        const advisor::s_empire_view& view = *in.view;

        std::vector<s_advice> advice;
        Collect_Advice(player, detail_level, in, &advice);
        std::stable_sort(advice.begin(), advice.end(), [](const s_advice& a, const s_advice& b) { return a.urgency < b.urgency; });

        std::vector<s_recommendation> areas[AREA_COUNT];
        areas[AREA_TREATIES] = Treaty_Lines_(player, view, in.directive, in.has_directive);
        areas[AREA_RESEARCH] = Research_Lines_(player, view, in.directive, in.has_directive);
        for (const s_advice& a : advice) {
            const uint8_t area = Area_Of_(a.kind);
            if (area >= AREA_COUNT) continue;
            s_recommendation line;
            line.area = area;
            line.estimate = a.estimate;
            line.text = a.text;
            line.why = a.why;
            areas[area].push_back(std::move(line));
        }
        Counter_Spy_Line_(player, view, &areas[AREA_SPIES]);

        if (areas[AREA_THREATS].empty()) areas[AREA_THREATS].push_back(None_(AREA_THREATS, "threats"));
        if (areas[AREA_BUILD].empty()) areas[AREA_BUILD].push_back(None_(AREA_BUILD, "build"));
        if (areas[AREA_SHIPS].empty()) areas[AREA_SHIPS].push_back(None_(AREA_SHIPS, "ships"));
        if (areas[AREA_TREATIES].empty()) areas[AREA_TREATIES].push_back(Treaty_None_(view));
        if (areas[AREA_SPIES].empty()) {
            int32_t abroad = 0;
            for (int16_t t = 0; t < Players_(); ++t) {
                if (t != player) abroad += Spies_At_(player, t);
            }
            areas[AREA_SPIES].push_back(None_(AREA_SPIES, "spies", {{"abroad", Num_(abroad)}, {"home", Num_(Spies_At_(player, player))}}));
        }

        const size_t limit = detail_level >= DETAIL_DETAILED ? static_cast<size_t>(RECOMMEND_LINES) : 1;
        for (std::vector<s_recommendation>& lines : areas) {
            for (size_t i = 0; i < lines.size() && i < limit; ++i) out->lines.push_back(std::move(lines[i]));
        }
        // M2c: the panel's "?" after a line of a new mechanic (the keys only; nothing the line says changes).
        for (s_recommendation& line : out->lines) line.text.mechanic = Mechanic_For_Key(line.text.key);
    }

} // namespace mentat
