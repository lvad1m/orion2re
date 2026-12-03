#include "pch.h"

#include "game/counterspy.h"

#include "game/bill.h"
#include "game/chronicle.h"
#include "game/dice.h"
#include "game/hostages.h"
#include "game/espionage.h"
#include "game/intrigue.h"
#include "game/loyalty.h"
#include "game/officer.h"
#include "game/orders.h"
#include "game/opinion.h"
#include "game/random.h"
#include "game/secrets.h"
#include "game/spy_ranks.h"

#include <algorithm>

// The behaviour of counter-intelligence (mechanics.md 3.5.5); the state and its save section are in
// counterspy_state.cpp. game_random is drawn only by the parts that are on: the hunt's dice check and
// the interrogation's roll.
namespace counterspy {

    namespace {
        constexpr int8_t STATUS_POOL = 0;
        constexpr int8_t STATUS_ASSIGNED = 1;
        constexpr int8_t STATUS_LIMBO = 2;

        int16_t Players_() {
            return static_cast<int16_t>(std::min<int32_t>(MOX::NUM_PLAYERS, MAX_PLAYERS));
        }

        bool Alive_(int16_t player) {
            return player >= 0 && player < Players_() && MOX::player[player].eliminated == 0;
        }

        bool Computer_(int16_t player) {
            return Alive_(player) && MOX::player[player].objectives != PLAYER_OBJECTIVE_HUMAN;
        }

        // A human who acts through the F11 panel (events human_actions): its suspicion is kept, it orders its mole hunts
        // and pays its guards itself (docs/LocalLLM/human-ui.md, R3).
        bool Acting_Human_(int16_t player) {
            return Alive_(player) && MOX::player[player].objectives == PLAYER_OBJECTIVE_HUMAN && orders::Human_Acts(player);
        }

        bool Holds_(const s_leader_data& leader, int16_t player) {
            return leader.player_index == player &&
                (leader.status == STATUS_POOL || leader.status == STATUS_ASSIGNED || leader.status == STATUS_LIMBO);
        }

        int32_t Loyalty_Or_Default_(int16_t leader) {
            const int32_t value = loyalty::Of(leader);
            return value == loyalty::UNTRACKED ? DEFAULT_LOYALTY : value;
        }

        bool Has_Skill_(int16_t player, int32_t mask) {
            for (int16_t i = 0; i < MAX_LEADERS; ++i) {
                const s_leader_data& l = MOX::leaders[i];
                if (Holds_(l, player) && (l.general_skills & mask) != 0) return true;
            }
            return false;
        }

        // The bribed leader is uncovered: the bribe ends, the leader is dismissed, the briber remembered.
        void Uncover_(int16_t owner, int16_t leader, const char* how) {
            const int16_t briber = spy_ops::Bribed_By(leader);
            if (briber < 0) return;
            *spy_ops::Bribed_Slot(leader) = -1;
            hostages::Arrest(leader, true);  // the uncovered mole is jailed (ab-review 3.1)
            opinion::Add(owner, briber, opinion::REASON_BRIBED_OUR_LEADER, UNCOVERED_OPINION);
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "counterspy: stardate %d, player %d uncovers its leader %d bribed by player %d (%s)",
                (int)MOX::stardate, (int)owner, (int)leader, (int)briber, how);
            chronicle::Add(briber, chronicle::GROUP_YOU, "chronicle.counterspy.you_bribe_uncovered", {{"name", chronicle::Empire(owner)}, {"leader", chronicle::Leader(leader)}});
        }

        void Add_Loyalty_(int16_t leader, int32_t delta) {
            if (loyalty::Of(leader) == loyalty::UNTRACKED) return;
            loyalty::s_record* r = loyalty::Record(leader);
            if (r == nullptr) return;
            r->loyalty = static_cast<int8_t>(std::clamp<int32_t>(r->loyalty + delta, 0, 100));
        }

        bool Kill_Op_(spy_ops::e_op op) {
            return op == spy_ops::OP_ASSASSINATION || op == spy_ops::OP_POISON_FEAST || op == spy_ops::OP_KILL_SCIENTIST;
        }

        bool Key_Leader_(int16_t player) {
            for (int16_t i = 0; i < MAX_LEADERS; ++i) {
                if (Holds_(MOX::leaders[i], player) && OFFICER::Owned_Officer_Level(i) >= GUARD_LEVEL) return true;
            }
            return false;
        }

        bool Wants_Guards_(int16_t player) {
            const int32_t last = State()->attempt[player];
            if (last != 0 && MOX::stardate - last <= GUARD_THREAT_TURNS) return true;
            return MOX::player[player].bc >= GUARD_RICH_BC && Key_Leader_(player);
        }

        void Guards_Turn_() {
            for (int16_t p = 0; p < Players_(); ++p) {
                if (!Computer_(p)) {
                    // A human's guards (Set_Human_Guards) are paid here for the next turn, as a computer's; they go when
                    // the treasury cannot pay.
                    if (State()->guarded[p] != 0 && Acting_Human_(p)) {
                        if (MOX::player[p].bc >= guard_fee) {
                            MOX::player[p].bc -= guard_fee;
                            continue;
                        }
                        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "counterspy: stardate %d, player %d cannot pay its guards",
                            (int)MOX::stardate, (int)p);
                        chronicle::Add(p, chronicle::GROUP_YOU, "chronicle.counterspy.guards_unpaid", {{"amount", chronicle::Num(guard_fee)}});
                    }
                    State()->guarded[p] = 0;
                    continue;
                }
                const bool was = State()->guarded[p] != 0;
                bool now = false;
                if (Wants_Guards_(p) && MOX::player[p].bc >= guard_fee) {
                    MOX::player[p].bc -= guard_fee;
                    now = true;
                }
                State()->guarded[p] = now ? 1 : 0;
                if (now != was) {
                    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "counterspy: stardate %d, player %d %s its leaders",
                        (int)MOX::stardate, (int)p, now ? "guards" : "stops guarding");
                }
            }
        }

        const char* False_Report_(int32_t report) {
            static const char* const names[CANARY_SUSPECTS] = {"a hidden fleet", "a planned attack", "a technology under development"};
            return report >= 0 && report < CANARY_SUSPECTS ? names[report] : "a report";
        }

        // The trap's choice (mechanics.md 3.5.5): up to CANARY_SUSPECTS assigned leaders, the least loyal
        // first, each gets its own false report (the report's number is the suspect's slot).
        void Plant_Canary_(int16_t owner) {
            int16_t chosen[CANARY_SUSPECTS];
            int32_t n = 0;
            for (int16_t i = 0; i < MAX_LEADERS; ++i) {
                const s_leader_data& l = MOX::leaders[i];
                if (!Holds_(l, owner) || l.status != STATUS_ASSIGNED) continue;
                // Insert by loyalty, the lower index first among equals; drop the most loyal when full.
                int32_t at = n;
                while (at > 0 && Loyalty_Or_Default_(i) < Loyalty_Or_Default_(chosen[at - 1])) --at;
                if (at >= CANARY_SUSPECTS) continue;
                const int32_t last = std::min(n, CANARY_SUSPECTS - 1);
                for (int32_t k = last; k > at; --k) chosen[k] = chosen[k - 1];
                chosen[at] = i;
                n = std::min(n + 1, CANARY_SUSPECTS);
            }
            for (int32_t k = 0; k < CANARY_SUSPECTS; ++k) {
                State()->canary_leader[owner][k] = k < n ? chosen[k] : static_cast<int16_t>(-1);
                if (k < n) {
                    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "counterspy: stardate %d, player %d feeds leader %d the false report \"%s\"",
                        (int)MOX::stardate, (int)owner, (int)chosen[k], False_Report_(k));
                }
            }
        }

        // The plan `owner` has against a third empire (or against `victim`): the attacked empire, -1 if none.
        int16_t Planned_Against_(int16_t owner) {
            const s_player& p = MOX::player[owner];
            if (p.sneak_attack_planet == -1) return -1;
            return Alive_(p.sneak_attack_player) && p.sneak_attack_player != owner ? p.sneak_attack_player : -1;
        }
    } // namespace

    namespace {
        bool Suspects_(int16_t player) {
            const int32_t since = State()->suspicion[player];
            if (since != 0 && MOX::stardate - since <= SUSPECT_TURNS) return true;
            return espionage::Mode(player) != espionage::MODE_NORMAL;
        }
    } // namespace

    bool Suspects(int16_t player) {
        return mole_hunt && Computer_(player) && Suspects_(player);
    }

    bool Human_Suspects(int16_t player) {
        return mole_hunt && Acting_Human_(player) && Suspects_(player);
    }

    int16_t Suspect_Leader(int16_t player) {
        int16_t best = -1;
        for (int16_t i = 0; i < MAX_LEADERS; ++i) {
            const s_leader_data& l = MOX::leaders[i];
            if (!Holds_(l, player) || l.status != STATUS_ASSIGNED) continue;
            if (best < 0 || Loyalty_Or_Default_(i) < Loyalty_Or_Default_(best)) best = i;
        }
        return best;
    }

    void On_Innocent_Jailed(int16_t hunter, int16_t leader) {
        if (hunter < 0 || hunter >= MAX_PLAYERS) return;
        uint8_t& jailed = State()->innocents[hunter];
        const int32_t shake = WITCH_LOYALTY + INNOCENT_STEP * std::min<int32_t>(jailed, INNOCENT_CAP);
        Add_Loyalty_(leader, JAILED_LOYALTY);
        for (int16_t i = 0; i < MAX_LEADERS; ++i) {
            if (i != leader && Holds_(MOX::leaders[i], hunter)) Add_Loyalty_(i, shake);
        }
        if (jailed < 255) ++jailed;
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "counterspy: stardate %d, player %d: innocent leader %d jailed (#%d), the others lose %d loyalty",
            (int)MOX::stardate, (int)hunter, (int)leader, (int)jailed, (int)-shake);
    }

    e_hunt Hunt(int16_t hunter) {
        return Hunt_With_Dice(hunter, nullptr);
    }

    namespace {
        e_hunt Hunt_(int16_t hunter, const int32_t* dice_values);
    } // namespace

    e_hunt Hunt_With_Dice(int16_t hunter, const int32_t* dice_values) {
        if (!mole_hunt || !Computer_(hunter)) return HUNT_NONE;
        return Hunt_(hunter, dice_values);
    }

    e_hunt Human_Hunt(int16_t hunter, const int32_t* dice_values) {
        if (!mole_hunt || !Acting_Human_(hunter)) return HUNT_NONE;
        const int16_t suspect = Suspect_Leader(hunter);
        const int16_t briber = suspect >= 0 ? spy_ops::Bribed_By(suspect) : int16_t(-1);  // Uncover_ clears it
        const e_hunt result = Hunt_(hunter, dice_values);
        if (result == HUNT_UNCOVERED) {
            chronicle::Add(hunter, chronicle::GROUP_YOU, "chronicle.counterspy.hunt_uncovered",
                {{"leader", chronicle::Leader(suspect)}, {"name", chronicle::Empire(briber)}});
        } else if (result == HUNT_NOTHING) {
            chronicle::Add(hunter, chronicle::GROUP_YOU, "chronicle.counterspy.hunt_nothing", {{"leader", chronicle::Leader(suspect)}});
        } else if (result == HUNT_JAILED) {
            chronicle::Add(hunter, chronicle::GROUP_YOU, "chronicle.counterspy.hunt_jailed", {{"leader", chronicle::Leader(suspect)}});
        }
        return result;
    }

    namespace {
        // The hunt's bonuses: a spy master, a telepath, the counter-agents of the hunter's colonies.
        void Hunt_Modifiers_(int16_t hunter, dice::s_modifier modifiers[3]) {
            int32_t agents = 0;
            for (int16_t c = 0; c < MOX::NUM_COLONIES && c < MAX_COLONIES; ++c) {
                if (MOX::colony[c].owner == hunter) agents += spy_ranks::Counter_Agents(c);
            }
            modifiers[0] = {"spy master", Has_Skill_(hunter, LEADER_GENERAL_SKILL_SPY_MASTER | LEADER_GENERAL_SKILL_SPY_MASTER2) ? HUNT_SKILL_BONUS : 0};
            modifiers[1] = {"telepath", Has_Skill_(hunter, LEADER_GENERAL_SKILL_TELEPATH | LEADER_GENERAL_SKILL_TELEPATH2) ? HUNT_SKILL_BONUS : 0};
            modifiers[2] = {"counter-agents", std::min(HUNT_AGENTS_MAX, agents / 2)};
        }
    } // namespace

    int32_t Hunt_Chance_Percent(int16_t hunter) {
        if (hunter < 0 || hunter >= MAX_PLAYERS) return 0;
        dice::s_modifier modifiers[3];
        Hunt_Modifiers_(hunter, modifiers);
        return dice::Success_Chance_Percent(static_cast<dice::e_roll_kind>(dice::roll_kind),
            modifiers[0].value + modifiers[1].value + modifiers[2].value, HUNT_DIFFICULTY);
    }

    namespace {
    e_hunt Hunt_(int16_t hunter, const int32_t* dice_values) {
        const int16_t suspect = Suspect_Leader(hunter);
        if (suspect < 0) return HUNT_NONE;
        dice::s_modifier modifiers[3];
        Hunt_Modifiers_(hunter, modifiers);
        const dice::s_check check = dice_values != nullptr
            ? dice::Resolve_Check(static_cast<dice::e_roll_kind>(dice::roll_kind), dice_values, modifiers, 3, HUNT_DIFFICULTY)
            : dice::Roll_Check(modifiers, 3, HUNT_DIFFICULTY);
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "counterspy: stardate %d, player %d hunts a mole, suspects leader %d: %s",
            (int)MOX::stardate, (int)hunter, (int)suspect, dice::Describe_Check("mole hunt", check, modifiers, 3).c_str());
        State()->suspicion[hunter] = 0;  // the hunt is held; a new suspicion starts a new one
        State()->last_hunt[hunter] = MOX::stardate;
        const bool success = check.outcome >= dice::OUTCOME_SUCCESS;
        if (spy_ops::Bribed_By(suspect) >= 0) {
            if (!success) return HUNT_NOTHING;
            Uncover_(hunter, suspect, "mole hunt");
            return HUNT_UNCOVERED;
        }
        if (success || check.outcome > dice::OUTCOME_FAILURE) return HUNT_NOTHING;
        // An innocent is jailed; the others are shaken (ab-review 3.1: a real jail).
        hostages::Arrest(suspect, false);
        On_Innocent_Jailed(hunter, suspect);
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "counterspy: stardate %d, player %d jails its innocent leader %d",
            (int)MOX::stardate, (int)hunter, (int)suspect);
        return HUNT_JAILED;
    }
    } // namespace

    void On_Secret_Leaked(int16_t owner) {
        if (!Computer_(owner)) {
            if (mole_hunt && Acting_Human_(owner)) State()->suspicion[owner] = MOX::stardate;
            return;
        }
        if (mole_hunt) State()->suspicion[owner] = MOX::stardate;
        if (canary_trap && State()->canary[owner] == 0) {
            State()->canary[owner] = MOX::stardate + CANARY_TURNS;
            Plant_Canary_(owner);
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "counterspy: stardate %d, player %d sets a canary trap",
                (int)MOX::stardate, (int)owner);
        }
    }

    int32_t Canary_Turn(int16_t owner) {
        return owner >= 0 && owner < MAX_PLAYERS ? State()->canary[owner] : 0;
    }

    int16_t Canary_Suspect(int16_t owner, int32_t report) {
        if (owner < 0 || owner >= MAX_PLAYERS || report < 0 || report >= CANARY_SUSPECTS) return -1;
        return State()->canary_leader[owner][report];
    }

    bool Spring_Canary(int16_t owner) {
        if (!canary_trap || !Alive_(owner)) return false;
        State()->canary[owner] = 0;
        bool caught = false;
        for (int32_t k = 0; k < CANARY_SUSPECTS; ++k) {
            const int16_t leader = State()->canary_leader[owner][k];
            State()->canary_leader[owner][k] = -1;
            if (leader < 0 || !Holds_(MOX::leaders[leader], owner)) continue;
            const int16_t briber = spy_ops::Bribed_By(leader);
            // The report leaked only if the leader's briber is bribed in and can listen (spies or a resident).
            if (briber < 0 || !Alive_(briber) ||
                (BILL::Get_Their_Spy_Number(briber, owner) == 0 && spy_ranks::Residents(briber, owner) == 0)) {
                continue;
            }
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "counterspy: stardate %d, player %d: the false report \"%s\" given to leader %d leaked",
                (int)MOX::stardate, (int)owner, False_Report_(k), (int)leader);
            Uncover_(owner, leader, "canary trap");
            caught = true;
        }
        if (!caught) {
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "counterspy: stardate %d, player %d's canary trap catches no one",
                (int)MOX::stardate, (int)owner);
        }
        return caught;
    }

    void On_Spy_Caught(int16_t victim, int16_t owner) {
        // A caught spy is an outsider, not a mole: it raises no suspicion (leaks do, On_Secret_Leaked).
        if (!interrogation) return;
        if (!Computer_(victim) || !Alive_(owner) || victim == owner) return;
        if (Planned_Against_(owner) < 0) return;
        On_Spy_Caught_With_Roll(victim, owner, static_cast<int32_t>(game_random::Random(100)));
    }

    bool On_Spy_Caught_With_Roll(int16_t victim, int16_t owner, int32_t roll) {
        if (!interrogation || !Computer_(victim) || !Alive_(owner) || victim == owner) return false;
        if (roll >= INTERROGATION_PERCENT) return false;
        const int16_t third = Planned_Against_(owner);
        if (third < 0) return false;
        if (third != victim) {
            if (!secrets::Learn(victim, secrets::KIND_PLAN, owner, third, -1)) return false;
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "counterspy: stardate %d, player %d interrogates a spy of player %d and learns its plan against player %d",
                (int)MOX::stardate, (int)victim, (int)owner, (int)third);
            return true;
        }
        // The plan is against the interrogator: it is warned, as by its own spies (intrigue.cpp).
        s_player& p = MOX::player[owner];
        opinion::Add(victim, owner, opinion::REASON_PLOTTED_AGAINST_US, intrigue::PLOTTED_OPINION);
        p.sneak_attack_planet = -1;
        p.sneak_attack_player = -1;
        p.war_buildup_duration = 0;
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "counterspy: stardate %d, player %d interrogates a spy of player %d and learns its plan to attack it; the surprise is lost",
            (int)MOX::stardate, (int)victim, (int)owner);
        chronicle::Add(owner, chronicle::GROUP_YOU, "chronicle.counterspy.plan_lost", {{"name", chronicle::Empire(victim)}});
        return true;
    }

    int16_t Blamed(int16_t target, int16_t attacker, int16_t framed) {
        if (!interrogation || !Computer_(target) || !Alive_(framed) || framed == attacker || framed == target) return attacker;
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "counterspy: stardate %d, player %d's interrogated spy names player %d instead of player %d",
            (int)MOX::stardate, (int)target, (int)framed, (int)attacker);
        return framed;
    }

    void On_Harm(int16_t victim, spy_ops::e_op op) {
        if (!mole_hunt || !(Computer_(victim) || Acting_Human_(victim))) return;
        if (!spy_ops::Is_Visible_Harm(op)) return;  // the mole hunt's list, spy_ops.h
        State()->suspicion[victim] = MOX::stardate;
    }

    void On_Attempt(int16_t target, spy_ops::e_op op) {
        if (!guards || !Kill_Op_(op) || !Computer_(target)) return;
        State()->attempt[target] = MOX::stardate;
    }

    bool Guarded(int16_t player) {
        return guards && player >= 0 && player < MAX_PLAYERS && State()->guarded[player] != 0;
    }

    bool Set_Human_Guards(int16_t player, bool on) {
        if (!guards || !Acting_Human_(player)) return false;
        uint8_t& guarded = State()->guarded[player];
        if (on == (guarded != 0)) return true;
        if (on) {
            if (MOX::player[player].bc < guard_fee) return false;
            MOX::player[player].bc -= guard_fee;  // this turn; counterspy::Turn pays each next one
        }
        guarded = on ? 1 : 0;
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "counterspy: stardate %d, player %d %s its leaders",
            (int)MOX::stardate, (int)player, on ? "guards" : "stops guarding");
        return true;
    }

    int32_t Guard_Difficulty(int16_t target, spy_ops::e_op op) {
        return Kill_Op_(op) && Guarded(target) ? GUARD_DIFFICULTY : 0;
    }

    void Turn() {
        if (guards) Guards_Turn_();
        if (canary_trap) {
            for (int16_t p = 0; p < Players_(); ++p) {
                const int32_t turn = State()->canary[p];
                if (turn != 0 && MOX::stardate >= turn) Spring_Canary(p);
            }
        }
        if (mole_hunt && MOX::stardate % PERIOD == PHASE) {
            for (int16_t p = 0; p < Players_(); ++p) {
                if (!Suspects(p)) continue;
                const int32_t last = State()->last_hunt[p];
                if (last != 0 && MOX::stardate - last < HUNT_COOLDOWN) continue;  // decision 2: one hunt per HUNT_COOLDOWN turns
                Hunt(p);
            }
        }
        if (mole_hunt) orders::Run_Mole_Hunts();  // a human's hunts, after the computers'
    }

} // namespace counterspy
