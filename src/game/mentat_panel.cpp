#include "pch.h"

#include "game/debug_overlay.h"
#include "game/mentat.h"
#include "game/mentat_review.h"
#include "game/texts.h"

#include "game/covenants.h"
#include "game/embargo.h"
#include "game/espionage.h"
#include "game/orders.h"
#include "game/pacts.h"
#include "game/rivalry.h"
#include "game/reputation.h"
#include "game/secrets.h"
#include "game/spy_ops.h"
#include "game/text_language.h"
#include "game/vassals.h"
#include "game/world_events.h"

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

        // M3: the game ended: the panel opens once on the review tab.
        bool g_select_review = false;
        review::s_review g_review;
        int32_t g_review_revision = -1;

        bool Take_Open_() {
            if (!Available()) {
                return false;
            }
            const bool review_request = review::Take_Request();
            if (!Take_Open_Request() && !review_request) {
                return false;
            }
            if (review_request) {
                g_select_review = true;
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
                if (order->kind == orders::KIND_MARRY || order->kind == orders::KIND_HIRE) continue;  // the Diplomacy tab lists them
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

        // ---- the Diplomacy tab (docs/LocalLLM/human-ui.md section 6, R4-A) ----

        constexpr const char* k_dip_keys[orders::DIP_ACT_COUNT] = {"rival", "rival_drop", "pact", "pact_end", "guarantee",
            "guarantee_end", "embargo", "embargo_join", "embargo_leave", "marry", "divorce", "clause", "clause_end",
            "vassal_ask", "vassal_free", "hire_raid", "hire_arm"};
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
            const std::string base = std::string("actions.diplomacy.") + k_dip_keys[act];
            ImGui::PushID(5000 + act * 16 + (third + 1));
            std::string line = Say_((base + ".name").c_str(), {{"third", Empire_Name_(third)}});
            if (why != orders::DIP_OK) line += " (" + std::string(texts::Get_Utf8(orders::Dip_Key(why))) + ")";
            if (why == orders::DIP_OK) {
                Bullet_(line);
            } else {
                const ImVec4 grey = ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
                Bullet_(line, &grey);
            }
            ImGui::Indent();
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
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
                        : act == orders::DIP_CLAUSE ? "actions.diplomacy.answer.clause" : "actions.diplomacy.answer.done"));
                } else {
                    Wrapped_(Say_("actions.diplomacy.answer.refused", {{"why", std::string(texts::Get_Utf8(orders::Dip_Key(static_cast<orders::e_dip_why>(answer))))}}));
                }
            }
            ImGui::Unindent();
            ImGui::PopID();
        }

        // What is so between the human and `t` now, in words.
        void Draw_Dip_Status_(int16_t me, int16_t t) {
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
            bool met = false;
            for (int16_t t = 0; t < MAX_PLAYERS && t < MOX::NUM_PLAYERS; ++t) {
                if (t == me || MOX::player[t].eliminated != 0 || MOX::player[me].contact[t] == 0) continue;
                met = true;
                ImGui::PushID(4000 + t);
                const std::string head = Say_("actions.diplomacy.empire_line", {{"name", Empire_Name_(t)}});
                if (ImGui::CollapsingHeader((head + "###dip_empire").c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
                    Draw_Dip_Status_(me, t);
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
                        Bullet_Line_(line);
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
                    Bullet_Line_(advice.text);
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

        // ---- the Review tab (M3): the turning points of the game so far, with what was done before them ----

        void Draw_Review_Tab_() {
            if (g_review_revision != review::Revision()) {
                review::Build_Review(&g_review);
                g_review_revision = review::Revision();
            }
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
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
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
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
        bool Begin_Tab_Content_(const char* id) {
            return ImGui::BeginChild(id, ImVec2(0.0f, 0.0f), ImGuiChildFlags_None, ImGuiWindowFlags_None);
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
            // The first size grows with the text (the font was 18 units when these sizes were chosen) and with the
            // window: the tabs and their lists need room, so a large window gets a large panel (45 % x 80 %).
            const float text_scale = std::max(1.0f, ImGui::GetFontSize() / 18.0f);
            ImGui::SetNextWindowSize(ImVec2(std::min(std::max(380.0f * text_scale, io.DisplaySize.x * 0.45f), io.DisplaySize.x - 16.0f),
                                         std::min(std::max(320.0f * text_scale, io.DisplaySize.y * 0.80f), io.DisplaySize.y - 16.0f)),
                ImGuiCond_FirstUseEver);
            ImGui::SetNextWindowSizeConstraints(ImVec2(std::min(220.0f * text_scale, io.DisplaySize.x), 80.0f),
                ImVec2(io.DisplaySize.x, io.DisplaySize.y));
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
