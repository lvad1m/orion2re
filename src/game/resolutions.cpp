#include "pch.h"

#include "game/resolutions.h"

#include "game/chronicle.h"
#include "game/council.h"
#include "game/embargo.h"
#include "game/opinion.h"
#include "game/texts.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>

// The behaviour of the bans and the Antaran defence fund, and the council's choice among
// resolutions; the state and its save section are in resolutions_state.cpp. Nothing here draws
// from game_random.
namespace resolutions {

    namespace {
        bool Valid_(int16_t player) {
            return player >= 0 && player < MAX_PLAYERS && player < MOX::NUM_PLAYERS;
        }

        bool Alive_(int16_t player) {
            return Valid_(player) && MOX::player[player].eliminated == 0;
        }

        bool Computer_(int16_t player) {
            return Alive_(player) && MOX::player[player].objectives != PLAYER_OBJECTIVE_HUMAN;
        }

        int16_t Players_() {
            return static_cast<int16_t>(std::min<int32_t>(MOX::NUM_PLAYERS, MAX_PLAYERS));
        }

        int32_t Votes_(int16_t player) {
            return Alive_(player) ? council::Get_Num_Votes(static_cast<uint8_t>(player)) : 0;
        }

        const char* Ban_Name_(e_ban ban) {
            return ban == BAN_BIO_WEAPONS ? "a ban on biological weapons" : "a ban on destroying planets";
        }

        // The alive empire with the most council votes, other than `except`.
        int16_t Largest_(int16_t except) {
            int16_t best = -1;
            for (int16_t k = 0; k < Players_(); ++k) {
                if (k == except || !Alive_(k)) continue;
                if (best < 0 || Votes_(k) > Votes_(best)) best = k;
            }
            return best;
        }

        enum e_kind : uint8_t { KIND_NONE, KIND_EMBARGO, KIND_BAN, KIND_FUND };

        struct s_proposal {
            e_kind kind = KIND_NONE;
            int16_t proposer = -1;
            int16_t target = -1;  // the embargo's target
            e_ban ban = BAN_BIO_WEAPONS;
            int32_t support = -1;
        };

        void Consider_(s_proposal* best, const s_proposal& candidate) {
            if (candidate.kind != KIND_NONE && candidate.proposer >= 0 && candidate.support > best->support) *best = candidate;
        }
    } // namespace

    void On_Banned_Act(int16_t player, e_ban ban) {
        if (!Active() || !Valid_(player) || ban >= BAN_COUNT) return;
        s_state* s = State();
        const bool first_this_turn = s->last_use[ban][player] != MOX::stardate;
        s->last_use[ban][player] = MOX::stardate;
        if (!Ban_In_Force(ban) || !first_this_turn) return;
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "resolutions: stardate %d, player %d breaks %s",
            (int)MOX::stardate, (int)player, Ban_Name_(ban));
        chronicle::Add(player, chronicle::GROUP_YOU, "chronicle.resolutions.violated");
        for (int16_t k = 0; k < Players_(); ++k) {
            if (k != player) opinion::Add(k, player, opinion::REASON_BROKE_BAN, violation_opinion);
        }
        const int16_t initiator = Largest_(player);
        if (initiator >= 0) embargo::Declare(initiator, player, true);
    }

    void On_Antaran_Attack(int16_t victim) {
        if (!Active()) return;
        s_state* s = State();
        s->last_antaran_attack = MOX::stardate;
        if (s->fund == 0 || !Alive_(victim)) return;
        const int32_t payout = s->fund_pool / 2;
        if (payout <= 0) return;
        s->fund_pool -= payout;
        MOX::player[victim].bc += payout;
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "resolutions: stardate %d, the Antaran defence fund pays player %d %d BC",
            (int)MOX::stardate, (int)victim, (int)payout);
        chronicle::Add(victim, chronicle::GROUP_YOU, "chronicle.resolutions.fund_payout", {{"amount", chronicle::Num(payout)}});
    }

    void End_Of_Turn() {
        if (!Active()) return;
        s_state* s = State();
        for (uint8_t b = 0; b < BAN_COUNT; ++b) {
            if (((s->bans >> b) & 1) != 0 && MOX::stardate - s->ban_start[b] >= turns) {
                s->bans = static_cast<uint8_t>(s->bans & ~(1u << b));
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "resolutions: stardate %d, %s ends", (int)MOX::stardate,
                    Ban_Name_(static_cast<e_ban>(b)));
                chronicle::Add_All(chronicle::GROUP_GALAXY, "chronicle.resolutions.ban_ended");
            }
        }
        if (s->fund == 0) return;
        if (MOX::stardate - s->fund_start >= turns) {
            s->fund = 0;
            s->fund_pool = 0;
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "resolutions: stardate %d, the Antaran defence fund ends", (int)MOX::stardate);
            chronicle::Add_All(chronicle::GROUP_GALAXY, "chronicle.resolutions.fund_ended");
            return;
        }
        for (int16_t k = 0; k < Players_(); ++k) {
            if (!Alive_(k)) continue;  // every member pays, a human too (R5: a council with a human votes the fund)
            s_player& member = MOX::player[k];
            const int32_t payment = std::min<int32_t>(member.bc, std::max<int32_t>(0, member.surplus_bc) * fund_percent / 100);
            if (payment <= 0) continue;
            member.bc -= payment;
            s->fund_pool += payment;
        }
    }

    namespace {
        // The proposal with the most support among an embargo, a ban on an act done since the last meeting and
        // the fund after an Antaran attack since then (for the fund, `target` is the richest, who votes against).
        s_proposal Pick_() {
            s_state* s = State();
            s_proposal best;
            {
                s_proposal p;
                p.kind = KIND_EMBARGO;
                if (embargo::Council_Proposal(&p.proposer, &p.target, &p.support)) Consider_(&best, p);
            }
            for (uint8_t b = 0; b < BAN_COUNT; ++b) {
                if (((s->bans >> b) & 1) != 0) continue;
                bool used_since = false;
                for (int16_t k = 0; k < Players_(); ++k) {
                    if (s->last_use[b][k] != 0 && s->last_use[b][k] >= s->last_meeting) used_since = true;
                }
                if (!used_since) continue;
                s_proposal p;
                p.kind = KIND_BAN;
                p.ban = static_cast<e_ban>(b);
                p.support = 0;
                for (int16_t k = 0; k < Players_(); ++k) {
                    if (!Alive_(k) || s->last_use[b][k] != 0) continue;  // those who never did it vote for
                    p.support += Votes_(k);
                    if (Computer_(k) && (p.proposer < 0 || Votes_(k) > Votes_(p.proposer))) p.proposer = k;
                }
                Consider_(&best, p);
            }
            if (s->fund == 0 && s->last_antaran_attack != 0 && s->last_antaran_attack >= s->last_meeting) {
                int16_t richest = -1;
                for (int16_t k = 0; k < Players_(); ++k) {
                    if (Alive_(k) && (richest < 0 || MOX::player[k].surplus_bc > MOX::player[richest].surplus_bc)) richest = k;
                }
                s_proposal p;
                p.kind = KIND_FUND;
                p.target = richest;
                p.support = 0;
                for (int16_t k = 0; k < Players_(); ++k) {
                    if (!Alive_(k) || k == richest) continue;  // the largest payer votes against
                    p.support += Votes_(k);
                    if (Computer_(k) && (p.proposer < 0 || Votes_(k) > Votes_(p.proposer))) p.proposer = k;
                }
                Consider_(&best, p);
            }
            return best;
        }

        // Whether `voter`'s votes are among the proposal's support by the rule of Pick_.
        bool Rule_Vote_(const s_proposal& p, int16_t voter) {
            if (!Alive_(voter)) return false;
            switch (p.kind) {
                case KIND_EMBARGO: return embargo::Council_Votes_For(voter, p.target, p.proposer);
                case KIND_BAN: return State()->last_use[p.ban][voter] == 0;
                case KIND_FUND: return voter != p.target;
                default: return false;
            }
        }

        int32_t Total_Votes_() {
            int32_t total = 0;
            for (int16_t k = 0; k < Players_(); ++k) total += Votes_(k);
            return total;
        }

        void Log_(const s_proposal& best, int32_t support, int32_t total, bool passed) {
            char what[96];
            if (best.kind == KIND_EMBARGO) {
                std::snprintf(what, sizeof(what), "an embargo on player %d", (int)best.target);
            } else if (best.kind == KIND_BAN) {
                std::snprintf(what, sizeof(what), "%s", Ban_Name_(best.ban));
            } else {
                std::snprintf(what, sizeof(what), "an Antaran defence fund");
            }
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "council: stardate %d, resolution: %s, proposed by player %d, %d of %d votes for, %s",
                (int)MOX::stardate, what, (int)best.proposer, (int)support, (int)total, passed ? "passed" : "failed");
        }

        void Enact_(const s_proposal& best) {
            s_state* s = State();
            if (best.kind == KIND_EMBARGO) {
                embargo::Council_Enact(best.proposer, best.target);
            } else if (best.kind == KIND_BAN) {
                s->bans = static_cast<uint8_t>(s->bans | (1u << best.ban));
                s->ban_start[best.ban] = MOX::stardate;
            } else {
                s->fund = 1;
                s->fund_start = MOX::stardate;
                s->fund_pool = 0;
            }
        }

        // R5: the proposal of the session with a human, between Human_Session_Ballot and Human_Session_Vote (the
        // session runs inside one call of the council screen, so it is never saved), and the human's vote from the
        // window (-1: none).
        s_proposal pending_;
        int16_t pending_human_ = -1;
        int32_t window_vote_ = -1;

        bool Network_Game_() {
            return MOX::game_type == 2 || MOX::game_type == 3 || NETMOX::net.is_network_active != 0;
        }

        std::string Short_Name_(int16_t player) {
            return std::string(MOX::player[player].race_name, strnlen(MOX::player[player].race_name, 14));
        }
    } // namespace

    void Council_Meeting() {
        if (!Active()) return;
        const s_proposal best = Pick_();
        State()->last_meeting = MOX::stardate;
        if (best.kind == KIND_NONE) return;
        const int32_t total = Total_Votes_();
        const bool passed = 2 * best.support > total;
        Log_(best, best.support, total, passed);
        if (passed) Enact_(best);
    }

    bool Human_Session_Ballot(int16_t human, choices::s_choice* ballot) {
        pending_ = s_proposal{};
        pending_human_ = -1;
        if (!Active() || !Alive_(human) || Computer_(human) || Network_Game_()) return false;
        const s_proposal best = Pick_();
        State()->last_meeting = MOX::stardate;
        if (best.kind == KIND_NONE) return false;
        pending_ = best;
        pending_human_ = human;
        if (ballot != nullptr) {
            *ballot = choices::s_choice{};
            ballot->module = choices::MODULE_COUNCIL;
            ballot->player = static_cast<int8_t>(human);
            ballot->target = static_cast<int16_t>(best.kind);
            ballot->other = best.kind == KIND_EMBARGO ? best.target : best.kind == KIND_BAN ? static_cast<int16_t>(best.ban) : int16_t(-1);
            ballot->value = best.support - (Rule_Vote_(best, human) ? Votes_(human) : 0);
            ballot->asked = MOX::stardate;
        }
        return true;
    }

    bool Human_Session_Vote(int16_t human, int32_t human_vote, int32_t* support_out, int32_t* total_out) {
        if (pending_.kind == KIND_NONE || human != pending_human_) return false;
        const s_proposal best = pending_;
        pending_ = s_proposal{};
        pending_human_ = -1;
        const bool rule_for = Rule_Vote_(best, human);
        const bool votes_for = human_vote == 0 || (human_vote < 0 && rule_for);
        const int32_t support = best.support - (rule_for ? Votes_(human) : 0) + (votes_for ? Votes_(human) : 0);
        const int32_t total = Total_Votes_();
        const bool passed = 2 * support > total;
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "council: stardate %d, the human player %d votes %s%s", (int)MOX::stardate,
            (int)human, votes_for ? "for" : "against", human_vote < 0 ? " (by the rule)" : "");
        Log_(best, support, total, passed);
        if (passed) Enact_(best);
        if (support_out != nullptr) *support_out = support;
        if (total_out != nullptr) *total_out = total;
        return passed;
    }

    void Human_Council_Meeting(int16_t human) {
        choices::s_choice ballot;
        if (!Human_Session_Ballot(human, &ballot)) return;
        const bool ask = choices::Ask_Human(human);
        window_vote_ = -1;
        if (ask) choices::Ask_Now(ballot);
        const int32_t vote = window_vote_;
        window_vote_ = -1;
        int32_t support = 0;
        int32_t total = 0;
        const bool passed = Human_Session_Vote(human, vote, &support, &total);
        if (!ask) return;
        choices::s_text result;
        const std::initializer_list<std::pair<const char*, std::string>> args = {
            {"support", std::to_string(support)}, {"total", std::to_string(total)}};
        texts::Format(result.title, sizeof(result.title), "choices.council.result.title", {});
        texts::Format(result.body, sizeof(result.body), passed ? "choices.council.result.passed" : "choices.council.result.failed", args);
        texts::Format(result.option[0], sizeof(result.option[0]), "choices.council.result.ok", {});
        result.count = 1;
        GENDRAW::Choice_Box(result, true);
    }

    bool Choice_Text(const choices::s_choice& c, choices::s_text* t) {
        if (c.module != choices::MODULE_COUNCIL || pending_.kind == KIND_NONE || c.player != pending_human_ ||
            c.target != static_cast<int16_t>(pending_.kind) || !Alive_(c.player)) {
            return false;
        }
        const s_proposal& p = pending_;
        const char* body = "choices.council.vote.fund";
        std::string race = p.proposer >= 0 && Alive_(p.proposer) ? Short_Name_(p.proposer) : std::string();
        std::string target;
        if (p.kind == KIND_EMBARGO) {
            body = p.target == c.player ? "choices.council.vote.embargo_you" : "choices.council.vote.embargo";
            if (Alive_(p.target)) target = Short_Name_(p.target);
        } else if (p.kind == KIND_BAN) {
            body = p.ban == BAN_BIO_WEAPONS ? "choices.council.vote.ban_bio" : "choices.council.vote.ban_planets";
        }
        const std::initializer_list<std::pair<const char*, std::string>> args = {
            {"race", race}, {"target", target}, {"turns", std::to_string(turns)}, {"percent", std::to_string(fund_percent)},
            {"opinion", std::to_string(violation_opinion)}, {"support", std::to_string(c.value)},
            {"total", std::to_string(Total_Votes_())}, {"mine", std::to_string(Votes_(c.player))}};
        *t = choices::s_text{};
        texts::Format(t->title, sizeof(t->title), "choices.council.vote.title", {});
        texts::Format(t->body, sizeof(t->body), body, args);
        texts::Format(t->option[0], sizeof(t->option[0]), "choices.council.vote.option1", args);
        texts::Format(t->option[1], sizeof(t->option[1]), "choices.council.vote.option2", args);
        t->count = 2;
        return true;
    }

    void Choice_Apply(const choices::s_choice& c, int32_t option) {
        choices::s_text unused;
        if (!Choice_Text(c, &unused)) return;
        window_vote_ = option == 0 ? 0 : 1;
    }

} // namespace resolutions
