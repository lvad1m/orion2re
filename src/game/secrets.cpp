#include "pch.h"

#include "game/secrets.h"

#include "game/ai_prudence.h"
#include "game/bill.h"
#include "game/chronicle.h"
#include "game/choices.h"
#include "game/colcalc.h"
#include "game/council.h"
#include "game/counterspy.h"
#include "game/covenants.h"
#include "game/dice.h"
#include "game/espionage.h"
#include "game/ambition.h"
#include "game/intrigue.h"
#include "game/opinion.h"
#include "game/orders.h"
#include "game/projects.h"
#include "game/random.h"
#include "game/reputation.h"
#include "game/rivalry.h"
#include "game/spy.h"
#include "game/spy_ops.h"
#include "game/spy_ranks.h"
#include "game/texts.h"

#include <algorithm>

// The behaviour of secrets and smear campaigns (mechanics.md 3.5.2 and 3.2); the store and its save
// section are in secrets_state.cpp. game_random is drawn only with spy secrets or spy smear on.
namespace secrets {

    namespace {
        constexpr int8_t TREATY_FIRST_WAR = 4;
        constexpr int8_t TREATY_PACT_ = 1;  // a non-aggression pact (advisor_view.cpp names the treaty kinds)


        int16_t Players_() {
            return static_cast<int16_t>(std::min<int32_t>(MOX::NUM_PLAYERS, MAX_PLAYERS));
        }

        bool Alive_(int16_t player) {
            return player >= 0 && player < Players_() && MOX::player[player].eliminated == 0;
        }

        bool Computer_(int16_t player) {
            return Alive_(player) && MOX::player[player].objectives != PLAYER_OBJECTIVE_HUMAN;
        }

        int32_t Spies_(int16_t owner, int16_t target) {
            return BILL::Get_Their_Spy_Number(owner, target);
        }

        bool Plans_(int16_t owner, int16_t victim) {
            int16_t victims[MAX_PLAYERS];
            const int32_t n = intrigue::Planned_Victims(owner, victims);
            for (int32_t i = 0; i < n; ++i) {
                if (victims[i] == victim) return true;
            }
            return false;
        }

        // The victim learns the secret: the same effects as its own spies uncovering it.
        void Tell_Victim_(const s_secret& s) {
            counterspy::On_Secret_Leaked(s.owner);  // the owner suspects a mole, sets a canary trap (off by default)
            const int16_t owner = s.owner;
            const int16_t victim = s.victim;
            if (s.kind == KIND_PLAN) {
                opinion::Add(victim, owner, opinion::REASON_PLOTTED_AGAINST_US, intrigue::PLOTTED_OPINION);
                s_player& p = MOX::player[owner];
                if (p.sneak_attack_planet != -1 && p.sneak_attack_player == victim) {
                    p.sneak_attack_planet = -1;
                    p.sneak_attack_player = -1;
                    p.war_buildup_duration = 0;
                }
                chronicle::Add(victim, chronicle::GROUP_YOU, "chronicle.secrets.plan_told", {{"name", chronicle::Empire(owner)}});
            } else if (s.kind == KIND_BRIBE && s.value >= 0 && s.value < MAX_LEADERS) {
                *spy_ops::Bribed_Slot(s.value) = -1;
                opinion::Add(victim, owner, opinion::REASON_BRIBED_OUR_LEADER, -25);
                chronicle::Add(victim, chronicle::GROUP_YOU, "chronicle.secrets.bribe_told", {{"name", chronicle::Empire(owner)}, {"leader", chronicle::Leader(s.value)}});
            } else if (s.kind == KIND_TREATY) {
                covenants::Reveal(covenants::Find_Clause(owner, s.value, victim), "a secret told");
                chronicle::Add(victim, chronicle::GROUP_YOU, "chronicle.secrets.treaty_told", {{"name", chronicle::Empire(owner)}});
            } else if (s.kind == KIND_BIOWEAPON) {
                opinion::Add(victim, owner, opinion::REASON_ATROCITY, reputation::ATROCITY_OPINION);  // the victim now knows the culprit
                chronicle::Add(victim, chronicle::GROUP_YOU, "chronicle.secrets.bio_told", {{"name", chronicle::Empire(owner)}});
            }
        }

        const char* Kind_Name_(uint8_t kind) {
            switch (kind) {
                case KIND_PLAN: return "a planned attack";
                case KIND_BRIBE: return "a bribed governor";
                case KIND_TREATY: return "a secret treaty";
                case KIND_BIOWEAPON: return "the use of biological weapons";
                default: return "a secret";
            }
        }

        bool Knows_(int16_t holder, e_kind kind, int16_t owner, int16_t victim, int16_t value) {
            for (int32_t k = 0; k < MAX_SECRETS; ++k) {
                const s_secret& s = Slots()[k];
                if (s.kind == kind && s.owner == owner && s.victim == victim && s.holder == holder && s.value == value) return true;
            }
            return false;
        }

        // The computer empire that would buy the secret now (the one that thinks worst of the owner); -1 if none.
        int16_t Buyer_For_(const s_secret& s) {
            int16_t buyer = -1;
            for (int16_t b = 0; b < Players_(); ++b) {
                if (b == s.owner || b == s.victim || b == s.holder || !Computer_(b) || MOX::player[b].contact[s.holder] == 0) continue;
                if (Knows_(b, static_cast<e_kind>(s.kind), s.owner, s.victim, s.value)) continue;
                if (opinion::Relations(b, s.owner) > THIRD_PARTY_MAX_RELATIONS) continue;
                if (MOX::player[b].bc < SALE_PRICE && !intrigue::favours) continue;
                if (buyer < 0 || opinion::Relations(b, s.owner) < opinion::Relations(buyer, s.owner)) buyer = b;
            }
            return buyer;
        }

        // The cheapest application `giver` knows and `taker` may get; -1 if none.
        int16_t Gift_App_(int16_t giver, int16_t taker) {
            s_player& from = MOX::player[giver];
            s_player& to = MOX::player[taker];
            int16_t best = -1;
            for (int16_t app = TECH_APP_NO_TECH + 1; app < TECH_APP_COUNT; ++app) {
                if (from.tech_applications[app] != TECH_RESEARCH_STATUS_RESEARCHED) continue;
                if (to.tech_applications[app] == TECH_RESEARCH_STATUS_RESEARCHED || !COLCALC::Player_May_Get_Tech_App(&to, app)) continue;
                if (best < 0 || projects::App_Cost(app) < projects::App_Cost(best)) best = app;
            }
            return best;
        }

        void Learn_All_() {
            for (int16_t h = 0; h < Players_(); ++h) {
                if (!Computer_(h) && !orders::Human_Acts(h)) continue;  // a human learns too (events human_actions)
                for (int16_t o = 0; o < Players_(); ++o) {
                    if (o == h || !Alive_(o)) continue;
                    const int32_t chance = LEARN_PER_SPY * std::min(5, Spies_(h, o)) + LEARN_PER_RESIDENT * spy_ranks::Residents(h, o);
                    if (chance <= 0) continue;
                    // The first secret of `o` that `h` does not know yet, if any; roll only then.
                    e_kind kind = KIND_NONE;
                    int16_t victim = -1;
                    int16_t value = -1;
                    int16_t victims[MAX_PLAYERS];
                    const int32_t n = intrigue::Planned_Victims(o, victims);
                    for (int32_t i = 0; i < n && kind == KIND_NONE; ++i) {
                        if (victims[i] == h) continue;
                        bool known = false;
                        for (int32_t k = 0; k < MAX_SECRETS; ++k) {
                            const s_secret& s = Slots()[k];
                            known = known || (s.kind == KIND_PLAN && s.owner == o && s.victim == victims[i] && s.holder == h);
                        }
                        if (!known) {
                            kind = KIND_PLAN;
                            victim = victims[i];
                        }
                    }
                    for (int16_t l = 0; l < MAX_LEADERS && kind == KIND_NONE; ++l) {
                        const s_leader_data& leader = MOX::leaders[l];
                        if (spy_ops::Bribed_By(l) != o || leader.player_index == h || leader.player_index < 0) continue;
                        bool known = false;
                        for (int32_t k = 0; k < MAX_SECRETS; ++k) {
                            const s_secret& s = Slots()[k];
                            known = known || (s.kind == KIND_BRIBE && s.value == l && s.holder == h);
                        }
                        if (!known) {
                            kind = KIND_BRIBE;
                            victim = leader.player_index;
                            value = l;
                        }
                    }
                    // A secret treaty `o` guarantees (covenants.h), unknown to its target and not revealed yet.
                    const covenants::s_state* treaties = covenants::State();
                    for (int32_t c = 0; c < treaties->count && kind == KIND_NONE; ++c) {
                        const covenants::s_clause& clause = treaties->clauses[c];
                        if (clause.guarantor != o || clause.revealed != 0 || clause.target == h || clause.protege == h) continue;
                        if (Knows_(h, KIND_TREATY, o, clause.target, clause.protege)) continue;
                        kind = KIND_TREATY;
                        victim = clause.target;
                        value = clause.protege;
                    }
                    // A use of biological weapons by `o` (On_Bio_Weapon), against a colony of another empire.
                    const s_bio& deed = Bio()[o];
                    if (kind == KIND_NONE && deed.turn != 0 && deed.victim >= 0 && deed.victim != h && !Knows_(h, KIND_BIOWEAPON, o, deed.victim, -1)) {
                        kind = KIND_BIOWEAPON;
                        victim = deed.victim;
                    }
                    if (kind == KIND_NONE) continue;
                    if (static_cast<int32_t>(game_random::Random(1000)) > chance) continue;
                    if (Learn(h, kind, o, victim, value)) {
                        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "secrets: stardate %d, player %d learns a secret of player %d: %s against player %d",
                            (int)MOX::stardate, (int)h, (int)o, Kind_Name_(kind), (int)victim);
                        if (kind == KIND_PLAN) {
                            chronicle::Add(h, chronicle::GROUP_YOU, "chronicle.secrets.you_learned_plan", {{"name", chronicle::Empire(o)}, {"other", chronicle::Empire(victim)}});
                        } else if (kind == KIND_BRIBE) {
                            chronicle::Add(h, chronicle::GROUP_YOU, "chronicle.secrets.you_learned_bribe", {{"name", chronicle::Empire(o)}, {"other", chronicle::Empire(victim)}});
                        } else if (kind == KIND_TREATY) {
                            chronicle::Add(h, chronicle::GROUP_YOU, "chronicle.secrets.you_learned_treaty", {{"name", chronicle::Empire(o)}, {"other", chronicle::Empire(victim)}});
                        } else {
                            chronicle::Add(h, chronicle::GROUP_YOU, "chronicle.secrets.you_learned_bio", {{"name", chronicle::Empire(o)}, {"other", chronicle::Empire(victim)}});
                        }
                    }
                }
            }
        }

        // The owner pays for the holder's silence (the demand, or tribute when it cannot be met); the secret ends,
        // except a council vote promised to a computer's holder, which waits for the vote.
        bool Pay_For_Silence_(int32_t index, e_demand demand) {
            s_secret& s = Slots()[index];
            s_player& owner = MOX::player[s.owner];
            if (demand == DEMAND_VOTE && ambition::council_bribery && Computer_(s.owner)) {
                // The silence is paid for in the council: the secret is kept (ambition.cpp spends it when
                // the holder stands as a nominee and the owner votes) until it goes stale.
                s.demanded = 1;
                opinion::Add(s.owner, s.holder, opinion::REASON_BLACKMAILED_US, BLACKMAIL_OPINION);
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "secrets: stardate %d, player %d demands the council vote of player %d for its silence about %s",
                    (int)MOX::stardate, (int)s.holder, (int)s.owner, Kind_Name_(s.kind));
                chronicle::Add(s.owner, chronicle::GROUP_YOU, "chronicle.secrets.vote_promised", {{"name", chronicle::Empire(s.holder)}});
                chronicle::Add(s.holder, chronicle::GROUP_YOU, "chronicle.secrets.you_vote_promised", {{"name", chronicle::Empire(s.owner)}});
                return true;
            }
            if (demand == DEMAND_TECH) {
                const int16_t app = Gift_App_(s.owner, s.holder);
                if (app >= 0) {
                    COLCALC::Player_Gets_Tech_App(&MOX::player[s.holder], app);
                    opinion::Add(s.owner, s.holder, opinion::REASON_BLACKMAILED_US, BLACKMAIL_OPINION);
                    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "secrets: stardate %d, player %d gives player %d the application %d for its silence about %s",
                        (int)MOX::stardate, (int)s.owner, (int)s.holder, (int)app, Kind_Name_(s.kind));
                    chronicle::Add(s.owner, chronicle::GROUP_YOU, "chronicle.secrets.tech_paid", {{"name", chronicle::Empire(s.holder)}});
                    chronicle::Add(s.holder, chronicle::GROUP_YOU, "chronicle.secrets.you_tech_paid", {{"name", chronicle::Empire(s.owner)}});
                    s = s_secret{};
                    return true;
                }
            }
            const int32_t price = owner.bc * BLACKMAIL_PERCENT / 100;
            owner.bc -= price;
            MOX::player[s.holder].bc += price;
            opinion::Add(s.owner, s.holder, opinion::REASON_BLACKMAILED_US, BLACKMAIL_OPINION);
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "secrets: stardate %d, player %d pays player %d %d BC for its silence about %s",
                (int)MOX::stardate, (int)s.owner, (int)s.holder, (int)price, Kind_Name_(s.kind));
            chronicle::Add(s.owner, chronicle::GROUP_YOU, "chronicle.secrets.silence_paid", {{"name", chronicle::Empire(s.holder)}, {"amount", chronicle::Num(price)}});
            chronicle::Add(s.holder, chronicle::GROUP_YOU, "chronicle.secrets.you_silence_paid", {{"name", chronicle::Empire(s.owner)}, {"amount", chronicle::Num(price)}});
            s = s_secret{};
            return true;
        }

        // A human owner is asked about the demand (once: a choice for the slot may be waiting); false when the
        // queue is full and the human gets what it gets today.
        bool Ask_Owner_(int32_t index, e_demand demand) {
            const s_secret& s = Slots()[index];
            const choices::s_state* queue = choices::State();
            for (int32_t i = 0; i < queue->count; ++i) {
                const choices::s_choice& q = queue->choice[i];
                if (q.module == choices::MODULE_SECRETS && q.target == index && q.other == s.holder && q.value == s.learned) return true;
            }
            choices::s_choice c;
            c.module = choices::MODULE_SECRETS;
            c.kind = static_cast<uint8_t>(demand);
            c.player = s.owner;
            c.target = static_cast<int16_t>(index);
            c.other = s.holder;
            c.value = s.learned;
            c.asked = MOX::stardate;
            return choices::Add(c);
        }

        // The secret a pending choice is about, when it still stands and is the same; else null.
        const s_secret* Choice_Secret_(const choices::s_choice& c) {
            if (!enabled || c.target < 0 || c.target >= MAX_SECRETS || c.kind > DEMAND_VOTE) return nullptr;
            const s_secret& s = Slots()[c.target];
            if (s.kind == KIND_NONE || s.owner != c.player || s.holder != c.other || s.learned != c.value) return nullptr;
            if (!Alive_(s.owner) || !Alive_(s.holder) || !Alive_(s.victim) || !Still_True(s)) return nullptr;
            return &s;
        }

        void Use_All_() {
            bool fresh[MAX_SECRETS] = {};  // copies sold this turn wait for the next one
            int16_t kompromat[MAX_PLAYERS];  // each holder's kompromat target in the pre-council window (-1: none)
            for (int16_t h = 0; h < MAX_PLAYERS; ++h) kompromat[h] = Kompromat_Target(h);
            for (int32_t i = 0; i < MAX_SECRETS; ++i) {
                s_secret& s = Slots()[i];
                if (s.kind == KIND_NONE || fresh[i]) continue;
                if (!Still_True(s) || (!Computer_(s.holder) && !orders::Human_Acts(s.holder)) || !Alive_(s.owner) || !Alive_(s.victim)) {
                    s = s_secret{};
                    continue;
                }
                if (!Computer_(s.holder)) continue;  // a human's secret waits for its orders (orders.cpp Run_Secrets)
                if (s.demanded != 0) continue;  // the owner pays with its council vote: kept for the vote
                const uint8_t use = Wanted_Use(s, kompromat[s.holder]);
                if (use != orders::SECRET_SELL && use != orders::SECRET_SELL_THIRD && prudence::Spares(s.holder, s.owner)) continue;
                switch (use) {
                    case orders::SECRET_SELL:
                        if (!Sell(i)) Make_Public(i);
                        break;
                    case orders::SECRET_BLACKMAIL_TRIBUTE:
                        Blackmail_For(i, DEMAND_TRIBUTE);
                        break;
                    case orders::SECRET_BLACKMAIL_TECH:
                        Blackmail_For(i, DEMAND_TECH);
                        break;
                    case orders::SECRET_BLACKMAIL_VOTE:
                        Blackmail_For(i, DEMAND_VOTE);
                        break;
                    case orders::SECRET_SELL_THIRD: {
                        int32_t copy = -1;
                        if (Sell_To_Third(i, &copy)) {
                            fresh[copy] = true;
                        } else {
                            Make_Public(i);
                        }
                        break;
                    }
                    default:
                        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "secrets: stardate %d, player %d aims its kompromat at council nominee %d",
                            (int)MOX::stardate, (int)s.holder, (int)s.owner);
                        Make_Public(i);
                        break;
                }
            }
        }

        void Smear_All_() {
            for (int16_t a = 0; a < Players_(); ++a) {
                if (!Computer_(a)) continue;
                // The kompromat rule: before a council session the campaign goes against the nominee `a` opposes.
                const int16_t nominee = Kompromat_Target(a);
                if (nominee >= 0 && nominee != a && Alive_(nominee) && !prudence::Spares(a, nominee) && Spies_(a, nominee) != 0 && espionage::Points(a, nominee) >= smear_cost) {
                    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "secrets: stardate %d, player %d aims its kompromat at council nominee %d",
                        (int)MOX::stardate, (int)a, (int)nominee);
                    Smear(a, nominee);
                    continue;
                }
                for (int16_t t = 0; t < Players_(); ++t) {
                    if (!Smear_Foe(a, t)) continue;
                    Smear(a, t);
                    break;  // one campaign a period
                }
            }
        }
    } // namespace

    bool Smear_Foe(int16_t player, int16_t target) {
        if (player == target || !Alive_(player) || !Alive_(target) || Spies_(player, target) == 0 || espionage::Points(player, target) < smear_cost) return false;
        if (prudence::Spares(player, target)) return false;
        return MOX::player[player].treaty[target] >= TREATY_FIRST_WAR || rivalry::Rival_Of(player) == target || opinion::Relations(player, target) <= -30;
    }

    uint8_t Wanted_Use(const s_secret& s, int16_t nominee) {
        // The kompromat rule: a secret of the nominee the holder opposes is made public before the session.
        if (nominee >= 0 && nominee == s.owner) return orders::SECRET_PUBLIC;
        switch (MOX::player[s.holder].personality) {
            case PLAYER_PERSONALITY_HONORABLE:
            case PLAYER_PERSONALITY_PACIFIST: return orders::SECRET_SELL;
            case PLAYER_PERSONALITY_RUTHLESS: return orders::SECRET_BLACKMAIL_TRIBUTE;
            case PLAYER_PERSONALITY_AGGRESSIVE: return orders::SECRET_BLACKMAIL_TECH;
            case PLAYER_PERSONALITY_XENOPHOBIC: return orders::SECRET_BLACKMAIL_VOTE;
            default: return orders::SECRET_SELL_THIRD;  // erratic, dishonored: to whoever pays
        }
    }

    int16_t Kompromat_Target(int16_t holder, int32_t lookahead) {
        return Computer_(holder) ? Opposed_Nominee(holder, lookahead) : int16_t(-1);
    }

    int16_t Opposed_Nominee(int16_t holder, int32_t lookahead) {
        if (!council_kompromat || !Alive_(holder) || !council::Session_Due_Within(KOMPROMAT_TURNS + lookahead)) return -1;
        uint8_t nominees[2];
        if (!council::Predict_Nominees(nominees)) return -1;
        for (int i = 0; i < 2; ++i) {
            if (nominees[i] == holder) return nominees[1 - i];
        }
        const bool against0 = council::Vote_Score(nominees[0], holder, nominees[1]) < KOMPROMAT_EVEN_SCORE;
        const bool against1 = council::Vote_Score(nominees[1], holder, nominees[0]) < KOMPROMAT_EVEN_SCORE;
        if (against0 && against1) {
            return council::Get_Num_Votes(nominees[1]) > council::Get_Num_Votes(nominees[0]) ? nominees[1] : nominees[0];
        }
        if (against0) return nominees[0];
        return against1 ? nominees[1] : -1;
    }

    bool Scandal_If_Exposed(int16_t attacker, int16_t target) {
        if (!kompromat_scandal) return false;
        if (Computer_(attacker)) return Kompromat_Target(attacker) == target;
        uint8_t nominees[2];
        return council_kompromat && council::Session_Due_Within(KOMPROMAT_TURNS) && council::Predict_Nominees(nominees) &&
            (nominees[0] == target || nominees[1] == target);
    }

    bool Still_True(const s_secret& s) {
        if (s.kind == KIND_NONE || MOX::stardate - s.learned >= SECRET_TURNS) return false;
        if (s.kind == KIND_PLAN) return Plans_(s.owner, s.victim);
        if (s.kind == KIND_BRIBE) return s.value >= 0 && s.value < MAX_LEADERS && spy_ops::Bribed_By(s.value) == s.owner;
        if (s.kind == KIND_TREATY) {
            const int32_t clause = covenants::Find_Clause(s.owner, s.value, s.victim);
            return clause >= 0 && covenants::State()->clauses[clause].revealed == 0;
        }
        if (s.kind == KIND_BIOWEAPON) {
            const s_bio& deed = Bio()[s.owner];
            return deed.turn != 0 && deed.victim == s.victim;
        }
        return false;
    }

    void On_Bio_Weapon(int16_t owner, int16_t star) {
        if (!enabled || !Alive_(owner)) return;
        for (int16_t c = 0; c < MOX::NUM_COLONIES && c < MAX_COLONIES; ++c) {
            const s_colony& colony = MOX::colony[c];
            if (colony.owner == owner || !Alive_(colony.owner) || colony.planet < 0 || colony.planet >= MAX_PLANETS) continue;
            if (MOX::planet[colony.planet].star_index != star) continue;
            Bio()[owner].turn = MOX::stardate;
            Bio()[owner].victim = static_cast<int8_t>(colony.owner);
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "secrets: stardate %d, player %d used biological weapons against player %d",
                (int)MOX::stardate, (int)owner, (int)colony.owner);
            return;
        }
    }

    bool Sell(int32_t index) {
        if (!enabled || index < 0 || index >= MAX_SECRETS) return false;
        s_secret& s = Slots()[index];
        if (s.kind == KIND_NONE || !Computer_(s.victim) || MOX::player[s.victim].bc < SALE_PRICE) return false;
        MOX::player[s.victim].bc -= SALE_PRICE;
        MOX::player[s.holder].bc += SALE_PRICE;
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "secrets: stardate %d, player %d sells player %d a secret of player %d: %s",
            (int)MOX::stardate, (int)s.holder, (int)s.victim, (int)s.owner, Kind_Name_(s.kind));
        chronicle::Add(s.holder, chronicle::GROUP_YOU, "chronicle.secrets.you_sold", {{"name", chronicle::Empire(s.victim)}, {"amount", chronicle::Num(SALE_PRICE)}});
        chronicle::Add(s.owner, chronicle::GROUP_YOU, "chronicle.secrets.secret_sold");
        Tell_Victim_(s);
        s = s_secret{};
        return true;
    }

    bool Blackmail(int32_t index) {
        return Blackmail_For(index, DEMAND_TRIBUTE);
    }

    bool Blackmail_For(int32_t index, e_demand demand) {
        if (!enabled || index < 0 || index >= MAX_SECRETS) return false;
        s_secret& s = Slots()[index];
        if (s.kind == KIND_NONE) return false;
        s_player& owner = MOX::player[s.owner];
        // A human owner with events human_choices on answers in the choice window (nothing is drawn or applied now).
        if (choices::Ask_Human(s.owner) && owner.bc >= BLACKMAIL_MIN_BC && Ask_Owner_(index, demand)) return false;
        const bool refuses = owner.objectives == PLAYER_OBJECTIVE_HUMAN || owner.bc < BLACKMAIL_MIN_BC ||
            opinion::Relations(s.owner, s.holder) <= BLACKMAIL_REFUSE_RELATIONS;
        if (refuses) {
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "secrets: stardate %d, player %d refuses to pay player %d for its silence",
                (int)MOX::stardate, (int)s.owner, (int)s.holder);
            chronicle::Add(s.owner, chronicle::GROUP_YOU, "chronicle.secrets.blackmail_refused", {{"name", chronicle::Empire(s.holder)}});
            chronicle::Add(s.holder, chronicle::GROUP_YOU, "chronicle.secrets.you_blackmail_refused", {{"name", chronicle::Empire(s.owner)}});
            Make_Public(index);
            return false;
        }
        return Pay_For_Silence_(index, demand);
    }

    bool Choice_Text(const choices::s_choice& c, choices::s_text* t) {
        const s_secret* s = Choice_Secret_(c);
        if (s == nullptr) return false;
        const s_player& owner = MOX::player[s->owner];
        const auto Short = [](int16_t p) { return std::string(MOX::player[p].race_name, strnlen(MOX::player[p].race_name, 14)); };
        const auto N = [](int32_t v) { return std::to_string(v); };
        const std::string holder = Short(s->holder);
        const std::string victim = Short(s->victim);
        const char* about_key = s->kind == KIND_PLAN ? "plan" : s->kind == KIND_BRIBE ? "bribe" : s->kind == KIND_TREATY ? "treaty" : "bio";
        char about[160];
        texts::Format(about, sizeof(about), (std::string("choices.secrets.about.") + about_key).c_str(), {{"victim", victim}});
        const bool can_pay = owner.bc >= BLACKMAIL_MIN_BC;
        const bool tech = c.kind == DEMAND_TECH && Gift_App_(s->owner, s->holder) >= 0;
        const int32_t price = owner.bc * BLACKMAIL_PERCENT / 100;
        *t = choices::s_text{};
        texts::Format(t->title, sizeof(t->title), "choices.secrets.blackmail.title", {});
        texts::Format(t->body, sizeof(t->body), tech ? "choices.secrets.blackmail.body_tech" : "choices.secrets.blackmail.body_tribute",
            {{"holder", holder}, {"victim", victim}, {"about", about}, {"price", N(price)}});
        const char* pay = !can_pay ? "option1_poor" : tech ? "option1_tech" : "option1";
        texts::Format(t->option[0], sizeof(t->option[0]), (std::string("choices.secrets.blackmail.") + pay).c_str(),
            {{"holder", holder}, {"price", N(price)}});
        texts::Format(t->option[1], sizeof(t->option[1]), "choices.secrets.blackmail.option2",
            {{"loss", N(s->kind == KIND_BIOWEAPON ? reputation::ATROCITY_OPINION : RUMOUR_OPINION)}});
        t->count = 2;
        return true;
    }

    void Choice_Apply(const choices::s_choice& c, int32_t option) {
        if (Choice_Secret_(c) == nullptr) return;
        const int32_t index = c.target;
        if (option == 0 && MOX::player[c.player].bc >= BLACKMAIL_MIN_BC) {
            Pay_For_Silence_(index, static_cast<e_demand>(c.kind));
            return;
        }
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "secrets: stardate %d, player %d refuses to pay player %d for its silence",
            (int)MOX::stardate, (int)c.player, (int)c.other);
        chronicle::Add(c.player, chronicle::GROUP_YOU, "chronicle.secrets.blackmail_refused", {{"name", chronicle::Empire(c.other)}});
        chronicle::Add(c.other, chronicle::GROUP_YOU, "chronicle.secrets.you_blackmail_refused", {{"name", chronicle::Empire(c.player)}});
        Make_Public(index);
    }

    void Make_Public(int32_t index) {
        if (!enabled || index < 0 || index >= MAX_SECRETS) return;
        s_secret& s = Slots()[index];
        if (s.kind == KIND_NONE) return;
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "secrets: stardate %d, player %d makes public a secret of player %d: %s against player %d",
            (int)MOX::stardate, (int)s.holder, (int)s.owner, Kind_Name_(s.kind), (int)s.victim);
        chronicle::Add(s.holder, chronicle::GROUP_YOU, "chronicle.secrets.you_public", {{"name", chronicle::Empire(s.owner)}, {"other", chronicle::Empire(s.victim)}});
        chronicle::Add(s.owner, chronicle::GROUP_YOU, "chronicle.secrets.secret_public", {{"name", chronicle::Empire(s.holder)}, {"other", chronicle::Empire(s.victim)}});
        Tell_Victim_(s);
        opinion::Add(s.owner, s.holder, opinion::REASON_EXPOSED_US, EXPOSED_OPINION);
        for (int16_t o = 0; o < Players_(); ++o) {
            if (o == s.owner || o == s.holder || o == s.victim || !Computer_(o) || MOX::player[o].contact[s.owner] == 0) continue;
            // Made public, the use of biological weapons is an atrocity in everyone's eyes.
            if (s.kind == KIND_BIOWEAPON) {
                opinion::Add(o, s.owner, opinion::REASON_ATROCITY, reputation::ATROCITY_OPINION);
            } else {
                opinion::Add(o, s.owner, opinion::REASON_BAD_RUMOURS, RUMOUR_OPINION);
            }
        }
        s = s_secret{};
    }

    bool Sell_To_Third(int32_t index, int32_t* new_index) {
        if (!enabled || index < 0 || index >= MAX_SECRETS) return false;
        s_secret& s = Slots()[index];
        if (s.kind == KIND_NONE) return false;
        // The buyer: a computer empire that thinks ill of the owner (the most), is in contact with the
        // seller, and can pay in BC or, being poor, in a favour.
        const int16_t buyer = Buyer_For_(s);
        if (buyer < 0) return false;
        const s_secret sold = s;
        if (!Learn(buyer, static_cast<e_kind>(sold.kind), sold.owner, sold.victim, sold.value)) return false;
        for (int32_t k = 0; k < MAX_SECRETS; ++k) {  // the buyer's copy is as old as the original
            s_secret& copy = Slots()[k];
            if (copy.kind == sold.kind && copy.holder == buyer && copy.owner == sold.owner && copy.victim == sold.victim && copy.value == sold.value) {
                copy.learned = sold.learned;
                if (new_index != nullptr) *new_index = k;
            }
        }
        if (MOX::player[buyer].bc >= SALE_PRICE) {
            MOX::player[buyer].bc -= SALE_PRICE;
            MOX::player[sold.holder].bc += SALE_PRICE;
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "secrets: stardate %d, player %d sells player %d a secret of player %d for %d BC: %s",
                (int)MOX::stardate, (int)sold.holder, (int)buyer, (int)sold.owner, (int)SALE_PRICE, Kind_Name_(sold.kind));
            chronicle::Add(sold.holder, chronicle::GROUP_YOU, "chronicle.secrets.you_sold_third", {{"name", chronicle::Empire(buyer)}, {"other", chronicle::Empire(sold.owner)}, {"amount", chronicle::Num(SALE_PRICE)}});
        } else {
            intrigue::Owe(buyer, sold.holder);
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "secrets: stardate %d, player %d sells player %d a secret of player %d for a favour: %s",
                (int)MOX::stardate, (int)sold.holder, (int)buyer, (int)sold.owner, Kind_Name_(sold.kind));
            chronicle::Add(sold.holder, chronicle::GROUP_YOU, "chronicle.secrets.you_sold_favour", {{"name", chronicle::Empire(buyer)}, {"other", chronicle::Empire(sold.owner)}});
        }
        opinion::Add(buyer, sold.owner, opinion::REASON_BAD_RUMOURS, RUMOUR_OPINION);
        counterspy::On_Secret_Leaked(sold.owner);  // the owner suspects a mole, sets a canary trap (off by default)
        chronicle::Add(sold.owner, chronicle::GROUP_YOU, "chronicle.secrets.secret_sold");
        Slots()[index] = s_secret{};
        return true;
    }

    int16_t Third_Buyer(int32_t index) {
        if (!enabled || index < 0 || index >= MAX_SECRETS || Slots()[index].kind == KIND_NONE) return -1;
        return Buyer_For_(Slots()[index]);
    }

    bool Smear(int16_t attacker, int16_t target) {
        return Smear_With_Dice(attacker, target, nullptr);
    }

    bool Smear_With_Dice(int16_t attacker, int16_t target, const int32_t* dice_values) {
        if (!smear || !espionage::network || !Alive_(attacker) || !Alive_(target) || attacker == target) return false;
        const int32_t spies = Spies_(attacker, target);
        if (spies == 0 || !espionage::Spend_Points(attacker, target, smear_cost)) return false;
        int16_t offense = 0;
        int16_t defense = 0;
        spy::Compute_Spy_Bonuses(&MOX::player[attacker], &offense, &defense);
        const dice::s_modifier modifiers[3] = {{"spies", std::min<int32_t>(5, spies / 2)}, {"spy skill", offense / 10},
            {"resident", spy_ranks::Resident_Bonus(attacker, target)}};
        const int32_t difficulty = spy_ops::Difficulty(attacker, spy_ops::OP_FALSE_FLAG, target);
        const dice::s_check check = dice_values != nullptr
            ? dice::Resolve_Check(static_cast<dice::e_roll_kind>(dice::roll_kind), dice_values, modifiers, 3, difficulty)
            : dice::Roll_Check(modifiers, 3, difficulty);
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "secrets: stardate %d, player %d smears player %d: %s",
            (int)MOX::stardate, (int)attacker, (int)target, dice::Describe_Check("smears", check, modifiers, 3).c_str());
        if (check.outcome >= dice::OUTCOME_SUCCESS) {
            for (int16_t o = 0; o < Players_(); ++o) {
                if (o == attacker || o == target || !Computer_(o) || MOX::player[o].contact[target] == 0) continue;
                opinion::Add(o, target, opinion::REASON_BAD_RUMOURS, RUMOUR_OPINION);
            }
            chronicle::Add(target, chronicle::GROUP_YOU, "chronicle.secrets.smear_believed");
            chronicle::Add(attacker, chronicle::GROUP_YOU, "chronicle.secrets.you_smear_ok", {{"name", chronicle::Empire(target)}});
            return true;
        }
        if (check.outcome == dice::OUTCOME_EXPOSED || check.outcome == dice::OUTCOME_CATASTROPHE) {
            BILL::Set_Their_Spy_Number(attacker, target, static_cast<uint8_t>(spies - 1));
            opinion::Add(target, attacker, opinion::REASON_SMEARED_US, SMEARED_OPINION);
            chronicle::Add(target, chronicle::GROUP_YOU, "chronicle.secrets.smear_exposed", {{"name", chronicle::Empire(attacker)}});
            chronicle::Add(attacker, chronicle::GROUP_YOU, "chronicle.secrets.you_smear_exposed", {{"name", chronicle::Empire(target)}});
            espionage::On_Spy_Caught(target, attacker);
            // «Уотергейт» (iteration 9): an exposed kompromat against a council nominee is a public scandal -
            // every other computer that knows the smearer thinks worse of it (SCANDAL_OPINION, secrets.h).
            if (Scandal_If_Exposed(attacker, target)) {
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "secrets: stardate %d, player %d's kompromat against council nominee %d is a public scandal",
                    (int)MOX::stardate, (int)attacker, (int)target);
                for (int16_t o = 0; o < Players_(); ++o) {
                    if (o == attacker || o == target || !Computer_(o) || MOX::player[o].contact[attacker] == 0) continue;
                    opinion::Add(o, attacker, opinion::REASON_BAD_RUMOURS, SCANDAL_OPINION);
                }
                chronicle::Add(attacker, chronicle::GROUP_YOU, "chronicle.secrets.you_scandal");
                // Iteration 10, the author's decision of 27.11.2026 (iterations.md, «скандал рвёт пакты»): "все
                // компьютеры, у которых с ним пакт о ненападении (и жертва тоже), расторгают пакт: договор
                // возвращается в «нет договора», без объявления войны; расторгнувший не получает ни пятна «нарушил
                // слово», ни штрафов разрыва договора". So not diplomac::Break_Treaties (the 1.40 break punishes the
                // breaker): the pact is set to none both ways, as the engine ends a treaty in its special events.
                if (scandal_breaks_pacts) {
                    for (int16_t o = 0; o < Players_(); ++o) {
                        if (o == attacker || !Computer_(o) || MOX::player[o].contact[attacker] == 0) continue;
                        if (MOX::player[o].treaty[attacker] != TREATY_PACT_) continue;
                        MOX::player[o].treaty[attacker] = 0;
                        MOX::player[attacker].treaty[o] = 0;
                        chronicle::Add(attacker, chronicle::GROUP_YOU, "chronicle.secrets.you_scandal_pact", {{"name", chronicle::Empire(o)}});
                        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "secrets: stardate %d, player %d cancels its non-aggression pact with player %d over the scandal",
                            (int)MOX::stardate, (int)o, (int)attacker);
                    }
                }
            }
        }
        return false;
    }

    void Turn() {
        if (enabled) {
            Learn_All_();
            if (MOX::stardate % PERIOD == 9) {
                Use_All_();
                orders::Run_Secrets();  // a human's ordered uses of its secrets (events human_actions), after the computers'
            }
        }
        if (smear && MOX::stardate % PERIOD == 1) Smear_All_();
        if (smear) orders::Run_Smears();  // a human's ordered campaigns (events human_actions), after the computers'
    }

} // namespace secrets
