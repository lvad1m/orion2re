#include "pch.h"

#include "game/leader_rules.h"

#include "game/advisor.h"
#include "game/ai_prudence.h"
#include "game/aileader.h"
#include "game/colcalc.h"
#include "game/officer.h"
#include "game/refit_rules.h"
#include "game/techdata.h"

#include <algorithm>
#include <numeric>

namespace leader_rules {

    namespace {
        constexpr int32_t POST_GAIN_MIN = 100;  // hundredths of a unit a turn: a smaller gain does not choose a post

        // The player's settled colony `index` lies at `star`: the leader of the star governs it.
        bool Governed_(int16_t player, int32_t index, int16_t star) {
            const s_colony& colony = MOX::colony[index];
            return colony.owner == player && colony.outpost_flag == 0 && colony.n_pops > 0 && colony.planet >= 0 && colony.planet < MAX_PLANETS
                && MOX::planet[colony.planet].star_index == star;
        }

        // The percentages of colcalc_main.cpp on what the colonies make now (money: one BC a colonist), so about right, not to the
        // unit.
        t_post_gain Post_Gain_(int16_t player, int16_t index, int16_t star) {
            const s_leader_data& leader = MOX::leaders[index];
            const bool pooled = leader.status == FOR_HIRE || leader.player_index != player;
            const int32_t level = 1 + (pooled ? OFFICER::Get_Officer_Level(index) : OFFICER::Owned_Officer_Level(index));
            const auto percent = [&leader, level](uint32_t skill, uint32_t better) {
                return leader.special_skills & better ? 15 * level : leader.special_skills & skill ? 10 * level : 0;
            };
            // Morale moves food, industry, research and money by five percent a step, except under Unification.
            int32_t morale = 0;
            if (MOX::player[player].traits[TRAIT_CURRENT_GOVERNMENT] / 2 != GOVERNMENT_UNIFICATION / 2) {
                if (leader.special_skills & LEADER_COLONY_SKILL_SPIRITUAL_LEADER2) {
                    morale = (3 * (level - 1) + 4) / 2 * 5;
                } else if (leader.special_skills & LEADER_COLONY_SKILL_SPIRITUAL_LEADER) {
                    morale = level * 5;
                }
            }
            const int32_t food = morale + percent(LEADER_COLONY_SKILL_FARMING_LEADER, LEADER_COLONY_SKILL_FARMING_LEADER2);
            const int32_t industry = morale + percent(LEADER_COLONY_SKILL_LABOR_LEADER, LEADER_COLONY_SKILL_LABOR_LEADER2);
            const int32_t research = morale + percent(LEADER_COLONY_SKILL_SCIENCE_LEADER, LEADER_COLONY_SKILL_SCIENCE_LEADER2);
            const int32_t money = morale + percent(LEADER_COLONY_SKILL_FINANCIAL_LEADER, LEADER_COLONY_SKILL_FINANCIAL_LEADER2);
            const int32_t pollution = percent(LEADER_COLONY_SKILL_ENVIRONMENTALIST, LEADER_COLONY_SKILL_ENVIRONMENTALIST2);
            t_post_gain gain{};
            for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                if (!Governed_(player, i, star)) continue;
                s_colony colony = MOX::colony[i];
                gain[PART_FOOD] += food * COLCALC::Colony_Job_Production(&colony, ECON_FOOD, nullptr);
                gain[PART_INDUSTRY] += industry * COLCALC::Colony_Job_Production(&colony, ECON_INDUSTRY, nullptr);
                gain[PART_RESEARCH] += research * COLCALC::Colony_Job_Production(&colony, ECON_RESEARCH, nullptr);
                gain[PART_MONEY] += money * colony.n_pops;
                gain[PART_POLLUTION] += pollution * colony.pollution;
            }
            return gain;
        }

        bool Armed_(const s_ship_data& ship) {
            return ship.d.ship_type == SHIP_TYPE_COMBAT && ship.status >= 0 && ship.status < 5 &&
                std::any_of(std::begin(ship.d.ship_weapon), std::end(ship.d.ship_weapon), [](const s_ship_weapons& w) { return w.count > 0; });
        }

        constexpr int32_t ORIGINAL_RESERVE = 50;  // the original computer keeps this after a hire
    } // namespace

    s_post Best_Post(int16_t player, int16_t index, const std::vector<int16_t>& taken) {
        s_post best;
        int32_t best_pops = 0;
        for (int32_t c = 0; c < MOX::NUM_COLONIES; ++c) {
            const int16_t planet = MOX::colony[c].planet;
            const int16_t at = planet >= 0 && planet < MAX_PLANETS ? MOX::planet[planet].star_index : static_cast<int16_t>(-1);
            if (at < 0 || at >= MOX::NUM_STARS || !Governed_(player, c, at) || at == best.star) continue;
            if (std::find(taken.begin(), taken.end(), at) != taken.end()) continue;
            s_post post;
            post.star = at;
            post.other = MOX::star[at].officer_index[player];
            if (post.other >= MAX_LEADERS) continue;
            post.gain = Post_Gain_(player, index, at);
            if (post.other >= 0) {
                const t_post_gain now = Post_Gain_(player, post.other, at);
                for (size_t part = 0; part < now.size(); ++part) post.gain[part] -= now[part];
            }
            post.value = std::accumulate(post.gain.begin(), post.gain.end(), 0);
            if (post.value < POST_GAIN_MIN) post.value = 0;
            if (post.other >= 0 && post.value == 0) continue;  // no better than the leader there
            // Nor in place of a leader who feeds the empire (a new game on turn 109: Brainac for Filaina at Sol, industry +14
            // and research +5, but food -5 with none to spare).
            if (post.gain[PART_FOOD] < 0 && MOX::player[player].surplus_food * 100 + post.gain[PART_FOOD] < 0) continue;
            int32_t pops = 0;
            for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) pops += Governed_(player, i, at) ? MOX::colony[i].n_pops : 0;
            if (best.star >= 0 && (post.value != best.value ? post.value < best.value : pops <= best_pops)) continue;
            best = post;
            best_pops = pops;
        }
        return best;
    }

    std::vector<s_posting> Postings(int16_t player) {
        std::vector<s_posting> postings;
        std::vector<int16_t> governors, captains;
        for (int16_t i = 0; i < MAX_LEADERS; ++i) {
            const s_leader_data& leader = MOX::leaders[i];
            if (leader.player_index != player || leader.status != IN_HQ) continue;
            (leader.type == LEADER_TYPE_SHIP ? captains : governors).push_back(i);
        }
        // The leader who adds the most chooses first (a new game on turn 116: Kimbazzi, of no use at Ptolemy, took it, and nothing
        // was said of Brainac, whose industry and research skills count there).
        std::vector<int16_t> taken;
        while (!governors.empty()) {
            size_t first = 0;
            s_post post = Best_Post(player, governors[0], taken);
            for (size_t k = 1; k < governors.size(); ++k) {
                const s_post next = Best_Post(player, governors[k], taken);
                if (next.star < 0 || (post.star >= 0 && next.value <= post.value)) continue;
                first = k;
                post = next;
            }
            if (post.star < 0) break;
            taken.push_back(post.star);
            postings.push_back({.leader = governors[first], .post = post});
            governors.erase(governors.begin() + static_cast<std::ptrdiff_t>(first));
        }
        if (captains.empty()) return postings;
        std::vector<int16_t> ships;
        for (int16_t i = 0; i < MOX::NUM_SHIPS; ++i) {
            const s_ship_data& ship = MOX::ship[i];
            // A ship in the dock for a refit gets its captain once it is out: the Leaders screen does not show it.
            if (ship.owner == player && ship.officer_index < 0 && ship.status != refit_rules::SHIP_IN_REFIT && Armed_(ship)) ships.push_back(i);
        }
        std::stable_sort(ships.begin(), ships.end(), [](int16_t a, int16_t b) { return MOX::ship[a].d.cost > MOX::ship[b].d.cost; });
        for (size_t k = 0; k < captains.size() && k < ships.size(); ++k) {
            postings.push_back({.leader = captains[k], .ship = ships[k], .ships = static_cast<int32_t>(ships.size() - k)});
        }
        return postings;
    }

    s_post Post_If_Hired(int16_t player, int16_t index) {
        const std::vector<s_posting> idle = Postings(player);
        for (const s_posting& p : idle) {
            if (p.post.star >= 0) MOX::star[p.post.star].officer_index[player] = static_cast<int8_t>(p.leader);
        }
        const s_post post = Best_Post(player, index, {});
        for (const s_posting& p : idle) {
            if (p.post.star >= 0) MOX::star[p.post.star].officer_index[player] = static_cast<int8_t>(p.post.other);
        }
        return post;
    }

    s_gain Gain(int16_t player, int16_t index) {
        const s_leader_data& leader = MOX::leaders[index];
        const bool own = leader.player_index == player;
        if (own && (leader.status == 0 || leader.status == 1)) return {};  // in the income already
        s_gain gain;
        if (leader.general_skills & LEADER_GENERAL_SKILL_MEGAWEALTH2) {
            gain.money = 15;
        } else if (leader.general_skills & LEADER_GENERAL_SKILL_MEGAWEALTH) {
            gain.money = 10;
        }
        const int32_t points = 5 * (own ? OFFICER::Owned_Officer_Level(index) : OFFICER::Get_Officer_Level(index)) + 5;
        if (leader.general_skills & LEADER_GENERAL_SKILL_RESEARCHER2) {
            gain.research = points * 15 / 10;
        } else if (leader.general_skills & LEADER_GENERAL_SKILL_RESEARCHER) {
            gain.research = points;
        }
        return gain;
    }

    std::vector<int16_t> Technologies(int16_t player, int16_t index) {
        // As OFFICER::Give_Leader_Specials_To_Player.
        std::vector<int16_t> brought;
        if (index == OFFICER::progression.special_leaders.advanced_government_leader_id) {
            brought.push_back(COLCALC::Get_Govt_Type_Tech_App(OFFICER::Get_Advanced_Government_Type(player)));
        } else {
            const s_leader_data leader = MOX::leaders[index];
            for (int32_t i = 0; i < 3; ++i) brought.push_back(leader.tech_application[i]);
        }
        s_player& me = MOX::player[player];
        std::erase_if(brought, [&me](int16_t application) { return application == 0 || !COLCALC::Player_May_Get_Tech_App(&me, application); });
        return brought;
    }

    int32_t Technology_Worth(int16_t player, int16_t index) {
        int32_t points = 0;
        for (const int16_t application : Technologies(player, index)) {
            const int16_t field = TECHDATA::technology_applications[application].tech_field_id;
            if (field > TECH_FIELD_INVALID) points += static_cast<int32_t>(TECHDATA::technology_fields[field].cost);
        }
        return points;
    }

    int32_t Net_Upkeep(int16_t player, int16_t index) {
        return OFFICER::Officer_Maintenance(player, index) - Gain(player, index).money;
    }

    int32_t Worth(int16_t player, int16_t index) {
        const int32_t post = MOX::leaders[index].type == LEADER_TYPE_SHIP ? 0 : Post_If_Hired(player, index).value;
        return post + (Gain(player, index).research - Net_Upkeep(player, index)) * 100;
    }

    int32_t Payback(int16_t player, int16_t index) {
        const int32_t worth = Worth(player, index);
        return worth > 0 ? std::max(1, (OFFICER::Officer_Cost(player, index) * 100 + worth - 1) / worth) : 0;
    }

    e_answer Answer(int16_t player, int16_t index, const s_purse& purse) {
        if (MOX::leaders[index].type == LEADER_TYPE_SHIP && !purse.warships) return ANSWER_NO_SHIPS;
        if (!aileader::Wants_Leader(MOX::player[player], MOX::leaders[index])) {
            const int32_t turns = Payback(player, index);
            if (turns == 0 || turns > advisor::leader_payback_turns) return ANSWER_NO_USE;
        }
        const int32_t net = Net_Upkeep(player, index);
        if (purse.bc - OFFICER::Officer_Cost(player, index) < purse.reserve) return ANSWER_TOO_DEAR;
        return net > 0 && purse.income - net < 0 ? ANSWER_TOO_DEAR : ANSWER_HIRE;  // one who raises the income is no burden
    }

    s_pool Pool(int16_t player, const s_purse& purse) {
        s_pool pool;
        const auto better = [player](int16_t a, int16_t b) {  // a over b
            if (b < 0) return true;
            const int16_t skill = MOX::leaders[a].skill_value, other = MOX::leaders[b].skill_value;
            return skill != other ? skill > other : OFFICER::Officer_Cost(player, a) < OFFICER::Officer_Cost(player, b);
        };
        for (int16_t i = 0; i < MAX_LEADERS; ++i) {
            const s_leader_data& leader = MOX::leaders[i];
            if (leader.player_index != player || leader.status != FOR_HIRE) continue;
            ++pool.waiting;
            const e_answer answer = Answer(player, i, purse);
            if (answer == ANSWER_NO_USE && better(i, pool.unwanted)) pool.unwanted = i;
            if (answer == ANSWER_NO_SHIPS || answer == ANSWER_NO_USE) continue;
            const int32_t cost = OFFICER::Officer_Cost(player, i);
            if (pool.cheapest < 0 || cost < OFFICER::Officer_Cost(player, pool.cheapest)) pool.cheapest = i;
            if (answer == ANSWER_HIRE) {
                if (better(i, pool.best)) pool.best = i;
                continue;
            }
            // The author's rule (17.12.2026; the author's game: Garron left the pool on turn 38 while the line said "wait"): never
            // into a deficit, where the game scraps buildings and ships (maintain.cpp).
            const int32_t left = purse.bc - cost;
            const int32_t income = purse.income - Net_Upkeep(player, i);
            if (purse.peace && POOL_TURNS - leader.eta <= LEAVING_TURNS && left >= 0 && income > 0 &&
                (purse.reserve - left + income - 1) / income <= REFILL_TURNS && better(i, pool.leaving)) {
                pool.leaving = i;
            }
        }
        if (pool.best >= 0) pool.leaving = -1;
        return pool;
    }

    int32_t Saves_For(int16_t player) {
        s_purse purse = Purse(player);
        if (Pool(player, purse).Hire() >= 0) return 0;  // it is there
        purse.bc = INT32_MAX / 2;
        int32_t price = 0;
        for (int16_t i = 0; i < MAX_LEADERS; ++i) {
            const s_leader_data& leader = MOX::leaders[i];
            if (leader.player_index != player || leader.status != FOR_HIRE || Answer(player, i, purse) != ANSWER_HIRE) continue;
            const int32_t cost = OFFICER::Officer_Cost(player, i);
            if (price == 0 || cost < price) price = cost;
        }
        return price;
    }

    bool Enabled(int16_t player) {
        return advisor::enabled && advisor::rules_leaders && player >= 0 && player < MAX_PLAYERS &&
            ((advisor::active_players >> player) & 1) != 0 && MOX::player[player].objectives != PLAYER_OBJECTIVE_HUMAN;
    }

    s_purse Purse(int16_t player) {
        const s_player& me = MOX::player[player];
        s_purse p{.bc = me.bc, .reserve = prudence::Enabled(player) ? prudence::Reserve(player) : ORIGINAL_RESERVE, .income = prudence::Enabled(player) ? prudence::True_Income(player) : me.surplus_bc};
        for (int32_t i = 0; i < MOX::NUM_SHIPS && !p.warships; ++i) p.warships = MOX::ship[i].owner == player && Armed_(MOX::ship[i]);
        p.peace = std::none_of(std::begin(me.treaty), std::end(me.treaty), [](int8_t treaty) { return treaty >= 4 && treaty <= 6; });  // at war with nobody
        return p;
    }

    void Play(int16_t player) {
        s_player& me = MOX::player[player];
        const auto hire = [&me, player](int16_t leader) {
            me.bc -= OFFICER::Officer_Cost(player, leader);
            OFFICER::Set_Officer_To_Player(leader, player, 1);
        };
        if (me.officer_for_hire >= 0 && me.officer_for_hire < MAX_LEADERS) {
            const int16_t offered = me.officer_for_hire;
            if (Answer(player, offered, Purse(player)) == ANSWER_HIRE) {
                hire(offered);
            } else {
                OFFICER::Set_Officer_To_Player(offered, player, 0);   // into the pool
            }
        }
        me.officer_for_hire = -1;
        const int16_t pooled = Pool(player, Purse(player)).Hire();
        if (pooled >= 0) hire(pooled);
        for (const s_posting& p : Postings(player)) {
            if (p.ship >= 0) {
                OFFICER::Ai_Assign_Leader_To_Ship(&me, &MOX::leaders[p.leader], &MOX::ship[p.ship]);
            } else {
                OFFICER::Ai_Assign_Leader_To_Star(&me, &MOX::leaders[p.leader], &MOX::star[p.post.star]);
            }
        }
    }
} // namespace leader_rules
