#include "pch.h"

#include "game/mentat_review.h"
#include "game/texts.h"

#include "game/council.h"
#include "game/news.h"
#include "game/shipstak.h"

#include <algorithm>

// The mentat's game review (mentat_review.h): the record of a human turn, the turning points and the review text. Reads the
// game, writes only the history. No draw from game_random.
namespace mentat::review {

    namespace {
        constexpr int32_t SHIP_STATUS_FIRST_NOT_ALIVE = 5;  // as mentat.cpp and news.cpp
        constexpr int8_t TREATY_NONE_MAX = 3;                // treaty values 1..3 are peace, alliance and the like; 4 and up are war
        constexpr int8_t TREATY_FIRST_WAR = 4;

        int16_t Players_() {
            return static_cast<int16_t>(std::min<int32_t>(MOX::NUM_PLAYERS, MAX_PLAYERS));
        }

        bool Alive_(int32_t p) {
            return p >= 0 && p < Players_() && MOX::player[p].eliminated == 0;
        }

        bool Human_(int16_t player) {
            return Alive_(player) && MOX::player[player].objectives == PLAYER_OBJECTIVE_HUMAN;
        }

        // A warship's weight: 1 for the hull and the damage its weapons can do (as mentat.cpp and news.cpp count them).
        int32_t Ship_Strength_(const s_ship_data& ship) {
            if (ship.d.ship_type != SHIP_TYPE_COMBAT) return 0;
            int32_t strength = 1;
            for (const s_ship_weapons& mount : ship.d.ship_weapon) {
                if (mount.type <= WEAPON_NO_WEAPONS || mount.type >= WEAPON_COUNT || mount.count <= 0) continue;
                strength += mount.count * TECHDATA::weapons[mount.type].max_damage;
            }
            return strength;
        }

        bool Ship_Alive_(const s_ship_data& ship) {
            return ship.owner >= 0 && ship.owner <= MAX_PLAYERS && ship.status < SHIP_STATUS_FIRST_NOT_ALIVE;
        }

        uint16_t Clamp16_(int64_t value) {
            return static_cast<uint16_t>(std::clamp<int64_t>(value, 0, 65535));
        }

        // The place of `player` among itself and the empires it has met in the last ranking (1 = best), 0 when none.
        uint8_t Visible_Rank_(int32_t rating, int16_t player) {
            const news::s_ratings& ratings = news::Ratings();
            if (ratings.stardate == 0) return 0;
            uint8_t rank = 0;
            for (int32_t k = 0; k < news::RANK_SLOTS; ++k) {
                const int32_t who = ratings.order[rating][k];
                if (who < 0) break;
                if (who != player && (!Alive_(who) || MOX::player[player].contact[who] == 0)) continue;
                ++rank;
                if (who == player) return rank;
            }
            return 0;
        }

        int32_t Bits_(uint32_t mask) {
            int32_t n = 0;
            for (; mask != 0; mask >>= 1) n += static_cast<int32_t>(mask & 1u);
            return n;
        }

        // The figures of `player` now.
        s_record Make_Record_(int16_t player) {
            const s_player& me = MOX::player[player];
            s_record r;
            r.stardate = MOX::stardate;
            for (int32_t k = 0; k < RATINGS; ++k) r.rank[k] = Visible_Rank_(k, player);
            for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                if (MOX::colony[i].owner == player) ++r.colonies;
            }
            r.population = std::max<int16_t>(me.total_pop, 0);
            r.bc = me.bc;
            r.income = me.surplus_bc;
            r.research = me.research_produced == 0x7FFF ? 0 : me.research_produced;  // the game stores 0x7FFF for a special case
            r.votes = std::max<int16_t>(council::Get_Num_Votes(static_cast<uint8_t>(player)), 0);
            int64_t own = 0;
            int64_t theirs[SLOTS] = {};
            if (MOX::ship != nullptr) {
                for (int32_t i = 0; i < MOX::NUM_SHIPS; ++i) {
                    const s_ship_data& ship = MOX::ship[i];
                    if (!Ship_Alive_(ship)) continue;
                    const int32_t strength = Ship_Strength_(ship);
                    if (strength == 0) continue;
                    if (ship.owner == player) {
                        own += strength;
                    } else if (ship.owner < Players_() && Alive_(ship.owner) && me.contact[ship.owner] != 0 &&
                               SHIPSTAK::Is_Ship_Detected_By(static_cast<int16_t>(i), static_cast<uint8_t>(player))) {
                        theirs[ship.owner] += strength;
                    }
                }
            }
            r.fleet = Clamp16_(own);
            for (int32_t k = 0; k < SLOTS; ++k) r.neighbour[k] = Clamp16_(theirs[k]);
            int32_t treaties = 0;
            for (int16_t o = 0; o < Players_(); ++o) {
                if (o == player || !Alive_(o) || me.contact[o] == 0) continue;
                if (me.treaty[o] >= TREATY_FIRST_WAR) r.wars |= static_cast<uint8_t>(1u << o);
                if (me.treaty[o] > 0 && me.treaty[o] <= TREATY_NONE_MAX) ++treaties;
                if (me.trade_treaty[o] != 0) ++treaties;
                if (me.research_treaty[o] != 0) ++treaties;
            }
            r.treaties = static_cast<uint8_t>(std::min(treaties, 255));
            return r;
        }
    } // namespace

    void Record_Turn(int16_t player) {
        if (!Available() || !Human_(player) || Ended() != END_NONE) return;
        const std::vector<s_record>& history = History();
        if (!history.empty() && Player() != player) return;  // the history belongs to the first human
        const int32_t now = MOX::stardate;
        if (!history.empty() && now <= history.back().stardate) return;
        s_record record = Make_Record_(player);
        // What the news the human may read says happened since the previous record: its own acts go to that record (it was
        // the turn they were done in), the council's result to this one.
        uint16_t previous_notes = 0;
        int8_t council = COUNCIL_NONE;
        if (!history.empty()) {
            const s_record& last = history.back();
            news::s_item items[news::NEWS_ITEMS];
            const int32_t count = news::Recent_For(player, items, news::NEWS_ITEMS);  // newest first
            for (int32_t i = 0; i < count; ++i) {
                const news::s_item& item = items[i];
                if (item.stardate < last.stardate || item.stardate >= now) continue;
                const bool mine = item.subject == player;
                const bool involved = mine || item.object == player;
                switch (item.kind) {
                    case news::KIND_WAR:
                        if (mine) previous_notes |= NOTE_WAR;
                        break;
                    case news::KIND_PEACE:
                        if (involved) previous_notes |= NOTE_PEACE;
                        break;
                    case news::KIND_ALLIANCE:
                        if (involved) previous_notes |= NOTE_ALLIANCE;
                        break;
                    case news::KIND_COLONY_FOUNDED:
                        if (mine) previous_notes |= NOTE_COLONY;
                        break;
                    case news::KIND_COLONY_TAKEN:
                        if (mine) previous_notes |= NOTE_TAKEN;
                        break;
                    case news::KIND_COUNCIL:
                        if (council == COUNCIL_NONE) council = item.subject >= 0 && item.subject < SLOTS ? item.subject : COUNCIL_NOBODY;
                        break;
                    default: break;
                }
            }
            if (record.treaties > last.treaties) previous_notes |= NOTE_TREATY;
        }
        record.council = council;
        const int32_t turn = now - FIRST_STARDATE;
        if (!history.empty() && turn > FULL_TURNS && (turn % 2) != 0) {
            // Thinning: every other turn after FULL_TURNS; the notes and the council's result go to the last record.
            Add_Notes(player, previous_notes, council);
            return;
        }
        if (!Append(player, record, previous_notes)) return;
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "mentat: stardate %d, player %d: history record %d kept, %d colonies, %d population", (int)now,
            (int)player, (int)History().size(), (int)record.colonies, (int)record.population);
    }

    void Note(int16_t player, uint16_t bits) {
        if (!Available() || Ended() != END_NONE) return;
        Add_Notes(player, bits);
    }

    void Game_Over(int16_t winner) {
        if (!Available() || History().empty() || Ended() != END_NONE) return;
        Record_Turn(Player());  // the last figures, when the human still lives
        const bool human_won = winner >= 0 && winner == Player();
        Set_Ended(human_won ? END_WON : END_LOST);
        Request();
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "mentat: stardate %d, player %d: the game is over, %s; %d history records", (int)MOX::stardate,
            (int)Player(), human_won ? "won" : "lost", (int)History().size());
    }

    // ---- the turning points ----

    namespace {
        int32_t Score_(int32_t value, int32_t cap) {
            return std::min(value, cap);
        }

        int32_t Percent_(int32_t part, int32_t whole) {
            return whole > 0 ? static_cast<int32_t>(static_cast<int64_t>(part) * 100 / whole) : 0;
        }

        // Every candidate between two records, scored.
        void Compare_(const s_record& a, const s_record& b, int16_t human, std::vector<s_point>* all) {
            const auto add = [&](s_point point) {
                point.stardate = b.stardate;
                if (point.score >= MIN_SCORE) all->push_back(point);
            };
            for (int32_t r = 0; r < RATINGS; ++r) {
                if (a.rank[r] == 0 || b.rank[r] == 0 || a.rank[r] == b.rank[r]) continue;
                const int32_t delta = static_cast<int32_t>(a.rank[r]) - static_cast<int32_t>(b.rank[r]);  // positive: a better place
                s_point p;
                p.kind = delta > 0 ? POINT_RANK_UP : POINT_RANK_DOWN;
                p.who = static_cast<int16_t>(r);
                p.from = a.rank[r];
                p.to = b.rank[r];
                p.score = Score_(30 + 25 * std::abs(delta), 100);
                add(p);
            }
            if (a.colonies != b.colonies) {
                const int32_t delta = static_cast<int32_t>(b.colonies) - static_cast<int32_t>(a.colonies);
                s_point p;
                p.kind = delta > 0 ? POINT_COLONIES_GAIN : POINT_COLONIES_LOSS;
                p.from = a.colonies;
                p.to = b.colonies;
                p.score = delta > 0 ? Score_(25 + 15 * delta, 100) : Score_(35 + 25 * -delta, 100);
                add(p);
            }
            for (int32_t o = 0; o < SLOTS; ++o) {
                if (o == human) continue;
                const int32_t theirs_was = a.neighbour[o];
                const int32_t theirs = b.neighbour[o];
                if (theirs_was > 0 && theirs > 0) {
                    const int32_t mine_was = a.fleet;
                    const int32_t mine = b.fleet;
                    const int32_t gap = std::abs(mine - theirs);
                    const bool lost = mine_was >= theirs_was && mine < theirs && Percent_(gap, std::max(mine, theirs)) >= BALANCE_MARGIN;
                    const bool won = mine_was <= theirs_was && mine > theirs && Percent_(gap, std::max(mine, theirs)) >= BALANCE_MARGIN;
                    if (lost || won) {
                        s_point p;
                        p.kind = lost ? POINT_BALANCE_LOST : POINT_BALANCE_WON;
                        p.who = static_cast<int16_t>(o);
                        p.mine = mine;
                        p.mine_was = mine_was;
                        p.theirs = theirs;
                        p.theirs_was = theirs_was;
                        p.score = 40 + Score_(Percent_(gap, std::max(mine, theirs)) / 2, 50);
                        add(p);
                    }
                }
                const bool was_war = ((a.wars >> o) & 1) != 0;
                const bool is_war = ((b.wars >> o) & 1) != 0;
                if (was_war != is_war) {
                    s_point p;
                    p.kind = is_war ? POINT_WAR_BEGIN : POINT_WAR_END;
                    p.who = static_cast<int16_t>(o);
                    p.from = Bits_(a.wars);
                    p.to = Bits_(b.wars);
                    p.score = is_war ? 70 : 55;
                    add(p);
                }
            }
            if (b.council != COUNCIL_NONE) {
                s_point p;
                p.kind = POINT_COUNCIL;
                p.who = b.council;
                p.from = a.votes;
                p.to = b.votes;
                p.score = b.council == human ? 90 : (b.council == COUNCIL_NOBODY ? 40 : 80);
                add(p);
            }
            if (a.population >= POPULATION_FALL_MIN && b.population < a.population) {
                const int32_t fall = a.population - b.population;
                const int32_t percent = Percent_(fall, a.population);
                if (fall >= POPULATION_FALL_MIN && percent >= POPULATION_FALL_PERCENT) {
                    s_point p;
                    p.kind = POINT_POPULATION_FALL;
                    p.from = a.population;
                    p.to = b.population;
                    p.score = Score_(20 + 4 * percent, 100);
                    add(p);
                }
            }
            if (a.income > 0 && b.income < a.income) {
                const int32_t fall = static_cast<int32_t>(a.income) - static_cast<int32_t>(b.income);
                const int32_t percent = Percent_(fall, a.income);
                if (fall >= INCOME_FALL_MIN && percent >= INCOME_FALL_PERCENT) {
                    s_point p;
                    p.kind = POINT_INCOME_FALL;
                    p.from = a.income;
                    p.to = b.income;
                    p.score = Score_(20 + percent, 100);
                    add(p);
                }
            }
        }
    } // namespace

    void Find_Points(const std::vector<s_record>& history, int16_t human, std::vector<s_point>* out) {
        out->clear();
        std::vector<s_point> all;
        for (size_t i = 1; i < history.size(); ++i) Compare_(history[i - 1], history[i], human, &all);
        std::sort(all.begin(), all.end(), [](const s_point& x, const s_point& y) {
            if (x.score != y.score) return x.score > y.score;
            if (x.stardate != y.stardate) return x.stardate < y.stardate;
            if (x.kind != y.kind) return x.kind < y.kind;
            return x.who < y.who;
        });
        if (all.size() > static_cast<size_t>(MAX_POINTS)) all.resize(MAX_POINTS);
        std::sort(all.begin(), all.end(), [](const s_point& x, const s_point& y) {
            if (x.stardate != y.stardate) return x.stardate < y.stardate;
            if (x.score != y.score) return x.score > y.score;
            if (x.kind != y.kind) return x.kind < y.kind;
            return x.who < y.who;
        });
        for (s_point& point : all) {
            for (const s_record& r : history) {
                if (r.stardate >= point.stardate - DONE_TURNS && r.stardate < point.stardate) point.done |= r.notes;
            }
            point.done_turns = std::min(DONE_TURNS, point.stardate - history.front().stardate);
        }
        *out = std::move(all);
    }

    // ---- the review text ----

    namespace {
        std::string Num_(int64_t value) {
            return std::to_string(value);
        }

        // A name of the game, in the game's bytes (converted when the panel is drawn).
        std::string Name_(int32_t p) {
            if (p < 0 || p >= Players_()) return "?";
            const s_player& player = MOX::player[p];
            return std::string(player.race_name, strnlen(player.race_name, sizeof(player.race_name)));
        }

        s_text Text_(const char* key, texts::t_args args = {}) {
            return s_text{key, std::move(args), {}};
        }

        const char* const RATING_KEYS[RATINGS] = {"population", "fleet", "technology"};  // news.h e_rating

        const char* const ACT_KEYS[NOTE_COUNT] = {
            "mentat.review.act.order_spy",
            "mentat.review.act.order_dip",
            "mentat.review.act.choice",
            "mentat.review.act.war",
            "mentat.review.act.peace",
            "mentat.review.act.alliance",
            "mentat.review.act.treaty",
            "mentat.review.act.colony",
            "mentat.review.act.taken",
        };
    } // namespace

    s_entry Describe_Point(const s_point& p) {
        s_entry entry;
        entry.turn = p.stardate - FIRST_STARDATE;
        entry.score = p.score;
        const std::string from = Num_(p.from);
        const std::string to = Num_(p.to);
        switch (p.kind) {
            case POINT_RANK_UP:
            case POINT_RANK_DOWN: {
                const std::string rating = texts::Get((std::string("mentat.review.rating.") + RATING_KEYS[std::clamp<int32_t>(p.who, 0, RATINGS - 1)]).c_str());
                entry.what = Text_(p.kind == POINT_RANK_UP ? "mentat.review.what.rank_up" : "mentat.review.what.rank_down", {{"rating", rating}});
                entry.changed = Text_("mentat.review.changed.rank", {{"from", from}, {"to", to}});
                break;
            }
            case POINT_COLONIES_GAIN:
                entry.what = Text_("mentat.review.what.colonies_gain", {{"n", Num_(p.to - p.from)}});
                entry.changed = Text_("mentat.review.changed.colonies", {{"from", from}, {"to", to}});
                break;
            case POINT_COLONIES_LOSS:
                entry.what = Text_("mentat.review.what.colonies_loss", {{"n", Num_(p.from - p.to)}});
                entry.changed = Text_("mentat.review.changed.colonies", {{"from", from}, {"to", to}});
                break;
            case POINT_BALANCE_WON:
            case POINT_BALANCE_LOST:
                entry.what = Text_(p.kind == POINT_BALANCE_WON ? "mentat.review.what.balance_won" : "mentat.review.what.balance_lost", {{"race", Name_(p.who)}});
                entry.changed = Text_("mentat.review.changed.balance", {{"mine", Num_(p.mine)}, {"theirs", Num_(p.theirs)}, {"mine_was", Num_(p.mine_was)}, {"theirs_was", Num_(p.theirs_was)}});
                break;
            case POINT_COUNCIL:
                if (p.who >= 0 && p.who == Player()) {
                    entry.what = Text_("mentat.review.what.council_me");
                } else if (p.who >= 0) {
                    entry.what = Text_("mentat.review.what.council", {{"race", Name_(p.who)}});
                } else {
                    entry.what = Text_("mentat.review.what.council_nobody");
                }
                entry.changed = Text_("mentat.review.changed.votes", {{"votes", to}});
                break;
            case POINT_WAR_BEGIN:
            case POINT_WAR_END:
                entry.what = Text_(p.kind == POINT_WAR_BEGIN ? "mentat.review.what.war_begin" : "mentat.review.what.war_end", {{"race", Name_(p.who)}});
                entry.changed = Text_("mentat.review.changed.wars", {{"from", from}, {"to", to}});
                break;
            case POINT_POPULATION_FALL:
                entry.what = Text_("mentat.review.what.population_fall");
                entry.changed = Text_("mentat.review.changed.population", {{"from", from}, {"to", to}});
                break;
            case POINT_INCOME_FALL:
                entry.what = Text_("mentat.review.what.income_fall");
                entry.changed = Text_("mentat.review.changed.income", {{"from", from}, {"to", to}});
                break;
            default: break;
        }
        std::string list;
        for (int32_t bit = 0; bit < NOTE_COUNT; ++bit) {
            if ((p.done & (1u << bit)) == 0) continue;
            if (!list.empty()) list += ", ";
            list += texts::Get(ACT_KEYS[bit]);
        }
        if (list.empty()) {
            entry.done = Text_("mentat.review.done.none", {{"n", Num_(p.done_turns)}});
        } else {
            entry.done = Text_("mentat.review.done.some", {{"n", Num_(p.done_turns)}, {"list", list}});
        }
        return entry;
    }

    void Build_Review(s_review* out) {
        *out = s_review{};
        const std::vector<s_record>& history = History();
        out->records = static_cast<int32_t>(history.size());
        out->ended = Ended();
        if (!history.empty()) {
            out->first_turn = history.front().stardate - FIRST_STARDATE;
            out->last_turn = history.back().stardate - FIRST_STARDATE;
        }
        std::vector<s_point> points;
        Find_Points(history, Player(), &points);
        for (const s_point& point : points) out->entries.push_back(Describe_Point(point));
    }

} // namespace mentat::review
