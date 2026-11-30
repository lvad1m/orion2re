#include "pch.h"

#include "game/debug_overlay.h"
#include "game/mentat.h"
#include "game/texts.h"

#include "game/espionage.h"
#include "game/orders.h"
#include "game/reputation.h"
#include "game/secrets.h"
#include "game/spy_ops.h"
#include "game/text_language.h"

#if defined(ORION2RE_ENABLE_DEBUG_OVERLAY)
#include <imgui.h>

// The mentat's window (docs/LocalLLM/mentat.md section 4): a Dear ImGui window of the overlay that works with the debugger
// off. F11 toggles it (debug_overlay.cpp), it opens itself as the settings say (mentat::Take_Open_Request), it can be
// moved, scrolled, closed with its X and collapsed to a one-line bar "Mentat: N new". The mentat tab only draws what
// mentat.cpp built; it changes nothing in the game. With events human_actions on the window has the tabs Mentat | Espionage |
// Diplomacy (docs/LocalLLM/human-ui.md section 6): the Espionage tab gives the human's orders through orders.h (the same
// functions and checks a computer uses) and sets the counterintelligence mode at once. The window's place and state are
// kept in memory for the session only.
namespace mentat {

    namespace {
        bool g_collapsed = false;
        bool g_switch_place = false;
        ImVec2 g_place = ImVec2(8.0f, 8.0f);

        constexpr ImVec4 k_threat_color = ImVec4(1.0f, 0.55f, 0.45f, 1.0f);
        constexpr ImVec4 k_head_color = ImVec4(0.55f, 0.8f, 1.0f, 1.0f);

        // The window is there when the mentat is on or the human's actions are on.
        bool Panel_Available_() {
            return Available() || orders::Panel_Available();
        }

        bool Take_Open_() {
            if (!Available() || !Take_Open_Request()) {
                return false;
            }
            g_collapsed = false;  // a situation that calls for attention opens the whole window
            g_switch_place = true;
            return true;
        }

        void Wrapped_(const std::string& text) {
            ImGui::TextWrapped("%s", text.c_str());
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

        // One action line: the name, the cost and the chance, the reason when it cannot be given, its description and
        // the button that queues it.
        void Draw_Action_(int16_t me, int16_t target, uint8_t kind, uint8_t op) {
            const int16_t third = kind == orders::KIND_SPY_OP && op == spy_ops::OP_FALSE_FLAG ? g_blame[target] : int16_t(-1);
            const orders::e_why why = orders::Why_Not(kind, me, target, op, third, true);
            ImGui::PushID(kind * 100 + op);
            std::string line = Say_("actions.spy.op_line", {{"name", Order_Name_(kind, op)}, {"cost", Num_(orders::Cost(kind, op))},
                {"chance", Num_(orders::Estimate_Percent(kind, me, target, op))}});
            if (why != orders::WHY_OK) line += " (" + std::string(texts::Get_Utf8(orders::Why_Key(why))) + ")";
            if (why == orders::WHY_OK) {
                Bullet_(line);
            } else {
                const ImVec4 grey = ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
                Bullet_(line, &grey);
            }
            ImGui::Indent();
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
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
            ImGui::PushID(op);
            std::string line = Order_Name_(orders::KIND_SECRET, op);
            if (why != orders::WHY_OK) line += " (" + std::string(texts::Get_Utf8(orders::Why_Key(why))) + ")";
            if (why == orders::WHY_OK) {
                Bullet_(line);
            } else {
                const ImVec4 grey = ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
                Bullet_(line, &grey);
            }
            ImGui::Indent();
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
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
                    const std::string text = Say_("actions.spy.mode_option", {{"name", std::string(texts::Get_Utf8(k_mode_keys[m]))},
                        {"defense", Num_(espionage::MODE_DEFENSE[m])}, {"morale", Num_(espionage::MODE_MORALE[m])},
                        {"percent", Num_(espionage::MODE_COST_PERCENT[m])}, {"bc", Num_(income * espionage::MODE_COST_PERCENT[m] / 100)}});
                    if (ImGui::RadioButton((text + "###mode" + std::to_string(m)).c_str(), current == m)) {
                        espionage::Set_Mode(me, static_cast<espionage::e_mode>(m));
                    }
                }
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
                ImGui::PushID(1000 + n);
                if (order->kind == orders::KIND_SECRET) {
                    Bullet_(Say_("actions.secrets.order_line", {{"name", Order_Name_(order->kind, order->op)},
                        {"owner", Empire_Name_(secrets::Slots()[order->target].owner)}}));
                } else {
                    Bullet_(Say_("actions.spy.order_line", {{"name", Order_Name_(order->kind, order->op)}, {"target", Empire_Name_(order->target)},
                        {"cost", Num_(orders::Cost(order->kind, order->op))}}));
                }
                ImGui::SameLine();
                if (ImGui::SmallButton(Label_("actions.spy.button_cancel", "cancel").c_str())) cancel = n;
                ImGui::PopID();
                if (order->kind != orders::KIND_SECRET && order->target >= 0 && order->target < 8) seen[order->target] = true;
            }
            for (int16_t t = 0; t < 8; ++t) {
                if (!seen[t]) continue;
                Wrapped_(Say_("actions.spy.order_left", {{"target", Empire_Name_(t)}, {"points", Num_(orders::Points_Left(me, t))}}));
            }
            if (cancel >= 0) orders::Cancel(me, cancel);  // after the list is drawn
        }

        void Draw_Spy_Tab_(int16_t me) {
            Draw_Own_Mode_(me);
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
                }
                ImGui::PopID();
            }
            if (!met) Wrapped_(texts::Get_Utf8("actions.spy.none"));
            ImGui::TextDisabled("%s", texts::Get_Utf8("actions.spy.estimate_note"));
            Draw_Secrets_(me);
            Draw_Orders_(me);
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
            if (ImGui::Begin("###mentat_bar", nullptr, flags)) {
                const std::string text = new_count > 0
                    ? Utf8(s_text{"mentat.collapsed", {{"count", std::to_string(new_count)}}})
                    : std::string(texts::Get_Utf8("mentat.collapsed_none"));
                if (ImGui::Button((text + "###mentat_expand").c_str())) {
                    g_collapsed = false;
                    g_switch_place = true;
                }
                g_place = ImGui::GetWindowPos();
            }
            ImGui::End();
        }

        void Draw_Summary_(const s_summary& summary) {
            const ImVec4 head = k_head_color;
            const bool several = summary.sections.size() > 1;
            if (ImGui::CollapsingHeader(Label_("mentat.section.summary", "mentat_h_summary").c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
                for (const s_section& section : summary.sections) {
                    if (several) {
                        ImGui::PushStyleColor(ImGuiCol_Text, head);
                        ImGui::TextUnformatted(texts::Get_Utf8(section.title_key.c_str()));
                        ImGui::PopStyleColor();
                    }
                    for (const s_text& line : section.lines) {
                        Bullet_(Utf8(line));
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
                    Bullet_(Utf8(alert.text), &k_threat_color);
                }
            }
        }

        // The advice: each line says what to do and on which screen, and the reason follows it in words.
        void Draw_Advice_(const s_summary& summary) {
            if (ImGui::CollapsingHeader(Label_("mentat.section.advice", "mentat_h_advice").c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
                if (summary.advice.empty()) {
                    Wrapped_(texts::Get_Utf8("mentat.advice_none"));
                }
                for (const s_advice& advice : summary.advice) {
                    Bullet_(Utf8(advice.text));
                    ImGui::Indent();
                    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                    Wrapped_(Utf8(advice.why));
                    ImGui::PopStyleColor();
                    ImGui::Unindent();
                }
            }
        }

        // The mentat's own content: the summary, the threats, the advice, the reckoning.
        void Draw_Mentat_Tab_(const s_summary* summary) {
            if (summary == nullptr) {
                Wrapped_(texts::Get_Utf8("mentat.waiting"));
                return;
            }
            Mark_Seen();
            Draw_Summary_(*summary);
            Draw_Threats_(*summary);
            if (mode == MODE_ADVICE) Draw_Advice_(*summary);
            if (summary->detail >= DETAIL_DETAILED && ImGui::CollapsingHeader(Label_("mentat.section.why", "mentat_h_why").c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
                for (const s_text& line : summary->why) {
                    Bullet_(Utf8(line));
                }
            }
        }

        void Draw_Window_(const debug_overlay::s_panel_context& context) {
            const s_summary* summary = Current();
            const int32_t new_count = New_Count();
            if (g_collapsed) {
                Draw_Bar_(new_count);
                return;
            }
            const ImGuiIO& io = ImGui::GetIO();
            ImGui::SetNextWindowPos(g_place, g_switch_place ? ImGuiCond_Always : ImGuiCond_FirstUseEver);
            g_switch_place = false;
            ImGui::SetNextWindowSize(ImVec2(std::min(380.0f, io.DisplaySize.x - 16.0f), std::min(320.0f, io.DisplaySize.y - 16.0f)), ImGuiCond_FirstUseEver);
            ImGui::SetNextWindowSizeConstraints(ImVec2(220.0f, 80.0f), ImVec2(io.DisplaySize.x, io.DisplaySize.y));
            bool open = true;
            if (ImGui::Begin(Label_("mentat.title", "mentat_window").c_str(), &open)) {
                g_place = ImGui::GetWindowPos();
                if (ImGui::Button(Label_("mentat.button.collapse", "mentat_collapse").c_str())) {
                    g_collapsed = true;
                    g_switch_place = true;
                }
                ImGui::SameLine();
                ImGui::TextDisabled("%s", texts::Get_Utf8("mentat.hint"));
                ImGui::Separator();
                if (!orders::Panel_Available()) {
                    Draw_Mentat_Tab_(summary);  // no action tabs: the window is the mentat's alone, as it always was
                } else if (ImGui::BeginTabBar("###panel_tabs")) {
                    if (ImGui::BeginTabItem(Label_("actions.tab.mentat", "tab_mentat").c_str())) {
                        if (Available()) {
                            Draw_Mentat_Tab_(summary);
                        } else {
                            Wrapped_(texts::Get_Utf8("actions.mentat_off"));
                        }
                        ImGui::EndTabItem();
                    }
                    if (ImGui::BeginTabItem(Label_("actions.tab.spy", "tab_spy").c_str())) {
                        const int16_t me = Acting_Human_(context);
                        if (me >= 0) {
                            Draw_Spy_Tab_(me);
                        } else {
                            Wrapped_(texts::Get_Utf8("actions.no_human"));
                        }
                        ImGui::EndTabItem();
                    }
                    if (ImGui::BeginTabItem(Label_("actions.tab.diplomacy", "tab_diplomacy").c_str())) {
                        Wrapped_(texts::Get_Utf8("actions.diplomacy_soon"));
                        ImGui::EndTabItem();
                    }
                    ImGui::EndTabBar();
                }
            }
            ImGui::End();
            if (!open) {
                debug_overlay::Set_Mentat_Visible(false);
            }
        }

        struct s_registration {
            s_registration() {
                debug_overlay::Register_Mentat_Window(Panel_Available_, Take_Open_, Draw_Window_);
            }
        } g_registration;
    } // namespace

} // namespace mentat
#endif
