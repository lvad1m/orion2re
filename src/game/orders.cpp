#include "pch.h"

#include "game/orders.h"

#include "game/ambition.h"
#include "game/bill.h"
#include "game/game_journal.h"
#include "game/chronicle.h"
#include "game/counterspy.h"
#include "game/council.h"
#include "game/covenants.h"
#include "game/dice.h"
#include "game/espionage.h"
#include "game/mentat_review.h"
#include "game/race_habit.h"
#include "game/secrets.h"
#include "game/spy_ops.h"
#include "game/world_events.h"

#include <algorithm>

// The behaviour of the human's orders (docs/LocalLLM/human-ui.md section 6); the queue and the save section are in
// orders_state.cpp. An order goes through the same functions a computer's action does (spy_ops::Execute,
// secrets::Smear), so every check and every dice roll is theirs; this module never draws from game_random itself.
namespace orders {

    namespace {
        static_assert(SMEAR_PERIOD == secrets::PERIOD, "a human's smear limit is the computers' period");
        static_assert(SECRET_SLOTS == secrets::MAX_SECRETS, "the orders know the secrets' slots");

        bool Network_Game_() {
            return MOX::game_type == 2 || MOX::game_type == 3 || NETMOX::net.is_network_active != 0;
        }

        int16_t Players_() {
            return static_cast<int16_t>(std::min<int32_t>(MOX::NUM_PLAYERS, MAX_PLAYERS));
        }

        bool Alive_(int16_t player) {
            return player >= 0 && player < Players_() && MOX::player[player].eliminated == 0;
        }

        bool Computer_(int16_t player) {
            return Alive_(player) && MOX::player[player].objectives != PLAYER_OBJECTIVE_HUMAN;
        }

        const char* Why_Text_(e_why why) {
            switch (why) {
                case WHY_OFF: return "the mechanic is off";
                case WHY_NOT_HUMAN: return "not a human who may act";
                case WHY_NO_CONTACT: return "no contact";
                case WHY_NO_SPIES: return "no spies there";
                case WHY_POINTS: return "too few network points";
                case WHY_NEEDS_THIRD: return "no third empire to blame";
                case WHY_SMEAR_WAIT: return "a campaign was run lately";
                case WHY_STALE: return "the secret is gone or too old";
                case WHY_NO_BUYER: return "nobody can buy the secret";
                case WHY_NO_VOTE: return "no council vote to demand";
                case WHY_ORDERED: return "already ordered";
                case WHY_WAITING: return "the secret waits for the council vote";
                case WHY_NEVER_FOOLED: return "telepaths are not fooled";
                case WHY_NO_SUSPICION: return "nothing to suspect";
                case WHY_HUNT_WAIT: return "a mole hunt was held lately";
                case WHY_NO_SUSPECT: return "no leader to check";
                default: return "ok";
            }
        }

        const char* What_(const s_order& o) {
            switch (o.kind) {
                case KIND_SMEAR: return "a smear campaign";
                case KIND_SECRET: return "a use of a secret";
                case KIND_MARRY: return "a marriage proposal";
                case KIND_HIRE: return "hired pirates";
                case KIND_MOLE_HUNT: return "a mole hunt";
                default: return "a spy operation";
            }
        }

        void Remove_(int32_t index) {
            s_state* s = State();
            for (int32_t i = index; i + 1 < s->count; ++i) s->order[i] = s->order[i + 1];
            --s->count;
            s->order[s->count] = s_order{};
        }

        void Log_Dropped_(const s_order& o, const char* why) {
            if (o.kind == KIND_MOLE_HUNT) {
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "orders: stardate %d, player %d's mole hunt is dropped: %s",
                    (int)MOX::stardate, (int)o.player, why);
                chronicle::Add(o.player, chronicle::GROUP_YOU, "chronicle.orders.dropped_hunt");
                return;
            }
            if (o.kind == KIND_SECRET) {
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "orders: stardate %d, player %d's order (%s %d on secret slot %d) is dropped: %s",
                    (int)MOX::stardate, (int)o.player, What_(o), (int)o.op, (int)o.target, why);
                chronicle::Add(o.player, chronicle::GROUP_YOU, "chronicle.orders.dropped_secret");
                return;
            }
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "orders: stardate %d, player %d's order (%s %d against player %d) is dropped: %s",
                (int)MOX::stardate, (int)o.player, What_(o), (int)o.op, (int)o.target, why);
            chronicle::Add(o.player, chronicle::GROUP_YOU, "chronicle.orders.dropped", {{"name", chronicle::Empire(o.target)}});
        }

        // The action on the secret, through the function a computer holder's turn calls; false when it did not come off.
        bool Execute_Secret_(const s_order& o) {
            switch (o.op) {
                case SECRET_SELL: return secrets::Sell(o.target);
                case SECRET_SELL_THIRD: return secrets::Sell_To_Third(o.target);
                case SECRET_BLACKMAIL_TRIBUTE: secrets::Blackmail_For(o.target, secrets::DEMAND_TRIBUTE); return true;
                case SECRET_BLACKMAIL_TECH: secrets::Blackmail_For(o.target, secrets::DEMAND_TECH); return true;
                case SECRET_BLACKMAIL_VOTE: secrets::Blackmail_For(o.target, secrets::DEMAND_VOTE); return true;
                case SECRET_PUBLIC: secrets::Make_Public(o.target); return true;
                default: return false;
            }
        }

        // A marriage proposal or a hire (R4-B): re-checked as a computer's call is, then made through the module's function.
        void Run_Diplomacy_(const s_order& o) {
            const uint8_t act = o.kind == KIND_MARRY ? DIP_MARRY : o.op == world_events::HIRE_ARM ? DIP_HIRE_ARM : DIP_HIRE_RAID;
            const e_dip_why why = Dip_Why(act, o.player, o.target);
            if (why != DIP_OK) {
                Log_Dropped_(o, "it is no longer possible");
                return;
            }
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "orders: stardate %d, player %d carries out its order (%s %d against player %d)",
                (int)MOX::stardate, (int)o.player, What_(o), (int)o.op, (int)o.target);
            if (o.kind == KIND_MARRY) {
                covenants::Propose_Marriage(o.player, o.target);
            } else if (world_events::Hire_Pirates(o.player, o.target, static_cast<world_events::e_hire>(o.op)) == world_events::HIRE_NOT_POSSIBLE) {
                Log_Dropped_(o, "it is no longer possible");
            }
        }

        // Executes the orders of `kind` in the order given; each is removed whatever comes of it.
        void Run_(uint8_t kind) {
            s_state* s = State();
            int32_t i = 0;
            while (i < s->count) {
                if (s->order[i].kind != kind) {
                    ++i;
                    continue;
                }
                const s_order o = s->order[i];
                Remove_(i);
                if (o.kind == KIND_MARRY || o.kind == KIND_HIRE) {
                    Run_Diplomacy_(o);
                    continue;
                }
                const e_why why = o.kind == KIND_SECRET ? Secret_Why(o.player, o.target, o.op, o.value, false)
                                                        : Why_Not(o.kind, o.player, o.target, o.op, o.third, false);
                if (why != WHY_OK) {
                    Log_Dropped_(o, Why_Text_(why));
                    continue;
                }
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "orders: stardate %d, player %d carries out its order (%s %d against player %d)",
                    (int)MOX::stardate, (int)o.player, What_(o), (int)o.op, (int)o.target);
                if (o.kind == KIND_MOLE_HUNT) {
                    counterspy::Human_Hunt(o.player);
                } else if (o.kind == KIND_SECRET) {
                    if (!Execute_Secret_(o)) Log_Dropped_(o, "it did not come off (the buyer cannot pay or is gone)");
                } else if (o.kind == KIND_SPY_OP) {
                    if (spy_ops::Execute(o.player, static_cast<spy_ops::e_op>(o.op), o.target, o.third) == spy_ops::RESULT_NOT_POSSIBLE) {
                        Log_Dropped_(o, "no target for it");
                    }
                } else {
                    s->last_smear[o.player] = MOX::stardate;
                    secrets::Smear(o.player, o.target);
                }
            }
        }
    } // namespace

    bool Panel_Available() {
        return enabled && !Network_Game_();
    }

    bool Human_Acts(int16_t player) {
        if (!Panel_Available() || !Alive_(player)) return false;
        return MOX::player[player].objectives == PLAYER_OBJECTIVE_HUMAN;
    }

    const char* Why_Key(e_why why) {
        switch (why) {
            case WHY_OFF: return "actions.spy.why.off";
            case WHY_NOT_HUMAN: return "actions.spy.why.not_human";
            case WHY_NO_CONTACT: return "actions.spy.why.no_contact";
            case WHY_NO_SPIES: return "actions.spy.why.no_spies";
            case WHY_POINTS: return "actions.spy.why.points";
            case WHY_NEEDS_THIRD: return "actions.spy.why.needs_third";
            case WHY_SMEAR_WAIT: return "actions.spy.why.smear_wait";
            case WHY_STALE: return "actions.secrets.why.stale";
            case WHY_NO_BUYER: return "actions.secrets.why.no_buyer";
            case WHY_NO_VOTE: return "actions.secrets.why.no_vote";
            case WHY_ORDERED: return "actions.secrets.why.ordered";
            case WHY_WAITING: return "actions.secrets.why.waiting";
            case WHY_NO_SUSPICION: return "actions.spy.why.no_suspicion";
            case WHY_HUNT_WAIT: return "actions.spy.why.hunt_wait";
            case WHY_NO_SUSPECT: return "actions.spy.why.no_suspect";
            case WHY_NEVER_FOOLED: return "actions.spy.why.never_fooled";
            default: return "";
        }
    }

    int32_t Cost(uint8_t kind, uint8_t op) {
        if (kind == KIND_SMEAR) return secrets::smear_cost;
        if (kind == KIND_SPY_OP && op < spy_ops::OP_COUNT) return spy_ops::Cost(static_cast<spy_ops::e_op>(op));
        return 0;
    }

    int32_t Points_Left(int16_t player, int16_t target) {
        int32_t left = espionage::Points(player, target);
        const s_state* s = State();
        for (int32_t i = 0; i < s->count; ++i) {
            const s_order& o = s->order[i];
            if (o.player == player && o.target == target) left -= Cost(o.kind, o.op);
        }
        return left;
    }

    e_why Why_Not(uint8_t kind, int16_t player, int16_t target, uint8_t op, int16_t third, bool count_pending) {
        if (!Human_Acts(player)) return WHY_NOT_HUMAN;
        if (kind == KIND_SECRET) return Secret_Why(player, target, op, -1, count_pending);
        if (kind == KIND_MOLE_HUNT) {
            // The computer's conditions (counterspy::Turn): a suspicion, a leader to check, one hunt in HUNT_COOLDOWN turns.
            if (!counterspy::mole_hunt) return WHY_OFF;
            if (count_pending) {
                for (int32_t i = 0; i < State()->count; ++i) {
                    if (State()->order[i].kind == KIND_MOLE_HUNT && State()->order[i].player == player) return WHY_ORDERED;
                }
            }
            if (!counterspy::Human_Suspects(player)) return WHY_NO_SUSPICION;
            const int32_t last = counterspy::State()->last_hunt[player];
            if (last != 0 && MOX::stardate - last < counterspy::HUNT_COOLDOWN) return WHY_HUNT_WAIT;
            if (counterspy::Suspect_Leader(player) < 0) return WHY_NO_SUSPECT;
            return WHY_OK;
        }
        if (!Alive_(target) || target == player) return WHY_NO_CONTACT;
        if (!espionage::network) return WHY_OFF;
        if (kind == KIND_SPY_OP) {
            if (op >= spy_ops::OP_COUNT || !spy_ops::Enabled(static_cast<spy_ops::e_op>(op))) return WHY_OFF;
        } else if (kind == KIND_SMEAR) {
            if (!secrets::smear) return WHY_OFF;
        } else {
            return WHY_OFF;
        }
        if (MOX::player[player].contact[target] == 0) return WHY_NO_CONTACT;
        if (BILL::Get_Their_Spy_Number(player, target) == 0) return WHY_NO_SPIES;
        if (kind == KIND_SPY_OP && op == spy_ops::OP_FALSE_FLAG && race_habit::Never_Fooled(target)) return WHY_NEVER_FOOLED;
        if (kind == KIND_SPY_OP && op == spy_ops::OP_FALSE_FLAG && !(Alive_(third) && third != player && third != target)) {
            return WHY_NEEDS_THIRD;
        }
        if (kind == KIND_SMEAR) {
            const int32_t last = State()->last_smear[player];
            if (last != 0 && MOX::stardate - last < SMEAR_PERIOD) return WHY_SMEAR_WAIT;
            if (count_pending) {
                for (int32_t i = 0; i < State()->count; ++i) {
                    if (State()->order[i].kind == KIND_SMEAR && State()->order[i].player == player) return WHY_SMEAR_WAIT;
                }
            }
        }
        const int32_t have = count_pending ? Points_Left(player, target) : espionage::Points(player, target);
        if (have < Cost(kind, op)) return WHY_POINTS;
        return WHY_OK;
    }

    e_why Secret_Why(int16_t player, int32_t slot, uint8_t op, int32_t stamp, bool count_pending) {
        if (!Human_Acts(player)) return WHY_NOT_HUMAN;
        if (!secrets::enabled || slot < 0 || slot >= SECRET_SLOTS || op >= SECRET_OP_COUNT) return WHY_OFF;
        const secrets::s_secret& s = secrets::Slots()[slot];
        if (s.kind == secrets::KIND_NONE || s.holder != player || (stamp >= 0 && s.learned != stamp) || !Alive_(s.owner) ||
            !Alive_(s.victim) || !secrets::Still_True(s)) {
            return WHY_STALE;
        }
        if (s.demanded != 0) return WHY_WAITING;
        if (count_pending) {
            for (int32_t i = 0; i < State()->count; ++i) {
                const s_order& o = State()->order[i];
                if (o.kind == KIND_SECRET && o.player == player && o.target == slot) return WHY_ORDERED;
            }
        }
        if (op == SECRET_SELL && !Computer_(s.victim)) return WHY_NO_BUYER;  // Sell: a human victim is not asked
        if (op == SECRET_SELL_THIRD && secrets::Third_Buyer(slot) < 0) return WHY_NO_BUYER;
        if (op == SECRET_BLACKMAIL_VOTE) {
            uint8_t nominees[2];
            const bool nominated = ambition::council_bribery && council::Session_Due_Within(secrets::SECRET_TURNS) &&
                council::Predict_Nominees(nominees) && (nominees[0] == player || nominees[1] == player);
            if (!nominated) return WHY_NO_VOTE;
        }
        return WHY_OK;
    }

    int32_t Estimate_Percent(uint8_t kind, int16_t player, int16_t target, uint8_t op) {
        const spy_ops::e_op as = kind == KIND_SPY_OP && op < spy_ops::OP_COUNT ? static_cast<spy_ops::e_op>(op) : spy_ops::OP_FALSE_FLAG;
        return dice::Success_Chance_Percent(static_cast<dice::e_roll_kind>(dice::roll_kind), spy_ops::Bonus(player, target),
            spy_ops::Difficulty(player, as, target));
    }

    bool Add(const s_order& order) {
        s_state* s = State();
        if (!Human_Acts(order.player) || s->count >= MAX_ORDERS) return false;
        if (order.kind == KIND_SECRET) {
            if (Secret_Why(order.player, order.target, order.op, -1, true) != WHY_OK) return false;
            game_journal::Act({order.player, std::string("actions.secrets.") + SECRET_NAMES[order.op] + ".name", -1, -1, {}});
            s_order& slot = s->order[s->count++];
            slot = order;
            slot.third = -1;
            slot.issued = MOX::stardate;
            slot.value = secrets::Slots()[order.target].learned;
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "orders: stardate %d, player %d orders action %d on secret slot %d",
                (int)MOX::stardate, (int)order.player, (int)order.op, (int)order.target);
            mentat::review::Note(order.player, mentat::review::NOTE_ORDER_SPY);
            return true;
        }
        if (order.kind == KIND_MARRY || order.kind == KIND_HIRE) {
            if (order.target < 0 || order.target == order.player || !Alive_(order.target)) return false;
            if (order.kind == KIND_HIRE && order.op > world_events::HIRE_ARM) return false;
            const uint8_t act = order.kind == KIND_MARRY ? DIP_MARRY : order.op == world_events::HIRE_ARM ? DIP_HIRE_ARM : DIP_HIRE_RAID;
            if (Dip_Why(act, order.player, order.target) != DIP_OK) return false;
            s_order& slot = s->order[s->count++];
            slot = order;
            slot.third = -1;
            slot.issued = MOX::stardate;
            slot.value = 0;
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "orders: stardate %d, player %d orders %s (%d) against player %d",
                (int)MOX::stardate, (int)order.player, What_(order), (int)order.op, (int)order.target);
            mentat::review::Note(order.player, mentat::review::NOTE_ORDER_DIP);
            return true;
        }
        if (order.kind == KIND_MOLE_HUNT) {
            if (Why_Not(KIND_MOLE_HUNT, order.player, order.player, 0, -1, true) != WHY_OK) return false;
            s_order& slot = s->order[s->count++];
            slot = order;
            slot.target = order.player;
            slot.op = 0;
            slot.third = -1;
            slot.issued = MOX::stardate;
            slot.value = 0;
            game_journal::Act({order.player, "journal.act.mole_hunt", -1, -1, {}});
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "orders: stardate %d, player %d orders a mole hunt", (int)MOX::stardate, (int)order.player);
            mentat::review::Note(order.player, mentat::review::NOTE_ORDER_SPY);
            return true;
        }
        if (order.kind != KIND_SPY_OP && order.kind != KIND_SMEAR) return false;
        if (order.target < 0 || order.target == order.player || !Alive_(order.target)) return false;
        if (order.kind == KIND_SPY_OP && order.op >= spy_ops::OP_COUNT) return false;
        if (order.third < -1 || order.third >= MAX_PLAYERS) return false;
        if (order.kind == KIND_SMEAR) {
            const int32_t last = s->last_smear[order.player];
            if (last != 0 && MOX::stardate - last < SMEAR_PERIOD) return false;
            for (int32_t i = 0; i < s->count; ++i) {
                if (s->order[i].kind == KIND_SMEAR && s->order[i].player == order.player) return false;
            }
        }
        s_order& slot = s->order[s->count++];
        slot = order;
        slot.issued = MOX::stardate;
        game_journal::Act({order.player, order.kind == KIND_SMEAR ? std::string("actions.spy.smear_name") : std::string("actions.spy.op.") + OP_NAMES[order.op] + ".name",
            order.target, order.third, {}});
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "orders: stardate %d, player %d orders %s (%d) against player %d",
            (int)MOX::stardate, (int)order.player, What_(order), (int)order.op, (int)order.target);
        mentat::review::Note(order.player, mentat::review::NOTE_ORDER_SPY);
        return true;
    }

    bool Cancel(int16_t player, int32_t n) {
        s_state* s = State();
        if (n < 0) return false;
        for (int32_t i = 0; i < s->count; ++i) {
            if (s->order[i].player != player) continue;
            if (n-- != 0) continue;
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "orders: stardate %d, player %d cancels an order", (int)MOX::stardate, (int)player);
            Remove_(i);
            return true;
        }
        return false;
    }

    void Run_Spy_Ops() {
        if (!enabled || State()->count == 0) return;
        Run_(KIND_SPY_OP);
    }

    void Run_Smears() {
        if (!enabled || State()->count == 0) return;
        Run_(KIND_SMEAR);
    }

    void Run_Secrets() {
        if (!enabled || State()->count == 0) return;
        Run_(KIND_SECRET);
    }

    int32_t Turns_To_Answer(uint8_t act) {
        const int32_t period = act == DIP_MARRY ? covenants::PERIOD : world_events::HIRE_PERIOD;
        const int32_t phase = act == DIP_MARRY ? covenants::PHASE : world_events::HIRE_PHASE;
        return (phase - MOX::stardate % period + period) % period + 1;
    }

    void Run_Marriages() {
        if (!enabled || State()->count == 0) return;
        Run_(KIND_MARRY);
    }

    void Run_Hires() {
        if (!enabled || State()->count == 0) return;
        Run_(KIND_HIRE);
    }

    void Run_Mole_Hunts() {
        if (!enabled || State()->count == 0) return;
        Run_(KIND_MOLE_HUNT);
    }

} // namespace orders
