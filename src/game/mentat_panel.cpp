#include "pch.h"

#include "game/chronicle.h"
#include "game/debug_overlay.h"
#include "game/battle_plan.h"
#include "game/mentat_battle.h"
#include "game/mentat.h"
#include "game/mentat_review.h"
#include "game/texts.h"

#include "game/council.h"
#include "game/counterspy.h"
#include "game/frame_trail.h"
#include "game/covenants.h"
#include "game/embargo.h"
#include "game/haccess.h"
#include "game/espionage.h"
#include "game/loyalty.h"
#include "game/opinion.h"
#include "game/orders.h"
#include "game/pacts.h"
#include "game/race_habit.h"
#include "game/rivalry.h"
#include "game/report.h"
#include "game/reputation.h"
#include "game/secrets.h"
#include "game/spy_ops.h"
#include "game/stability.h"
#include "game/text_language.h"
#include "game/ultimatums.h"
#include "game/vassals.h"
#include "game/world_events.h"

#include <algorithm>

#if defined(ORION2RE_ENABLE_DEBUG_OVERLAY)
#include <imgui.h>

// The mentat's window (docs/LocalLLM/mentat.md section 4): a Dear ImGui window of the overlay that works with the debugger
// off. It stands folded to its bar from the start of a game (interface mentat_shown), F11 opens and folds it, it opens itself as the settings say (mentat::Take_Open_Request), it can be
// moved, scrolled, closed with its X and collapsed to a one-line bar "Mentat: N new". The mentat tab only draws what
// mentat.cpp built; it changes nothing in the game. With events human_actions on the window has the tabs Mentat | Espionage |
// Diplomacy (docs/LocalLLM/human-ui.md section 6): the Espionage tab gives the human's orders through orders.h (the same
// functions and checks a computer uses) and sets the counterintelligence mode at once. The window's place and state are
// kept in memory for the session only.
namespace mentat {

    namespace {
        bool g_collapsed = false;
        bool g_refresh = false;  // the content is worked out again on the next frame (back from the bar, Recommend)
        bool g_switch_place = false;  // the window or the bar takes g_place now, open (the other one stood there)
        ImVec2 g_place = ImVec2(0.0f, 0.0f);  // the corner itself: every screen of the game has only its frame there
        // The folded bar is mostly its button, so dragging the button moves the bar (the author, 09.12.2026: the panel
        // goes anywhere on the screen); a release after a drag does not open the window.
        bool g_bar_dragged = false;
        ImVec2 g_bar_origin = ImVec2(0.0f, 0.0f);

        constexpr ImVec4 k_threat_color = ImVec4(1.0f, 0.55f, 0.45f, 1.0f);
        constexpr ImVec4 k_head_color = ImVec4(0.55f, 0.8f, 1.0f, 1.0f);
        constexpr ImVec4 k_note_color = ImVec4(0.93f, 0.82f, 0.58f, 1.0f);  // reasons and notes: 13:1 on the dark window, the style's grey is 4:1
        constexpr ImVec4 k_off_color = ImVec4(0.72f, 0.74f, 0.77f, 1.0f);   // what cannot be done now, or needs nothing: a light grey, 10:1
        constexpr int32_t WHY_LOW_LOYALTY = 30;  // a leader below this loyalty is shown as unreliable (programming choice)

        // The window is there when the mentat is on, the human's actions are on or a human keeps a chronicle.
        bool Panel_Available_() {
            return Available() || orders::Panel_Available() || chronicle::Panel_Available();
        }

        // M3: the game ended: the panel opens once on the review tab.
        bool g_select_review = false;
        // The Spy and Diplomacy tabs hide the actions that cannot be given now unless the human asks to see them;
        // a line after each list says how many are hidden.
        bool g_show_unavailable = false;
        int32_t g_hidden = 0;
        review::s_review g_review;
        int32_t g_review_revision = -1;

        // The game shows the turn's own windows (its summary, the reports, the questions) before the map is back. Until then
        // the panel does not open by itself, and an open one folds to its bar: it covered the turn summary and the answers
        // of a question (the author's game on turn 142). F11 and the bar still open it.
        // The turn's battles come before its windows, while the turn is worked out and the date is still the old one: the open
        // window covered the battle field and the panel of the ship (28.12.2026), so it folds when that work begins.
        int32_t g_fold_stardate = -1;  // the turn whose windows were met already
        bool g_fold_battles = false;   // the turn being worked out now was met already
        bool g_unfold = false;         // folded for them: the window comes back after the last one

        bool Turn_Windows_Open_() {
            return MOX::stardate > 35000 && MOX::PLAYER_NUM >= 0 && MOX::PLAYER_NUM < MAX_PLAYERS &&
                ((REPORT::done_player_reports >> MOX::PLAYER_NUM) & 1) == 0;
        }

        void Fold_For_Turn_Windows_(bool asked, int16_t screen) {
            const bool battles = screen == SCREEN_MAIN_NEXT_TURN || screen == SCREEN_NET_NEXT_TURN;
            const bool battles_begin = battles && !g_fold_battles;
            g_fold_battles = battles;
            if (battles || Turn_Windows_Open_()) {
                if (!battles_begin && (battles || g_fold_stardate == MOX::stardate)) return;
                if (!battles) g_fold_stardate = MOX::stardate;
                if (asked || g_collapsed) return;
                g_collapsed = true;
                g_switch_place = true;
                g_unfold = true;
            } else if (g_unfold) {
                g_unfold = false;
                g_refresh = true;
                if (!g_collapsed) return;  // the player opened it meanwhile
                g_collapsed = false;
                g_switch_place = true;
            }
        }

        // The advice is read on the map and carried out on the other screens, where the open panel covered the build list
        // and the farmers of the colonies list (the author's game on turn 161): it folds to its bar on the way there and
        // comes back on the map. A player who opens it on such a screen wants it there: no more folding this session.
        bool g_on_screen = false;        // since the map, a screen of Work_Screen_ was met
        bool g_screen_unfold = false;    // folded for it: the window comes back on the map
        bool g_keep_on_screens = false;

        bool Work_Screen_(int16_t screen) {
            switch (screen) {
                case SCREEN_COLONY:
                case SCREEN_DESIGN:
                case SCREEN_FLEET:
                case SCREEN_RACE:
                case SCREEN_INFO:
                case SCREEN_PLANET_DATA:
                case SCREEN_COLONY_SUMMARY:
                case SCREEN_QUEUE_POPUP:
                case SCREEN_OFFICERS:
                case SCREEN_PLANET_SUMMARY:
                    return true;
                default:
                    return false;
            }
        }

        void Fold_For_Screen_(bool asked, int16_t screen) {
            if (Turn_Windows_Open_()) return;
            if (g_screen_unfold && !g_collapsed) {  // the player opened it meanwhile
                g_screen_unfold = false;
                g_keep_on_screens = true;
            }
            if (screen == SCREEN_MAIN) {
                g_on_screen = false;
                if (!g_screen_unfold) return;
                g_screen_unfold = false;
                g_collapsed = false;
                g_switch_place = true;
                g_refresh = true;
            } else if (!g_on_screen && Work_Screen_(screen)) {
                g_on_screen = true;
                if (asked || g_collapsed || g_keep_on_screens) return;
                g_collapsed = true;
                g_switch_place = true;
                g_screen_unfold = true;
            }
        }

        // From the start of a game the mentat stands folded to its bar (interface mentat_shown): once a session, on the first
        // map. A player who closes the window with its cross does not see the bar again until F11.
        bool g_shown_once = false;

        bool Take_Start_() {
            if (g_shown_once || !shown || MOX::current_screen != SCREEN_MAIN || MOX::stardate < 35000) return false;
            g_shown_once = true;
            if (debug_overlay::Mentat_Visible()) return false;
            g_collapsed = true;
            g_switch_place = true;
            return true;
        }

        // F11: the whole window; when it stands open, back to the bar, or away when the bar is not wanted.
        void On_Key_() {
            const bool visible = debug_overlay::Mentat_Visible();
            g_shown_once = true;
            if (visible && !g_collapsed && !shown) {
                debug_overlay::Set_Mentat_Visible(false);
                return;
            }
            g_collapsed = visible && !g_collapsed;
            g_switch_place = true;
            g_refresh = true;
            if (!visible) debug_overlay::Set_Mentat_Visible(true);
        }

        bool Take_Open_() {
            if (!Available()) {
                return false;
            }
            const bool start = Take_Start_();
            const bool review_request = review::Take_Request();
            const bool turn_request = !Turn_Windows_Open_() && Take_Open_Request();
            if (!turn_request && !review_request) {
                return start;
            }
            if (review_request) {
                g_select_review = true;
            }
            g_collapsed = false;  // a situation that calls for attention opens the whole window
            g_switch_place = true;
            g_refresh = true;
            return true;
        }

        void Wrapped_(const std::string& text) {
            ImGui::TextWrapped("%s", text.c_str());
        }

        // A note that wraps, in the colour of the reasons.
        void Note_Wrapped_(const std::string& text) {
            ImGui::PushStyleColor(ImGuiCol_Text, k_note_color);
            Wrapped_(text);
            ImGui::PopStyleColor();
        }

        void Bullet_(const std::string& text, const ImVec4* color = nullptr) {
            ImGui::Bullet();
            ImGui::SameLine();
            if (color != nullptr) {
                ImGui::PushStyleColor(ImGuiCol_Text, *color);
            }
            Wrapped_(text);
            if (color != nullptr) {
                ImGui::PopStyleColor();
            }
        }

        // M2c: the Help tab's state. A click on a "?" sets the mechanic to open; the Help tab takes it when it is drawn.
        std::string g_focus_mechanic;
        char g_help_search[64] = "";

        // A line of the mentat with the "?" of its mechanic (shown only when that mechanic is on and so listed in the Help tab).
        void Bullet_Line_(const s_text& line, const ImVec4* color = nullptr) {
            if (line.mechanic.empty() || !Mechanic_Enabled(line.mechanic)) {
                Bullet_(Utf8(line), color);
                return;
            }
            ImGui::Bullet();
            ImGui::SameLine();
            ImGui::PushID(&line);
            if (ImGui::SmallButton("?")) {
                g_focus_mechanic = line.mechanic;
                g_help_search[0] = '\0';
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", texts::Get_Utf8("mechanics.ui.what_tip"));
            ImGui::PopID();
            ImGui::SameLine();
            if (color != nullptr) ImGui::PushStyleColor(ImGuiCol_Text, *color);
            Wrapped_(Utf8(line));
            if (color != nullptr) ImGui::PopStyleColor();
        }

        std::string Label_(const char* key, const char* id) {
            return std::string(texts::Get_Utf8(key)) + "###" + id;
        }

        // ---- the Espionage tab (docs/LocalLLM/human-ui.md section 6, R3-A) ----

        constexpr const char* k_op_keys[spy_ops::OP_COUNT] = {"unrest", "kill_scientist", "bribery", "frame_leader", "data",
            "false_flag", "assassination", "poison_feast", "sabotage_shipyard", "sabotage_research", "sabotage_food",
            "sabotage_trade", "strike", "poison_water"};
        constexpr const char* k_mode_keys[espionage::MODE_COUNT] = {"actions.spy.mode.normal", "actions.spy.mode.heightened",
            "actions.spy.mode.witch_hunt"};

        constexpr const char* k_secret_keys[orders::SECRET_OP_COUNT] = {"sell", "sell_third", "blackmail_tribute", "blackmail_tech",
            "blackmail_vote", "make_public"};
        constexpr const char* k_secret_kind_keys[secrets::KIND_COUNT] = {"", "plan", "bribe", "treaty", "bio"};

        int16_t g_blame[8] = {-1, -1, -1, -1, -1, -1, -1, -1};  // the empire to blame in a false flag, per target

        std::string Say_(const char* key, const texts::t_args& args = {}) {
            return texts::Expand(key, args, true);
        }

        std::string Num_(int64_t value) {
            return std::to_string(value);
        }

        std::string Empire_Name_(int32_t p) {
            if (p < 0 || p >= MAX_PLAYERS) return "?";
            const s_player& player = MOX::player[p];
            return text_language::To_Utf8(std::string(player.race_name, strnlen(player.race_name, sizeof(player.race_name))));
        }

        std::string Op_Key_(uint8_t kind, uint8_t op, const char* part) {
            if (kind == orders::KIND_SMEAR) return std::string("actions.spy.smear_") + (part[0] == 'n' ? "name" : "desc");
            if (kind == orders::KIND_SECRET) return std::string("actions.secrets.") + k_secret_keys[op] + "." + part;
            return std::string("actions.spy.op.") + k_op_keys[op] + "." + part;
        }

        std::string Order_Name_(uint8_t kind, uint8_t op) {
            return std::string(texts::Get_Utf8(Op_Key_(kind, op, "name").c_str()));
        }

        void Draw_Show_Unavailable_() {
            ImGui::Checkbox(Label_("actions.show_unavailable", "show_unavailable").c_str(), &g_show_unavailable);
        }

        void Draw_Hidden_Count_() {
            if (g_hidden > 0) Note_Wrapped_(Say_("actions.hidden_count", {{"count", Num_(g_hidden)}}));
            g_hidden = 0;
        }

        // One action line: the name, the cost and the chance, the reason when it cannot be given, its description and
        // the button that queues it.
        void Draw_Action_(int16_t me, int16_t target, uint8_t kind, uint8_t op) {
            const int16_t third = kind == orders::KIND_SPY_OP && op == spy_ops::OP_FALSE_FLAG ? g_blame[target] : int16_t(-1);
            const orders::e_why why = orders::Why_Not(kind, me, target, op, third, true);
            if (!g_show_unavailable && why != orders::WHY_OK && why != orders::WHY_NEEDS_THIRD) {  // a false flag waits for its empire
                ++g_hidden;
                return;
            }
            ImGui::PushID(kind * 100 + op);
            std::string line = Say_("actions.spy.op_line", {{"name", Order_Name_(kind, op)}, {"cost", Num_(orders::Cost(kind, op))},
                {"chance", Num_(orders::Estimate_Percent(kind, me, target, op))}});
            if (why != orders::WHY_OK) line += " (" + std::string(texts::Get_Utf8(orders::Why_Key(why))) + ")";
            if (why == orders::WHY_OK) {
                Bullet_(line);
            } else {
                Bullet_(line, &k_off_color);
            }
            ImGui::Indent();
            ImGui::PushStyleColor(ImGuiCol_Text, k_note_color);
            if (kind == orders::KIND_SMEAR) {
                Wrapped_(Say_("actions.spy.smear_desc", {{"turns", Num_(orders::SMEAR_PERIOD)}}));
            } else {
                Wrapped_(std::string(texts::Get_Utf8(Op_Key_(kind, op, "desc").c_str())));
            }
            ImGui::PopStyleColor();
            if (kind == orders::KIND_SPY_OP && op == spy_ops::OP_FALSE_FLAG) {
                ImGui::TextUnformatted(texts::Get_Utf8("actions.spy.blame"));
                ImGui::SameLine();
                const std::string preview = g_blame[target] >= 0 ? Empire_Name_(g_blame[target]) : std::string(texts::Get_Utf8("actions.spy.blame_none"));
                if (ImGui::BeginCombo("###blame", preview.c_str())) {
                    for (int16_t other = 0; other < MAX_PLAYERS && other < MOX::NUM_PLAYERS; ++other) {
                        if (other == me || other == target || MOX::player[other].eliminated != 0 || MOX::player[me].contact[other] == 0) continue;
                        if (ImGui::Selectable((Empire_Name_(other) + "###blame_" + std::to_string(other)).c_str(), g_blame[target] == other)) {
                            g_blame[target] = other;
                        }
                    }
                    ImGui::EndCombo();
                }
            }
            ImGui::BeginDisabled(why != orders::WHY_OK);
            if (ImGui::Button(Label_("actions.spy.button_order", "order").c_str())) {
                orders::s_order order;
                order.kind = kind;
                order.player = static_cast<int8_t>(me);
                order.target = static_cast<int8_t>(target);
                order.op = op;
                order.third = static_cast<int8_t>(third);
                orders::Add(order);
            }
            ImGui::EndDisabled();
            ImGui::Unindent();
            ImGui::PopID();
        }

        // One action on a secret the human holds: the name, the reason when it cannot be given, what it does, the button.
        void Draw_Secret_Action_(int16_t me, int32_t slot, uint8_t op) {
            const secrets::s_secret& s = secrets::Slots()[slot];
            const orders::e_why why = orders::Secret_Why(me, slot, op, -1, true);
            if (!g_show_unavailable && why != orders::WHY_OK) {
                ++g_hidden;
                return;
            }
            ImGui::PushID(op);
            std::string line = Order_Name_(orders::KIND_SECRET, op);
            if (why != orders::WHY_OK) line += " (" + std::string(texts::Get_Utf8(orders::Why_Key(why))) + ")";
            if (why == orders::WHY_OK) {
                Bullet_(line);
            } else {
                Bullet_(line, &k_off_color);
            }
            ImGui::Indent();
            ImGui::PushStyleColor(ImGuiCol_Text, k_note_color);
            const int16_t buyer = op == orders::SECRET_SELL_THIRD ? secrets::Third_Buyer(slot) : int16_t(-1);
            Wrapped_(Say_(Op_Key_(orders::KIND_SECRET, op, "desc").c_str(), {{"price", Num_(secrets::SALE_PRICE)},
                {"buyer", buyer >= 0 ? Empire_Name_(buyer) : std::string("?")}, {"percent", Num_(secrets::BLACKMAIL_PERCENT)},
                {"rumour", Num_(-(s.kind == secrets::KIND_BIOWEAPON ? reputation::ATROCITY_OPINION : secrets::RUMOUR_OPINION))},
                {"exposed", Num_(-secrets::EXPOSED_OPINION)}}));
            ImGui::PopStyleColor();
            ImGui::BeginDisabled(why != orders::WHY_OK);
            if (ImGui::Button(Label_("actions.spy.button_order", "order").c_str())) {
                orders::s_order order;
                order.kind = orders::KIND_SECRET;
                order.player = static_cast<int8_t>(me);
                order.target = static_cast<int8_t>(slot);
                order.op = op;
                orders::Add(order);
            }
            ImGui::EndDisabled();
            ImGui::Unindent();
            ImGui::PopID();
        }

        // The secrets the human holds (docs/LocalLLM/human-ui.md section 6, R3-B).
        void Draw_Secrets_(int16_t me) {
            if (!secrets::enabled) return;
            if (!ImGui::CollapsingHeader(Label_("actions.secrets.header", "spy_h_secrets").c_str(), ImGuiTreeNodeFlags_DefaultOpen)) return;
            Wrapped_(texts::Get_Utf8("actions.secrets.help"));
            bool any = false;
            for (int32_t i = 0; i < secrets::MAX_SECRETS; ++i) {
                const secrets::s_secret& s = secrets::Slots()[i];
                if (s.kind == secrets::KIND_NONE || s.kind >= secrets::KIND_COUNT || s.holder != me || !secrets::Still_True(s)) continue;
                any = true;
                ImGui::PushID(3000 + i);
                const std::string kind = Say_((std::string("actions.secrets.kind.") + k_secret_kind_keys[s.kind]).c_str(),
                    {{"victim", Empire_Name_(s.victim)}});
                Wrapped_(Say_("actions.secrets.line", {{"owner", Empire_Name_(s.owner)}, {"kind", kind}, {"age", Num_(MOX::stardate - s.learned)}}));
                for (uint8_t op = 0; op < orders::SECRET_OP_COUNT; ++op) Draw_Secret_Action_(me, i, op);
                Draw_Hidden_Count_();
                ImGui::PopID();
            }
            if (!any) Wrapped_(texts::Get_Utf8("actions.secrets.none"));
        }

        void Draw_Own_Mode_(int16_t me) {
            if (!espionage::counterintelligence) return;
            if (ImGui::CollapsingHeader(Label_("actions.spy.own_header", "spy_h_own").c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
                Wrapped_(texts::Get_Utf8("actions.spy.own_help"));
                const espionage::e_mode current = espionage::Mode(me);
                const int32_t income = std::max<int32_t>(0, MOX::player[me].surplus_bc);
                for (int32_t m = 0; m < espionage::MODE_COUNT; ++m) {
                    const std::string name = texts::Get_Utf8(k_mode_keys[m]);
                    if (ImGui::RadioButton((name + "###mode" + std::to_string(m)).c_str(), current == m)) {
                        espionage::Set_Mode(me, static_cast<espionage::e_mode>(m));
                    }
                    ImGui::Indent();
                    ImGui::PushStyleColor(ImGuiCol_Text, k_note_color);
                    Wrapped_(Say_("actions.spy.mode_detail", {{"defense", Num_(espionage::MODE_DEFENSE[m])}, {"morale", Num_(espionage::MODE_MORALE[m])},
                        {"percent", Num_(espionage::MODE_COST_PERCENT[m])}, {"bc", Num_(income * espionage::MODE_COST_PERCENT[m] / 100)}}));
                    ImGui::PopStyleColor();
                    ImGui::Unindent();
                }
            }
        }

        // Guards and the mole hunt (counterspy.h, R3): the guards are a switch that pays its first turn at once; the hunt is
        // an order whose dice are thrown at the end of the turn, after the computers' hunts.
        void Draw_Guards_And_Hunt_(int16_t me) {
            if (!counterspy::guards && !counterspy::mole_hunt) return;
            if (!ImGui::CollapsingHeader(Label_("actions.spy.guard_header", "spy_h_guard").c_str(), ImGuiTreeNodeFlags_DefaultOpen)) return;
            if (counterspy::guards) {
                ImGui::PushStyleColor(ImGuiCol_Text, k_note_color);
                Wrapped_(Say_("actions.spy.guard_help", {{"level", Num_(counterspy::GUARD_LEVEL)},
                    {"difficulty", Num_(counterspy::GUARD_DIFFICULTY)}}));
                ImGui::PopStyleColor();
                bool on = counterspy::Guarded(me);
                const bool can_switch = on || MOX::player[me].bc >= counterspy::guard_fee;
                ImGui::BeginDisabled(!can_switch);
                const std::string label = Say_("actions.spy.guard_option", {{"fee", Num_(counterspy::guard_fee)}}) + "###guard";
                if (ImGui::Checkbox(label.c_str(), &on)) counterspy::Set_Human_Guards(me, on);
                ImGui::EndDisabled();
                if (!can_switch) Note_Wrapped_(texts::Get_Utf8("actions.spy.guard_no_money"));
            }
            if (counterspy::mole_hunt) {
                ImGui::Spacing();
                Wrapped_(counterspy::Human_Suspects(me) ? Say_("actions.spy.hunt_suspicion", {{"turns", Num_(counterspy::SUSPECT_TURNS)}})
                                                        : Say_("actions.spy.hunt_no_suspicion"));
                const orders::e_why why = orders::Why_Not(orders::KIND_MOLE_HUNT, me, me, 0, -1, true);
                std::string line = Say_("actions.spy.hunt_line", {{"name", std::string(texts::Get_Utf8("actions.spy.hunt_name"))},
                    {"chance", Num_(counterspy::Hunt_Chance_Percent(me))}});
                if (why != orders::WHY_OK) line += " (" + std::string(texts::Get_Utf8(orders::Why_Key(why))) + ")";
                Bullet_(line, why == orders::WHY_OK ? nullptr : &k_off_color);
                ImGui::Indent();
                const int16_t suspect = counterspy::Suspect_Leader(me);
                ImGui::PushStyleColor(ImGuiCol_Text, k_note_color);
                Wrapped_(Say_("actions.spy.hunt_desc", {{"leader", suspect >= 0 ? text_language::To_Utf8(chronicle::Leader(suspect))
                    : std::string(texts::Get_Utf8("actions.spy.hunt_suspect_none"))}, {"turns", Num_(counterspy::HUNT_COOLDOWN)}}));
                ImGui::PopStyleColor();
                ImGui::BeginDisabled(why != orders::WHY_OK);
                if (ImGui::Button(Label_("actions.spy.button_order", "hunt_order").c_str())) {
                    orders::s_order order;
                    order.kind = orders::KIND_MOLE_HUNT;
                    order.player = static_cast<int8_t>(me);
                    order.target = static_cast<int8_t>(me);
                    orders::Add(order);
                }
                ImGui::EndDisabled();
                ImGui::Unindent();
            }
        }

        void Draw_Orders_(int16_t me) {
            if (!ImGui::CollapsingHeader(Label_("actions.spy.orders_header", "spy_h_orders").c_str(), ImGuiTreeNodeFlags_DefaultOpen)) return;
            if (orders::Count(me) == 0) {
                Wrapped_(texts::Get_Utf8("actions.spy.orders_none"));
                return;
            }
            Wrapped_(texts::Get_Utf8("actions.spy.orders_note"));
            bool seen[8] = {};
            int32_t cancel = -1;
            for (int32_t n = 0; const orders::s_order* order = orders::Nth(me, n); ++n) {
                if (order->kind == orders::KIND_MARRY || order->kind == orders::KIND_HIRE) continue;  // the Diplomacy tab lists them
                ImGui::PushID(1000 + n);
                if (order->kind == orders::KIND_MOLE_HUNT) {
                    Bullet_(Say_("actions.spy.hunt_order_line", {{"name", std::string(texts::Get_Utf8("actions.spy.hunt_name"))}}));
                } else if (order->kind == orders::KIND_SECRET) {
                    Bullet_(Say_("actions.secrets.order_line", {{"name", Order_Name_(order->kind, order->op)},
                        {"owner", Empire_Name_(secrets::Slots()[order->target].owner)}}));
                } else {
                    Bullet_(Say_("actions.spy.order_line", {{"name", Order_Name_(order->kind, order->op)}, {"target", Empire_Name_(order->target)},
                        {"cost", Num_(orders::Cost(order->kind, order->op))}}));
                }
                ImGui::SameLine();
                if (ImGui::SmallButton(Label_("actions.spy.button_cancel", "cancel").c_str())) cancel = n;
                ImGui::PopID();
                if (order->kind != orders::KIND_SECRET && order->kind != orders::KIND_MOLE_HUNT && order->target >= 0 && order->target < 8) {
                    seen[order->target] = true;
                }
            }
            for (int16_t t = 0; t < 8; ++t) {
                if (!seen[t]) continue;
                Wrapped_(Say_("actions.spy.order_left", {{"target", Empire_Name_(t)}, {"points", Num_(orders::Points_Left(me, t))}}));
            }
            if (cancel >= 0) orders::Cancel(me, cancel);  // after the list is drawn
        }

        void Draw_Spy_Tab_(int16_t me) {
            Draw_Show_Unavailable_();
            Draw_Own_Mode_(me);
            Draw_Guards_And_Hunt_(me);
            bool met = false;
            for (int16_t t = 0; t < MAX_PLAYERS && t < MOX::NUM_PLAYERS; ++t) {
                if (t == me || MOX::player[t].eliminated != 0 || MOX::player[me].contact[t] == 0) continue;
                met = true;
                ImGui::PushID(2000 + t);
                const std::string head = Say_("actions.spy.empire_line", {{"name", Empire_Name_(t)}, {"spies", Num_(BILL::Get_Their_Spy_Number(me, t))}});
                if (ImGui::CollapsingHeader((head + "###spy_empire").c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
                    if (espionage::network) {
                        Wrapped_(Say_("actions.spy.network_line", {{"points", Num_(espionage::Points(me, t))},
                            {"gain", Num_(espionage::Gain_Per_Turn(me, t))}, {"cap", Num_(espionage::network_cap)}}));
                    }
                    ImGui::TextUnformatted(texts::Get_Utf8("actions.spy.ops_header"));
                    for (int32_t op = 0; op < spy_ops::OP_COUNT; ++op) {
                        if (spy_ops::Enabled(static_cast<spy_ops::e_op>(op))) Draw_Action_(me, t, orders::KIND_SPY_OP, static_cast<uint8_t>(op));
                    }
                    if (secrets::smear) Draw_Action_(me, t, orders::KIND_SMEAR, 0);
                    Draw_Hidden_Count_();
                }
                ImGui::PopID();
            }
            if (!met) Wrapped_(texts::Get_Utf8("actions.spy.none"));
            Note_Wrapped_(texts::Get_Utf8("actions.spy.estimate_note"));
            Draw_Secrets_(me);
            Draw_Orders_(me);
        }

        // ---- the Diplomacy tab (docs/LocalLLM/human-ui.md section 6, R4-A) ----

        constexpr const char* k_dip_keys[orders::DIP_ACT_COUNT] = {"rival", "rival_drop", "pact", "pact_end", "guarantee",
            "guarantee_end", "embargo", "embargo_join", "embargo_leave", "marry", "divorce", "clause", "clause_end",
            "vassal_ask", "vassal_free", "hire_raid", "hire_arm", "proof"};
        // The last answer to an act of the human, per target (-1 none); shown under the act. A clause's answer is kept
        // with the empire it was aimed at.
        int16_t g_dip_answer[8][orders::DIP_ACT_COUNT] = {};
        int16_t g_dip_third[8][orders::DIP_ACT_COUNT] = {};
        bool g_dip_answer_ready = false;

        std::string Yes_No_(int32_t value) {
            return std::string(texts::Get_Utf8(value != 0 ? "actions.diplomacy.yes" : "actions.diplomacy.no"));
        }

        void Draw_Dip_Act_(int16_t me, int16_t target, uint8_t act, int16_t third = -1) {
            const orders::e_dip_why why = orders::Dip_Why(act, me, target, third);
            if (!g_show_unavailable && why != orders::DIP_OK && g_dip_answer[target][act] < 0) {  // an answer stays in sight
                ++g_hidden;
                return;
            }
            const std::string base = std::string("actions.diplomacy.") + k_dip_keys[act];
            ImGui::PushID(5000 + act * 16 + (third + 1));
            std::string line = Say_((base + ".name").c_str(), {{"third", Empire_Name_(third)}});
            if (why != orders::DIP_OK) line += " (" + std::string(texts::Get_Utf8(orders::Dip_Key(why))) + ")";
            if (why == orders::DIP_OK) {
                Bullet_(line);
            } else {
                Bullet_(line, &k_off_color);
            }
            ImGui::Indent();
            ImGui::PushStyleColor(ImGuiCol_Text, k_note_color);
            const bool is_marry = act == orders::DIP_MARRY;
            const bool is_clause = act == orders::DIP_CLAUSE || act == orders::DIP_CLAUSE_END;
            const int32_t percent = act == orders::DIP_RIVAL ? rivalry::strength_percent : is_marry ? covenants::MARRY_PERCENT
                : act == orders::DIP_VASSAL_ASK ? vassals::WEAK_PERCENT : embargo::penalty_percent;
            const int32_t opinion_value = act == orders::DIP_PACT ? pacts::opinion_min : act == orders::DIP_RIVAL ? rivalry::opinion_value
                : is_marry ? covenants::MARRY_FRIENDSHIP : is_clause ? covenants::SIGN_FRIENDSHIP : act == orders::DIP_VASSAL_FREE ? vassals::FAILED_OPINION
                : act == orders::DIP_DIVORCE ? covenants::BROKEN_OPINION : embargo::opinion_value;
            const bool is_hire = act == orders::DIP_HIRE_RAID || act == orders::DIP_HIRE_ARM;
            Wrapped_(Say_((base + ".desc").c_str(), {{"percent", Num_(percent)}, {"opinion", Num_(opinion_value)},
                {"max", Num_(pacts::guarantees_max)}, {"turns", Num_(is_clause ? covenants::CLAUSE_TURNS : is_hire ? world_events::HIRED_PIRATE_TURNS : embargo::min_turns)},
                {"hatred", Num_(covenants::SIGN_HATRED)}, {"tribute", Num_(vassals::VASSAL_TRIBUTE)},
                {"rumour", Num_(covenants::RUMOUR_OPINION)}, {"family", Num_(covenants::FAMILY_OPINION)},
                {"price", Num_(is_hire ? orders::Hire_Price(me, target, act == orders::DIP_HIRE_ARM) : 0)},
                {"third", Empire_Name_(third)}}));
            ImGui::PopStyleColor();
            ImGui::BeginDisabled(why != orders::DIP_OK);
            if (ImGui::Button(Label_("actions.diplomacy.button_do", "do").c_str())) {
                for (int16_t& old_answer : g_dip_answer[target]) old_answer = -1;
                g_dip_answer[target][act] = static_cast<int16_t>(orders::Dip_Do(act, me, target, third));
                g_dip_third[target][act] = third;
            }
            ImGui::EndDisabled();
            const int16_t answer = g_dip_third[target][act] == third ? g_dip_answer[target][act] : int16_t(-1);
            if (answer >= 0) {
                ImGui::SameLine();
                if (answer == orders::DIP_QUEUED) {
                    Wrapped_(texts::Get_Utf8("actions.diplomacy.answer.queued"));
                } else if (answer == orders::DIP_OK) {
                    Wrapped_(texts::Get_Utf8(act == orders::DIP_PACT ? "actions.diplomacy.answer.ok" : act == orders::DIP_VASSAL_ASK ? "actions.diplomacy.answer.vassal"
                        : act == orders::DIP_CLAUSE ? "actions.diplomacy.answer.clause" : act == orders::DIP_PROOF ? "actions.diplomacy.answer.proof"
                        : "actions.diplomacy.answer.done"));
                } else {
                    Wrapped_(Say_("actions.diplomacy.answer.refused", {{"why", std::string(texts::Get_Utf8(orders::Dip_Key(static_cast<orders::e_dip_why>(answer))))}}));
                }
            }
            ImGui::Unindent();
            ImGui::PopID();
        }

        // What is so between the human and `t` now, in words.
        void Draw_Dip_Status_(int16_t me, int16_t t) {
            if (race_habit::Enabled(t) && MOX::player[t].race < STOCK_RACE_COUNT) {
                const std::string habit = "actions.diplomacy.habit." + std::to_string(MOX::player[t].race);
                Bullet_(texts::Get_Utf8(habit.c_str()));
            }
            if (rivalry::Rival_Of(me) == t) Bullet_(Say_("actions.diplomacy.status.rival_is"));
            if (rivalry::Rival_Of(t) == me) Bullet_(Say_("actions.diplomacy.status.rival_of_us"));
            if (pacts::Has_Pact(me, t)) Bullet_(Say_("actions.diplomacy.status.pact"));
            if (pacts::Guarantees(me, t)) Bullet_(Say_("actions.diplomacy.status.guard_yours"));
            if (pacts::Guarantees(t, me)) Bullet_(Say_("actions.diplomacy.status.guard_theirs"));
            if (covenants::Spouse(me) == t) Bullet_(Say_("actions.diplomacy.status.spouse"));
            if (covenants::secret_clauses) {
                for (int32_t i = 0; i < covenants::State()->count; ++i) {
                    const covenants::s_clause& c = covenants::State()->clauses[i];
                    if (c.guarantor == me && c.protege == t) Bullet_(Say_("actions.diplomacy.status.clause", {{"third", Empire_Name_(c.target)}}));
                }
            }
            if (vassals::Is_Vassal_Of(me, t)) Bullet_(Say_("actions.diplomacy.status.overlord"));
            if (vassals::Is_Vassal_Of(t, me)) Bullet_(Say_("actions.diplomacy.status.vassal"));
            if (embargo::Active(t)) {
                std::string holders;
                for (int16_t k = 0; k < MAX_PLAYERS && k < MOX::NUM_PLAYERS; ++k) {
                    if (!embargo::Participates(k, t)) continue;
                    holders += (holders.empty() ? "" : ", ") + (k == me ? std::string(texts::Get_Utf8("actions.diplomacy.status.embargo_you")) : Empire_Name_(k));
                }
                Bullet_(Say_("actions.diplomacy.status.embargo_on", {{"holders", holders}}));
                if (embargo::Record(t)->by_council != 0) Bullet_(Say_("actions.diplomacy.status.embargo_by_council"));
            }
            if (ultimatums::enabled) {
                // An ultimatum of `t` to the human (ultimatums.h): the time left, and the tribute paid from here.
                const int32_t u = ultimatums::Find(t, me);
                if (u >= 0) {
                    const ultimatums::s_record& r = ultimatums::State()->record[u];
                    if (r.state == ultimatums::STATE_CAUSE) {
                        Bullet_(Say_("actions.diplomacy.status.ultimatum_cause",
                            {{"left", Num_(std::max(0, r.deadline + ultimatums::CAUSE_TURNS - MOX::stardate))}}));
                    } else if (r.amount <= 0) {
                        Bullet_(Say_("actions.diplomacy.status.ultimatum_classic", {{"left", Num_(std::max(0, r.deadline - MOX::stardate))}}));
                    } else {
                        Bullet_(Say_("actions.diplomacy.status.ultimatum_tribute", {{"amount", Num_(r.amount)},
                            {"left", Num_(std::max(0, r.deadline - MOX::stardate))}}));
                        ImGui::Indent();
                        ImGui::BeginDisabled(MOX::player[me].bc < r.amount);
                        const std::string label = Say_("actions.diplomacy.status.ultimatum_pay", {{"amount", Num_(r.amount)}}) + "###ult_pay";
                        if (ImGui::SmallButton(label.c_str())) ultimatums::Human_Pay(me, t);
                        ImGui::EndDisabled();
                        ImGui::Unindent();
                    }
                }
            }
            if (embargo::enabled) {
                Wrapped_(Say_("actions.diplomacy.status.treaties", {{"trade", Yes_No_(MOX::player[me].trade_treaty[t])},
                    {"research", Yes_No_(MOX::player[me].research_treaty[t])}}));
            }
        }

        // The human's pending proposals and hires (carried out in the turn, after the computers act).
        void Draw_Dip_Orders_(int16_t me) {
            int32_t cancel = -1;
            bool any = false;
            for (int32_t n = 0; const orders::s_order* order = orders::Nth(me, n); ++n) {
                if (order->kind != orders::KIND_MARRY && order->kind != orders::KIND_HIRE) continue;
                if (!any) {
                    ImGui::Separator();
                    Wrapped_(texts::Get_Utf8("actions.diplomacy.orders_header"));
                    any = true;
                }
                ImGui::PushID(6000 + n);
                const char* key = order->kind == orders::KIND_MARRY ? "actions.diplomacy.order_marry" : order->op == 1 ? "actions.diplomacy.order_hire_arm"
                    : "actions.diplomacy.order_hire_raid";
                Bullet_(Say_(key, {{"target", Empire_Name_(order->target)}}));
                ImGui::SameLine();
                if (ImGui::SmallButton(Label_("actions.spy.button_cancel", "cancel").c_str())) cancel = n;
                ImGui::PopID();
            }
            if (cancel >= 0) orders::Cancel(me, cancel);  // after the list is drawn
        }

        void Draw_Diplomacy_Tab_(int16_t me) {
            if (!g_dip_answer_ready) {
                for (auto& row : g_dip_answer) {
                    for (int16_t& value : row) value = -1;
                }
                for (auto& row : g_dip_third) {
                    for (int16_t& value : row) value = -1;
                }
                g_dip_answer_ready = true;
            }
            Wrapped_(texts::Get_Utf8("actions.diplomacy.help"));
            Draw_Show_Unavailable_();
            bool met = false;
            for (int16_t t = 0; t < MAX_PLAYERS && t < MOX::NUM_PLAYERS; ++t) {
                if (t == me || MOX::player[t].eliminated != 0 || MOX::player[me].contact[t] == 0) continue;
                met = true;
                ImGui::PushID(4000 + t);
                const std::string head = Say_("actions.diplomacy.empire_line", {{"name", Empire_Name_(t)}});
                if (ImGui::CollapsingHeader((head + "###dip_empire").c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
                    Draw_Dip_Status_(me, t);
                    if (frame_trail::enabled) Draw_Dip_Act_(me, t, orders::DIP_PROOF);
                    if (rivalry::enabled) {
                        Draw_Dip_Act_(me, t, orders::DIP_RIVAL);
                        Draw_Dip_Act_(me, t, orders::DIP_RIVAL_DROP);
                    }
                    if (pacts::enabled) {
                        Draw_Dip_Act_(me, t, orders::DIP_PACT);
                        Draw_Dip_Act_(me, t, orders::DIP_PACT_END);
                        Draw_Dip_Act_(me, t, orders::DIP_GUARANTEE);
                        Draw_Dip_Act_(me, t, orders::DIP_GUARANTEE_END);
                    }
                    if (embargo::enabled) {
                        Draw_Dip_Act_(me, t, orders::DIP_EMBARGO);
                        Draw_Dip_Act_(me, t, orders::DIP_EMBARGO_JOIN);
                        Draw_Dip_Act_(me, t, orders::DIP_EMBARGO_LEAVE);
                    }
                    if (covenants::marriages) {
                        Draw_Dip_Act_(me, t, orders::DIP_MARRY);
                        Draw_Dip_Act_(me, t, orders::DIP_DIVORCE);
                    }
                    if (covenants::secret_clauses) {
                        // The clauses with this empire, to end; and every empire it could be aimed at under the computer's terms.
                        for (int32_t i = 0; i < covenants::State()->count; ++i) {
                            const covenants::s_clause& c = covenants::State()->clauses[i];
                            if (c.guarantor == me && c.protege == t) Draw_Dip_Act_(me, t, orders::DIP_CLAUSE_END, c.target);
                        }
                        for (int16_t k = 0; k < MAX_PLAYERS && k < MOX::NUM_PLAYERS; ++k) {
                            if (orders::Dip_Why(orders::DIP_CLAUSE, me, t, k) == orders::DIP_OK) Draw_Dip_Act_(me, t, orders::DIP_CLAUSE, k);
                        }
                    }
                    if (vassals::enabled) {
                        Draw_Dip_Act_(me, t, orders::DIP_VASSAL_ASK);
                        Draw_Dip_Act_(me, t, orders::DIP_VASSAL_FREE);
                    }
                    if (world_events::hired_pirates && MOX::player[me].treaty[t] >= 4) {
                        Draw_Dip_Act_(me, t, orders::DIP_HIRE_RAID);
                        Draw_Dip_Act_(me, t, orders::DIP_HIRE_ARM);
                    }
                    Draw_Hidden_Count_();
                }
                ImGui::PopID();
            }
            if (!met) Wrapped_(texts::Get_Utf8("actions.diplomacy.none"));
            Draw_Dip_Orders_(me);
        }

        // The panel's player: the one whose screen is shown, when it is a human who may act.
        int16_t Acting_Human_(const debug_overlay::s_panel_context& context) {
            return orders::Human_Acts(context.player_id) ? context.player_id : int16_t(-1);
        }

        void Draw_Bar_(int32_t new_count) {
            ImGui::SetNextWindowPos(g_place, g_switch_place ? ImGuiCond_Always : ImGuiCond_FirstUseEver);
            g_switch_place = false;
            const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize |
                ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoCollapse;
            // As low as its text: the bar stands on every screen, and the headings and the first line of the build list begin right below.
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1.0f, 1.0f));
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6.0f, 0.0f));
            if (ImGui::Begin("###mentat_bar", nullptr, flags)) {
                const std::string text = new_count > 0
                    ? Utf8(s_text{"mentat.collapsed", {{"count", std::to_string(new_count)}}})
                    : std::string(texts::Get_Utf8("mentat.collapsed_none"));
                const bool pressed = ImGui::Button((text + "###mentat_expand").c_str());
                if (ImGui::IsItemActivated()) g_bar_origin = ImGui::GetWindowPos();
                if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                    g_bar_dragged = true;
                    const ImVec2 moved = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left);
                    ImGui::SetWindowPos(ImVec2(g_bar_origin.x + moved.x, g_bar_origin.y + moved.y));
                }
                if (pressed && !g_bar_dragged) {
                    g_collapsed = false;
                    g_switch_place = true;
                    g_refresh = true;
                }
                if (!ImGui::IsItemActive()) g_bar_dragged = false;
            }
            g_place = ImGui::GetWindowPos();
            ImGui::End();
            ImGui::PopStyleVar(4);
        }

        // In a tactical battle, while a ship waits for the player's order: what the engine would do with it, in a small window under the bar.
        // Its title folds it. A red ring marks the target, a yellow one the place whose right click turns the ship.
        void Draw_Battle_(const battle_plan::s_plan& plan) {
            const std::vector<s_text> lines = Battle_Lines(plan);
            if (lines.empty()) return;
            const ImGuiIO& io = ImGui::GetIO();
            // The game's picture stands in the middle of the window, as large as fits (platform.cpp, Ensure_Render_Presentation).
            const float scale = std::min(io.DisplaySize.x / static_cast<float>(video::g_screen_res_x), io.DisplaySize.y / static_cast<float>(video::g_screen_res_y));
            const ImVec2 corner((io.DisplaySize.x - scale * video::g_screen_res_x) / 2.0f, (io.DisplaySize.y - scale * video::g_screen_res_y) / 2.0f);
            const auto mark = [&](int32_t x, int32_t y, float radius, ImU32 color) {
                if (x < 0 || y < 0 || x >= COMBAT_GRID_VIEW_WIDTH * 20 || y >= COMBAT_GRID_VIEW_HEIGHT * 20) return;
                const ImVec2 at(corner.x + scale * x, corner.y + scale * y);
                ImGui::GetBackgroundDrawList()->AddCircle(at, radius * scale + 2.0f, IM_COL32(0, 0, 0, 200), 0, 4.0f);
                ImGui::GetBackgroundDrawList()->AddCircle(at, radius * scale + 2.0f, color, 0, 2.0f);
            };
            if (plan.order == battle_plan::e_order::FIGHT && (plan.can_shoot || plan.nearer)) {
                mark(plan.x, plan.y, static_cast<float>(plan.size), IM_COL32(255, 90, 70, 255));
            }
            const float width = std::min(io.DisplaySize.x * 0.42f, 30.0f * ImGui::GetFontSize());
            ImGui::SetNextWindowPos(ImVec2(g_place.x, g_place.y + ImGui::GetFontSize() + 6.0f), ImGuiCond_FirstUseEver);
            ImGui::SetNextWindowBgAlpha(0.72f);
            const ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoFocusOnAppearing;
            if (ImGui::Begin(Label_("mentat.battle.title", "mentat_battle").c_str(), nullptr, flags)) {
                ImGui::PushTextWrapPos(width);
                for (const s_text& line : lines) {
                    std::string words = Utf8(line);
                    for (size_t at = words.find(" %"); at != std::string::npos; at = words.find(" %", at)) words.replace(at, 1, "\xC2\xA0");  // the sign stays with its number
                    ImGui::TextUnformatted(words.c_str());
                }
                ImGui::PopTextWrapPos();
                ImGui::Dummy(ImVec2(width, 0.0f));
            }
            ImGui::End();
        }

        void Draw_Summary_(const s_summary& summary) {
            const ImVec4 head = k_head_color;
            const bool several = summary.sections.size() > 1;
            if (ImGui::CollapsingHeader(Label_("mentat.section.summary", "mentat_h_summary").c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
                for (const s_section& section : summary.sections) {
                    if (section.lines.empty()) continue;  // no heading over nothing (diplomacy before the first contact)
                    if (several) {
                        ImGui::PushStyleColor(ImGuiCol_Text, head);
                        ImGui::TextUnformatted(texts::Get_Utf8(section.title_key.c_str()));
                        ImGui::PopStyleColor();
                    }
                    for (const s_text& line : section.lines) {
                        s_text live;
                        if (Live_Text(summary.player, line, &live)) Bullet_Line_(live);
                    }
                }
            }
        }

        void Draw_Threats_(const s_summary& summary) {
            if (ImGui::CollapsingHeader(Label_("mentat.section.threats", "mentat_h_threats").c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
                if (summary.alerts.empty()) {
                    Wrapped_(texts::Get_Utf8("mentat.none_threats"));
                }
                for (const s_alert& alert : summary.alerts) {
                    Bullet_Line_(alert.text, &k_threat_color);
                    if (!alert.why.key.empty()) {
                        ImGui::Indent();
                        Note_Wrapped_(Utf8(alert.why));
                        ImGui::Unindent();
                    }
                }
            }
        }

        // The advice: each line says what to do and on which screen, and the reason follows it in words.
        void Draw_Advice_(const s_summary& summary) {
            if (ImGui::CollapsingHeader(Label_("mentat.section.advice", "mentat_h_advice").c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
                int32_t shown = 0;
                for (const s_advice& advice : summary.advice) {
                    s_text text;
                    s_text why;
                    if (!Live_Text(summary.player, advice.text, &text) || !Live_Text(summary.player, advice.why, &why)) continue;
                    ++shown;
                    Bullet_Line_(text);
                    ImGui::Indent();
                    ImGui::PushStyleColor(ImGuiCol_Text, k_note_color);
                    Wrapped_(Utf8(why));
                    ImGui::PopStyleColor();
                    ImGui::Unindent();
                }
                if (shown == 0) {
                    Wrapped_(texts::Get_Utf8("mentat.advice_none"));
                }
            }
        }

        // "Recommend" (mentat.md section 10): worked out when the button is pressed, for this turn and the panel's player;
        // Refresh works it out again after the human's changes. Kept for the session only, never saved.
        s_recommendations g_recommend;
        constexpr const char* k_area_keys[AREA_COUNT] = {"mentat.recommend.area.threats", "mentat.recommend.area.build",
            "mentat.recommend.area.ships", "mentat.recommend.area.research", "mentat.recommend.area.treaties",
            "mentat.recommend.area.spies", "mentat.recommend.area.leaders"};

        bool Recommend_Current_(const s_summary& summary) {
            return g_recommend.stardate == MOX::stardate && g_recommend.player == summary.player;
        }

        void Draw_Recommend_(const s_summary& summary) {
            const char* key = Recommend_Current_(summary) ? "mentat.recommend.refresh" : "mentat.recommend.button";
            if (ImGui::Button(Label_(key, "mentat_recommend").c_str())) {
                Build_Recommendations(summary.player, detail, &g_recommend);
                g_refresh = true;  // the summary and the advice too, on the next frame (this one draws them still)
            }
            if (!Recommend_Current_(summary)) return;
            const std::string title = texts::Expand("mentat.recommend.title", {{"turn", std::to_string(MOX::stardate - 35000)}}, true);
            if (!ImGui::CollapsingHeader((title + "###mentat_h_recommend").c_str(), ImGuiTreeNodeFlags_DefaultOpen)) return;
            Note_Wrapped_(texts::Get_Utf8("mentat.recommend.intro"));
            uint8_t area = AREA_COUNT;
            for (const s_recommendation& line : g_recommend.lines) {
                if (line.area >= AREA_COUNT) continue;
                if (line.area != area) {
                    area = line.area;
                    ImGui::PushStyleColor(ImGuiCol_Text, k_head_color);
                    ImGui::TextUnformatted(texts::Get_Utf8(k_area_keys[area]));
                    ImGui::PopStyleColor();
                }
                Bullet_Line_(line.text, line.urgent ? &k_threat_color : line.none ? &k_off_color : nullptr);
                if (!line.why.key.empty()) {
                    ImGui::Indent();
                    Note_Wrapped_(Utf8(line.why));
                    ImGui::Unindent();
                }
            }
        }

        // The mentat's own content: the Recommend button, the summary, the threats, the advice, the reckoning.
        void Draw_Mentat_Tab_(const s_summary* summary) {
            if (summary == nullptr) {
                Wrapped_(texts::Get_Utf8("mentat.waiting"));
                return;
            }
            Mark_Seen();
            Draw_Recommend_(*summary);
            Draw_Summary_(*summary);
            Draw_Threats_(*summary);
            if (mode == MODE_ADVICE) Draw_Advice_(*summary);
            if (!summary->why.empty() && ImGui::CollapsingHeader(Label_("mentat.section.why", "mentat_h_why").c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
                for (const s_text& line : summary->why) {
                    Bullet_(Utf8(line));
                }
            }
        }

        // ---- the Review tab (M3): the turning points of the game so far, with what was done before them ----

        // ---- the Chronicle tab (human-ui.md stage 1): the lines of the last turns, newest turn first, by group ----

        struct s_chronicle_turn {
            int32_t turn = 0;
            std::vector<std::string> lines[chronicle::GROUP_COUNT];
        };
        std::vector<s_chronicle_turn> g_chronicle;
        uint32_t g_chronicle_revision = 0;
        int16_t g_chronicle_player = -1;
        bool g_chronicle_built = false;

        void Build_Chronicle_(int16_t me) {
            g_chronicle.clear();
            const int32_t oldest = MOX::stardate - chronicle::PANEL_TURNS;
            for (int32_t i = chronicle::Count() - 1; i >= 0; --i) {
                const chronicle::s_entry* e = chronicle::Nth(i);
                if (e == nullptr || e->player != me || e->stardate < oldest) continue;
                const int32_t turn = e->stardate + 1 - 35000;  // shown in the window at the start of the next turn
                if (g_chronicle.empty() || g_chronicle.back().turn != turn) {
                    g_chronicle.push_back(s_chronicle_turn{});
                    g_chronicle.back().turn = turn;
                }
                g_chronicle.back().lines[e->group < chronicle::GROUP_COUNT ? e->group : 0].push_back(chronicle::Utf8(*e));
            }
            // Turns stay newest first; the lines of a turn read in their order, as in the window.
            for (s_chronicle_turn& turn : g_chronicle) {
                for (std::vector<std::string>& lines : turn.lines) std::reverse(lines.begin(), lines.end());
            }
        }

        void Draw_Chronicle_Tab_(int16_t me) {
            if (!g_chronicle_built || g_chronicle_revision != chronicle::Revision() || g_chronicle_player != me) {
                Build_Chronicle_(me);
                g_chronicle_revision = chronicle::Revision();
                g_chronicle_player = me;
                g_chronicle_built = true;
            }
            ImGui::PushStyleColor(ImGuiCol_Text, k_note_color);
            Wrapped_(texts::Expand("chronicle.tab_intro", {{"turns", std::to_string(chronicle::PANEL_TURNS)}}, true));
            ImGui::PopStyleColor();
            if (g_chronicle.empty()) {
                Wrapped_(texts::Get_Utf8("chronicle.tab_empty"));
                return;
            }
            static const char* const group_keys[chronicle::GROUP_COUNT] = {"chronicle.group.you", "chronicle.group.colonies",
                "chronicle.group.galaxy"};
            for (const s_chronicle_turn& turn : g_chronicle) {
                ImGui::Spacing();
                ImGui::PushStyleColor(ImGuiCol_Text, k_head_color);
                Wrapped_(texts::Expand("chronicle.tab_turn", {{"turn", std::to_string(turn.turn)}}, true));
                ImGui::PopStyleColor();
                for (int32_t g = 0; g < chronicle::GROUP_COUNT; ++g) {
                    if (turn.lines[g].empty()) continue;
                    ImGui::PushStyleColor(ImGuiCol_Text, g == chronicle::GROUP_YOU ? k_threat_color : k_note_color);
                    Wrapped_(texts::Get_Utf8(group_keys[g]));
                    ImGui::PopStyleColor();
                    for (const std::string& line : turn.lines[g]) Bullet_(line);
                }
            }
        }

        // ---- the Why tab (human-ui.md stage 5): what the others hold for and against you, your titles, your leaders'
        // loyalty, your colonies' stability, the council's expected votes. Read only, from what the empire knows. ----

        constexpr ImVec4 k_good_color = ImVec4(0.55f, 0.95f, 0.55f, 1.0f);

        std::string Signed_(int32_t value) {
            return (value > 0 ? "+" : "") + std::to_string(value);
        }

        std::string Empire_Utf8_(int32_t player) {
            return text_language::To_Utf8(chronicle::Empire(player));
        }

        void Why_Heading_(const char* key, const texts::t_args& args = {}) {
            ImGui::Spacing();
            ImGui::PushStyleColor(ImGuiCol_Text, k_head_color);
            Wrapped_(texts::Expand(key, args, true));
            ImGui::PopStyleColor();
        }

        bool Known_(int16_t me, int32_t other) {
            return other != me && other >= 0 && other < std::clamp<int32_t>(MOX::NUM_PLAYERS, 0, MAX_PLAYERS) &&
                MOX::player[other].eliminated == 0 && MOX::player[me].contact[other] != 0;
        }

        void Why_Opinions_(int16_t me) {
            Why_Heading_("why.opinion.head");
            bool any = false;
            for (int16_t o = 0; o < std::clamp<int32_t>(MOX::NUM_PLAYERS, 0, MAX_PLAYERS); ++o) {
                if (!Known_(me, o)) continue;
                any = true;
                const int32_t total = opinion::Relations(o, me);
                ImGui::PushStyleColor(ImGuiCol_Text, total < 0 ? k_threat_color : k_good_color);
                Wrapped_(texts::Expand("why.opinion.empire", {{"name", Empire_Utf8_(o)}, {"value", Signed_(total)}}, true));
                ImGui::PopStyleColor();
                // The game's own relations (treaties, war, envoys), then the reasons of the opinions, then the titles:
                // their sum is the total, kept within -100..100.
                const int32_t classic = MOX::player[o].relations[me];
                if (classic != 0) {
                    Bullet_(texts::Expand("why.opinion.base", {{"value", Signed_(classic)}}, true), classic < 0 ? &k_threat_color : &k_good_color);
                }
                std::vector<std::pair<int32_t, int32_t>> reasons;  // value, reason
                for (int32_t r = 0; r < opinion::REASON_RESERVED_30; ++r) {
                    const int32_t value = opinion::Modifier(o, me, static_cast<opinion::e_reason>(r));
                    if (value != 0) reasons.emplace_back(value, r);
                }
                std::sort(reasons.begin(), reasons.end(), [](const auto& a, const auto& b) { return std::abs(a.first) > std::abs(b.first); });
                for (const auto& [value, r] : reasons) {
                    const std::string key = "mentat.reason." + std::to_string(r);
                    Bullet_(texts::Expand("why.opinion.line", {{"value", Signed_(value)}, {"reason", texts::Get_Utf8(key.c_str())}}, true),
                        value < 0 ? &k_threat_color : &k_good_color);
                }
                const int32_t bias = reputation::Relations_Bias(o, me);
                if (bias != 0) {
                    Bullet_(texts::Expand("why.opinion.titles", {{"value", Signed_(bias)}}, true), bias < 0 ? &k_threat_color : &k_good_color);
                }
                if (classic == 0 && reasons.empty() && bias == 0) Bullet_(texts::Get_Utf8("why.opinion.nothing"));
            }
            if (!any) Wrapped_(texts::Get_Utf8("why.opinion.nobody"));
        }

        std::string Title_List_(uint32_t titles) {
            std::string out;
            for (int32_t t = 0; t < reputation::TITLE_COUNT; ++t) {
                if ((titles & (1u << t)) == 0) continue;
                const std::string key = "why.title." + std::to_string(t) + ".name";
                if (!out.empty()) out += ", ";
                out += texts::Get_Utf8(key.c_str());
            }
            return out;
        }

        void Why_Titles_(int16_t me) {
            Why_Heading_("why.titles.head");
            const uint32_t mine = reputation::Titles(me);
            if (mine == 0) {
                Wrapped_(texts::Get_Utf8("why.titles.none"));
            } else {
                Wrapped_(texts::Get_Utf8("why.titles.yours"));
                for (int32_t t = 0; t < reputation::TITLE_COUNT; ++t) {
                    if ((mine & (1u << t)) == 0) continue;
                    const std::string name = "why.title." + std::to_string(t) + ".name";
                    const std::string what = "why.title." + std::to_string(t) + ".what";
                    const bool stain = t == reputation::TITLE_OATHBREAKER || t == reputation::TITLE_KINGSLAYER ||
                        t == reputation::TITLE_ATROCITIES || t == reputation::TITLE_HOSPITALITY_BREAKER;
                    Bullet_(std::string(texts::Get_Utf8(name.c_str())) + ": " + texts::Get_Utf8(what.c_str()), stain ? &k_threat_color : &k_good_color);
                }
            }
            for (int16_t o = 0; o < std::clamp<int32_t>(MOX::NUM_PLAYERS, 0, MAX_PLAYERS); ++o) {
                if (!Known_(me, o)) continue;
                const uint32_t titles = reputation::Titles(o);
                if (titles != 0) Bullet_(texts::Expand("why.titles.other", {{"name", Empire_Utf8_(o)}, {"titles", Title_List_(titles)}}, true));
            }
        }

        void Why_Leaders_(int16_t me) {
            Why_Heading_("why.leaders.head");
            std::vector<std::pair<int32_t, int16_t>> held;  // loyalty, leader
            for (int16_t l = 0; MOX::leaders != nullptr && l < MAX_LEADERS; ++l) {
                if (MOX::leaders[l].player_index != me) continue;
                const int32_t value = loyalty::Of(l);
                if (value != loyalty::UNTRACKED) held.emplace_back(value, l);
            }
            std::sort(held.begin(), held.end());
            if (held.empty()) Wrapped_(texts::Get_Utf8("why.leaders.none"));
            for (const auto& [value, l] : held) {
                const texts::t_args args = {{"name", text_language::To_Utf8(chronicle::Leader(l))}, {"value", std::to_string(value)}};
                const bool low = value < WHY_LOW_LOYALTY;
                Bullet_(texts::Expand(low ? "why.leaders.low" : "why.leaders.line", args, true), low ? &k_threat_color : nullptr);
            }
        }

        void Why_Colonies_(int16_t me) {
            Why_Heading_("why.colonies.head", {{"threshold", std::to_string(stability::rebellion_threshold)}});
            std::vector<std::pair<int32_t, int16_t>> held;  // stability, colony
            for (int16_t c = 0; MOX::colony != nullptr && c < MOX::NUM_COLONIES; ++c) {
                if (MOX::colony[c].owner == me) held.emplace_back(stability::Of(c), c);
            }
            std::sort(held.begin(), held.end());
            if (held.empty()) Wrapped_(texts::Get_Utf8("why.colonies.none"));
            for (const auto& [value, c] : held) {
                char planet_name[64] = {};
                const int32_t planet = MOX::colony[c].planet;
                if (planet >= 0 && planet < MAX_PLANETS) HACCESS::Do_Get_Planet_Name(static_cast<int16_t>(planet), planet_name, 0);
                const std::string star = text_language::To_Utf8(planet_name[0] != 0 ? std::string(planet_name) : chronicle::Colony(c));
                if (value > stability::rebellion_threshold) {
                    Bullet_(texts::Expand("why.colonies.line", {{"star", star}, {"value", Signed_(value)}}, true), value < 0 ? &k_threat_color : nullptr);
                    continue;
                }
                const int16_t leaning = stability::Leaning_Neighbour(c);
                if (leaning >= 0) {
                    Bullet_(texts::Expand("why.colonies.leaning", {{"star", star}, {"value", Signed_(value)}, {"name", Empire_Utf8_(leaning)}}, true),
                        &k_threat_color);
                } else {
                    Bullet_(texts::Expand("why.colonies.unrest", {{"star", star}, {"value", Signed_(value)}}, true), &k_threat_color);
                }
            }
        }

        void Why_Council_(int16_t me) {
            uint8_t nominee[2] = {0, 0};
            if (!council::Predict_Nominees(nominee)) return;
            Why_Heading_("why.council.head", {{"a", Empire_Utf8_(nominee[0])}, {"b", Empire_Utf8_(nominee[1])}});
            ImGui::PushStyleColor(ImGuiCol_Text, k_note_color);
            Wrapped_(texts::Get_Utf8("why.council.note"));
            ImGui::PopStyleColor();
            for (int16_t m = 0; m < std::clamp<int32_t>(MOX::NUM_PLAYERS, 0, MAX_PLAYERS); ++m) {
                if (m == me || MOX::player[m].eliminated != 0 || MOX::player[m].objectives == PLAYER_OBJECTIVE_HUMAN) continue;
                const int32_t votes = council::Get_Num_Votes(static_cast<uint8_t>(m));
                if (votes <= 0) continue;
                // Vote_Check casts the vote when Random(200) <= score: the chance is about score / 2 percent.
                const int32_t a = m == nominee[0] ? 100 : std::clamp<int32_t>(council::Vote_Score(nominee[0], m, nominee[1]), 0, 200) / 2;
                const int32_t b = m == nominee[1] ? 100 : std::clamp<int32_t>(council::Vote_Score(nominee[1], m, nominee[0]), 0, 200) / 2;
                Bullet_(texts::Expand("why.council.member", {{"name", Empire_Utf8_(m)}, {"votes", std::to_string(votes)},
                    {"a", Empire_Utf8_(nominee[0])}, {"pa", std::to_string(a)}, {"b", Empire_Utf8_(nominee[1])}, {"pb", std::to_string(b)}}, true));
            }
        }

        void Draw_Why_Tab_(int16_t me) {
            ImGui::PushStyleColor(ImGuiCol_Text, k_note_color);
            Wrapped_(texts::Get_Utf8("why.intro"));
            ImGui::PopStyleColor();
            bool any = false;
            if (opinion::enabled) {
                Why_Opinions_(me);
                any = true;
            }
            if (reputation::enabled) {
                Why_Titles_(me);
                any = true;
            }
            if (loyalty::enabled) {
                Why_Leaders_(me);
                any = true;
            }
            if (stability::enabled) {
                Why_Colonies_(me);
                any = true;
            }
            Why_Council_(me);
            if (!any) Wrapped_(texts::Get_Utf8("why.nothing_on"));
        }

        void Draw_Review_Tab_() {
            if (g_review_revision != review::Revision()) {
                review::Build_Review(&g_review);
                g_review_revision = review::Revision();
            }
            ImGui::PushStyleColor(ImGuiCol_Text, k_note_color);
            Wrapped_(texts::Get_Utf8("mentat.review.intro"));
            ImGui::PopStyleColor();
            if (g_review.ended != review::END_NONE) {
                ImGui::PushStyleColor(ImGuiCol_Text, g_review.ended == review::END_WON ? k_head_color : k_threat_color);
                Wrapped_(texts::Get_Utf8(g_review.ended == review::END_WON ? "mentat.review.won" : "mentat.review.lost"));
                ImGui::PopStyleColor();
            }
            if (g_review.records == 0) {
                Wrapped_(texts::Get_Utf8("mentat.review.empty"));
                return;
            }
            Wrapped_(texts::Expand("mentat.review.count",
                {{"n", std::to_string(g_review.records)}, {"from", std::to_string(g_review.first_turn)}, {"to", std::to_string(g_review.last_turn)}}, true));
            if (g_review.entries.empty()) {
                Wrapped_(texts::Get_Utf8("mentat.review.no_points"));
                return;
            }
            for (const review::s_entry& entry : g_review.entries) {
                ImGui::Spacing();
                ImGui::PushStyleColor(ImGuiCol_Text, k_head_color);
                Wrapped_(texts::Expand("mentat.review.entry", {{"turn", std::to_string(entry.turn)}, {"what", Utf8(entry.what)}}, true));
                ImGui::PopStyleColor();
                Bullet_(Utf8(entry.changed));
                Bullet_(Utf8(entry.done));
            }
        }

        // ---- the Help tab (M2c): the new mechanics that are on in this game, by category, each a collapsible title ----

        void Draw_Help_Tab_() {
            const std::vector<s_help_group> groups = Enabled_Mechanics();
            Wrapped_(Utf8(s_text{"mechanics.ui.count", {{"n", std::to_string(Enabled_Mechanic_Count())}}, {}}));
            ImGui::PushStyleColor(ImGuiCol_Text, k_note_color);
            Wrapped_(texts::Get_Utf8("mechanics.ui.intro"));
            ImGui::PopStyleColor();
            if (groups.empty()) {
                Wrapped_(texts::Get_Utf8("mechanics.ui.none"));
                g_focus_mechanic.clear();
                return;
            }
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::InputTextWithHint("###help_search", texts::Get_Utf8("mechanics.ui.search"), g_help_search, sizeof(g_help_search));
            const std::string query = g_help_search;
            bool any = false;
            for (const s_help_group& group : groups) {
                bool heading = false;
                for (const std::string& mechanic : group.mechanics) {
                    const std::string title = texts::Get_Utf8(("mechanics." + mechanic + ".title").c_str());
                    if (!Title_Matches(title, query)) continue;
                    any = true;
                    if (!heading) {
                        heading = true;
                        ImGui::PushStyleColor(ImGuiCol_Text, k_head_color);
                        ImGui::TextUnformatted(texts::Get_Utf8(("mechanics.category." + group.category).c_str()));
                        ImGui::PopStyleColor();
                    }
                    const bool target = g_focus_mechanic == mechanic;
                    if (target) ImGui::SetNextItemOpen(true, ImGuiCond_Always);
                    if (ImGui::CollapsingHeader((title + "###help_" + mechanic).c_str())) {
                        Wrapped_(texts::Get_Utf8(("mechanics." + mechanic + ".body").c_str()));
                    }
                    if (target) {
                        ImGui::SetScrollHereY(0.0f);
                        g_focus_mechanic.clear();
                    }
                }
            }
            if (!any) Wrapped_(texts::Get_Utf8("mechanics.ui.no_match"));
            g_focus_mechanic.clear();  // a mechanic that is not listed (off) is not shown
        }

        // A tab's content scrolls in its own region under the tab bar, so the tabs stay in view (ImGui::EndChild
        // always follows, whatever this returns).
        // A click on the title bar folds the window or opens it again, as the arrow does: the whole title bar, as windows
        // usually behave. Not a drag (that moves the window), not on the arrow or the close button (items). A double
        // click is ImGui's own fold (on its second press), so a single click acts once the double-click time has passed
        // with no second press (ImGui's way to tell them apart): one fold or one opening each, however fast the clicks.
        // Between Begin and End, folded or not, every frame the window is drawn.
        bool g_title_click = false;

        void Fold_On_Title_Click_() {
            const ImGuiIO& io = ImGui::GetIO();
            const ImGuiMouseButton left = ImGuiMouseButton_Left;
            if (ImGui::IsMouseClicked(left)) g_title_click = false;  // a new press forgets an earlier click
            if (ImGui::IsMouseReleased(left)) {
                const ImVec2 min = ImGui::GetWindowPos();
                const ImVec2 max(min.x + ImGui::GetWindowWidth(), min.y + ImGui::GetFrameHeight());
                const auto on_title = [&](const ImVec2& p) { return p.x >= min.x && p.x < max.x && p.y >= min.y && p.y < max.y; };
                g_title_click = io.MouseClickedLastCount[left] == 1 &&
                    io.MouseDragMaxDistanceSqr[left] <= io.MouseDragThreshold * io.MouseDragThreshold &&
                    !ImGui::IsAnyItemHovered() && ImGui::IsWindowHovered() && on_title(io.MouseClickedPos[left]) && on_title(io.MousePos);
            }
            if (g_title_click && ImGui::IsMouseReleasedWithDelay(left, io.MouseDoubleClickTime)) {
                g_title_click = false;
                ImGui::SetWindowCollapsed(!ImGui::IsWindowCollapsed());
            }
        }

        bool Begin_Tab_Content_(const char* id) {
            return ImGui::BeginChild(id, ImVec2(0.0f, 0.0f), ImGuiChildFlags_None, ImGuiWindowFlags_None);
        }

        // The summary and the advice are of the turn's start, and the human acts within the turn (a research picked,
        // a queue filled, ships sent): they are worked out again whenever the window opens, comes back from the bar or
        // its screen changes (back from the research or colony screen), and so is a Recommend list of this turn.
        void Refresh_Content_() {
            Refresh();
            const s_summary* summary = Current();
            if (summary != nullptr && Recommend_Current_(*summary)) Build_Recommendations(summary->player, detail, &g_recommend);
        }

        void Draw_Window_(const debug_overlay::s_panel_context& context) {
            const bool opened = debug_overlay::Take_Mentat_Opened();
            Fold_For_Turn_Windows_(opened, context.screen_id);
            Fold_For_Screen_(opened, context.screen_id);
            panel_folded = g_collapsed && !g_unfold && !g_screen_unfold;
            if (opened || g_refresh || context.screen_entered) {
                g_refresh = false;
                Refresh_Content_();
            }
            const s_summary* summary = Current();
            const int32_t new_count = New_Count();
            battle_plan::listening = Available();
            if (battle_plan::listening) Draw_Battle_(battle_plan::Told());
            if (g_collapsed) {
                Draw_Bar_(new_count);
                return;
            }
            const ImGuiIO& io = ImGui::GetIO();
            ImGui::SetNextWindowPos(g_place, g_switch_place ? ImGuiCond_Always : ImGuiCond_FirstUseEver);
            // Back from the bar or opened by a situation: the whole window, even when its title bar had folded it.
            if (g_switch_place) ImGui::SetNextWindowCollapsed(false, ImGuiCond_Always);
            g_switch_place = false;
            // The first size grows with the text (the font was 18 units when these sizes were chosen) and with the
            // window: the tabs and their lists need room, so a large window gets a large panel (45 % x 80 %).
            const float text_scale = std::max(1.0f, ImGui::GetFontSize() / 18.0f);
            ImGui::SetNextWindowSize(ImVec2(std::min(std::max(380.0f * text_scale, io.DisplaySize.x * 0.45f), io.DisplaySize.x - 16.0f),
                                         std::min(std::max(320.0f * text_scale, io.DisplaySize.y * 0.80f), io.DisplaySize.y - 16.0f)),
                ImGuiCond_FirstUseEver);
            ImGui::SetNextWindowSizeConstraints(ImVec2(std::min(220.0f * text_scale, io.DisplaySize.x), 80.0f),
                ImVec2(io.DisplaySize.x, io.DisplaySize.y));
            ImGui::PushStyleVar(ImGuiStyleVar_DisabledAlpha, 0.35f);  // a disabled button reads clearly as one
            bool open = true;
            const bool shown = ImGui::Begin(Label_("mentat.title", "mentat_window").c_str(), &open);
            Fold_On_Title_Click_();
            g_place = ImGui::GetWindowPos();  // also while folded by the title bar: a folded window may be dragged too
            if (shown) {
                if (ImGui::Button(Label_("mentat.button.collapse", "mentat_collapse").c_str())) {
                    g_collapsed = true;
                    g_switch_place = true;
                }
                ImGui::SameLine();
                ImGui::TextColored(k_note_color, "%s", texts::Get_Utf8(mentat::shown ? "mentat.hint_fold" : "mentat.hint"));  // not the local `shown`
                ImGui::Separator();
                if (ImGui::BeginTabBar("###panel_tabs")) {
                    if (ImGui::BeginTabItem(Label_("actions.tab.mentat", "tab_mentat").c_str())) {
                        if (Begin_Tab_Content_("###content_mentat")) {
                            if (Available()) {
                                Draw_Mentat_Tab_(summary);
                            } else {
                                Wrapped_(texts::Get_Utf8("actions.mentat_off"));
                            }
                        }
                        ImGui::EndChild();
                        ImGui::EndTabItem();
                    }
                    if (chronicle::Panel_Available() && ImGui::BeginTabItem(Label_("chronicle.tab", "tab_chronicle").c_str())) {
                        if (Begin_Tab_Content_("###content_chronicle")) {
                            const int16_t me = Acting_Human_(context);
                            if (me >= 0) {
                                Draw_Chronicle_Tab_(me);
                            } else {
                                Wrapped_(texts::Get_Utf8("actions.no_human"));
                            }
                        }
                        ImGui::EndChild();
                        ImGui::EndTabItem();
                    }
                    if (orders::Panel_Available() && ImGui::BeginTabItem(Label_("actions.tab.spy", "tab_spy").c_str())) {
                        if (Begin_Tab_Content_("###content_spy")) {
                            const int16_t me = Acting_Human_(context);
                            if (me >= 0) {
                                Draw_Spy_Tab_(me);
                            } else {
                                Wrapped_(texts::Get_Utf8("actions.no_human"));
                            }
                        }
                        ImGui::EndChild();
                        ImGui::EndTabItem();
                    }
                    if (orders::Panel_Available() && ImGui::BeginTabItem(Label_("actions.tab.diplomacy", "tab_diplomacy").c_str())) {
                        if (Begin_Tab_Content_("###content_diplomacy")) {
                            const int16_t me = Acting_Human_(context);
                            if (me >= 0) {
                                Draw_Diplomacy_Tab_(me);
                            } else {
                                Wrapped_(texts::Get_Utf8("actions.no_human"));
                            }
                        }
                        ImGui::EndChild();
                        ImGui::EndTabItem();
                    }
                    if (Panel_Available_() && ImGui::BeginTabItem(Label_("why.tab", "tab_why").c_str())) {
                        if (Begin_Tab_Content_("###content_why")) {
                            const int16_t me = Acting_Human_(context);
                            if (me >= 0) {
                                Draw_Why_Tab_(me);
                            } else {
                                Wrapped_(texts::Get_Utf8("actions.no_human"));
                            }
                        }
                        ImGui::EndChild();
                        ImGui::EndTabItem();
                    }
                    // M3: the review of the game; it opens by itself once when the game ends.
                    if (Available() && ImGui::BeginTabItem(Label_("mentat.review.tab", "tab_review").c_str(),
                            nullptr, g_select_review ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None)) {
                        g_select_review = false;
                        if (Begin_Tab_Content_("###content_review")) Draw_Review_Tab_();
                        ImGui::EndChild();
                        ImGui::EndTabItem();
                    }
                    // M2c: the Help tab is always there; a click on a "?" brings it to the front at its mechanic.
                    if (ImGui::BeginTabItem(Label_("mechanics.ui.tab", "tab_help").c_str(),
                            nullptr, g_focus_mechanic.empty() ? ImGuiTabItemFlags_None : ImGuiTabItemFlags_SetSelected)) {
                        if (Begin_Tab_Content_("###content_help")) Draw_Help_Tab_();
                        ImGui::EndChild();
                        ImGui::EndTabItem();
                    }
                    ImGui::EndTabBar();
                }
            }
            ImGui::End();
            ImGui::PopStyleVar();
            if (!open) {
                debug_overlay::Set_Mentat_Visible(false);
            }
        }

        struct s_registration {
            s_registration() {
                debug_overlay::Register_Mentat_Window(Panel_Available_, Take_Open_, On_Key_, Draw_Window_);
            }
        } g_registration;
    } // namespace

} // namespace mentat
#endif
