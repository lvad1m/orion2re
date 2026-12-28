#include "pch.h"

#include "game/frame_trail.h"

#include "game/bill.h"
#include "game/chronicle.h"
#include "game/dice.h"
#include "game/diplodef.h"
#include "game/diplomac.h"
#include "game/intrigue.h"
#include "game/msg.h"
#include "game/opinion.h"
#include "game/orders.h"
#include "game/random.h"
#include "game/spy.h"
#include "game/spy_ranks.h"
#include "game/techdata.h"
#include "game/war_odds.h"

#include <algorithm>

// The behaviour of the frame-ups' trail (race-character.md section 10); the state and its save section are in frame_trail_state.cpp.
// game_random is drawn only by a try of an empire that was framed and keeps agents.
namespace frame_trail {

    namespace {
        constexpr int8_t STATUS_IN_LIMBO = 2;          // a leader held: in the pool, assigned or on the way
        constexpr int8_t FIRST_WAR = 4;                // s_player::treaty: this and above is war
        constexpr int8_t ALLIED = 2;
        constexpr int8_t RELATIONS_MAX = 65;           // without an alliance (diplomac::Change_Relations)
        constexpr int32_t COUNCIL_WAR = 3;             // diplodef::COUNCIL_FLAG: the final war, no peace
        constexpr int32_t INCIDENT_THEFT = 1;          // diplomac::Change_Relations; one more when it is blamed on another
        constexpr int32_t INCIDENT_SABOTAGE = 3;

        int16_t Players_() {
            return static_cast<int16_t>(std::min<int32_t>(MOX::NUM_PLAYERS, MAX_PLAYERS));
        }

        bool Alive_(int16_t player) {
            return player >= 0 && player < Players_() && MOX::player[player].eliminated == 0;
        }

        bool Human_(int16_t player) {
            return MOX::player[player].objectives == PLAYER_OBJECTIVE_HUMAN;
        }

        bool At_War_(int16_t a, int16_t b) {
            return MOX::player[a].treaty[b] >= FIRST_WAR;
        }

        bool Has_Skill_(int16_t player, int32_t mask) {
            for (int16_t i = 0; i < MAX_LEADERS; ++i) {
                const s_leader_data& l = MOX::leaders[i];
                if (l.player_index == player && l.status >= 0 && l.status <= STATUS_IN_LIMBO && (l.general_skills & mask) != 0) return true;
            }
            return false;
        }

        void Modifiers_(int16_t framed, int16_t culprit, dice::s_modifier modifiers[4]) {
            int16_t offense = 0;
            int16_t defense = 0;
            spy::Compute_Spy_Bonuses(&MOX::player[culprit], &offense, &defense);
            modifiers[0] = {"agents", std::min(AGENTS_MAX, Agents(framed) / 2)};
            modifiers[1] = {"spy master", Has_Skill_(framed, LEADER_GENERAL_SKILL_SPY_MASTER | LEADER_GENERAL_SKILL_SPY_MASTER2) ? SKILL_BONUS : 0};
            modifiers[2] = {"telepath", Has_Skill_(framed, LEADER_GENERAL_SKILL_TELEPATH | LEADER_GENERAL_SKILL_TELEPATH2) ? SKILL_BONUS : 0};
            modifiers[3] = {"the culprit's skill", -(offense / 10)};
        }

        void Erase_(int32_t index) {
            s_state* s = State();
            for (int32_t i = index; i + 1 < s->count; ++i) s->frame[i] = s->frame[i + 1];
            s->frame[--s->count] = s_frame{};
        }

        bool Standing_(const s_frame& f) {
            return Alive_(f.culprit) && Alive_(f.victim) && Alive_(f.framed);
        }

        const char* Deed_Word_(uint8_t deed) {
            return deed == DEED_THEFT ? "theft" : "sabotage";
        }

        std::string Named_(const char* name) {
            return name != nullptr ? std::string(name) : std::string("?");
        }

        // A line for a human: `key` with the deed's word at its end, and what was stolen or destroyed.
        void Tell_(int16_t player, const char* key, const s_frame& f, chronicle::t_args args = {}) {
            const bool theft = f.deed == DEED_THEFT;
            args.push_back({"name", chronicle::Empire(f.culprit)});
            args.push_back({"victim", chronicle::Empire(f.victim)});
            args.push_back({"framed", chronicle::Empire(f.framed)});
            args.push_back({"what", theft ? Named_(TECHDATA::technology_applications[f.what].name) : Named_(TECHDATA::buildings[f.what].name)});
            chronicle::Add(player, chronicle::GROUP_YOU, (std::string("chronicle.frame.") + key + "_" + Deed_Word_(f.deed)).c_str(), std::move(args));
        }
    } // namespace

    int32_t Agents(int16_t player) {
        if (!Alive_(player)) return 0;
        int32_t agents = BILL::Get_Their_Spy_Number(player, player);
        for (int16_t c = 0; c < MOX::NUM_COLONIES && c < MAX_COLONIES; ++c) {
            if (MOX::colony[c].owner == player) agents += spy_ranks::Counter_Agents(c);
        }
        return agents;
    }

    int32_t Chance_Percent(int16_t framed, int16_t culprit) {
        if (!Alive_(framed) || !Alive_(culprit) || Agents(framed) <= 0) return 0;
        dice::s_modifier modifiers[4];
        Modifiers_(framed, culprit, modifiers);
        return dice::Success_Chance_Percent(static_cast<dice::e_roll_kind>(dice::roll_kind),
            modifiers[0].value + modifiers[1].value + modifiers[2].value + modifiers[3].value, DIFFICULTY);
    }

    void On_Framed(int16_t culprit, int16_t victim, int16_t framed, e_deed deed, int16_t what, int16_t planet, int32_t penalty, int32_t before) {
        if (framed == culprit || !Alive_(culprit) || !Alive_(victim) || !Alive_(framed)) return;
        const int32_t after = Human_(victim) ? before : MOX::player[victim].relations[framed];
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "frame: stardate %d, the %s of player %d against player %d is blamed on player %d: relations %d -> %d, agents %d, chance %d %%",
            (int)MOX::stardate, Deed_Word_(deed), (int)culprit, (int)victim, (int)framed, (int)before, (int)after, (int)Agents(framed),
            (int)Chance_Percent(framed, culprit));
        if (!enabled) return;
        s_state* s = State();
        if (s->count >= MAX_FRAMES) Erase_(0);
        s_frame& f = s->frame[s->count++];
        f = s_frame{};
        f.culprit = static_cast<int8_t>(culprit);
        f.victim = static_cast<int8_t>(victim);
        f.framed = static_cast<int8_t>(framed);
        f.deed = deed;
        f.what = what;
        f.planet = planet;
        f.before = static_cast<int8_t>(std::clamp<int32_t>(before, -100, 100));
        f.taken = static_cast<uint8_t>(std::clamp<int32_t>(before - after, 0, 200));
        f.penalty = static_cast<uint8_t>(std::clamp<int32_t>(-penalty, 0, 200));
        f.turn = MOX::stardate;
        Tell_(framed, "accused", f);
        if (Agents(framed) <= 0) chronicle::Add(framed, chronicle::GROUP_YOU, "chronicle.frame.no_agents");
    }

    bool Investigate(int32_t index, const int32_t* dice_values) {
        s_state* s = State();
        if (!enabled || index < 0 || index >= s->count) return false;
        s_frame& f = s->frame[index];
        if (f.found != 0 || !Standing_(f) || Agents(f.framed) <= 0) return false;
        dice::s_modifier modifiers[4];
        Modifiers_(f.framed, f.culprit, modifiers);
        const dice::s_check check = dice_values != nullptr
            ? dice::Resolve_Check(static_cast<dice::e_roll_kind>(dice::roll_kind), dice_values, modifiers, 4, DIFFICULTY)
            : dice::Roll_Check(modifiers, 4, DIFFICULTY);
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "frame: stardate %d, player %d looks for who framed it before player %d: %s", (int)MOX::stardate, (int)f.framed,
            (int)f.victim, dice::Describe_Check("inquiry", check, modifiers, 4).c_str());
        if (check.outcome < dice::OUTCOME_SUCCESS) return false;
        f.found = 1;
        opinion::Add(f.framed, f.culprit, opinion::REASON_PLOTTED_AGAINST_US, intrigue::PLOTTED_OPINION);
        Tell_(f.framed, "found", f);
        return true;
    }

    int32_t Proof(int16_t framed, int16_t victim) {
        if (!enabled || !Alive_(framed) || !Alive_(victim) || MOX::player[framed].contact[victim] == 0) return -1;
        const s_state* s = State();
        for (int32_t i = s->count - 1; i >= 0; --i) {
            const s_frame& f = s->frame[i];
            if (f.found != 0 && f.framed == framed && f.victim == victim && Alive_(f.culprit)) return i;
        }
        return -1;
    }

    bool War_Over(const s_frame& f) {
        if (!Alive_(f.victim) || !Alive_(f.framed) || Human_(f.victim) || !At_War_(f.victim, f.framed)) return false;
        if (diplodef::COUNCIL_FLAG == COUNCIL_WAR) return false;
        const int32_t cause = (f.deed == DEED_THEFT ? INCIDENT_THEFT : INCIDENT_SABOTAGE) + 1;
        return MOX::player[f.victim].last_bad_diplomatic_incident[f.framed] == cause;
    }

    bool Shows(int16_t framed, int16_t victim) {
        const int32_t index = Proof(framed, victim);
        return index >= 0 && (!At_War_(framed, victim) || War_Over(State()->frame[index]));
    }

    int32_t Given_Back(const s_frame& f) {
        if (!Alive_(f.victim) || !Alive_(f.framed) || Human_(f.victim) || At_War_(f.victim, f.framed)) return 0;
        const s_player& victim = MOX::player[f.victim];
        const int32_t base = victim.base_relations[f.framed];
        const int32_t drift = std::max(0, MOX::stardate - f.turn) / DRIFT_TURNS;
        // Where the relations would stand without the frame; more than this is not the frame's doing.
        const int32_t without = f.before > base ? std::max(base, f.before - drift) : std::min(base, f.before + drift);
        return std::clamp<int32_t>(without - victim.relations[f.framed], 0, f.taken);
    }

    e_answer Answer(int16_t framed, int16_t victim) {
        const int32_t index = Proof(framed, victim);
        if (index < 0) return ANSWER_NONE;
        if (!War_Over(State()->frame[index])) return ANSWER_RELATIONS;
        return war_odds::War_Points(victim, framed) <= 0 ? ANSWER_PEACE : ANSWER_WAR;
    }

    e_answer Show(int16_t framed, int16_t victim) {
        const e_answer answer = Answer(framed, victim);
        if (answer == ANSWER_NONE) return answer;
        const int32_t index = Proof(framed, victim);
        const s_frame f = State()->frame[index];
        Erase_(index);
        s_player& judge = MOX::player[victim];
        s_player& innocent = MOX::player[framed];
        // The culprit is charged as if the victim had caught it itself.
        const bool theft = f.deed == DEED_THEFT;
        diplomac::Change_Relations(static_cast<int16_t>(-static_cast<int32_t>(f.penalty)), f.culprit, victim,
            static_cast<int16_t>(theft ? INCIDENT_THEFT : INCIDENT_SABOTAGE), theft ? int16_t(0) : f.planet, f.what);
        if (answer != ANSWER_RELATIONS) {
            judge.last_bad_diplomatic_incident[framed] = 0;
            judge.dishonored_flag[framed] = 0;
            innocent.dishonored_flag[victim] = 0;
            if (answer == ANSWER_PEACE) {
                diplomac::Declare_Peace(victim, framed);
                MSG_::Add_Peace_Msg(victim, framed);
            }
        }
        const int32_t back = Given_Back(f);
        if (back > 0) {
            const int32_t top = judge.treaty[framed] == ALLIED ? 100 : RELATIONS_MAX;
            judge.relations[framed] = static_cast<int8_t>(std::max<int32_t>(judge.relations[framed], std::min<int32_t>(top, judge.relations[framed] + back)));
            innocent.relations[victim] = judge.relations[framed];
        }
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "frame: stardate %d, player %d proves to player %d that the %s was player %d's: relations +%d%s", (int)MOX::stardate,
            (int)framed, (int)victim, Deed_Word_(f.deed), (int)f.culprit, (int)back,
            answer == ANSWER_PEACE ? ", peace" : answer == ANSWER_WAR ? ", the war goes on" : "");
        Tell_(framed, answer == ANSWER_PEACE ? "shown_peace" : answer == ANSWER_WAR ? "shown_war" : back > 0 ? "shown" : "shown_blame", f,
            {{"amount", chronicle::Num(back)}});
        Tell_(victim, "told", f);
        Tell_(f.culprit, "exposed", f);
        return answer;
    }

    void Turn() {
        if (!enabled) return;
        s_state* s = State();
        for (int32_t i = s->count - 1; i >= 0; --i) {
            if (!Standing_(s->frame[i])) Erase_(i);
        }
        if (MOX::stardate % PERIOD == PHASE) {
            for (int16_t p = 0; p < Players_(); ++p) {
                for (int32_t i = s->count - 1; i >= 0; --i) {
                    if (s->frame[i].framed != p || s->frame[i].found != 0) continue;
                    Investigate(i);
                    break;
                }
            }
        }
        for (int16_t framed = 0; framed < Players_(); ++framed) {
            if (!Alive_(framed) || orders::Human_Acts(framed)) continue;  // it has the button; a human without the panel's acts has not
            for (int16_t victim = 0; victim < Players_(); ++victim) {
                while (victim != framed && Shows(framed, victim)) Show(framed, victim);
            }
        }
    }

} // namespace frame_trail
