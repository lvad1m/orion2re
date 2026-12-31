#include "pch.h"

#include "game/mentat.h"

#include "config/config_runtime.h"

#include <cstring>
#include <string>
#include <vector>

// The mentat's Help tab, the data side (docs/LocalLLM/mentat.md, M2c): which new mechanics are on in this game, by the
// launcher's categories, and which mechanic a line of the summary, an alert or an advice belongs to. It only reads: each
// setting is read through the config runtime by its name ("namespace.name"), so it follows what the player set, the same way
// the debugger's tree does. The table is the list of tools/launcher/mechanics.json5 (a test compares them); the texts are
// data/base/texts mechanics.<namespace>.<name>.title and .body.
namespace mentat {

    namespace {
        struct s_row {
            const char* category;
            const char* key;
        };

        const s_row TABLE[] = {
            {"interface_and_presentation", "interface.chronicle"},
            {"interface_and_presentation", "interface.auto_backup"},
            {"interface_and_presentation", "interface.auto_backup_player_names"},
            {"interface_and_presentation", "multiplayer.silent_player_drop"},
            {"colonies_and_economy", "loyalty.colony_stability"},
            {"colonies_and_economy", "loyalty.tax_temper"},
            {"colonies_and_economy", "loyalty.leaders"},
            {"colonies_and_economy", "loyalty.leader_rivalry"},
            {"colonies_and_economy", "loyalty.ambitious_governors"},
            {"tactical_combat", "combat.ai_tactical_battles"},
            {"tactical_combat", "combat.ai_focus_fire"},
            {"tactical_combat", "combat.ai_keep_range"},
            {"tactical_combat", "combat.ai_withdraw_damaged"},
            {"tactical_combat", "combat.ai_value_retreat"},
            {"tactical_combat", "combat.ai_real_volley"},
            {"tactical_combat", "combat.ai_siege"},
            {"tactical_combat", "combat.ai_wear_down"},
            {"ai_and_diplomacy", "diplomacy.opinion"},
            {"ai_and_diplomacy", "diplomacy.vassals"},
            {"ai_and_diplomacy", "diplomacy.secret_clauses"},
            {"ai_and_diplomacy", "diplomacy.marriages"},
            {"ai_and_diplomacy", "diplomacy.hostages"},
            {"ai_and_diplomacy", "diplomacy.prisoners"},
            {"ai_and_diplomacy", "diplomacy.spy_prison"},
            {"ai_and_diplomacy", "diplomacy.council_bribery"},
            {"ai_and_diplomacy", "diplomacy.council_bribery_exposes_voters"},
            {"ai_and_diplomacy", "diplomacy.ultimatums"},
            {"ai_and_diplomacy", "diplomacy.red_wedding"},
            {"ai_and_diplomacy", "diplomacy.titles"},
            {"ai_and_diplomacy", "diplomacy.slow_grudges"},
            {"ai_and_diplomacy", "diplomacy.rivalry"},
            {"ai_and_diplomacy", "diplomacy.pacts"},
            {"ai_and_diplomacy", "diplomacy.embargo"},
            {"ai_and_diplomacy", "diplomacy.council_resolutions"},
            {"ai_and_diplomacy", "diplomacy.proxy_wars"},
            {"ai_and_diplomacy", "diplomacy.neighbour_model"},
            {"ai_and_diplomacy", "diplomacy.favours"},
            {"ai_and_diplomacy", "advisor.rules_production"},
            {"ai_and_diplomacy", "advisor.rules_war_goals"},
            {"ai_and_diplomacy", "advisor.rules_tactics"},
            {"espionage", "dice.combat_log"},
            {"espionage", "dice.combat_crits"},
            {"espionage", "spy.network"},
            {"espionage", "spy.counterintelligence"},
            {"espionage", "spy.counter_agents"},
            {"espionage", "spy.ranks"},
            {"espionage", "spy.reveal_plans"},
            {"espionage", "spy.forged_letters"},
            {"espionage", "spy.spy_fate"},
            {"espionage", "spy.disinformation"},
            {"espionage", "spy.secrets"},
            {"espionage", "spy.smear"},
            {"espionage", "spy.council_kompromat"},
            {"espionage", "spy.kompromat_scandal"},
            {"espionage", "spy.scandal_breaks_pacts"},
            {"espionage", "spy.hired_pirates"},
            {"espionage", "spy.inside_man"},
            {"espionage", "spy.mole_hunt"},
            {"espionage", "spy.canary_trap"},
            {"espionage", "spy.interrogation"},
            {"espionage", "spy.guards"},
            {"espionage", "spy.frame_trail"},
            {"galaxy_and_events", "events.new_events"},
            {"galaxy_and_events", "events.crises"},
            {"galaxy_and_events", "events.situations"},
            {"galaxy_and_events", "events.weariness_by_government"},
            {"galaxy_and_events", "events.weariness_by_aggressor"},
            {"galaxy_and_events", "events.crisis_front"},
            {"galaxy_and_events", "events.become_crisis"},
            {"galaxy_and_events", "events.news"},
            {"galaxy_and_events", "events.news_intelligence"},
            {"galaxy_and_events", "events.projects"},
            {"galaxy_and_events", "events.wanderers"},
            {"galaxy_and_events", "events.human_choices"},
            {"galaxy_and_events", "events.human_actions"},
            {"galaxy_and_events", "events.incidents"},
            {"galaxy_and_events", "events.overtures"},
            {"galaxy_and_events", "events.pirate_world"},
            {"galaxy_and_events", "events.beasts"},
            {"galaxy_and_events", "events.discoveries"},
            {"galaxy_and_events", "events.heroes"},
            {"galaxy_and_events", "events.moo_world"},
            {"government_and_victory", "gameplay.council_without_humans"},
        };

        // The mechanic a text key belongs to: the key of an alert, a summary line or an advice (a "why" line goes with its text).
        struct s_link {
            const char* key;       // the exact text key
            const char* mechanic;
        };
        const s_link LINKS[] = {
            {"mentat.alert.secession", "loyalty.colony_stability"},
            {"mentat.alert.unrest", "loyalty.colony_stability"},
            {"mentat.alert.rebels", "loyalty.colony_stability"},
            {"mentat.alert.spy", "spy.spy_fate"},
            {"mentat.alert.ultimatum", "diplomacy.ultimatums"},
            {"mentat.alert.prisoner", "diplomacy.prisoners"},
            {"mentat.alert.weariness", "events.situations"},
            {"mentat.alert.crisis", "events.crises"},
            {"mentat.alert.antarans", "events.crisis_front"},
            {"mentat.alert.beasts_swallowed", "events.beasts"},
            {"mentat.alert.beasts_harvesters", "events.beasts"},
            {"mentat.pending", "events.human_choices"},
            {"mentat.espionage.network", "spy.network"},
            {"mentat.espionage.caught", "spy.spy_fate"},
            {"mentat.ranking_line", "events.news"},
            {"mentat.event.war", "events.news"},
            {"mentat.event.peace", "events.news"},
            {"mentat.event.alliance", "events.news"},
            {"mentat.event.pact", "events.news"},
            {"mentat.event.peace_ended", "events.news"},
            {"mentat.event.eliminated", "events.news"},
        };
        // The advice names (mentat.advice.<name> and mentat.advice_why.<name>).
        const s_link ADVICE_LINKS[] = {
            {"unrest", "loyalty.colony_stability"},
            {"choices", "events.human_choices"},
            {"spy_send", "spy.network"},
            {"spy_steal", "spy.network"},
            {"spy_sabotage", "spy.network"},
            {"net_sabotage", "spy.network"},
            {"net_unrest", "spy.network"},
            {"net_data", "spy.network"},
            {"counter_agent", "spy.counter_agents"},
            {"resident", "spy.ranks"},
            {"saboteur", "spy.ranks"},
            {"counter_heighten", "spy.counterintelligence"},
            {"counter_normal", "spy.counterintelligence"},
            {"smear", "spy.smear"},
            {"secret_public", "spy.secrets"},
            {"secret_blackmail", "spy.secrets"},
            {"secret_stale", "spy.secrets"},
            {"opinion", "diplomacy.opinion"},
            {"rival", "diplomacy.rivalry"},
            {"defence_pact", "diplomacy.pacts"},
            {"guarantee", "diplomacy.pacts"},
            {"protection", "diplomacy.vassals"},
            {"protection_threat", "diplomacy.vassals"},
            {"embargo_join", "diplomacy.embargo"},
            {"pirates", "spy.hired_pirates"},
            {"marry", "diplomacy.marriages"},
            {"marry_est", "diplomacy.marriages"},
            {"clause", "diplomacy.secret_clauses"},
            {"clause_est", "diplomacy.secret_clauses"},
            {"pact_end", "diplomacy.pacts"},
            {"pact_end_war", "diplomacy.pacts"},
            {"pact_end_enemy", "diplomacy.pacts"},
            {"guarantee_end", "diplomacy.pacts"},
            {"guarantee_end_war", "diplomacy.pacts"},
            {"guarantee_end_enemy", "diplomacy.pacts"},
            {"embargo", "diplomacy.embargo"},
            {"embargo_war", "diplomacy.embargo"},
            {"embargo_leave", "diplomacy.embargo"},
            {"vassal_free", "diplomacy.vassals"},
            {"divorce", "diplomacy.marriages"},
            {"divorce_war", "diplomacy.marriages"},
            {"divorce_betrayed", "diplomacy.marriages"},
            {"rival_drop", "diplomacy.rivalry"},
            {"rival_drop_weak", "diplomacy.rivalry"},
            {"rival_drop_peace", "diplomacy.rivalry"},
            {"pirates_arm", "spy.hired_pirates"},
            {"secret_sell", "spy.secrets"},
            {"harvesters", "events.beasts"},
            {"harvesters_base", "events.beasts"},
            {"harvesters_estimate", "events.beasts"},
            {"harvesters_base_estimate", "events.beasts"},
            {"rescue", "events.beasts"},
            {"swarm_back", "events.beasts"},
            {"swarm_back_held", "events.beasts"},
            {"secret_sell_est", "spy.secrets"},
        };

        bool Starts_With_(const std::string& text, const char* prefix) {
            return text.compare(0, std::strlen(prefix), prefix) == 0;
        }

        // The settings, found once by name (the schema does not change while the game runs).
        bool Read_On_(const char* key) {
            static std::vector<config::s_variable_accessor> accessors;
            static bool resolved = false;
            if (!resolved) {
                resolved = true;
                accessors.resize(sizeof(TABLE) / sizeof(TABLE[0]));
                for (size_t i = 0; i < accessors.size(); ++i) {
                    if (!config::Find_Variable_Accessor(TABLE[i].key, std::strlen(TABLE[i].key), &accessors[i])) {
                        accessors[i].variable_id = UINT32_MAX;
                    }
                }
            }
            for (size_t i = 0; i < accessors.size(); ++i) {
                if (std::strcmp(TABLE[i].key, key) != 0) continue;
                if (accessors[i].variable_id == UINT32_MAX) return false;
                config::s_typed_value value;
                return config::generated::Get_Current_Leaf_Value(accessors[i].variable_id, accessors[i].leaf_index, &value) &&
                    value.type == config::CONFIG_VALUE_BOOL && value.bool_value;
            }
            return false;
        }

        // ASCII and Cyrillic (UTF-8) lower-cased: the search box must not care about the case of a Russian title.
        std::string Fold_(const std::string& text) {
            std::string out;
            out.reserve(text.size());
            for (size_t i = 0; i < text.size(); ++i) {
                const unsigned char c = static_cast<unsigned char>(text[i]);
                if (c >= 'A' && c <= 'Z') {
                    out.push_back(static_cast<char>(c + 32));
                } else if (c == 0xD0 && i + 1 < text.size()) {
                    const unsigned char d = static_cast<unsigned char>(text[i + 1]);
                    if (d >= 0x90 && d <= 0x9F) {          // A-P
                        out.push_back(static_cast<char>(0xD0));
                        out.push_back(static_cast<char>(d + 0x20));
                    } else if (d >= 0xA0 && d <= 0xAF) {   // R-Ya
                        out.push_back(static_cast<char>(0xD1));
                        out.push_back(static_cast<char>(d - 0x20));
                    } else if (d == 0x81) {                // Yo
                        out.push_back(static_cast<char>(0xD1));
                        out.push_back(static_cast<char>(0x91));
                    } else {
                        out.push_back(static_cast<char>(c));
                        out.push_back(static_cast<char>(d));
                    }
                    ++i;
                } else {
                    out.push_back(static_cast<char>(c));
                }
            }
            return out;
        }
    } // namespace

    std::vector<std::string> All_Mechanics() {
        std::vector<std::string> list;
        for (const s_row& row : TABLE) list.emplace_back(row.key);
        return list;
    }

    std::string Mechanic_Category(const std::string& mechanic) {
        for (const s_row& row : TABLE) {
            if (mechanic == row.key) return row.category;
        }
        return std::string();
    }

    bool Mechanic_Enabled(const std::string& mechanic) {
        return Read_On_(mechanic.c_str());
    }

    std::vector<s_help_group> Enabled_Mechanics() {
        std::vector<s_help_group> groups;
        for (const s_row& row : TABLE) {
            if (!Read_On_(row.key)) continue;
            if (groups.empty() || groups.back().category != row.category) {
                groups.push_back(s_help_group{row.category, {}});
            }
            groups.back().mechanics.emplace_back(row.key);
        }
        return groups;
    }

    int32_t Enabled_Mechanic_Count() {
        int32_t count = 0;
        for (const s_row& row : TABLE) {
            if (Read_On_(row.key)) ++count;
        }
        return count;
    }

    std::string Mechanic_For_Key(const std::string& text_key) {
        for (const s_link& link : LINKS) {
            if (text_key == link.key) return link.mechanic;
        }
        const char* const prefixes[] = {"mentat.advice.", "mentat.advice_why."};
        for (const char* prefix : prefixes) {
            if (!Starts_With_(text_key, prefix)) continue;
            const std::string name = text_key.substr(std::strlen(prefix));
            for (const s_link& link : ADVICE_LINKS) {
                if (name == link.key) return link.mechanic;
            }
        }
        return std::string();
    }

    bool Title_Matches(const std::string& title, const std::string& query) {
        return query.empty() || Fold_(title).find(Fold_(query)) != std::string::npos;
    }

} // namespace mentat
