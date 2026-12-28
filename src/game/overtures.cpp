#include "pch.h"

#include "game/overtures.h"

#include "game/choices.h"
#include "game/chronicle.h"
#include "game/colcalc.h"
#include "game/diplomac.h"
#include "game/diplomacy_memory.h"
#include "game/intrigue.h"
#include "game/opinion.h"
#include "game/race_habit.h"
#include "game/random.h"
#include "game/ships.h"
#include "game/techdata.h"
#include "game/texts.h"

#include <algorithm>
#include <climits>

// The behaviour of the four overtures (events-catalog.md 3.5 and 3.12); the records and the save section are
// in overtures_state.cpp. game_random is drawn only with events overtures on: the chance of a new event, the
// pick of a leaked application, the chance of peace each turn, and Declare_War when an ally goes to war.
namespace overtures {

    namespace {
        constexpr int8_t TREATY_ALLIANCE = 2;
        constexpr int8_t TREATY_FIRST_WAR = 4;

        int16_t Players_() {
            return static_cast<int16_t>(std::min<int32_t>(MOX::NUM_PLAYERS, MAX_PLAYERS));
        }

        bool Alive_(int16_t player) {
            return player >= 0 && player < Players_() && MOX::player[player].eliminated == 0;
        }

        bool Computer_(int16_t player) {
            return Alive_(player) && MOX::player[player].objectives != PLAYER_OBJECTIVE_HUMAN;
        }

        bool At_War_(int16_t a, int16_t b) {
            return MOX::player[a].treaty[b] >= TREATY_FIRST_WAR;
        }

        bool Contact_(int16_t a, int16_t b) {
            return MOX::player[a].contact[b] != 0 || MOX::player[b].contact[a] != 0;
        }

        int32_t Pick_(int32_t n) {
            return n <= 1 ? 0 : static_cast<int32_t>(game_random::Random(n)) - 1;
        }

        void Log_(int16_t player, const char* what) {
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "overtures: stardate %d, player %d: %s", (int)MOX::stardate, (int)player, what);
        }

        void Remove_Record_(int32_t index) {
            s_state* s = State();
            for (int32_t i = index; i + 1 < s->count; ++i) s->record[i] = s->record[i + 1];
            s->record[--s->count] = s_record{};
        }

        void Add_Bc_(int16_t player, int32_t delta) {
            s_player& me = MOX::player[player];
            me.bc = static_cast<int32_t>(std::clamp<int64_t>(static_cast<int64_t>(me.bc) + delta, 0, INT32_MAX / 2));
        }

        bool Known_(const s_player& p, int32_t app) {
            return p.tech_applications[app] == TECH_RESEARCH_STATUS_RESEARCHED;
        }

        int64_t App_Cost_(int32_t app) {
            const int16_t field = TECHDATA::technology_applications[app].tech_field_id;
            return field >= 0 && field < TECH_FIELD_COUNT ? static_cast<int64_t>(TECHDATA::technology_fields[field].cost) : INT64_MAX;
        }

        // A ship in service: SHIPS::Kill_Ship leaves the owner and sets status 5 (retired); 4 (a refit) and 6 (a new
        // ship being built) stand in a colony's production queue, which refers to the slot - scrapping one let the
        // slot be reused and the colony later finished someone else's ship at star -1 (heap corruption, 27.11.2026).
        bool Live_Ship_(int16_t ship, int16_t player) {
            const int8_t status = MOX::ship[ship].status;
            return MOX::ship[ship].owner == player && status != 5 && status != 4 && status != 6;
        }

        int32_t Ship_Count_(int16_t player) {
            int32_t n = 0;
            for (int16_t s = 0; s < MOX::NUM_SHIPS && s < MAX_SHIPS; ++s) {
                if (Live_Ship_(s, player)) ++n;
            }
            return n;
        }

        // Scraps up to `count` of the cheapest ships of `player` (the lowest index among equals); returns how many.
        int32_t Scrap_Cheapest_(int16_t player, int32_t count) {
            int32_t done = 0;
            for (; done < count; ++done) {
                int16_t best = -1;
                for (int16_t s = 0; s < MOX::NUM_SHIPS && s < MAX_SHIPS; ++s) {
                    if (!Live_Ship_(s, player)) continue;
                    if (best < 0 || MOX::ship[s].d.cost < MOX::ship[best].d.cost) best = s;
                }
                if (best < 0) break;
                SHIPS::Kill_Ship(best);
            }
            return done;
        }

        // Unknown applications `player` may get, the cheapest (by field cost) first; returns how many.
        int32_t Unknown_Apps_(int16_t player, int16_t* out, int32_t capacity) {
            s_player* me = &MOX::player[player];
            int32_t n = 0;
            for (int32_t app = TECH_APP_NO_TECH + 1; app < TECH_APP_COUNT && n < capacity; ++app) {
                if (!Known_(*me, app) && COLCALC::Player_May_Get_Tech_App(me, app)) out[n++] = static_cast<int16_t>(app);
            }
            std::stable_sort(out, out + n, [](int16_t a, int16_t b) { return App_Cost_(a) < App_Cost_(b) || (App_Cost_(a) == App_Cost_(b) && a < b); });
            return n;
        }

        void Give_App_(int16_t player, int32_t app) {
            COLCALC::Player_Gets_Tech_App(&MOX::player[player], static_cast<int16_t>(app));
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "overtures: stardate %d, player %d: gets application %d", (int)MOX::stardate, (int)player, app);
        }

        // The outstretched hand can come: more than HAND_SHIPS ships, an empire in contact and an application to learn
        // (`apps`, the cheapest first); returns the number of applications, 0 when it cannot.
        int32_t Hand_Apps_(int16_t player, int16_t* apps) {
            if (Ship_Count_(player) <= HAND_SHIPS) return 0;
            bool contact = false;
            for (int16_t o = 0; o < Players_(); ++o) contact = contact || (o != player && Alive_(o) && Contact_(player, o));
            if (!contact) return 0;
            return Unknown_Apps_(player, apps, TECH_APP_COUNT);
        }

        choices::s_choice Choice_(e_kind kind, int16_t player, int16_t other) {
            choices::s_choice c;
            c.module = choices::MODULE_OVERTURES;
            c.kind = kind;
            c.player = static_cast<int8_t>(player);
            c.other = other;
            c.asked = MOX::stardate;
            return c;
        }

        // `ask`: a human with the setting on; the event is queued and nothing is applied (`option` is the first
        // option, used when the queue is full).
        bool Start_Hand_(int16_t player, int32_t option, bool ask) {
            int16_t apps[TECH_APP_COUNT];
            const int32_t n = Hand_Apps_(player, apps);
            if (n == 0) return false;
            if (ask && choices::Add(Choice_(KIND_HAND, player, -1))) return true;
            switch (option) {
                case HAND_ACCEPT: {
                    Scrap_Cheapest_(player, HAND_SHIPS);
                    const int32_t count = std::min(n, HAND_APPS);
                    for (int32_t i = 0; i < count; ++i) Give_App_(player, apps[i]);
                    Log_(player, "accepts the outstretched hand: the fleet is cut, the scientists share their work");
                    chronicle::Add(player, chronicle::GROUP_YOU, "chronicle.overtures.hand_accepted", {{"amount", chronicle::Num(count)}});
                    break;
                }
                case HAND_BARGAIN:
                    Scrap_Cheapest_(player, 1);
                    Give_App_(player, apps[0]);
                    Add_Bc_(player, HAND_BARGAIN_BC);
                    Log_(player, "bargains with the scientists: one ship for one discovery and some money");
                    chronicle::Add(player, chronicle::GROUP_YOU, "chronicle.overtures.hand_bargained", {{"amount", chronicle::Num(HAND_BARGAIN_BC)}});
                    break;
                default:
                    Add_Bc_(player, HAND_LOOT);
                    for (int16_t o = 0; o < Players_(); ++o) {
                        if (o != player && Alive_(o) && Contact_(player, o)) opinion::Add(o, player, opinion::REASON_BAD_RUMOURS, HAND_SEIZE_OPINION);
                    }
                    Log_(player, "seizes the delegation of scientists");
                    chronicle::Add(player, chronicle::GROUP_YOU, "chronicle.overtures.hand_seized", {{"amount", chronicle::Num(HAND_LOOT)}});
                    break;
            }
            return true;
        }

        // Applications known here and missing at an empire in contact.
        int32_t Leak_Apps_(int16_t player, int16_t* apps) {
            const s_player& me = MOX::player[player];
            int32_t n = 0;
            for (int32_t app = TECH_APP_NO_TECH + 1; app < TECH_APP_COUNT; ++app) {
                if (!Known_(me, app)) continue;
                for (int16_t o = 0; o < Players_(); ++o) {
                    if (o != player && Alive_(o) && Contact_(player, o) && !Known_(MOX::player[o], app) &&
                        COLCALC::Player_May_Get_Tech_App(&MOX::player[o], app)) {
                        apps[n++] = static_cast<int16_t>(app);
                        break;
                    }
                }
            }
            return n;
        }

        // The empires in contact that lack `app`.
        int32_t Leak_Takers_(int16_t player, int32_t app, int16_t* takers) {
            int32_t t = 0;
            for (int16_t o = 0; o < Players_(); ++o) {
                if (o != player && Alive_(o) && Contact_(player, o) && !Known_(MOX::player[o], app) &&
                    COLCALC::Player_May_Get_Tech_App(&MOX::player[o], app)) {
                    takers[t++] = o;
                }
            }
            return t;
        }

        // The richest taker that can pay LEAK_PRICE, -1 when none.
        int16_t Leak_Buyer_(const int16_t* takers, int32_t t) {
            int16_t buyer = -1;
            for (int32_t i = 0; i < t; ++i) {
                if (MOX::player[takers[i]].bc >= LEAK_PRICE && (buyer < 0 || MOX::player[takers[i]].bc > MOX::player[buyer].bc)) buyer = takers[i];
            }
            return buyer;
        }

        void Apply_Leak_(int16_t player, int16_t app, int32_t option);

        bool Start_Leak_(int16_t player, int32_t option, bool ask) {
            int16_t apps[TECH_APP_COUNT];
            const int32_t n = Leak_Apps_(player, apps);
            if (n == 0) return false;
            const int16_t app = apps[Pick_(n)];
            if (ask && choices::Add(Choice_(KIND_LEAK, player, app))) return true;
            Apply_Leak_(player, app, option);
            return true;
        }

        void Apply_Leak_(int16_t player, int16_t app, int32_t option) {
            int16_t takers[MAX_PLAYERS];
            const int32_t t = Leak_Takers_(player, app, takers);
            switch (option) {
                case LEAK_SHARE:
                    for (int32_t i = 0; i < t && i < LEAK_MAX_SHARE; ++i) {
                        Give_App_(takers[i], app);
                        opinion::Add(takers[i], player, opinion::REASON_DID_US_A_SERVICE, LEAK_SHARE_OPINION);
                        chronicle::Add(takers[i], chronicle::GROUP_YOU, "chronicle.overtures.leak_gift", {{"name", chronicle::Empire(player)}});
                    }
                    Log_(player, "shares a discovery that was about to leak");
                    chronicle::Add(player, chronicle::GROUP_YOU, "chronicle.overtures.leak_shared", {{"amount", chronicle::Num(std::min<int32_t>(t, LEAK_MAX_SHARE))}});
                    break;
                case LEAK_SELL: {
                    const int16_t buyer = Leak_Buyer_(takers, t);
                    if (buyer < 0) {
                        Log_(player, "finds no buyer for a discovery that was about to leak");
                        chronicle::Add(player, chronicle::GROUP_YOU, "chronicle.overtures.leak_no_buyer");
                        break;
                    }
                    Add_Bc_(buyer, -LEAK_PRICE);
                    Add_Bc_(player, LEAK_PRICE);
                    Give_App_(buyer, app);
                    Log_(player, "sells a discovery that was about to leak");
                    chronicle::Add(player, chronicle::GROUP_YOU, "chronicle.overtures.leak_sold",
                        {{"name", chronicle::Empire(buyer)}, {"amount", chronicle::Num(LEAK_PRICE)}});
                    chronicle::Add(buyer, chronicle::GROUP_YOU, "chronicle.overtures.leak_bought",
                        {{"name", chronicle::Empire(player)}, {"amount", chronicle::Num(LEAK_PRICE)}});
                    break;
                }
                default:
                    Add_Bc_(player, -std::min(LEAK_SUPPRESS_COST, MOX::player[player].bc));
                    Log_(player, "suppresses a discovery that was about to leak");
                    chronicle::Add(player, chronicle::GROUP_YOU, "chronicle.overtures.leak_suppressed");
                    break;
            }
        }

        bool Pair_Busy_(int16_t a, int16_t b) {
            const s_state* s = State();
            for (int32_t i = 0; i < s->count; ++i) {
                const s_record& r = s->record[i];
                if (r.kind == KIND_MEDIATOR && ((r.target == a && r.other == b) || (r.target == b && r.other == a))) return true;
            }
            return false;
        }

        bool Record_(const s_record& record) {
            s_state* s = State();
            if (s->count >= MAX_RECORDS) return false;
            s->record[s->count++] = record;
            return true;
        }

        // The mediator can speak with both sides and neither thinks ill of it.
        bool May_Mediate_(int16_t mediator, int16_t a, int16_t b) {
            return Contact_(mediator, a) && Contact_(mediator, b) && !At_War_(mediator, a) && !At_War_(mediator, b) &&
                opinion::Relations(mediator, a) >= 0 && opinion::Relations(mediator, b) >= 0;
        }

        bool Offer_Mediation_(int16_t mediator, int16_t player, int16_t enemy) {
            s_record r;
            r.kind = KIND_MEDIATOR;
            r.player = static_cast<int8_t>(mediator);
            r.target = player;
            r.other = enemy;
            r.started = MOX::stardate;
            r.ends = MOX::stardate + PEACE_TURNS;
            if (!Record_(r)) return false;
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "overtures: stardate %d, player %d offers to mediate between players %d and %d",
                (int)MOX::stardate, (int)mediator, (int)player, (int)enemy);
            chronicle::Add(player, chronicle::GROUP_YOU, "chronicle.overtures.mediator_offers",
                {{"name", chronicle::Empire(mediator)}, {"other", chronicle::Empire(enemy)}});
            chronicle::Add(enemy, chronicle::GROUP_YOU, "chronicle.overtures.mediator_offers",
                {{"name", chronicle::Empire(mediator)}, {"other", chronicle::Empire(player)}});
            return true;
        }

        // The habit of the Trilarian (race_habit.h): of the wars it can mediate in, the one whose two sides like it best.
        void Mediate_By_Habit_(int16_t mediator) {
            int16_t side[2] = {-1, -1};
            int32_t liked = -1;
            for (int16_t a = 0; a < Players_(); ++a) {
                for (int16_t b = a + 1; b < Players_(); ++b) {
                    if (a == mediator || b == mediator || !Computer_(a) || !Computer_(b) || !At_War_(a, b)) continue;
                    if (Pair_Busy_(a, b) || !May_Mediate_(mediator, a, b)) continue;
                    const int32_t both = opinion::Relations(mediator, a) + opinion::Relations(mediator, b);
                    if (both <= liked) continue;
                    liked = both;
                    side[0] = a;
                    side[1] = b;
                }
            }
            if (liked >= 0) Offer_Mediation_(mediator, side[0], side[1]);
        }

        bool Start_Mediator_(int16_t player) {
            if (!Computer_(player)) return false;
            for (int16_t enemy = 0; enemy < Players_(); ++enemy) {
                if (enemy == player || !Computer_(enemy) || !At_War_(player, enemy) || Pair_Busy_(player, enemy)) continue;
                int16_t mediator = -1;
                for (int16_t m = 0; m < Players_(); ++m) {
                    if (m == player || m == enemy || !Computer_(m) || !May_Mediate_(m, player, enemy)) continue;
                    if (mediator < 0 || MOX::player[m].total_ship_strength[player] > MOX::player[mediator].total_ship_strength[player]) mediator = m;
                }
                if (mediator < 0) continue;
                return Offer_Mediation_(mediator, player, enemy);
            }
            return false;
        }

        bool Start_Offensive_(int16_t payer, int32_t option) {
            if (!Computer_(payer)) return false;
            const int32_t payment = std::max(PAYMENT_MIN, MOX::player[payer].bc / 100 * PAYMENT_PERCENT[option]);
            if (MOX::player[payer].bc < payment) return false;
            for (int16_t enemy = 0; enemy < Players_(); ++enemy) {
                if (enemy == payer || !Alive_(enemy) || !At_War_(payer, enemy)) continue;
                int16_t ally = -1;
                int32_t best = INT_MIN;
                for (int16_t a = 0; a < Players_(); ++a) {
                    if (a == payer || a == enemy || !Computer_(a)) continue;
                    if (!Contact_(a, payer) || !Contact_(a, enemy) || At_War_(a, payer)) continue;
                    if (MOX::player[a].treaty[enemy] == TREATY_ALLIANCE || diplomemory::Too_Weary_For_New_War(a)) continue;
                    const int32_t liking = opinion::Relations(a, payer);
                    if (liking < 0) continue;
                    const int32_t score = liking - opinion::Relations(a, enemy);
                    if (score > best) {
                        best = score;
                        ally = a;
                    }
                }
                if (ally < 0) continue;
                Add_Bc_(payer, -payment);
                Add_Bc_(ally, payment);
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "overtures: stardate %d, player %d pays %d BC to player %d for an offensive against player %d",
                    (int)MOX::stardate, (int)payer, (int)payment, (int)ally, (int)enemy);
                chronicle::Add(enemy, chronicle::GROUP_YOU, "chronicle.overtures.offensive_against_you",
                    {{"name", chronicle::Empire(ally)}, {"other", chronicle::Empire(payer)}});
                if (!At_War_(ally, enemy)) {
                    const race_habit::s_cause cause(-1, true);
                    diplomac::Declare_War(ally, enemy);
                }
                s_record r;
                r.kind = KIND_OFFENSIVE;
                r.player = static_cast<int8_t>(payer);
                r.target = ally;
                r.other = enemy;
                r.started = MOX::stardate;
                r.ends = MOX::stardate + OFFENSIVE_TURNS;
                r.option = static_cast<int8_t>(option);
                r.value = static_cast<int16_t>(std::min<int32_t>(payment, INT16_MAX));
                Record_(r);  // a full table only means the deal is not judged later
                return true;
            }
            return false;
        }

        // Runs one record a turn; true when it ends.
        bool Run_(s_record& r) {
            if (r.kind == KIND_MEDIATOR) {
                const int16_t a = r.target;
                const int16_t b = r.other;
                if (!Alive_(r.player) || !Alive_(a) || !Alive_(b) || !At_War_(a, b)) {
                    Log_(r.player, "the mediation is void, the war or a party is gone");
                    return true;
                }
                const int32_t weariness = (diplomemory::War_Weariness(a, b) + diplomemory::War_Weariness(b, a)) / 2;
                const int32_t chance = std::min(PEACE_MAX, PEACE_BASE + weariness);
                if (static_cast<int32_t>(game_random::Random(100)) <= chance) {
                    {
                        const race_habit::s_cause cause(r.player, false);
                        diplomac::Declare_Peace(a, b);
                    }
                    opinion::Add(a, r.player, opinion::REASON_DID_US_A_SERVICE, PEACE_OPINION);
                    opinion::Add(b, r.player, opinion::REASON_DID_US_A_SERVICE, PEACE_OPINION);
                    // "за услуги от обоих": each side now owes the mediator a favour (nothing without diplomacy favours).
                    intrigue::Owe(a, r.player);
                    intrigue::Owe(b, r.player);
                    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "overtures: stardate %d, the mediator, player %d, brings peace between players %d and %d; both owe it a favour",
                        (int)MOX::stardate, (int)r.player, (int)a, (int)b);
                    chronicle::Add(a, chronicle::GROUP_YOU, "chronicle.overtures.mediator_peace",
                        {{"name", chronicle::Empire(r.player)}, {"other", chronicle::Empire(b)}});
                    chronicle::Add(b, chronicle::GROUP_YOU, "chronicle.overtures.mediator_peace",
                        {{"name", chronicle::Empire(r.player)}, {"other", chronicle::Empire(a)}});
                    return true;
                }
                if (MOX::stardate < r.ends) return false;
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "overtures: stardate %d, the mediator, player %d, gives up on players %d and %d, the war goes on",
                    (int)MOX::stardate, (int)r.player, (int)a, (int)b);
                chronicle::Add(a, chronicle::GROUP_YOU, "chronicle.overtures.mediator_gave_up",
                    {{"name", chronicle::Empire(r.player)}, {"other", chronicle::Empire(b)}});
                chronicle::Add(b, chronicle::GROUP_YOU, "chronicle.overtures.mediator_gave_up",
                    {{"name", chronicle::Empire(r.player)}, {"other", chronicle::Empire(a)}});
                return true;
            }
            // KIND_OFFENSIVE
            const int16_t payer = r.player;
            const int16_t ally = r.target;
            const int16_t enemy = r.other;
            if (!Alive_(payer) || !Alive_(ally) || !Alive_(enemy)) {
                Log_(payer, "the paid offensive is void, a party is gone");
                return true;
            }
            if (MOX::stardate < r.ends) return false;
            if (At_War_(ally, enemy)) {
                opinion::Add(payer, ally, opinion::REASON_HELPED_IN_WAR, OFFENSIVE_OPINION);
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "overtures: stardate %d, player %d: player %d kept its war on player %d, the money was well spent",
                    (int)MOX::stardate, (int)payer, (int)ally, (int)enemy);
            } else {
                opinion::Add(payer, ally, opinion::REASON_BROKE_ITS_WORD, -OFFENSIVE_OPINION);
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "overtures: stardate %d, player %d: player %d took the money and made peace with player %d",
                    (int)MOX::stardate, (int)payer, (int)ally, (int)enemy);
            }
            return true;
        }
    } // namespace

    int32_t Choose(e_kind kind, int16_t player) {
        (void)kind;
        if (!enabled || player < 0 || player >= Players_() || !Computer_(player)) return 0;
        switch (MOX::player[player].personality) {
            case PLAYER_PERSONALITY_HONORABLE:
            case PLAYER_PERSONALITY_PACIFIST: return 0;
            case PLAYER_PERSONALITY_RUTHLESS:
            case PLAYER_PERSONALITY_AGGRESSIVE: return 2;
            default: return 1;
        }
    }

    bool Start(e_kind kind, int16_t player, int32_t option) {
        if (!enabled || !Alive_(player)) return false;
        const int32_t chosen = std::clamp(option >= 0 ? option : Choose(kind, player), 0, 2);
        // A human with events human_choices on picks the subject now and chooses the option later (choices.h).
        const bool ask = option < 0 && (kind == KIND_HAND || kind == KIND_LEAK) && choices::Ask_Human(player);
        switch (kind) {
            case KIND_HAND: return Start_Hand_(player, chosen, ask);
            case KIND_LEAK: return Start_Leak_(player, chosen, ask);
            case KIND_MEDIATOR: return Start_Mediator_(player);
            case KIND_OFFENSIVE: return Start_Offensive_(player, chosen);
            default: return false;
        }
    }

    bool Choice_Text(const choices::s_choice& c, choices::s_text* t) {
        const int16_t player = c.player;
        if (!enabled || !Alive_(player) || (c.kind != KIND_HAND && c.kind != KIND_LEAK)) return false;
        auto N = [](int32_t v) { return std::to_string(v); };
        auto Short = [](const char* name) { return std::string(name, strnlen(name, 14)); };
        constexpr const char* P = "choices.overtures.";
        auto Line = [&](const char* part, const char* name) { return std::string(P) + part + "." + name; };
        auto Title_Body = [&](const char* part, std::initializer_list<std::pair<const char*, std::string>> args) {
            texts::Format(t->title, sizeof(t->title), Line(part, "title").c_str(), {});
            texts::Format(t->body, sizeof(t->body), Line(part, "body").c_str(), args);
        };
        auto Option = [&](const std::string& full_key, std::initializer_list<std::pair<const char*, std::string>> args) {
            texts::Format(t->option[t->count], sizeof(t->option[t->count]), full_key.c_str(), args);
            ++t->count;
        };
        if (c.kind == KIND_HAND) {
            int16_t apps[TECH_APP_COUNT];
            const int32_t n = Hand_Apps_(player, apps);
            if (n == 0) return false;
            *t = choices::s_text{};
            Title_Body("hand", {});
            Option(Line("hand", "option1"), {{"ships", N(HAND_SHIPS)}, {"apps", N(std::min(n, HAND_APPS))}});
            Option(Line("hand", "option2"), {{"bc", N(HAND_BARGAIN_BC)}});
            Option(Line("hand", "option3"), {{"bc", N(HAND_LOOT)}});
            return true;
        }
        const int32_t app = c.other;
        if (app <= TECH_APP_NO_TECH || app >= TECH_APP_COUNT || !Known_(MOX::player[player], app)) return false;
        int16_t takers[MAX_PLAYERS];
        const int32_t n = Leak_Takers_(player, app, takers);
        if (n == 0) return false;
        *t = choices::s_text{};
        Title_Body("leak", {{"count", N(n)}});
        Option(Line("leak", "option1"), {{"count", N(std::min(n, LEAK_MAX_SHARE))}});
        const int16_t buyer = Leak_Buyer_(takers, n);
        if (buyer >= 0) {
            Option(Line("leak", "option2"), {{"race", Short(MOX::player[buyer].race_name)}, {"price", N(LEAK_PRICE)}});
        } else {
            Option(Line("leak", "option2_nobuyer"), {{"price", N(LEAK_PRICE)}});
        }
        Option(Line("leak", "option3"), {{"cost", N(std::min(LEAK_SUPPRESS_COST, MOX::player[player].bc))}});
        return true;
    }

    void Choice_Apply(const choices::s_choice& c, int32_t option) {
        const int16_t player = c.player;
        if (!enabled || !Alive_(player)) return;
        option = std::clamp(option, 0, 2);
        if (c.kind == KIND_HAND) {
            Start_Hand_(player, option, false);  // the same checks as at the start: a fleet too small does nothing
        } else if (c.kind == KIND_LEAK) {
            const int32_t app = c.other;
            int16_t takers[MAX_PLAYERS];
            if (app <= TECH_APP_NO_TECH || app >= TECH_APP_COUNT || !Known_(MOX::player[player], app)) return;
            if (Leak_Takers_(player, app, takers) == 0) return;
            Apply_Leak_(player, static_cast<int16_t>(app), option);
        }
    }

    void Run_Records() {
        if (!enabled) return;
        s_state* s = State();
        for (int32_t i = 0; i < s->count;) {
            if (Run_(s->record[i])) {
                Remove_Record_(i);
            } else {
                ++i;
            }
        }
    }

    void Turn() {
        if (!enabled) return;
        Run_Records();
        for (int16_t p = 0; p < Players_(); ++p) {
            if (MOX::stardate % race_habit::MEDIATE_EVERY == 0 && Alive_(p) && race_habit::Mediates(p)) Mediate_By_Habit_(p);
        }
        for (int16_t p = 0; p < Players_(); ++p) {
            if (!Alive_(p)) continue;
            if (static_cast<int32_t>(game_random::Random(1000)) > EMPIRE_CHANCE) continue;
            const e_kind kind = static_cast<e_kind>(Pick_(KIND_LAST) + 1);
            if (Start(kind, p)) return;
        }
    }

} // namespace overtures
