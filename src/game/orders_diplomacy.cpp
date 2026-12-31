#include "pch.h"

#include "game/orders.h"

#include "game/covenants.h"
#include "game/embargo.h"
#include "game/game_journal.h"
#include "game/frame_trail.h"
#include "game/mentat_review.h"
#include "game/pacts.h"
#include "game/rivalry.h"
#include "game/vassals.h"
#include "game/world_events.h"

#include <algorithm>

// The human's plain diplomatic acts (docs/LocalLLM/human-ui.md section 6, R4-A): the rival, defence pacts and guarantees,
// embargoes. Each goes through the module's own function and the conditions a computer must meet; a computer answers a
// pact by the rule it uses for a computer partner (pacts::Pact_Answer). Nothing here draws from game_random.
namespace orders {

    namespace {
        e_dip_why From_Rivalry_(rivalry::e_check check) {
            switch (check) {
                case rivalry::CHECK_OK: return DIP_OK;
                case rivalry::CHECK_OFF: return DIP_OFF;
                case rivalry::CHECK_ALREADY: return DIP_ALREADY;
                case rivalry::CHECK_RANGE: return DIP_NO_RANGE;
                case rivalry::CHECK_FRIENDS: return DIP_FRIENDS;
                default: return DIP_NO_CONTACT;
            }
        }

        e_dip_why From_Covenants_(covenants::e_check check) {
            switch (check) {
                case covenants::CHECK_OK: return DIP_OK;
                case covenants::CHECK_OFF: return DIP_OFF;
                case covenants::CHECK_NOT_COMPUTER: return DIP_NOT_COMPUTER;
                case covenants::CHECK_NO_CONTACT: return DIP_NO_CONTACT;
                case covenants::CHECK_AT_WAR: return DIP_AT_WAR;
                case covenants::CHECK_ALLIED: return DIP_ALLIED;
                case covenants::CHECK_OPINION: return DIP_REFUSE_OPINION;
                case covenants::CHECK_NO_HATRED: return DIP_NO_HATRED;
                case covenants::CHECK_EXISTS: return DIP_ALREADY;
                case covenants::CHECK_NO_SLOT: return DIP_NO_ROOM;
                case covenants::CHECK_MARRIED: return DIP_MARRIED;
                case covenants::CHECK_NO_TREATY: return DIP_NO_TREATY;
                case covenants::CHECK_DICE: return DIP_REFUSE_DICE;
            }
            return DIP_OFF;
        }

        e_dip_why From_Ask_(vassals::e_ask ask) {
            switch (ask) {
                case vassals::ASK_OK: return DIP_OK;
                case vassals::ASK_OFF: return DIP_OFF;
                case vassals::ASK_NOT_COMPUTER: return DIP_NOT_COMPUTER;
                case vassals::ASK_NO_CONTACT: return DIP_NO_RANGE;
                case vassals::ASK_BUSY: return DIP_BUSY;
                case vassals::ASK_AT_WAR: return DIP_AT_WAR;
                case vassals::ASK_OPINION: return DIP_REFUSE_OPINION;
                case vassals::ASK_NOT_WEAK: return DIP_REFUSE_STRONG;
            }
            return DIP_OFF;
        }

        e_dip_why From_Hire_(world_events::e_hire_check check) {
            switch (check) {
                case world_events::HIRE_CHECK_OK: return DIP_OK;
                case world_events::HIRE_CHECK_OFF: return DIP_OFF;
                case world_events::HIRE_CHECK_NO_SPIES: return DIP_NO_SPIES;
                case world_events::HIRE_CHECK_NO_STAR: return DIP_NO_STAR;
                case world_events::HIRE_CHECK_NO_SLOT: return DIP_NO_ROOM;
                case world_events::HIRE_CHECK_POOR: return DIP_POOR;
                case world_events::HIRE_CHECK_NO_MONEY: return DIP_NO_MONEY;
            }
            return DIP_OFF;
        }

        // An order of this kind for this target (and hire kind) is already given.
        bool Ordered_(uint8_t kind, int16_t player, int16_t target, uint8_t op) {
            const s_state* s = State();
            for (int32_t i = 0; i < s->count; ++i) {
                const s_order& o = s->order[i];
                if (o.kind == kind && o.player == player && o.target == target && (kind != KIND_HIRE || o.op == op)) return true;
            }
            return false;
        }

        e_dip_why From_Pacts_(pacts::e_answer answer) {
            switch (answer) {
                case pacts::ANSWER_YES: return DIP_OK;
                case pacts::ANSWER_OFF: return DIP_OFF;
                case pacts::ANSWER_NOT_COMPUTER: return DIP_NOT_COMPUTER;
                case pacts::ANSWER_NO_CONTACT: return DIP_NO_CONTACT;
                case pacts::ANSWER_ALREADY: return DIP_ALREADY;
                case pacts::ANSWER_AT_WAR: return DIP_AT_WAR;
                case pacts::ANSWER_OPINION: return DIP_REFUSE_OPINION;
                case pacts::ANSWER_ADVISOR: return DIP_REFUSE_ADVISOR;
                case pacts::ANSWER_NOT_FAITHFUL: return DIP_REFUSE_FAITH;
                case pacts::ANSWER_NO_THREAT: return DIP_NO_THREAT;
                case pacts::ANSWER_NO_SLOT: return DIP_NO_SLOT;
                case pacts::ANSWER_NOT_STRONGER: return DIP_NOT_STRONGER;
                case pacts::ANSWER_NO_RANGE: return DIP_NO_RANGE;
            }
            return DIP_OFF;
        }

        e_dip_why From_Embargo_(embargo::e_check check) {
            switch (check) {
                case embargo::CHECK_OK: return DIP_OK;
                case embargo::CHECK_OFF: return DIP_OFF;
                case embargo::CHECK_ALLIED: return DIP_FRIENDS;
                case embargo::CHECK_ACTIVE: return DIP_ALREADY;
                case embargo::CHECK_NO_GROUNDS: return DIP_NO_GROUNDS;
                case embargo::CHECK_NONE: return DIP_NO_EMBARGO;
                case embargo::CHECK_IN: return DIP_ALREADY;
                case embargo::CHECK_NOT_IN: return DIP_NOTHING;
                case embargo::CHECK_COUNCIL: return DIP_COUNCIL;
                case embargo::CHECK_TOO_SOON: return DIP_TOO_SOON;
                default: return DIP_NO_CONTACT;
            }
        }
    } // namespace

    const char* Dip_Key(e_dip_why why) {
        switch (why) {
            case DIP_OFF: return "actions.diplomacy.why.off";
            case DIP_NOT_HUMAN: return "actions.diplomacy.why.not_human";
            case DIP_NO_CONTACT: return "actions.diplomacy.why.no_contact";
            case DIP_NOT_COMPUTER: return "actions.diplomacy.why.not_computer";
            case DIP_ALREADY: return "actions.diplomacy.why.already";
            case DIP_NOTHING: return "actions.diplomacy.why.nothing";
            case DIP_AT_WAR: return "actions.diplomacy.why.at_war";
            case DIP_FRIENDS: return "actions.diplomacy.why.friends";
            case DIP_NO_GROUNDS: return "actions.diplomacy.why.no_grounds";
            case DIP_TOO_SOON: return "actions.diplomacy.why.too_soon";
            case DIP_COUNCIL: return "actions.diplomacy.why.council";
            case DIP_NO_SLOT: return "actions.diplomacy.why.no_slot";
            case DIP_NOT_STRONGER: return "actions.diplomacy.why.not_stronger";
            case DIP_NO_THREAT: return "actions.diplomacy.why.no_threat";
            case DIP_NO_EMBARGO: return "actions.diplomacy.why.no_embargo";
            case DIP_NO_RANGE: return "actions.diplomacy.why.no_range";
            case DIP_REFUSE_OPINION: return "actions.diplomacy.why.refuse_opinion";
            case DIP_REFUSE_ADVISOR: return "actions.diplomacy.why.refuse_advisor";
            case DIP_REFUSE_FAITH: return "actions.diplomacy.why.refuse_faith";
            case DIP_MARRIED: return "actions.diplomacy.why.married";
            case DIP_NO_TREATY: return "actions.diplomacy.why.no_treaty";
            case DIP_REFUSE_DICE: return "actions.diplomacy.why.refuse_dice";
            case DIP_ALLIED: return "actions.diplomacy.why.allied";
            case DIP_NO_HATRED: return "actions.diplomacy.why.no_hatred";
            case DIP_NO_ROOM: return "actions.diplomacy.why.no_room";
            case DIP_BUSY: return "actions.diplomacy.why.busy";
            case DIP_REFUSE_STRONG: return "actions.diplomacy.why.refuse_strong";
            case DIP_NO_SPIES: return "actions.diplomacy.why.no_spies";
            case DIP_NO_MONEY: return "actions.diplomacy.why.no_money";
            case DIP_NO_STAR: return "actions.diplomacy.why.no_star";
            case DIP_POOR: return "actions.diplomacy.why.poor";
            case DIP_ORDERED: return "actions.diplomacy.why.ordered";
            case DIP_NOT_AT_WAR: return "actions.diplomacy.why.not_at_war";
            case DIP_QUEUED: return "actions.diplomacy.why.queued";
            case DIP_NO_PROOF: return "actions.diplomacy.why.no_proof";
            default: return "";
        }
    }

    int32_t Hire_Price(int16_t player, int16_t target, bool arm) {
        int32_t price = 0;
        world_events::Hire_Check(player, target, arm ? world_events::HIRE_ARM : world_events::HIRE_RAID, &price);
        return price;
    }

    e_dip_why Dip_Why(uint8_t act, int16_t player, int16_t target, int16_t third) {
        if (!Human_Acts(player)) return DIP_NOT_HUMAN;
        if (act >= DIP_ACT_COUNT) return DIP_OFF;
        if (target < 0 || target >= std::min<int32_t>(MOX::NUM_PLAYERS, MAX_PLAYERS) || target == player ||
            MOX::player[target].eliminated != 0 || MOX::player[player].contact[target] == 0) {
            return DIP_NO_CONTACT;
        }
        switch (act) {
            case DIP_RIVAL: return From_Rivalry_(rivalry::Can_Declare(player, target));
            case DIP_RIVAL_DROP:
                if (!rivalry::enabled) return DIP_OFF;
                return rivalry::Rival_Of(player) == target ? DIP_OK : DIP_NOTHING;
            case DIP_PACT: {
                const e_dip_why why = From_Pacts_(pacts::Pact_Answer(player, target, nullptr));
                // Only what keeps the proposal from being made; the answer's own reasons come after it.
                const bool answer = why == DIP_REFUSE_OPINION || why == DIP_REFUSE_ADVISOR || why == DIP_REFUSE_FAITH || why == DIP_NO_THREAT;
                return answer ? DIP_OK : why;
            }
            case DIP_PACT_END:
                if (!pacts::enabled) return DIP_OFF;
                return pacts::Has_Pact(player, target) ? DIP_OK : DIP_NOTHING;
            case DIP_GUARANTEE: return From_Pacts_(pacts::Guarantee_Check(player, target, nullptr));
            case DIP_GUARANTEE_END:
                if (!pacts::enabled) return DIP_OFF;
                return pacts::Guarantees(player, target) ? DIP_OK : DIP_NOTHING;
            case DIP_EMBARGO: return From_Embargo_(embargo::Can_Declare(player, target));
            case DIP_EMBARGO_JOIN: return From_Embargo_(embargo::Can_Join(player, target));
            case DIP_EMBARGO_LEAVE: return From_Embargo_(embargo::Can_Leave(player, target));
            case DIP_MARRY:
                if (Ordered_(KIND_MARRY, player, target, 0)) return DIP_ORDERED;
                return From_Covenants_(covenants::Marriage_Check(player, target));
            case DIP_DIVORCE:
                if (!covenants::marriages) return DIP_OFF;
                return covenants::Spouse(player) == target ? DIP_OK : DIP_NOTHING;
            case DIP_CLAUSE:
            case DIP_CLAUSE_END: {
                if (!covenants::secret_clauses) return DIP_OFF;
                if (third < 0 || third >= std::min<int32_t>(MOX::NUM_PLAYERS, MAX_PLAYERS) || third == player || third == target) return DIP_NO_CONTACT;
                if (act == DIP_CLAUSE) return From_Covenants_(covenants::Clause_Check(player, target, third));
                return covenants::Find_Clause(player, target, third) >= 0 || covenants::Find_Clause(target, player, third) >= 0 ? DIP_OK : DIP_NOTHING;
            }
            case DIP_VASSAL_ASK: {
                const e_dip_why why = From_Ask_(vassals::Ask_Check(player, target));
                // Only what keeps the request from being made; the computer's own reasons come with its answer.
                return why == DIP_REFUSE_OPINION || why == DIP_REFUSE_STRONG ? DIP_OK : why;
            }
            case DIP_VASSAL_FREE:
                if (!vassals::enabled) return DIP_OFF;
                return vassals::Is_Vassal_Of(player, target) ? DIP_OK : DIP_NOTHING;
            case DIP_HIRE_RAID:
            case DIP_HIRE_ARM: {
                if (!world_events::hired_pirates) return DIP_OFF;
                if (MOX::player[player].treaty[target] < 4) return DIP_NOT_AT_WAR;  // a computer hires at war or at -30; a human only at war
                const bool arm = act == DIP_HIRE_ARM;
                if (Ordered_(KIND_HIRE, player, target, arm ? world_events::HIRE_ARM : world_events::HIRE_RAID)) return DIP_ORDERED;
                return From_Hire_(world_events::Hire_Check(player, target, arm ? world_events::HIRE_ARM : world_events::HIRE_RAID, nullptr));
            }
            case DIP_PROOF:
                if (!frame_trail::enabled) return DIP_OFF;
                return frame_trail::Proof(player, target) >= 0 ? DIP_OK : DIP_NO_PROOF;
            default: return DIP_OFF;
        }
    }

    static e_dip_why Dip_Do_Run_(uint8_t act, int16_t player, int16_t target, int16_t third);

    e_dip_why Dip_Do(uint8_t act, int16_t player, int16_t target, int16_t third) {
        const e_dip_why result = Dip_Do_Run_(act, player, target, third);
        if (act < DIP_ACT_COUNT) {
            game_journal::Act({player, std::string("actions.diplomacy.") + DIP_NAMES[act] + ".name", target, third, result == DIP_OK || result == DIP_QUEUED ? "" : Dip_Key(result)});
        }
        if (result == DIP_OK) mentat::review::Note(player, mentat::review::NOTE_ORDER_DIP);  // the mentat's history (M3)
        return result;
    }

    static e_dip_why Dip_Do_Run_(uint8_t act, int16_t player, int16_t target, int16_t third) {
        const e_dip_why why = Dip_Why(act, player, target, third);
        if (why != DIP_OK) return why;
        switch (act) {
            case DIP_RIVAL:
                rivalry::Drop(player);  // an earlier rival goes first, as in a computer's change of rival
                rivalry::Declare(player, target);
                return DIP_OK;
            case DIP_RIVAL_DROP:
                rivalry::Drop(player);
                return DIP_OK;
            case DIP_PACT: return From_Pacts_(pacts::Propose_Pact(player, target));
            case DIP_PACT_END:
                pacts::End_Pact(player, target, "ended by the human");
                return DIP_OK;
            case DIP_GUARANTEE: return From_Pacts_(pacts::Give_Human_Guarantee(player, target));
            case DIP_GUARANTEE_END:
                pacts::End_Guarantee(player, target, "ended by the human");
                return DIP_OK;
            case DIP_EMBARGO:
                embargo::Declare(player, target, false);
                return DIP_OK;
            case DIP_EMBARGO_JOIN:
                embargo::Join(player, target);
                return DIP_OK;
            case DIP_EMBARGO_LEAVE:
                embargo::Leave(player, target, "left by the human");
                return DIP_OK;
            case DIP_MARRY:
            case DIP_HIRE_RAID:
            case DIP_HIRE_ARM: {
                s_order order;
                order.kind = act == DIP_MARRY ? KIND_MARRY : KIND_HIRE;
                order.player = static_cast<int8_t>(player);
                order.target = static_cast<int8_t>(target);
                order.op = act == DIP_HIRE_ARM ? world_events::HIRE_ARM : world_events::HIRE_RAID;
                return Add(order) ? DIP_QUEUED : DIP_ORDERED;
            }
            case DIP_DIVORCE:
                covenants::Divorce(player, target, player, "broken by the human");
                return DIP_OK;
            case DIP_CLAUSE: return From_Covenants_(covenants::Propose_Clause(player, target, third));
            case DIP_CLAUSE_END:
                covenants::End_Clause_Pair(player, target, third, "ended by the human");
                return DIP_OK;
            case DIP_VASSAL_ASK: return From_Ask_(vassals::Ask_Protection(player, target));
            case DIP_VASSAL_FREE:
                vassals::Break_Away(player);
                return DIP_OK;
            case DIP_PROOF:
                frame_trail::Show(player, target);
                return DIP_OK;
            default: return DIP_OFF;
        }
    }

} // namespace orders
