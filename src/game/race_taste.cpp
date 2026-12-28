#include "pch.h"

#include "game/race_taste.h"

#include <algorithm>
#include <optional>

#include "game/advisor.h"
#include "game/advisor_apply.h"
#include "game/ai_prudence.h"
#include "game/building_worth.h"
#include "game/geo.h"
#include "game/npcdiplo.h"
#include "game/race_habit.h"
#include "game/war_odds.h"

namespace race_taste {
    namespace {
        constexpr int8_t TREATY_ALLIANCE = 2;
        constexpr int8_t AT_WAR = 4;  // and above

        bool Seen_(int16_t player, const s_colony& colony) {
            return ((MOX::star[MOX::planet[colony.planet].star_index].visited >> player) & 1) != 0;
        }

        // How much `player` likes to fight `target`; nothing: there is no such reason.
        std::optional<int32_t> Liking_(int16_t player, int16_t target, e_foe taste) {
            const s_player& me = MOX::player[player];
            switch (taste) {
                case FOE_NEAREST: {
                    std::optional<int32_t> near;
                    for (int32_t a = 0; a < MOX::NUM_COLONIES; ++a) {
                        if (MOX::colony[a].owner != player) continue;
                        for (int32_t b = 0; b < MOX::NUM_COLONIES; ++b) {
                            if (MOX::colony[b].owner != target || !Seen_(player, MOX::colony[b])) continue;
                            const int32_t closer = -GEO::Parsecs_Between_Stars(MOX::planet[MOX::colony[a].planet].star_index,
                                MOX::planet[MOX::colony[b].planet].star_index);
                            near = std::max(near.value_or(closer), closer);
                        }
                    }
                    return near;
                }
                case FOE_STRONGEST: return war_odds::Graph(target).fleet;
                case FOE_WEAKEST: return -war_odds::Graph(target).fleet;
                case FOE_LEARNED: return war_odds::Graph(target).technology;
                case FOE_PEOPLED: return war_odds::Graph(target).people;
                case FOE_SETTLED: {
                    int32_t settled = 0;
                    for (int32_t i = 0; i < MOX::NUM_COLONIES; ++i) {
                        const s_colony& colony = MOX::colony[i];
                        settled += colony.owner == target && colony.outpost_flag == 0 && Seen_(player, colony);
                    }
                    if (settled == 0) return std::nullopt;
                    return settled;
                }
                case FOE_FAITHLESS:
                    if (me.broken_treaties_modifier[target] >= 0) return std::nullopt;
                    return -me.broken_treaties_modifier[target];
                case FOE_EMBROILED:
                case FOE_OF_ALLY: {
                    int32_t wars = 0;
                    for (int32_t other = 0; other < MOX::NUM_PLAYERS && other < MAX_PLAYERS; ++other) {
                        if (other == player || other == target || MOX::player[other].eliminated != 0) continue;
                        if (taste == FOE_OF_ALLY && me.treaty[other] != TREATY_ALLIANCE) continue;
                        wars += MOX::player[target].treaty[other] >= AT_WAR;
                    }
                    if (wars == 0) return std::nullopt;
                    return wars;
                }
                case FOE_SUREST: return war_odds::War_Worth(player, target);
                default: return std::nullopt;
            }
        }

        // What the war with each of the others is worth to `player`, 0: not a foe to pick now; `field` tells why, a letter for each empire.
        void Weigh_(int16_t player, int16_t chosen, uint32_t spared, int32_t (&worth)[MAX_PLAYERS], char (&field)[MAX_PLAYERS + 1], bool taste = true) {
            const s_player& me = MOX::player[player];
            int32_t best = 0;
            for (int16_t other = 0; other < MOX::NUM_PLAYERS && other < MAX_PLAYERS; ++other) {
                const s_player& them = MOX::player[other];
                // A treaty of 100 stands against 10 of the points (npcdiplo::NPC_Declarations_Of_War).
                const int32_t bonds = other == player ? 0 : npcdiplo::War_Bonds(player, other) / 10;
                char& why = field[other];
                why = '.';
                if (other == player) why = '-';
                else if (them.eliminated != 0) why = 'x';
                else if (other != chosen && them.objectives == PLAYER_OBJECTIVE_HUMAN) why = 'h';
                else if (other != chosen && me.contact[other] != 1) why = 'c';
                else if (other != chosen && me.within_range[other] != 1) why = 'r';
                else if (other != chosen && me.treaty[other] >= AT_WAR) why = 'w';
                else if (other != chosen && me.peace_duration[other] >= 1) why = 'p';
                else if (other != chosen && ((spared >> other) & 1) != 0) why = 's';
                else if (war_odds::War_Points(player, other, taste) - bonds <= 0) why = war_odds::War_Points(player, other, taste) > 0 ? 't' : 'b';  // a treaty, the bar
                if (why != '.') continue;
                // The bar decides whether a war pays; what it brings goes by the odds themselves (the economy 50 turns later: 0.975 of them, 12.14).
                worth[other] = std::max(0, war_odds::War_Worth(player, other) - bonds / (war_odds::Refitted(player) ? 2 : 1));
                best = std::max(best, worth[other]);
            }
            for (int16_t other = 0; other < MOX::NUM_PLAYERS && other < MAX_PLAYERS; ++other) {
                // An enemy of old is taken from half of the best on (12.17).
                const bool less = race_habit::Old_Foes(player, other) ? 2 * worth[other] < best : 3 * worth[other] < 2 * best;
                if (field[other] == '.' && less) {
                    field[other] = 'l';
                    worth[other] = 0;
                }
            }
        }
    } // namespace

    // The rule is the rivals'. For the player the engine always works out both answers, and `interface mentat_taste` says which are told.
    bool Enabled(int16_t player) {
        if (prudence::seated == player) return advisor::enabled;
        return building_worth::On_Trial(player, advisor::rules_race_taste, building_worth::TRIAL_TASTE);
    }

    e_foe Taste(int16_t player) {
        switch (MOX::player[player].race) {
            case STOCK_RACE_ALKARI: return FOE_FAITHLESS;
            case STOCK_RACE_BULRATHI:
            case STOCK_RACE_KLACKON: return FOE_NEAREST;
            case STOCK_RACE_DARLOK: return FOE_EMBROILED;
            case STOCK_RACE_ELERIAN:
            case STOCK_RACE_HUMAN: return FOE_PEOPLED;
            case STOCK_RACE_MEKLAR: return FOE_SUREST;
            case STOCK_RACE_MRRSHAN: return FOE_STRONGEST;
            case STOCK_RACE_PSILON: return FOE_LEARNED;
            case STOCK_RACE_SAKKRA: return FOE_SETTLED;
            case STOCK_RACE_SILICOID: return FOE_WEAKEST;
            case STOCK_RACE_TRILARIAN: return FOE_OF_ALLY;
            default: return FOE_ANY;
        }
    }

    e_foe Reason(int16_t player, int16_t foe) { return race_habit::Old_Foes(player, foe) ? FOE_FEUD : Taste(player); }

    int16_t Foe(int16_t player, int16_t chosen, uint32_t spared) {
        const e_foe taste = Taste(player);
        if (!Enabled(player) || advisor::Against_Winner(static_cast<uint8_t>(player), static_cast<uint8_t>(chosen))) return chosen;
        int32_t worth[MAX_PLAYERS] = {};
        char field[MAX_PLAYERS + 1] = {};
        Weigh_(player, chosen, spared, worth, field);
        int16_t foe = chosen;
        int16_t feud = -1;
        for (int16_t other = 0; other < MOX::NUM_PLAYERS && other < MAX_PLAYERS; ++other) {
            if (worth[other] > 0 && race_habit::Old_Foes(player, other) && (feud < 0 || worth[other] > worth[feud])) feud = other;
        }
        if (feud >= 0) return feud;
        if (taste == FOE_ANY) return chosen;
        std::optional<int32_t> liked;
        for (int16_t other = 0; other < MOX::NUM_PLAYERS && other < MAX_PLAYERS; ++other) {
            if (worth[other] <= 0) continue;
            const std::optional<int32_t> liking = Liking_(player, other, taste);
            if (!liking || (liked && (*liking < *liked || (*liking == *liked && worth[other] <= worth[foe])))) continue;
            foe = other;
            liked = liking;
        }
        return foe;
    }

    s_sums War_By_Sums(int16_t player, int16_t foe) {
        s_sums sums;
        if (!Enabled(player) || !war_odds::Wars_By_Worth(player) || advisor::Against_Winner(static_cast<uint8_t>(player), static_cast<uint8_t>(foe))) return sums;
        int32_t worth[MAX_PLAYERS] = {};
        char field[MAX_PLAYERS + 1] = {};
        Weigh_(player, foe, 0, worth, field, false);
        int16_t best = foe;
        for (int16_t other = 0; other < MOX::NUM_PLAYERS && other < MAX_PLAYERS; ++other) {
            if (worth[other] > worth[best]) best = other;
        }
        sums.waits = worth[best] <= 0;
        if (sums.waits || best != foe) sums.foe = best;
        return sums;
    }

    std::string Field(int16_t player, int16_t chosen, uint32_t spared) {
        int32_t worth[MAX_PLAYERS] = {};
        char field[MAX_PLAYERS + 1] = {};
        Weigh_(player, chosen, spared, worth, field);
        return field;
    }

    e_foe Motive(int16_t declarer, int16_t target) {
        if (declarer < 0 || declarer >= MAX_PLAYERS || target < 0 || target >= MAX_PLAYERS || !Enabled(declarer)) return FOE_ANY;
        if (race_habit::Old_Foes(declarer, target)) return FOE_FEUD;
        const e_foe taste = Taste(declarer);
        if (taste == FOE_ANY || taste == FOE_SUREST) return FOE_ANY;
        const std::optional<int32_t> liking = Liking_(declarer, target, taste);
        if (!liking) return FOE_ANY;
        for (int16_t other = 0; other < MOX::NUM_PLAYERS && other < MAX_PLAYERS; ++other) {
            if (other == declarer || other == target || MOX::player[other].eliminated != 0 || MOX::player[declarer].contact[other] == 0) continue;
            const std::optional<int32_t> theirs = Liking_(declarer, other, taste);
            if (theirs && *theirs > *liking) return FOE_ANY;
        }
        return taste;
    }

    int32_t Liked_Percent(int16_t player, int16_t target) {
        const e_foe taste = Taste(player);
        const std::optional<int32_t> liking = Liking_(player, target, taste);
        int32_t others = 0, halves = 0;
        for (int16_t other = 0; other < MOX::NUM_PLAYERS && other < MAX_PLAYERS; ++other) {
            if (other == player || other == target || MOX::player[other].eliminated != 0 || MOX::player[player].contact[other] == 0) continue;
            const std::optional<int32_t> theirs = Liking_(player, other, taste);
            ++others;
            halves += liking > theirs ? 2 : liking == theirs ? 1 : 0;  // no reason at all ranks below any
        }
        return taste == FOE_ANY || others == 0 ? -1 : 50 * halves / others;
    }

    const char* Name(e_foe foe) {
        constexpr const char* NAMES[FOE_COUNT] = {"", "surest", "nearest", "strongest", "weakest", "learned", "peopled", "settled", "faithless",
            "embroiled", "of_ally", "feud", "paid"};
        return foe < FOE_COUNT ? NAMES[foe] : "";
    }

    int32_t Temper(int16_t player) {
        if (!Enabled(player) || prudence::seated == player) return 0;
        switch (MOX::player[player].personality) {
            case PLAYER_PERSONALITY_AGGRESSIVE:
            case PLAYER_PERSONALITY_RUTHLESS:
            case PLAYER_PERSONALITY_XENOPHOBIC: return TEMPER;
            case PLAYER_PERSONALITY_PACIFIST: return -TEMPER;
            default: return 0;
        }
    }

    double Warship_Share(int16_t player) {
        const uint8_t race = MOX::player[player].race;
        return (race == STOCK_RACE_ALKARI || race == STOCK_RACE_BULRATHI || race == STOCK_RACE_MRRSHAN) && Enabled(player) ? FAVOURITE : 1;
    }

    double Defence_Share(int16_t player) { return MOX::player[player].race == STOCK_RACE_SILICOID && Enabled(player) ? FAVOURITE : 1; }
} // namespace race_taste
