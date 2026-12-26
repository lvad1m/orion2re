#include "pch.h"

#include "game/mentat.h"
#include "game/mentat_advice.h"
#include "game/mentat_economy.h"
#include "game/mentat_turn.h"
#include "game/texts.h"

#include "game/advisor_apply.h"
#include "game/advisor_directive.h"
#include "game/advisor_sources.h"
#include "game/advisor_view.h"
#include "game/aipower.h"
#include "game/beasts.h"
#include "game/choices.h"
#include "game/council.h"
#include "game/covenants.h"
#include "game/crises.h"
#include "game/diplomacy_memory.h"
#include "game/embargo.h"
#include "game/espionage.h"
#include "game/events.h"
#include "game/legacy_world.h"
#include "game/opinion.h"
#include "game/orders.h"
#include "game/pacts.h"
#include "game/reputation.h"
#include "game/rivalry.h"
#include "game/secrets.h"
#include "game/spy_ops.h"
#include "game/spy_ranks.h"
#include "game/techdata.h"
#include "game/vassals.h"
#include "game/world_events.h"

#include <bit>

// The mentat's advice (docs/LocalLLM/mentat.md, M2). Read-only, like the rest of the mentat:
// - the human's own view is built with AIPOWER::read_only_strength set (Build_Empire_View measures ships with
//   AIPOWER::Ship_Strength_Vs_Ships, which in strategic combat refreshes each ship's design: a write);
// - advisor::Rules_Directive works only on that view and the advisor's flags (no stored directive, no draw);
// - the view's other readers are getters of the modules' tables (checked one by one while writing M2: rivalry, pacts,
//   embargo, espionage::Points, reputation::Titles, vassals, hostages, covenants, beliefs::Percent and Distortion_Percent,
//   opinion::Modifier, spy_ranks::Residents, stability::Of, loyalty::Of, the intel memory's Seen_Ships, Military_Report
//   (empty for a human), news::Recent_For);
// - the builds, the purchases and the colonists are the computer's own turn in the player's place (mentat_computer.h), played on the
//   game's state and taken back; mentat_turn.cpp puts it into words.
// The advisor's rule flags decide only which rules of the plain set run (doctrine and phase parts are off by default);
// `advisor enabled` is not consulted: the human gets the same advice with the advisor off.
namespace mentat {

    namespace {
        constexpr int32_t TREATY_NONE = 0;
        constexpr int32_t TREATY_PACT = 1;
        constexpr int32_t TREATY_ALLIANCE = 2;
        constexpr int32_t TREATY_PEACE = 3;
        constexpr int32_t PEACE_HOPELESS = 10;  // per cent: below it an answer is not worth naming
        constexpr int32_t TREATY_WAR_FIRST = 4;
        constexpr int32_t TREATY_WAR_LAST = 6;
        constexpr int8_t SHIP_STATUS_ORBIT = 0;  // as events.cpp Ship_Size_Points_At_Star counts

        // What the strategy keys are called: mentat.advice.<name>, mentat.advice_why.<name>.
        const char* const NAMES[ADVICE_COUNT] = {
            "defend", "unrest", "peace", "choices", "famine", "bankrupt", "spy_send", "spy_steal", "spy_sabotage",
            "counter_agent", "resident", "pact", "trade", "research_treaty", "alliance", "opinion", "war", "", "colonize",
            "net_sabotage", "net_unrest", "net_data", "counter_heighten", "counter_normal", "smear", "secret_public", "secret_blackmail",
            "secret_sell_third", "rival", "defence_pact", "guarantee", "embargo_join", "protection", "pirates", "marry",
            "", "", "", "", "", "", "",  // mentat_turn.cpp names its texts itself
            "", "", "", "economy.expand",
            "clause", "", "", "embargo", "embargo_leave", "vassal_free", "", "rival_drop", "pirates_arm",
            "secret_sell", "harvesters", "rescue", "swarm_back", "economy.explore",
            "saboteur",
        };
        // The urgency of each kind: threats first, then decisions and the economy, spies, diplomacy, growth.
        const uint8_t URGENCY[ADVICE_COUNT] = {0, 0, 0, 1, 1, 1, 2, 2, 2, 2, 2, 3, 3, 3, 3, 3, 3, 4, 4,
            2, 2, 2, 2, 2, 2, 2, 2, 2, 3, 3, 3, 3, 3, 3, 3,
            1, 2, 1, 2, 1, 1, 2, 1, 2, 4, 2,
            3, 3, 3, 3, 3, 3, 3, 3, 3, 2,
            0, 0, 0, 2,
            2};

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

        std::string Colony_Star_Name_(int32_t colony) {
            if (colony < 0 || colony >= MOX::NUM_COLONIES) return "?";
            return Planet_Name(MOX::colony[colony].planet);
        }

        std::string Star_Name_(int32_t star) {
            if (star < 0 || star >= MAX_STARS) return "?";
            const s_star_data& data = MOX::star[star];
            return std::string(data.name, strnlen(data.name, sizeof(data.name)));
        }

        bool At_War_(const advisor::s_view_contact& c) {
            return c.treaty.value >= TREATY_WAR_FIRST && c.treaty.value <= TREATY_WAR_LAST;
        }

        const advisor::s_view_contact* Find_Contact_(const advisor::s_empire_view& view, int32_t player) {
            for (int32_t i = 0; i < view.contact_count && i < MAX_PLAYERS; ++i) {
                if (view.contacts[i].player == player) return &view.contacts[i];
            }
            return nullptr;
        }

        // An empire bound to defend you: a defence pact, its guarantee or an alliance. No hostile act against it is advised
        // while it is not at war with you (the author's game on turn 211: an embargo on the Psilon, the player's guarantor).
        bool Defends_Us_(const advisor::s_view_contact& c) {
            return !At_War_(c) && (c.pact != 0 || c.they_guarantee != 0 || c.treaty.value == TREATY_ALLIANCE);
        }

        std::string Screen_(const char* screen) {
            const std::string key = std::string("mentat.screen.") + screen;
            return texts::Get(key.c_str());
        }

        struct s_builder {
            std::vector<s_advice>* list;
            uint32_t courted = 0;  // a bit a player: advised to offer it peace or a treaty

            void Court(int16_t other) {
                courted |= 1U << other;
            }

            // Nothing hostile is advised against it: it defends us, or the same list proposes it peace or a treaty.
            bool Spares(const advisor::s_view_contact& c) const {
                return Defends_Us_(c) || ((courted >> c.player) & 1) != 0;
            }

            void Add(e_advice kind, const char* screen, texts::t_args args, texts::t_args why_args, const char* why_name = nullptr,
                bool estimate = false, const char* text_name = nullptr) {
                s_advice advice;
                advice.kind = kind;
                advice.urgency = URGENCY[kind];
                advice.estimate = estimate;
                args.emplace_back("screen", Screen_(screen));
                advice.text.key = std::string("mentat.advice.") + (text_name != nullptr ? text_name : NAMES[kind]);
                advice.text.args = std::move(args);
                advice.why.key = std::string("mentat.advice_why.") + (why_name != nullptr ? why_name : NAMES[kind]);
                advice.why.args = std::move(why_args);
                list->push_back(std::move(advice));
            }
        };

        // The agents the computer would buy in the player's place, on the game's own state: the empire a resident goes to is settled there
        // once it is built (spy_ranks::On_Built). A player builds them, so the colony is the quickest one, but for a counter-agent, who guards
        // the colony that trains it. One on its way is enough.
        void Agents_Advice_(s_builder* b, int16_t player, const advisor::s_empire_view& view) {
            const s_player& me = MOX::player[player];
            int32_t bc = me.bc;
            const auto advise = [&](e_advice kind, int16_t product, int32_t guarded, texts::t_args args, texts::t_args why_args, const char* why) {
                bc -= spy_ranks::Price(product);
                int32_t best = -1, turns = 0;
                for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                    const s_colony& colony = MOX::colony[i];
                    if (colony.owner != player || colony.outpost_flag != 0) continue;
                    if (std::find(std::begin(colony.producing), std::end(colony.producing), product) != std::end(colony.producing)) return;
                    const int32_t net = colony.production[ECON_INDUSTRY] - colony.maintenance[ECON_INDUSTRY];
                    if ((guarded >= 0 && i != guarded) || net <= 0 || !spy_ranks::Can_Build(&colony, product)) continue;
                    const int32_t needs = (spy_ranks::Cost(product) + net - 1) / net;
                    if (best >= 0 && needs >= turns) continue;
                    best = i;
                    turns = needs;
                }
                if (best < 0) return;
                args.insert(args.end(), {{"star", Colony_Star_Name_(best)}, {"turns", Num_(turns)}});
                why_args.insert(why_args.end(), {{"star", Colony_Star_Name_(best)}, {"bc", Num_(me.bc)}, {"income", Num_(me.surplus_bc)}});
                b->Add(kind, "colony", std::move(args), std::move(why_args), why);
            };
            const int16_t guarded = spy_ranks::Counter_Agent_Wanted(player, bc);
            if (guarded >= 0) {
                advise(ADVICE_COUNTER_AGENT, spy_ranks::PRODUCT_COUNTER_AGENT, guarded, {}, {{"percent", Num_(spy_ranks::FOIL_PERCENT)}},
                    spy_ranks::State()->last_sabotaged[player] == guarded ? "counter_agent_hit" : "counter_agent");
            }
            if (spy_ranks::Saboteur_Wanted(player, bc)) {
                advise(ADVICE_SABOTEUR, spy_ranks::PRODUCT_SABOTEUR, -1, {}, {{"percent", Num_(spy_ranks::SABOTEUR_PERCENT)}}, "saboteur");
            }
            const int16_t host = spy_ranks::Resident_Wanted(player, bc);
            const advisor::s_view_contact* contact = host >= 0 ? Find_Contact_(view, host) : nullptr;
            if (contact != nullptr && !Defends_Us_(*contact)) {
                advise(ADVICE_RESIDENT, spy_ranks::PRODUCT_RESIDENT, -1, {{"name", Name_(host)}},
                    {{"name", Name_(host)}, {"count", Num_(contact->our_spies)}}, contact->our_rival != 0 ? "resident_rival" : "resident");
            }
        }

        // What calms a colony in unrest: the factors of its stability (stability::Compute) the player can move, the two heaviest named.
        void Unrest_Advice_(s_builder* b, int16_t player, const s_alert& alert) {
            const s_player& me = MOX::player[player];
            const s_colony& colony = MOX::colony[alert.colony];
            int32_t weariness = 0;
            int32_t foe = -1;
            for (int32_t k = 0; k < MOX::NUM_PLAYERS && k < MAX_PLAYERS; ++k) {
                if (k == player || !At_War_With(player, k)) continue;
                const int32_t tired = diplomemory::War_Weariness(player, static_cast<int16_t>(k));
                if (foe < 0 || tired > weariness) {
                    weariness = tired;
                    foe = k;
                }
            }
            struct s_cure {
                const char* key;
                int32_t weight;
                texts::t_args args;
            };
            const bool rebels = alert.why.key == "mentat.why.rebels";
            const bool barracks = colony.buildings[BUILDING_MARINE_BARRACKS] != 0 || colony.buildings[BUILDING_ARMOR_BARRACKS] != 0;
            const auto building = [&](const char* key, int16_t product, int32_t weight) {
                const bool queued = std::find(std::begin(colony.producing), std::end(colony.producing), product) != std::end(colony.producing);
                if (colony.buildings[product] != 0 || (!queued && COLCALC::Colony_Can_Build_Product(&MOX::colony[alert.colony], product) != 1)) weight = 0;
                return s_cure{queued ? "queued" : key, weight, {{"item", Product_Name(player, product)}}};
            };
            std::vector<s_cure> cures = {
                building(rebels ? "garrison" : "barracks", BUILDING_MARINE_BARRACKS, barracks ? 0 : 3),
                building("control_center", BUILDING_ALIEN_CONTROL_CENTER, rebels ? 2 : 0),
                {"food", std::min<int32_t>(10, me.food_shortage_duration), {}},
                {"tax", me.tax_rate / 10, {{"tax", Num_(me.tax_rate)}}},
                {"deficit", me.surplus_bc < 0 ? 5 : 0, {{"income", Num_(me.surplus_bc)}}},
                {"war", foe < 0 ? 0 : std::min(10, weariness / 6) + 3, {{"name", foe < 0 ? std::string() : Name_(static_cast<int16_t>(foe))}}},
            };
            if (rebels) cures.resize(2);  // a conquered people's rebels go by the garrison only (invasion::Check_Rebellion)
            std::erase_if(cures, [](const s_cure& cure) { return cure.weight <= 0; });
            std::stable_sort(cures.begin(), cures.end(), [](const s_cure& x, const s_cure& y) { return x.weight > y.weight; });
            if (cures.size() > 2) cures.resize(2);
            texts::t_args args = alert.why.args;  // it names the colony; the alert's own line may count the rebels only
            std::string list;
            for (const s_cure& cure : cures) {
                list += (list.empty() ? "" : "; ") + texts::Expand((std::string("mentat.unrest_cure.") + cure.key).c_str(), cure.args, false);
            }
            args.emplace_back("cures", list);
            b->Add(ADVICE_UNREST, "colony", std::move(args), alert.why.args, rebels ? "unrest_rebels" : nullptr, false,
                cures.empty() ? rebels ? "unrest_hold" : "unrest_wait" : nullptr);
        }

        void Alert_Advice_(s_builder* b, int16_t player, uint8_t detail_level, const advisor::s_empire_view& view, const s_computer_turn& turn) {
            for (const s_alert& alert : Find_Alerts(player, detail_level)) {
                switch (alert.kind) {
                    case ALERT_FLEET: {
                        // The computer's own answer is a line of its turn (mentat_turn.cpp Fleet); here, why there is none.
                        if (std::any_of(turn.fleets.begin(), turn.fleets.end(), [&alert](const s_fleet_plan& plan) {
                                return (plan.mission == FLEET_INTERCEPT && plan.to == alert.star) || (plan.mission == FLEET_RETREAT && plan.from == alert.star);
                            })) break;
                        const s_fleet_help help = Fleet_Help(player, alert.star);
                        const char* name = help.coming > 0 ? "defend_coming" : help.free == 0 ? "defend_none" : help.free < alert.theirs ? "defend_weak" : "defend_late";
                        texts::t_args why = alert.why.args;
                        why.emplace_back("free", Num_(help.free));
                        why.emplace_back("coming", Num_(help.coming));
                        b->Add(ADVICE_DEFEND, "fleet", alert.text.args, std::move(why), name, false, name);
                        break;
                    }
                    case ALERT_UNREST:
                        Unrest_Advice_(b, player, alert);
                        break;
                    case ALERT_BANKRUPTCY:
                    {
                        s_treasury_fix fix = Treasury_Fix(player);
                        fix.args.insert(fix.args.end(), alert.why.args.begin(), alert.why.args.end());
                        b->Add(ADVICE_BANKRUPT, fix.screen, std::move(fix.args), alert.why.args, nullptr, false, fix.name);
                        b->list->back().orders = std::move(fix.orders);
                        break;
                    }
                    default: break;
                }
            }
            (void)view;
        }

        bool Has_Colony_At_(int16_t player, int32_t star) {
            for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                const s_colony& colony = MOX::colony[i];
                if (colony.owner != player || colony.planet < 0 || colony.planet >= MAX_PLANETS) continue;
                if (MOX::planet[colony.planet].star_index == star) return true;
            }
            return false;
        }

        // Beasts (mentat.md section 11.2): harvesters at a colony star of the player, a swallowed ship, the base's coming
        // counter-strike. Only reads beasts::State(); no draw. The size points are the rule's own: every ship in orbit.
        void Beasts_Advice_(s_builder* b, int16_t player, uint8_t detail_level) {
            const beasts::s_state* state = beasts::State();
            if (!beasts::enabled || state == nullptr) return;
            // The first record of `kind` (at `star`, -1: any): read from the table, so the records alone decide.
            const auto find = [state](beasts::e_kind kind, int32_t star) -> const beasts::s_record* {
                for (int32_t i = 0; i < state->count && i < beasts::MAX_RECORDS; ++i) {
                    if (state->record[i].kind == kind && (star < 0 || state->record[i].target == star)) return &state->record[i];
                }
                return nullptr;
            };
            const beasts::s_record* base = find(beasts::KIND_BASE, -1);
            for (int32_t i = 0; i < state->count && i < beasts::MAX_RECORDS; ++i) {
                const beasts::s_record& r = state->record[i];
                if (r.kind == beasts::KIND_HARVESTERS && Has_Colony_At_(player, r.target)) {
                    int32_t points = 0;
                    for (int32_t s = 0; s < MOX::NUM_SHIPS; ++s) {
                        const s_ship_data& ship = MOX::ship[s];
                        if (ship.owner == player && ship.status == SHIP_STATUS_ORBIT && ship.location == r.target) points += ship.d.size + 1;
                    }
                    const std::string star = Star_Name_(r.target);
                    texts::t_args why = {{"points", Num_(points)}, {"salvage", Num_(beasts::SALVAGE_BC)}};
                    if (base != nullptr) {
                        why.emplace_back("base", Star_Name_(base->target));
                        why.emplace_back("delay", Num_(beasts::COUNTER_DELAY));
                        why.emplace_back("base_bc", Num_(beasts::BASE_BC));
                    }
                    std::string name = base != nullptr ? "harvesters_base" : "harvesters";
                    // The mentat's estimate (the swarm's strength is hidden): the turns they last against every ship
                    // there, whoever owns it, and the next strip (nextturn.cpp: the records run, then the date moves on).
                    const int32_t total = EVENTS::Ship_Size_Points_At_Star(static_cast<int16_t>(r.target));
                    if (detail_level >= DETAIL_DETAILED && total > 0) {
                        const int32_t age = MOX::stardate - r.started;
                        const int32_t strip = ((std::max(1, age) + beasts::HARVEST_PERIOD - 1) / beasts::HARVEST_PERIOD) * beasts::HARVEST_PERIOD;
                        why.emplace_back("total", Num_(total));
                        why.emplace_back("turns", Num_((r.value + total - 1) / total));
                        why.emplace_back("next", Num_(strip - age + 1));
                        name += "_estimate";
                    }
                    b->Add(ADVICE_HARVESTERS, "fleet",
                        {{"star", star}, {"amount", Num_(beasts::HARVEST_BC)}, {"period", Num_(beasts::HARVEST_PERIOD)}}, std::move(why), name.c_str());
                } else if (r.kind == beasts::KIND_AMBUSH && r.option == 1 && r.player == player) {
                    b->Add(ADVICE_RESCUE, "fleet", {{"star", Star_Name_(r.target)}, {"turns", Num_(r.value)}},
                        {{"star", Star_Name_(r.target)}, {"save", Num_(beasts::AMBUSH_SAVE_TURNS)}});
                }
            }
            // The base answers a lost swarm: the stronger one comes to the star where the last was destroyed. With
            // MAX_HARVESTERS swarms alive it is held (Run_Base_ tries again every turn) until one of them falls.
            if (base != nullptr && base->ends > 0 && base->other >= 0 && Has_Colony_At_(player, base->other) &&
                find(beasts::KIND_HARVESTERS, base->other) == nullptr) {
                int32_t swarms = 0;
                for (int32_t i = 0; i < state->count && i < beasts::MAX_RECORDS; ++i) swarms += state->record[i].kind == beasts::KIND_HARVESTERS;
                if (swarms >= beasts::MAX_HARVESTERS) {
                    b->Add(ADVICE_SWARM_BACK, "fleet",
                        {{"star", Star_Name_(base->other)}, {"base", Star_Name_(base->target)}, {"max", Num_(beasts::MAX_HARVESTERS)}},
                        {{"delay", Num_(beasts::COUNTER_DELAY)}, {"max", Num_(beasts::MAX_HARVESTERS)}}, "swarm_back_held", false, "swarm_back_held");
                } else {
                    b->Add(ADVICE_SWARM_BACK, "fleet",
                        {{"star", Star_Name_(base->other)}, {"base", Star_Name_(base->target)}, {"turns", Num_(std::max(1, base->ends - MOX::stardate + 1))}},
                        {{"delay", Num_(beasts::COUNTER_DELAY)}});
                }
            }
        }

        // When peace can be proposed: the ambassador turns yours away for a time after the declaration, and nobody makes peace for some
        // turns after a battle. The key of the line, nullptr for "now".
        const char* Peace_When_(int16_t player, int16_t other, const s_diplomacy_plan& plan, int32_t* turns) {
            const int32_t closed = Audience_Turns(player, other);
            const int32_t battle = plan.with[other].peace_in;
            *turns = std::max(closed, battle);
            return battle > closed ? "peace_battle" : closed > 0 ? "peace_later" : nullptr;
        }

        // Peace with `other`, now or when it can be proposed, with the chance of a yes. The Alkari on turn 166: "propose peace", and the
        // Bulrathi refused without a word of it beforehand. They had warships the Alkari did not see, and the Alkari had none: the
        // game then counts the Bulrathi fleet 8 times stronger, so the chance by the seen fleets (69 %) would have been a false promise.
        void Peace_Line_(s_builder* b, int16_t player, int16_t other, const s_diplomacy_plan& plan, texts::t_args why_args, const char* why) {
            const s_neighbour_plan& with = plan.with[other];
            int32_t turns = 0;
            const char* text = Peace_When_(player, other, plan, &turns);
            if (text != nullptr) {
                b->Add(ADVICE_PEACE, "diplomacy", {{"name", Name_(other)}, {"turns", Num_(turns)}}, std::move(why_args), why, false, text);
                return;
            }
            if (with.fleet_unseen) {
                b->Add(ADVICE_PEACE, "diplomacy", {{"name", Name_(other)}},
                    {{"reason", texts::Expand((std::string("mentat.advice_why.") + why).c_str(), why_args, false)},
                        {"odds", texts::Get(with.unarmed ? "mentat.advice_why.peace_unarmed" : "mentat.advice_why.peace_unseen")}},
                    "peace_with", with.unarmed, with.unarmed ? "peace_unarmed" : nullptr);
                return;
            }
            const bool deaf = with.peace_yes + with.peace_price < PEACE_HOPELESS;
            const bool fleet = with.peace_wait < 0;  // waiting does not change their mind
            const char* odds = deaf ? (fleet ? "mentat.advice_why.peace_fleet" : "mentat.advice_why.peace_deaf") : with.peace_price < PEACE_HOPELESS ? "mentat.advice_why.peace_odds" : "mentat.advice_why.peace_odds_price";
            b->Add(ADVICE_PEACE, "diplomacy", {{"name", Name_(other)}, {"turns", Num_(with.peace_wait)}},
                {{"reason", texts::Expand((std::string("mentat.advice_why.") + why).c_str(), why_args, false)},
                    {"odds", texts::Expand(odds, {{"yes", Num_(with.peace_yes)}, {"price", Num_(with.peace_price)}}, false)}},
                "peace_with", deaf, deaf ? (fleet ? "peace_fleet" : "peace_deaf") : nullptr);
        }

        // A war going badly (the advisor's directive wants peace, and the human's own numbers agree) -> peace; true when said.
        // Ships lost in a war are counted by size (combat_lifecycle.cpp: a frigate 2, a destroyer 4, a cruiser 8): four lost
        // warships read as "12 ships" on the author's screen.
        int32_t Frigates_(int32_t losses) {
            return (losses + 1) / 2;
        }

        bool Peace_Losing_(s_builder* b, const advisor::s_empire_view& view, const advisor::s_directive& d, bool has_directive, const s_diplomacy_plan& plan) {
            if (!has_directive || (d.posture != advisor::POSTURE_MAKE_PEACE && d.rule_id != 102)) return false;
            const advisor::s_view_contact* rival = d.main_rival != advisor::NO_PLAYER ? Find_Contact_(view, d.main_rival) : nullptr;
            if (rival == nullptr || !At_War_(*rival)) {
                rival = nullptr;
                for (int32_t i = 0; i < view.contact_count && i < MAX_PLAYERS && rival == nullptr; ++i) {
                    if (At_War_(view.contacts[i])) rival = &view.contacts[i];
                }
            }
            if (rival == nullptr) return false;
            const advisor::s_view_self& self = view.self;
            const bool stronger = 2 * static_cast<int64_t>(rival->visible_fleet_strength.value) > 3 * static_cast<int64_t>(self.fleet_strength);
            const bool losses = rival->our_ship_losses.value >= 2 * std::max(1, rival->their_ship_losses.value);
            const int32_t settled = std::max<int32_t>(1, self.colonies - self.outposts);
            const bool unrest = self.unstable_colonies > 0 && 3 * self.unstable_colonies >= settled;
            const std::string name = Name_(rival->player);
            if (stronger || losses || unrest) b->Court(rival->player);
            if (stronger || losses) {
                Peace_Line_(b, view.self.player, rival->player, plan,
                    {{"name", name}, {"theirs", Num_(rival->visible_fleet_strength.value)}, {"mine", Num_(self.fleet_strength)},
                        {"lost", Num_(Frigates_(rival->our_ship_losses.value))}, {"killed", Num_(Frigates_(rival->their_ship_losses.value))}},
                    stronger ? "peace_losing" : "peace_losses");
            } else if (unrest) {
                Peace_Line_(b, view.self.player, rival->player, plan,
                    {{"unstable", Num_(self.unstable_colonies)}, {"colonies", Num_(settled)}}, "peace_unrest");
            } else {
                return false;
            }
            return true;
        }

        // Else a war the computer would end now (npcdiplo::Peace_Lull). Why, by what the player sees: the enemy's colonies are out of
        // reach, or the war's weariness costs BC every turn while the treasury shrinks, or there have been no battles for long.
        void Peace_Advice_(s_builder* b, const advisor::s_empire_view& view, const advisor::s_directive& d, bool has_directive, const s_diplomacy_plan& plan) {
            if (Peace_Losing_(b, view, d, has_directive, plan)) return;
            for (int32_t i = 0; i < view.contact_count && i < MAX_PLAYERS; ++i) {
                const advisor::s_view_contact& c = view.contacts[i];
                if (!At_War_(c) || !plan.with[c.player].peace) continue;
                const int32_t cost = crises::Weariness_Cost(view.self.player);
                const int32_t income = True_Income(view.self.player);
                b->Court(c.player);
                Peace_Line_(b, view.self.player, c.player, plan,
                    {{"name", Name_(c.player)}, {"cost", Num_(cost)}, {"loss", Num_(-income)}, {"quiet", Num_(plan.with[c.player].quiet)}},
                    c.in_range == 0 ? "peace_unreachable" : cost > 0 && income < 0 ? "peace_drain" : "peace_quiet");
                return;
            }
        }

        void Spy_Advice_(s_builder* b, int16_t player, const advisor::s_empire_view& view, const advisor::s_directive& d, bool has_directive, int32_t wanted) {
            if (!has_directive || d.spy_target == advisor::NO_PLAYER) return;
            const advisor::s_view_contact* target = Find_Contact_(view, d.spy_target);
            if (target == nullptr) return;
            const std::string name = Name_(target->player);
            const bool war = At_War_(*target);
            if (Defends_Us_(*target) || (d.spy_mission == advisor::SPY_SABOTAGE && target->our_spies != 0 && b->Spares(*target))) return;
            if (target->our_spies == 0) {
                // Spies at home go first; at war or with a rival one of them stays to guard the empire. New ones only when the computer
                // would train more (`wanted`, the same count its build queues go by).
                bool guard = false;
                for (int32_t i = 0; i < view.contact_count && i < MAX_PLAYERS; ++i) {
                    guard = guard || At_War_(view.contacts[i]) || view.contacts[i].our_rival != 0;
                }
                const int32_t home = (MOX::player[player].spies[player] & 0x3F) - (guard ? 1 : 0);
                if (home <= 0 && wanted <= 0) return;
                b->Add(ADVICE_SPY_SEND, "spies", {{"name", name}, {"home", Num_(home)}}, {{"name", name}}, war ? "spy_send_war" : "spy_send", false,
                    home > 0 ? "spy_move" : nullptr);
                return;
            }
            const int32_t mission = static_cast<uint8_t>(MOX::player[player].spies[target->player]) >> 6;  // 0: theft, 1: sabotage, 2: hiding
            if (d.spy_mission == advisor::SPY_STEAL_TECH && mission != 0) {
                b->Add(ADVICE_SPY_STEAL, "spies", {{"name", name}, {"count", Num_(target->our_spies)}},
                    {{"name", name}, {"relations", Num_(target->relations.value)}}, war ? "spy_steal_war" : "spy_steal");
            } else if (d.spy_mission == advisor::SPY_SABOTAGE && mission != 1) {
                b->Add(ADVICE_SPY_SABOTAGE, "spies", {{"name", name}, {"count", Num_(target->our_spies)}}, {{"name", name}});
            }
        }

        // The treaties a neighbour would rather sign than not, by the computers' own rule of answering: one proposal per neighbour, the
        // biggest first.
        void Treaty_Advice_(s_builder* b, int16_t player, const advisor::s_empire_view& view, const s_diplomacy_plan& plan) {
            for (int32_t i = 0; i < view.contact_count && i < MAX_PLAYERS; ++i) {
                const advisor::s_view_contact& c = view.contacts[i];
                if (At_War_(c) || Audience_Turns(player, c.player) > 0) continue;
                const s_neighbour_plan& with = plan.with[c.player];
                const std::string name = Name_(c.player);
                for (const auto& [kind, chance] : {std::pair{ADVICE_ALLIANCE, with.alliance}, std::pair{ADVICE_RESEARCH_TREATY, with.research},
                         std::pair{ADVICE_TRADE, with.trade}, std::pair{ADVICE_PACT, with.pact}}) {
                    if (chance < LIKELY) continue;
                    b->Court(c.player);
                    b->Add(kind, "diplomacy", {{"name", name}}, {{"name", name}, {"relations", Num_(c.relations.value)}, {"chance", Num_(chance)}});
                    break;
                }
            }
        }

        // Advice on the neighbours' hidden state, detailed only: the empire that remembers the most against you (the view
        // keeps its opinion of you in opinion::Modifier(it, you, reason)), and a war the advisor's reckoning of the council would start.
        void Estimate_Advice_(s_builder* b, int16_t player, const advisor::s_empire_view& view, const advisor::s_directive& d, bool has_directive, const s_diplomacy_plan& plan) {
            int32_t worst_value = 0;
            int32_t worst_reason = -1;
            const advisor::s_view_contact* worst = nullptr;
            for (int32_t i = 0; i < view.contact_count && i < MAX_PLAYERS; ++i) {
                const advisor::s_view_contact& c = view.contacts[i];
                const s_neighbour_plan& with = plan.with[c.player];
                if (At_War_(c) || std::max({with.pact, with.alliance, with.trade, with.research}) >= LIKELY) continue;
                for (int32_t r = 0; r < opinion::REASON_RESERVED_30; ++r) {
                    if (r == opinion::REASON_VIOLATED_HOSPITALITY) continue;  // never fades: nothing to wait for
                    const int32_t value = opinion::Modifier(c.player, player, static_cast<opinion::e_reason>(r));
                    if (value <= -OPINION_MIN && value < worst_value) {
                        worst_value = value;
                        worst_reason = r;
                        worst = &c;
                    }
                }
            }
            if (worst != nullptr) {
                const std::string reason = texts::Get(("mentat.reason." + Num_(worst_reason)).c_str());
                b->Add(ADVICE_OPINION, "diplomacy", {{"name", Name_(worst->player)}, {"reason", reason}},
                    {{"name", Name_(worst->player)}, {"reason", reason}, {"value", Num_(worst_value)}}, nullptr, true);
            }
            if (has_directive && d.posture == advisor::POSTURE_START_NEW_WAR && d.main_rival != advisor::NO_PLAYER) {
                const advisor::s_view_contact* rival = Find_Contact_(view, d.main_rival);
                if (rival != nullptr && !At_War_(*rival) && !b->Spares(*rival) && !(plan.rival_drop && rivalry::Rival_Of(player) == d.main_rival)) {
                    b->Add(ADVICE_WAR, "diplomacy", {{"name", Name_(rival->player)}},
                        {{"name", Name_(rival->player)}, {"theirs", Num_(rival->visible_fleet_strength.value)},
                            {"mine", Num_(view.self.fleet_strength)}}, nullptr, true);
                }
            }
        }

        void Economy_Advice_(s_builder* b, int16_t player, const advisor::s_empire_view& view) {
            const advisor::s_view_self& self = view.self;
            if (self.food_surplus <= -FAMINE_DEFICIT) {
                b->Add(ADVICE_FAMINE, "colony", {{"deficit", Num_(-self.food_surplus)}}, {{"deficit", Num_(-self.food_surplus)}});
            }
            const int32_t waiting = choices::Count(player);
            if (waiting > 0) {
                b->Add(ADVICE_CHOICES, "choices", {{"count", Num_(waiting)}}, {{"count", Num_(waiting)}});
            }
        }
        // ---- M2b: advice on the actions of the human's Espionage and Diplomacy tabs (events human_actions) ----
        // Every call below was read for writes and draws: orders::Human_Acts, Why_Not, Secret_Why, Dip_Why, Points_Left, Cost,
        // Hire_Price; espionage::Points, Gain_Per_Turn, Mode, State (a pointer, only read here); spy_ops::Enabled and Cost;
        // secrets::Slots (a pointer, read), Still_True (Plans_ reads the stored directive, Bribed_By, Find_Clause, Bio);
        // rivalry::Rival_Of, Can_Declare; pacts::Pact_Answer, Guarantee_Check (strength tables, opinion::Relations,
        // beliefs::Believes_Faithful, the advisor's stored directive: getters); embargo::Can_Join; vassals::Ask_Check;
        // covenants::Marriage_Check; world_events::Hire_Check (Pirate_Star_ reads colonies and EVENTS::Star_Has_Event);
        // council::Session_Due_Within. spy_ops::Difficulty and Bonus are not called: they rest on the target's defence.
        // What rests on another empire's hidden state (would it accept a pact, a marriage, a request for protection; has
        // it anything to take) is asked only at the detailed level and marked as the mentat's estimate; at the lower levels
        // the refusals that come from the computer's own state are not counted against an act (as Dip_Why does for a pact).
        constexpr const char* const OP_KEYS[spy_ops::OP_COUNT] = {"unrest", "kill_scientist", "bribery", "frame_leader", "data",
            "false_flag", "assassination", "poison_feast", "sabotage_shipyard", "sabotage_research", "sabotage_food",
            "sabotage_trade", "strike", "poison_water"};

        std::string Op_Name_(int32_t op) {
            return texts::Get((std::string("actions.spy.op.") + OP_KEYS[op] + ".name").c_str());
        }

        // The act may be given now. Below the detailed level a refusal of kind `soft` (the computer's own state) does not count.
        bool Available_(uint8_t act, int16_t player, int16_t target, bool detailed, orders::e_dip_why soft = orders::DIP_OK,
            orders::e_dip_why soft2 = orders::DIP_OK, int16_t third = -1) {
            const orders::e_dip_why why = orders::Dip_Why(act, player, target, third);
            return why == orders::DIP_OK || (!detailed && (why == soft || why == soft2));
        }

        // Network points near their cap at an empire: spend them on the operation that fits the situation.
        void Net_Advice_(s_builder* b, int16_t player, const advisor::s_empire_view& view, const advisor::s_directive& d, bool has_directive) {
            if (!espionage::network || espionage::network_cap <= 0) return;
            int32_t best_points = 0;
            int32_t best_target = -1;
            int32_t best_op = -1;
            e_advice best_kind = ADVICE_COUNT;
            for (int32_t i = 0; i < view.contact_count && i < MAX_PLAYERS; ++i) {
                const advisor::s_view_contact& c = view.contacts[i];
                const int32_t points = espionage::Points(player, c.player);
                if (b->Spares(c) || points <= best_points || points + 2 * espionage::Gain_Per_Turn(player, c.player) < espionage::network_cap) continue;
                std::vector<std::pair<e_advice, spy_ops::e_op>> tries;
                if (At_War_(c)) {
                    for (const spy_ops::e_op op : {spy_ops::OP_SABOTAGE_SHIPYARD, spy_ops::OP_SABOTAGE_RESEARCH, spy_ops::OP_SABOTAGE_TRADE,
                             spy_ops::OP_SABOTAGE_FOOD}) {
                        tries.emplace_back(ADVICE_NET_SABOTAGE, op);
                    }
                }
                if (c.our_rival != 0) tries.emplace_back(ADVICE_NET_UNREST, spy_ops::OP_UNREST);
                if (has_directive && d.posture == advisor::POSTURE_START_NEW_WAR && d.main_rival == c.player) {
                    tries.emplace_back(ADVICE_NET_DATA, spy_ops::OP_DATA);
                }
                for (const auto& [kind, op] : tries) {
                    if (orders::Why_Not(orders::KIND_SPY_OP, player, c.player, op, -1, true) != orders::WHY_OK) continue;
                    best_points = points;
                    best_target = c.player;
                    best_op = op;
                    best_kind = kind;
                    break;
                }
            }
            if (best_target < 0) return;
            b->Add(best_kind, "tab_spy", {{"name", Name_(best_target)}, {"op", Op_Name_(best_op)}},
                {{"name", Name_(best_target)}, {"points", Num_(best_points)}, {"cap", Num_(espionage::network_cap)},
                    {"gain", Num_(espionage::Gain_Per_Turn(player, best_target))},
                    {"cost", Num_(orders::Cost(orders::KIND_SPY_OP, static_cast<uint8_t>(best_op)))}});
        }

        // The counterintelligence mode the computer would set (espionage::Wanted_Mode).
        void Counter_Advice_(s_builder* b, int16_t player) {
            if (!espionage::counterintelligence || player < 0 || player >= MAX_PLAYERS) return;
            const espionage::e_mode mode = espionage::Mode(player);
            const espionage::e_mode wanted = espionage::Wanted_Mode(player);
            if (wanted == mode) return;
            const bool harmed = espionage::Harmed_Lately(player);
            const texts::t_args why = {{"catches", Num_(espionage::Recent_Catches(player))}, {"cost", Num_(espionage::MODE_COST_PERCENT[wanted])},
                {"was", Num_(espionage::MODE_COST_PERCENT[mode])}, {"window", Num_(harmed ? espionage::HARM_TURNS : espionage::CATCH_WINDOW)}};
            if (wanted == espionage::MODE_WITCH_HUNT) {
                b->Add(ADVICE_COUNTER_HEIGHTEN, "tab_spy", {}, why, harmed ? "counter_witch_harm" : "counter_witch_caught", false, "counter_witch");
            } else if (wanted == espionage::MODE_HEIGHTENED) {
                b->Add(ADVICE_COUNTER_HEIGHTEN, "tab_spy", {}, why, mode == espionage::MODE_WITCH_HUNT ? "counter_heighten_down" : "counter_heighten_caught");
            } else {
                b->Add(ADVICE_COUNTER_NORMAL, "tab_spy", {}, why);
            }
        }

        // Why an empire is a foe: a war, the rivalry, bad relations.
        std::string Foe_(const advisor::s_view_contact& c) {
            return texts::Expand(At_War_(c) ? "mentat.advice_why.foe_war" : c.our_rival != 0 ? "mentat.advice_why.foe_rival" : "mentat.advice_why.foe_cold",
                {{"name", Name_(c.player)}, {"relations", Num_(c.relations.value)}}, false);
        }

        // The smear campaign the computer would run: against the council nominee it opposes, else the first foe (secrets::Smear_Foe).
        void Smear_Advice_(s_builder* b, int16_t player, const advisor::s_empire_view& view) {
            if (!secrets::smear) return;
            const int16_t nominee = secrets::Opposed_Nominee(player);
            const advisor::s_view_contact* target = nullptr;
            for (int32_t i = 0; i < view.contact_count && i < MAX_PLAYERS; ++i) {
                const advisor::s_view_contact& c = view.contacts[i];
                if (b->Spares(c) || (c.player != nominee && (target != nullptr || !secrets::Smear_Foe(player, c.player)))) continue;
                if (orders::Why_Not(orders::KIND_SMEAR, player, c.player, 0, -1, true) != orders::WHY_OK) continue;
                target = &c;
                if (c.player == nominee) break;
            }
            if (target == nullptr) return;
            const bool council = target->player == nominee;
            b->Add(ADVICE_SMEAR, "tab_spy", {{"name", Name_(target->player)}},
                {{"name", Name_(target->player)}, {"cost", Num_(secrets::smear_cost)}, {"turns", Num_(secrets::KOMPROMAT_TURNS)},
                    {"foe", council ? std::string() : Foe_(*target)},
                    {"risk", texts::Expand(secrets::Scandal_If_Exposed(player, target->player) ? "mentat.advice_why.smear_scandal" : "mentat.advice_why.smear_known", {}, false)}},
                council ? "smear_council" : "smear");
        }

        // The first secret you hold, used as the computer would use it (secrets::Wanted_Use). Whether the victim can pay is known at the
        // detailed level only, as an estimate. Nothing that hurts an empire bound to defend you.
        void Secret_Advice_(s_builder* b, int16_t player, const advisor::s_empire_view& view, bool detailed) {
            if (!secrets::enabled) return;
            const int16_t nominee = secrets::Opposed_Nominee(player);
            for (int32_t i = 0; i < secrets::MAX_SECRETS; ++i) {
                const secrets::s_secret& s = secrets::Slots()[i];
                if (s.kind == secrets::KIND_NONE || s.holder != player) continue;
                const auto can = [&](uint8_t op) { return orders::Secret_Why(player, i, op, -1, true) == orders::WHY_OK; };
                uint8_t op = secrets::Wanted_Use(s, nominee);
                const bool council = op == orders::SECRET_PUBLIC;
                const bool poor = op == orders::SECRET_SELL && detailed && can(op) && MOX::player[s.victim].bc < secrets::SALE_PRICE;
                if (op == orders::SECRET_BLACKMAIL_VOTE && !can(op)) op = orders::SECRET_BLACKMAIL_TRIBUTE;  // no session you are a nominee of
                if (poor || ((op == orders::SECRET_SELL || op == orders::SECRET_SELL_THIRD) && !can(op))) op = orders::SECRET_PUBLIC;
                if (!can(op)) continue;
                const bool sale = op == orders::SECRET_SELL || op == orders::SECRET_SELL_THIRD;
                const advisor::s_view_contact* owner = Find_Contact_(view, s.owner);
                if (!sale && owner != nullptr && b->Spares(*owner)) continue;
                const std::string stale = texts::Expand("mentat.advice_why.secret_stale",
                    {{"turns", Num_(std::max<int32_t>(1, secrets::SECRET_TURNS - (MOX::stardate - s.learned)))}}, false);
                const bool bio = s.kind == secrets::KIND_BIOWEAPON;
                texts::t_args args = {{"owner", Name_(s.owner)}, {"victim", Name_(s.victim)}};
                const texts::t_args why = {{"owner", Name_(s.owner)}, {"victim", Name_(s.victim)}, {"stale", stale}, {"price", Num_(secrets::SALE_PRICE)},
                    {"percent", Num_(secrets::BLACKMAIL_PERCENT)}, {"opinion", Num_(secrets::BLACKMAIL_OPINION)}, {"exposed", Num_(secrets::EXPOSED_OPINION)},
                    {"rumour", Num_(bio ? reputation::ATROCITY_OPINION : secrets::RUMOUR_OPINION)}, {"turns", Num_(secrets::KOMPROMAT_TURNS)}};
                const auto blackmail = [&](const char* button, const char* why_name) {
                    args.emplace_back("op", texts::Get(button));
                    b->Add(ADVICE_SECRET_BLACKMAIL, "tab_spy", args, why, why_name);
                };
                switch (op) {
                    case orders::SECRET_SELL:
                        b->Add(ADVICE_SECRET_SELL, "tab_spy", args, why, detailed ? "secret_sell_est" : nullptr, detailed, detailed ? "secret_sell_est" : nullptr);
                        break;
                    case orders::SECRET_SELL_THIRD:
                        args.emplace_back("buyer", Name_(secrets::Third_Buyer(i)));
                        b->Add(ADVICE_SECRET_SELL_THIRD, "tab_spy", args, why);
                        break;
                    case orders::SECRET_BLACKMAIL_TRIBUTE: blackmail("actions.secrets.blackmail_tribute.name", "secret_tribute"); break;
                    case orders::SECRET_BLACKMAIL_TECH: blackmail("actions.secrets.blackmail_tech.name", "secret_tech"); break;
                    case orders::SECRET_BLACKMAIL_VOTE: blackmail("actions.secrets.blackmail_vote.name", "secret_vote"); break;
                    default:
                        b->Add(ADVICE_SECRET_PUBLIC, "tab_spy", args, why, council ? "secret_public_council" : poor ? "secret_public_est" : nullptr, poor,
                            poor ? "secret_public_est" : nullptr);
                        break;
                }
                return;
            }
        }

        // Declare the rival the computer would; not one stronger by Peace_Losing_'s measure, nor one the list asks for peace: a
        // rivalry only makes it think worse of you, and the same list asks it for peace or for protection. No warship of its seen (0):
        // its strength is unknown, not small.
        void Rival_Advice_(s_builder* b, int16_t player, const advisor::s_empire_view& view, const s_diplomacy_plan& plan) {
            if (plan.rival < 0 || rivalry::Rival_Of(player) == plan.rival) return;
            const advisor::s_view_contact* rival = Find_Contact_(view, plan.rival);
            if (rival == nullptr || orders::Dip_Why(orders::DIP_RIVAL, player, rival->player) != orders::DIP_OK) return;
            if (rival->visible_fleet_strength.value <= 0 || Defends_Us_(*rival)) return;
            if (2 * static_cast<int64_t>(rival->visible_fleet_strength.value) > 3 * static_cast<int64_t>(view.self.fleet_strength)) return;
            for (const s_advice& advice : *b->list) {
                if (advice.kind == ADVICE_PEACE) return;
            }
            b->Add(ADVICE_RIVAL, "tab_diplomacy", {{"name", Name_(rival->player)}},
                {{"name", Name_(rival->player)}, {"theirs", Num_(rival->visible_fleet_strength.value)}, {"mine", Num_(view.self.fleet_strength)}});
        }

        // A defence pact the computer would sign in your place, with the friendliest partner, against a threat whose fleet you have seen
        // and that is not bound to defend you. Brief and medium: no word on the answer. Detailed: only with an empire whose own rule
        // would accept (Pact_Answer).
        void Pact_Advice_(s_builder* b, int16_t player, const advisor::s_empire_view& view, const s_diplomacy_plan& plan, bool detailed) {
            const advisor::s_view_contact* partner = nullptr;
            const advisor::s_view_contact* threat = nullptr;
            for (int32_t i = 0; i < view.contact_count && i < MAX_PLAYERS; ++i) {
                const advisor::s_view_contact& c = view.contacts[i];
                if (plan.with[c.player].defence < 0 || (partner != nullptr && c.relations.value <= partner->relations.value)) continue;
                const advisor::s_view_contact* foe = Find_Contact_(view, plan.with[c.player].defence);
                if (foe == nullptr || foe->visible_fleet_strength.value <= 0 || Defends_Us_(*foe)) continue;
                if (!Available_(orders::DIP_PACT, player, c.player, detailed)) continue;
                int16_t found = -1;
                if (detailed && pacts::Pact_Answer(player, c.player, &found) != pacts::ANSWER_YES) continue;
                partner = &c;
                threat = foe;
            }
            if (partner == nullptr) return;
            const std::string name = Name_(partner->player);
            const std::string aim = Name_(threat->player);
            const texts::t_args why = {{"name", name}, {"threat", aim}, {"theirs", Num_(threat->visible_fleet_strength.value)},
                {"mine", Num_(view.self.fleet_strength)}, {"relations", Num_(partner->relations.value)}};
            if (detailed) {
                b->Add(ADVICE_DEFENCE_PACT, "tab_diplomacy", {{"name", name}, {"threat", aim}}, why, "defence_pact_est", true, "defence_pact_est");
            } else {
                b->Add(ADVICE_DEFENCE_PACT, "tab_diplomacy", {{"name", name}, {"threat", aim}}, why);
            }
        }

        // A guarantee the computer would give in your place (twice the ward's strength, on good terms, a threat you both dislike). It
        // binds you to fight the threat: not one much stronger than you (End_Advice_'s measure) or bound to protect you, and
        // no strength unseen (0) is taken for weakness (the author's game on turn 198: a guarantee against the Psilon, just
        // accepted as the player's own guarantor).
        void Guarantee_Advice_(s_builder* b, int16_t player, const advisor::s_empire_view& view, const s_diplomacy_plan& plan) {
            for (int32_t i = 0; i < view.contact_count && i < MAX_PLAYERS; ++i) {
                const advisor::s_view_contact& c = view.contacts[i];
                const int16_t threat = plan.with[c.player].guarantee;
                if (threat < 0 || orders::Dip_Why(orders::DIP_GUARANTEE, player, c.player) != orders::DIP_OK) continue;
                const advisor::s_view_contact* foe = Find_Contact_(view, threat);
                if (foe == nullptr || Defends_Us_(*foe)) continue;
                if (c.visible_fleet_strength.value <= 0 || foe->visible_fleet_strength.value <= 0 || c.visible_fleet_strength.value >= view.self.fleet_strength) continue;
                if (static_cast<int64_t>(foe->visible_fleet_strength.value) > 2 * static_cast<int64_t>(view.self.fleet_strength)) continue;
                b->Add(ADVICE_GUARANTEE, "tab_diplomacy", {{"name", Name_(c.player)}, {"threat", Name_(threat)}},
                    {{"name", Name_(c.player)}, {"threat", Name_(threat)}, {"mine", Num_(view.self.fleet_strength)},
                        {"theirs", Num_(c.visible_fleet_strength.value)}});
                return;
            }
        }

        // Join an embargo the computer would join in your place, on an empire that you have no treaty of trade or research with.
        void Embargo_Advice_(s_builder* b, int16_t player, const advisor::s_empire_view& view, const s_diplomacy_plan& plan) {
            for (int32_t i = 0; i < view.contact_count && i < MAX_PLAYERS; ++i) {
                const advisor::s_view_contact& c = view.contacts[i];
                if (!plan.with[c.player].embargo_join || c.trade_treaty.value != 0 || c.research_treaty.value != 0 || b->Spares(c)) continue;
                // It holds the embargo against you (opinion::REASON_EMBARGO): not worth it with an empire at peace that is stronger
                // by Peace_Advice_'s measure or of unseen strength (the author's game on turn 217: the Psilon next door).
                if (!At_War_(c) && (c.visible_fleet_strength.value <= 0 ||
                    2 * static_cast<int64_t>(c.visible_fleet_strength.value) > 3 * static_cast<int64_t>(view.self.fleet_strength))) continue;
                if (orders::Dip_Why(orders::DIP_EMBARGO_JOIN, player, c.player) != orders::DIP_OK) continue;
                b->Add(ADVICE_EMBARGO_JOIN, "tab_diplomacy", {{"name", Name_(c.player)}},
                    {{"name", Name_(c.player)}, {"relations", Num_(c.relations.value)}});
                return;
            }
        }

        // Ask a stronger empire for protection where the computer becomes a vassal (vassals.cpp Review_: Threatens, Weak_Beside), by the
        // strengths the player sees and not the true ones. Detailed: only an empire
        // that would take you (Ask_Check), marked as an estimate.
        void Protection_Advice_(s_builder* b, int16_t player, const advisor::s_empire_view& view, bool detailed) {
            const advisor::s_view_contact* threat = nullptr;
            for (int32_t i = 0; i < view.contact_count && i < MAX_PLAYERS; ++i) {
                const advisor::s_view_contact& c = view.contacts[i];
                if (Defends_Us_(c) || !vassals::Threatens(At_War_(c), c.relations.value, c.visible_fleet_strength.value, view.self.fleet_strength)) continue;
                if (threat == nullptr || c.visible_fleet_strength.value > threat->visible_fleet_strength.value) threat = &c;
            }
            if (threat == nullptr) return;
            const advisor::s_view_contact* protector = nullptr;
            for (int32_t i = 0; i < view.contact_count && i < MAX_PLAYERS; ++i) {
                const advisor::s_view_contact& c = view.contacts[i];
                if (At_War_(c) || c.relations.value < 0 || c.visible_fleet_strength.value <= 0 || !vassals::Weak_Beside(view.self.fleet_strength, c.visible_fleet_strength.value)) continue;
                if (protector != nullptr && c.visible_fleet_strength.value <= protector->visible_fleet_strength.value) continue;
                if (!Available_(orders::DIP_VASSAL_ASK, player, c.player, detailed)) continue;
                if (detailed && vassals::Ask_Check(player, c.player) != vassals::ASK_OK) continue;
                protector = &c;
            }
            if (protector == nullptr) return;
            const std::string name = Name_(protector->player);
            const std::string danger = texts::Expand(At_War_(*threat) ? "mentat.advice_why.protection_war" : "mentat.advice_why.protection_threat",
                {{"threat", Name_(threat->player)}, {"theirs", Num_(threat->visible_fleet_strength.value)}, {"mine", Num_(view.self.fleet_strength)},
                    {"relations", Num_(threat->relations.value)}}, false);
            const texts::t_args why = {{"danger", danger}, {"name", name}, {"tribute", Num_(vassals::VASSAL_TRIBUTE)}};
            if (detailed) {
                b->Add(ADVICE_PROTECTION, "tab_diplomacy", {{"name", name}}, why, "protection_est", true, "protection_est");
            } else {
                b->Add(ADVICE_PROTECTION, "tab_diplomacy", {{"name", name}}, why);
            }
        }

        // The pirates the computer would pay for (world_events::Hire_Target, Arms_Pirates): armed at a star, or a raid. Detailed: a raid only
        // when the target has something to take (an estimate).
        void Pirates_Advice_(s_builder* b, int16_t player, const advisor::s_empire_view& view, bool detailed) {
            const advisor::s_view_contact* c = Find_Contact_(view, world_events::Hire_Target(player));
            if (c == nullptr || b->Spares(*c)) return;
            const std::string name = Name_(c->player);
            const auto add = [&](e_advice kind, int32_t price, const std::string& star, const char* estimate) {
                b->Add(kind, "tab_diplomacy", {{"name", name}, {"star", star}, {"price", Num_(price)}},
                    {{"foe", Foe_(*c)}, {"name", name}, {"star", star}, {"price", Num_(price)}, {"left", Num_(MOX::player[player].bc - price)}},
                    estimate, estimate != nullptr, estimate);
            };
            const int16_t star = world_events::Arm_Star(player, c->player);
            if (world_events::Arms_Pirates(player) && star >= 0 && star < MAX_STARS && orders::Dip_Why(orders::DIP_HIRE_ARM, player, c->player) == orders::DIP_OK) {
                add(ADVICE_PIRATES_ARM, orders::Hire_Price(player, c->player, true),
                    std::string(MOX::star[star].name, strnlen(MOX::star[star].name, sizeof(MOX::star[star].name))), nullptr);
            } else if (Available_(orders::DIP_HIRE_RAID, player, c->player, detailed, orders::DIP_POOR)) {
                add(ADVICE_PIRATES, orders::Hire_Price(player, c->player, false), "", detailed ? "pirates_est" : nullptr);
            }
        }

        // Propose a marriage where the computers marry each other (covenants::Can_Marry), the other's opinion at the detailed level only.
        void Marry_Advice_(s_builder* b, int16_t player, const advisor::s_empire_view& view, bool detailed) {
            for (int32_t i = 0; i < view.contact_count && i < MAX_PLAYERS; ++i) {
                const advisor::s_view_contact& c = view.contacts[i];
                if (c.relations.value < covenants::MARRY_FRIENDSHIP) continue;
                if (!Available_(orders::DIP_MARRY, player, c.player, detailed, orders::DIP_REFUSE_OPINION)) continue;
                const std::string name = Name_(c.player);
                const texts::t_args why = {{"name", name}, {"relations", Num_(c.relations.value)}, {"opinion", Num_(covenants::FAMILY_OPINION)}};
                if (detailed) {
                    b->Add(ADVICE_MARRY, "tab_diplomacy", {{"name", name}}, why, "marry_est", true, "marry_est");
                } else {
                    b->Add(ADVICE_MARRY, "tab_diplomacy", {{"name", name}}, why);
                }
                return;
            }
        }

        // ---- M2d: the acts the first tabs' advice left out ----
        // More readers, each checked for writes and draws: orders::Dip_Why for DIP_CLAUSE, DIP_EMBARGO,
        // DIP_EMBARGO_LEAVE, DIP_VASSAL_FREE, DIP_RIVAL_DROP, DIP_HIRE_ARM (covenants::Clause_Check, Find_Clause;
        // pacts::Has_Pact, Guarantees; embargo::Can_Declare, Can_Leave; vassals::Overlord, Is_Vassal_Of; rivalry::Rival_Of;
        // world_events::Hire_Check and the new Arm_Star, which only read colonies and events); vassals::Overlord; secrets::Slots.
        // Honesty as in M2b: what the human knows (wars and alliances of the others as the public bits of the view, strengths seen,
        // the human's own treaties and relations) is used at every level; a computer's own opinion or purse is asked only at the detailed
        // level and the line is marked as the mentat's estimate. No advice to end a pact, a guarantee or a marriage: the computer
        // never does, the rules end them for everyone (pacts.cpp Review_, covenants.cpp Keep_Marriages_).

        // A secret clause as the computers sign it (covenants::Can_Sign): with a friend, against an empire you both think ill of. Brief and
        // medium: the friend is at war with that empire (public), its own opinions are not counted. Detailed: the whole check, an estimate.
        void Clause_Advice_(s_builder* b, int16_t player, const advisor::s_empire_view& view, bool detailed) {
            for (int32_t i = 0; i < view.contact_count && i < MAX_PLAYERS; ++i) {
                const advisor::s_view_contact& c = view.contacts[i];
                if (At_War_(c) || c.relations.value < covenants::SIGN_FRIENDSHIP) continue;
                for (int32_t k = 0; k < view.contact_count && k < MAX_PLAYERS; ++k) {
                    const advisor::s_view_contact& threat = view.contacts[k];
                    if (k == i || threat.relations.value > covenants::SIGN_HATRED || Defends_Us_(threat)) continue;
                    if (!detailed && (threat.player >= 8 || ((c.at_war_with >> threat.player) & 1) == 0)) continue;
                    if (!Available_(orders::DIP_CLAUSE, player, c.player, detailed, orders::DIP_REFUSE_OPINION, orders::DIP_NO_HATRED, threat.player)) continue;
                    const char* const name = detailed ? "clause_est" : nullptr;
                    b->Add(ADVICE_CLAUSE, "tab_diplomacy", {{"name", Name_(c.player)}, {"threat", Name_(threat.player)}},
                        {{"name", Name_(c.player)}, {"threat", Name_(threat.player)}, {"hatred", Num_(threat.relations.value)},
                            {"relations", Num_(c.relations.value)}}, name, detailed, name);
                    return;
                }
            }
        }

        // Declare the embargo the computer would, on an empire you have no treaty with to lose; not on a stronger one at peace.
        void Embargo_Declare_Advice_(s_builder* b, int16_t player, const advisor::s_empire_view& view, const s_diplomacy_plan& plan) {
            for (int32_t i = 0; i < view.contact_count && i < MAX_PLAYERS; ++i) {
                const advisor::s_view_contact& c = view.contacts[i];
                if (c.player != plan.embargo || c.trade_treaty.value != 0 || c.research_treaty.value != 0 || c.pact != 0 || b->Spares(c)) continue;
                if (!At_War_(c) && (c.visible_fleet_strength.value <= 0 ||
                    2 * static_cast<int64_t>(c.visible_fleet_strength.value) > 3 * static_cast<int64_t>(view.self.fleet_strength))) continue;
                if (orders::Dip_Why(orders::DIP_EMBARGO, player, c.player) != orders::DIP_OK) continue;
                const std::string name = Name_(c.player);
                b->Add(ADVICE_EMBARGO, "tab_diplomacy", {{"name", name}}, {{"name", name}, {"relations", Num_(c.relations.value)}},
                    At_War_(c) ? "embargo_war" : "embargo");
                return;
            }
        }

        // Leave the embargo you declared where the computer lifts its own (embargo::Would_Lift).
        void Embargo_Leave_Advice_(s_builder* b, int16_t player, const advisor::s_empire_view& view) {
            for (int32_t i = 0; i < view.contact_count && i < MAX_PLAYERS; ++i) {
                const advisor::s_view_contact& c = view.contacts[i];
                if (c.our_embargo == 0 || embargo::Record(c.player)->initiator != player) continue;
                if (!embargo::Would_Lift(c.player, c.relations.value, std::popcount(c.at_war_with))) continue;
                if (orders::Dip_Why(orders::DIP_EMBARGO_LEAVE, player, c.player) != orders::DIP_OK) continue;
                b->Court(c.player);
                b->Add(ADVICE_EMBARGO_LEAVE, "tab_diplomacy", {{"name", Name_(c.player)}}, {{"name", Name_(c.player)}, {"relations", Num_(c.relations.value)}});
                return;
            }
        }

        // Break away from the overlord once you are at least the module's share of its visible strength.
        void Vassal_Free_Advice_(s_builder* b, int16_t player, const advisor::s_empire_view& view) {
            const int16_t overlord = vassals::Overlord(player);
            if (overlord < 0) return;
            const advisor::s_view_contact* c = Find_Contact_(view, overlord);
            if (c == nullptr || c->visible_fleet_strength.value <= 0 || orders::Dip_Why(orders::DIP_VASSAL_FREE, player, overlord) != orders::DIP_OK) return;
            if (100 * static_cast<int64_t>(view.self.fleet_strength) < static_cast<int64_t>(vassals::GROWN_PERCENT) * c->visible_fleet_strength.value) return;
            const std::string name = Name_(overlord);
            b->Add(ADVICE_VASSAL_FREE, "tab_diplomacy", {{"name", name}},
                {{"name", name}, {"mine", Num_(view.self.fleet_strength)}, {"theirs", Num_(c->visible_fleet_strength.value)},
                    {"percent", Num_(vassals::GROWN_PERCENT)}});
        }

        // Drop the rival where the computer would: friends again, or its strategy names another.
        void Rival_Drop_Advice_(s_builder* b, int16_t player, const advisor::s_empire_view& view, const advisor::s_directive& d, bool has_directive,
            const s_diplomacy_plan& plan) {
            const int16_t rival = rivalry::Rival_Of(player);
            if (rival < 0 || !plan.rival_drop) return;
            const advisor::s_view_contact* c = Find_Contact_(view, rival);
            if (c == nullptr || orders::Dip_Why(orders::DIP_RIVAL_DROP, player, rival) != orders::DIP_OK) return;
            const std::string name = Name_(rival);
            const bool treaty = c->treaty.value == TREATY_PEACE || c->treaty.value == TREATY_ALLIANCE;
            b->Court(rival);
            if (treaty || c->relations.value > 0) {
                b->Add(ADVICE_RIVAL_DROP, "tab_diplomacy", {{"name", name}}, {{"name", name}, {"relations", Num_(c->relations.value)}},
                    treaty ? "rival_drop_peace" : "rival_drop_warm");
            } else if (has_directive && d.main_rival < MAX_PLAYERS && d.main_rival != rival) {
                b->Add(ADVICE_RIVAL_DROP, "tab_diplomacy", {{"name", name}}, {{"name", name}, {"other", Name_(d.main_rival)}}, "rival_drop_other");
            }
        }

        // The tabs' advice: only for a human who may act (events human_actions on, no network game).
        void Action_Advice_(s_builder* b, int16_t player, uint8_t detail_level, const advisor::s_empire_view& view, const advisor::s_directive& d,
            bool has_directive, const s_diplomacy_plan& plan) {
            if (!orders::Human_Acts(player)) return;
            const bool detailed = detail_level >= DETAIL_DETAILED;
            Rival_Drop_Advice_(b, player, view, d, has_directive, plan);  // these two first: nothing hostile is said beside them
            Embargo_Leave_Advice_(b, player, view);
            Net_Advice_(b, player, view, d, has_directive);
            Counter_Advice_(b, player);
            Smear_Advice_(b, player, view);
            Secret_Advice_(b, player, view, detailed);
            Rival_Advice_(b, player, view, plan);
            Pact_Advice_(b, player, view, plan, detailed);
            Guarantee_Advice_(b, player, view, plan);
            Embargo_Advice_(b, player, view, plan);
            Protection_Advice_(b, player, view, detailed);
            Pirates_Advice_(b, player, view, detailed);
            Marry_Advice_(b, player, view, detailed);
            // M2d
            Clause_Advice_(b, player, view, detailed);
            Embargo_Declare_Advice_(b, player, view, plan);
            Vassal_Free_Advice_(b, player, view);
        }
    } // namespace

    s_read_only_scope::s_read_only_scope() : saved(AIPOWER::read_only_strength) {
        AIPOWER::read_only_strength = true;
    }

    s_read_only_scope::~s_read_only_scope() {
        AIPOWER::read_only_strength = saved;
    }

    bool Advice_Input(int16_t player, s_advice_input* out) {
        if (out == nullptr || player < 0 || player >= Players_() || MOX::player == nullptr) return false;
        const game::s_view world = legacy_world::World();
        out->view = std::make_unique<advisor::s_empire_view>();
        if (!advisor::Build_Empire_View(&world, static_cast<uint8_t>(player), out->view.get())) {
            out->view.reset();
            return false;
        }
        std::string note;
        out->has_directive = advisor::Rules_Directive(out->view.get(), &out->directive, &note);
        const advisor::s_view_self& self = out->view->self;
        bool explore = 2 * self.stars_explored < self.stars_total;
        for (int32_t i = 0; i < out->view->contact_count && i < MAX_PLAYERS; ++i) explore = explore && !At_War_(out->view->contacts[i]);
        out->turn = Computer_Turn(player, out->has_directive ? &out->directive : nullptr, self.free_planets_in_reach, self.free_outpost_sites_in_reach, explore);
        return true;
    }

    void Collect_Advice(int16_t player, uint8_t detail_level, const s_advice_input& in, std::vector<s_advice>* out) {
        if (out == nullptr || in.view == nullptr) return;
        const advisor::s_empire_view& view = *in.view;
        const advisor::s_directive& directive = in.directive;
        const bool has_directive = in.has_directive;
        s_builder builder{out};
        Alert_Advice_(&builder, player, detail_level, view, in.turn);
        Beasts_Advice_(&builder, player, detail_level);
        Peace_Advice_(&builder, view, directive, has_directive, in.turn.diplomacy);
        Spy_Advice_(&builder, player, view, directive, has_directive, in.turn.spies_wanted);
        Agents_Advice_(&builder, player, view);
        Treaty_Advice_(&builder, player, view, in.turn.diplomacy);
        Economy_Advice_(&builder, player, view);
        Turn_Advice(player, in, out);
        Economy_Advice(player, view.self.free_planets_in_reach, view.self.free_outpost_sites_in_reach, in.turn.scouts, out);
        if (detail_level >= DETAIL_DETAILED) Estimate_Advice_(&builder, player, view, directive, has_directive, in.turn.diplomacy);
        Action_Advice_(&builder, player, detail_level, view, directive, has_directive, in.turn.diplomacy);
    }

    void Build_Advice(int16_t player, uint8_t detail_level, std::vector<s_advice>* out) {
        if (out == nullptr) return;
        out->clear();
        if (player < 0 || player >= Players_() || MOX::player == nullptr) return;
        const s_read_only_scope read_only;
        s_advice_input in;
        if (!Advice_Input(player, &in)) return;
        Collect_Advice(player, detail_level, in, out);

        std::stable_sort(out->begin(), out->end(), [](const s_advice& a, const s_advice& b) { return a.urgency < b.urgency; });
        const size_t limit = detail_level >= DETAIL_DETAILED ? out->size()
            : static_cast<size_t>(detail_level == DETAIL_MEDIUM ? ADVICE_MEDIUM : ADVICE_BRIEF);
        if (out->size() > limit) out->resize(limit);
    }

} // namespace mentat
