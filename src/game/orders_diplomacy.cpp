#include "pch.h"

#include "game/orders.h"

#include "game/embargo.h"
#include "game/pacts.h"
#include "game/rivalry.h"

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
            default: return "";
        }
    }

    e_dip_why Dip_Why(uint8_t act, int16_t player, int16_t target) {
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
            default: return DIP_OFF;
        }
    }

    e_dip_why Dip_Do(uint8_t act, int16_t player, int16_t target) {
        const e_dip_why why = Dip_Why(act, player, target);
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
            default: return DIP_OFF;
        }
    }

} // namespace orders
