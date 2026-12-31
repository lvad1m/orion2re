#include "pch.h"

#include "game/raid_worth.h"

#include <algorithm>
#include <cmath>

#include "legacy_world.h"
#include "game/advisor.h"
#include "game/building_worth.h"
#include "game/colony_worth.h"
#include "game/troops_worth.h"
#include "game/war_odds.h"

namespace raid_worth {
    namespace {
        constexpr int32_t MOST_HITS = 400;
        constexpr double REGROWN = 0.9;      // of the horizon a killed colonist's work is missing (colcalc.cpp, the growth of 448 bombed colonies)
        constexpr double BLOCKADE = 0.5;     // of the work of farmers and workers (COLCALC::Colony_Job_Production)
        constexpr int32_t DAYS = 11;         // a raid is reckoned for so many days at most: the troops come within ten

        bool At_War_(int16_t a, int16_t b) { return MOX::player[a].treaty[b] >= 4 && MOX::player[a].treaty[b] <= 6; }

        double People_(int16_t player) { return std::max<double>(1, war_odds::Graph(player).people); }

        double Chance_(int16_t player) {
            double all = 0;
            for (int16_t i = 0; i < MOX::NUM_PLAYERS && i < MAX_PLAYERS; ++i) {
                if (MOX::player[i].eliminated == 0) all += std::pow(People_(i), WIN_POWER);
            }
            return all <= 0 ? 0 : std::pow(People_(player), WIN_POWER) / all;
        }

        // What the blockade takes a turn while no other empire holds one there.
        double Blockade_(int16_t player, int32_t colony) {
            const s_colony& c = MOX::colony[colony];
            const s_star_data& star = MOX::star[MOX::planet[c.planet].star_index];
            const uint8_t by = star.blockaded_by[c.owner];
            if ((by & ~(1 << player)) != 0) return 0;
            // It holds the star, with all the colonies this enemy has there.
            double work = 0;
            for (const int16_t planet : star.planet_index) {
                const int16_t other = planet < 0 ? int16_t{-1} : MOX::planet[planet].colony_index;
                if (other < 0 || MOX::colony[other].owner != c.owner || MOX::colony[other].outpost_flag != 0) continue;
                work += MOX::colony[other].production[ECON_INDUSTRY] + building_worth::Rates(player).food * MOX::colony[other].production[ECON_FOOD];
            }
            return by != 0 ? work : work * BLOCKADE;  // held already, the figures of the colonies are the halved ones
        }

        // The colony as a prize for whoever else fights this enemy: good for us when it goes from a strong hand to a weaker one, bad the other way.
        double Third_(int16_t player, int32_t colony) {
            const s_colony& c = MOX::colony[colony];
            s_star_data* const star = &MOX::star[MOX::planet[c.planet].star_index];
            double fleets = 0, sum = 0;
            for (int16_t i = 0; i < MOX::NUM_PLAYERS && i < MAX_PLAYERS; ++i) {
                if (i == player || i == c.owner || MOX::player[i].eliminated != 0 || !At_War_(i, c.owner) || !SHIPMOVE::Star_In_Normal_Range_Of_Player(star, i)) continue;
                const double fleet = std::max<double>(1, war_odds::Graph(i).fleet);
                fleets += fleet;
                sum += fleet * (Share(player, c.owner) - Share(player, i));
            }
            return fleets <= 0 ? 0 : THIRD_TAKES * colony_worth::Of_Enemy(player, c) * sum / fleets;
        }
    } // namespace

    bool Enabled(int16_t player) {
        return war_odds::Attacks_By_Worth(player) && building_worth::Seated(player, advisor::rules_raid_worth, advisor::raid_worth_scope);
    }

    double Share(int16_t player, int16_t foe) {
        return People_(player) / People_(foe) * Chance_(foe) / std::max(0.01, 1 - Chance_(player));
    }

    std::array<double, PLANETARY_SHIELD_COUNT> Ship_Hits(int32_t index) {
        std::array<double, PLANETARY_SHIELD_COUNT> hits{};
        s_ship_data& ship = MOX::ship[index];
        const int16_t owner = ship.owner;
        const auto mean = [](int32_t least, int32_t most) { return (least + most) / 2.0; };
        if (MOX::settings.strategic_combat_flag == 1) {
            // COMBAT::Strategic_Bombardment: three rounds of the arms its hull has, whatever its design says; the planet's shield stops nothing.
            const s_tech_hull_data& hull = TECHDATA::hull_data[ship.d.size];
            const s_tech_weapon_data& beam = TECHDATA::weapons[INITSHIP::Best_Beam_Weapon(owner)];
            const s_tech_weapon_data& missile = TECHDATA::weapons[INITSHIP::Best_Missile_Weapon(owner)];
            const s_tech_weapon_data& bomb = TECHDATA::weapons[INITSHIP::Best_Bomb_Weapon(owner)];
            int32_t aim = 0, beams = 0, both = 0, missiles = 0;
            for (int16_t i = 0; i < SPECIAL_COUNT; ++i) {
                if (struct_::Test_Bit_Field(ship.d.special_device_flags, i) == 0 || struct_::Test_Bit_Field(ship.special_device_damage_flags, i) != 0) continue;
                const int32_t bonus = TECHDATA::specials[i].strategic;
                switch (TECHDATA::specials[i].category) {
                    case SPECIAL_CATEGORY_BEAM_ACCURACY: aim = std::max(aim, bonus); break;
                    case SPECIAL_CATEGORY_BEAM_DAMAGE: beams = std::max(beams, bonus); break;
                    case SPECIAL_CATEGORY_MISSILE_DAMAGE: missiles = std::max(missiles, bonus); break;
                    case SPECIAL_CATEGORY_BEAM_MISSILE_DAMAGE: both = std::max(both, bonus); break;
                    default: break;
                }
            }
            const game::s_view world = legacy_world::World();
            const int32_t miss = std::clamp(40 - AIPOWER::Base_Generic_Ocv(&world, legacy_world::Player_Id(owner)) - aim, 1, 95);
            const double day = 3 * (hull.strat_beam * (101 - miss) / 100.0 * mean(beam.strat_min_damage, beam.strat_max_damage) * (100 + std::max(beams, both)) / 100
                + hull.strat_missile * missile.strat_max_damage * (100 + std::max(missiles, both)) / 100.0
                + hull.strat_bomb * mean(bomb.strat_min_damage, bomb.strat_max_damage));
            hits.fill(day / 40);
            return hits;
        }
        // COMBAT::Tactical_Bombardment: ten rounds of the ship's own arms, civilian armour of 100.
        constexpr int32_t ROUNDS = 10;
        constexpr int32_t NEEDED = 40;     // to hit: at a planet the distance is nothing
        int16_t defence = 0, evades = 0, attack = 0;
        INITSHIP::Get_Ship_Combat_Bonuses(static_cast<int16_t>(index), &defence, &evades, &attack);
        const double armour = std::max<int32_t>(1, CMBTFIRE::civilian_armor[0]);
        for (const s_ship_weapons& slot : ship.d.ship_weapon) {
            if (slot.type <= 0 || slot.type >= WEAPON_COUNT || slot.current_count <= 0) continue;
            const s_tech_weapon_data& weapon = TECHDATA::weapons[slot.type];
            if ((weapon.natural_mods & (WEAPON_NATURAL_FLAG_ANTI_SHIELD | WEAPON_NATURAL_FLAG_IGNORES_ARMOR_STRUCTURE)) != 0) continue;
            const double twice = (weapon.natural_mods & WEAPON_NATURAL_FLAG_EXTRA_STRUCTURAL_DAMAGE) != 0 ? 2 : 1;
            double least = weapon.min_damage, most = weapon.max_damage, shots = slot.current_count;
            switch (weapon.type) {
                case WEAPON_TYPE_BEAM: {  // CMBTFIRE::Fire_Beam_Weapon, roll by roll: small hits lose much to the halves and to the shield
                    const int32_t mount = (slot.specials & WEAPON_MOD_FLAG_HEAVY_MOUNT) != 0 ? 150 : (slot.specials & WEAPON_MOD_FLAG_POINT_DEFENSE) != 0 ? 50 : 100;
                    const bool volley = (slot.specials & WEAPON_MOD_FLAG_AUTO_FIRE) != 0;
                    const int32_t aim = attack + 20 - MOX::crew_data[CREW_QUALITY_REGULAR].defense - (volley ? 20 : 0);  // a planet does not move
                    const int32_t low = std::max(1, (weapon.min_damage * mount + 50) / 100), high = std::max(low, (weapon.max_damage * mount + 50) / 100);
                    for (int32_t roll = 1; roll <= 100; ++roll) {
                        const int32_t sum = roll > 95 ? 100 : std::min(100, roll + aim);
                        if (sum < NEEDED) continue;
                        const int32_t hit = std::min(high, (sum - NEEDED) * (high - low + 1) / (100 - NEEDED) + low) / 2;  // at a planet the half of it
                        for (int32_t shield = 0; shield < PLANETARY_SHIELD_COUNT; ++shield) {
                            hits[shield] += shots * ROUNDS * (volley ? 3 : 1) * std::max(0, hit - TECHDATA::planetary_shields[shield].absorption) * twice / armour / 100;
                        }
                    }
                    continue;
                }
                case WEAPON_TYPE_MISSILE:
                    least = most;
                    shots *= std::min<int32_t>(ROUNDS, weapon.ammo) * ((slot.specials & WEAPON_MOD_FLAG_MIRV) != 0 ? 4 : 1);
                    break;
                case WEAPON_TYPE_TORPEDO:
                    least = most = most / 2;
                    shots *= ROUNDS / std::max<int32_t>(1, weapon.ammo);
                    break;
                case WEAPON_TYPE_BOMB:
                    shots *= std::min<int32_t>(ROUNDS, weapon.ammo);
                    break;
                case WEAPON_TYPE_FIGHTER: {  // they come once, with a bomb each
                    if (slot.type != WEAPON_BOMBER && slot.type != WEAPON_HEAVY_FIGHTER) continue;
                    const s_tech_weapon_data& bomb = TECHDATA::weapons[INITSHIP::Best_Bomb_Weapon(owner)];
                    least = bomb.min_damage, most = bomb.max_damage;
                    shots *= 4;
                    break;
                }
                default: continue;
            }
            for (int32_t shield = 0; shield < PLANETARY_SHIELD_COUNT; ++shield) {
                const double stops = TECHDATA::planetary_shields[shield].absorption;
                const double through = most <= stops ? 0 : least >= stops ? (least + most) / 2 - stops : (most - stops) * (most - stops) / 2 / (most - least);
                hits[shield] += shots * through * twice / armour;
            }
        }
        return hits;
    }

    double Damage(int16_t player, int32_t colony, double hits, int32_t days) {
        s_colony& c = MOX::colony[colony];
        const double whole = colony_worth::Of_Enemy(player, c);
        if (c.outpost_flag != 0) return whole;  // it falls with its sky
        const double head = c.n_pops == 0 ? 0 : building_worth::Makes(player, c) / c.n_pops * REGROWN * advisor::building_horizon;
        double buildings = 0, price = 0;
        for (int16_t i = BUILDING_NO_BUILDING + 1; i < BUILDING_COUNT; ++i) {
            if (c.buildings[i] == 0 || i == BUILDING_CAPITOL || i == BUILDING_BATTLESTATION || i == BUILDING_STAR_BASE || i == BUILDING_STAR_FORTRESS) continue;
            ++buildings;
            price += COLCALC::Colony_Product_Cost(&c, i);
        }
        const double each = buildings <= 0 ? 0 : price / buildings, built = buildings, lived = c.n_pops;
        double people = c.n_pops, marines = c.military[0], tanks = c.military[1];
        const double work = c.production_spent != 0 ? 1 : 0;
        // BOMB::Resolve_Bomb_Hit: what one of them takes.
        const s_player& owner = MOX::player[c.owner];
        const int32_t heavy = owner.traits[TRAIT_HEAVY_G_WORLD] != 0 ? 1 : 0;
        const int32_t marine = 1 + (owner.tech_applications[TECH_APP_POWERED_ARMOR] == TECH_RESEARCH_STATUS_RESEARCHED ? 1 : 0) + heavy;
        const int32_t tank = 2 + (owner.tech_applications[TECH_APP_BATTLEOIDS] == TECH_RESEARCH_STATUS_RESEARCHED ? 1 : 0) + heavy;
        // The game counts whole hits, so half of one is lost a day; a ship too weak for one does nothing, however long it stays.
        const double all = std::min<double>(MOST_HITS, std::max(0.0, hits - 0.5) * days);
        // The last colonist is spared while the enemy has other colonies and this is the only one in range (COMBFIND), or troops are here.
        const bool spared = lived <= 1 + all && COMBFIND::N_Enemy_Stars_In_Range(player, c.owner) < 2 && COMBFIND::N_Enemy_Stars(c.owner) != 1;
        if (spared && lived <= 1) return 0;
        const auto done = [&] { return (lived - people) * head + (built - buildings) * each; };
        // visits[h]: the chance that the bombs aim at something with h hits left. Too few for what they aim at end the day (BOMB::Apply_Bomb_Hits).
        std::array<double, MOST_HITS + 2> visits{};
        const int32_t whole_hits = static_cast<int32_t>(all);
        visits[whole_hits] = 1 - (all - whole_hits);
        visits[whole_hits + 1] = all - whole_hits;
        for (int32_t left = whole_hits + 1; left > 0; --left) {
            if (visits[left] <= 0) continue;
            if (people <= 1 && spared) break;  // the fleet stops there, whatever else still stands
            const double mortal = people > 1 ? people : 0, targets = mortal + marines + tanks + buildings + work;
            if (targets < 1) {  // the last one, hidden from the bombs until nothing else is left, takes a hit for every hundred of the round-off
                const int32_t race = c.pop[0] & 0xF;  // it grows from day to day, often as fast as a weak ship hits
                const int32_t takes = lived < 1 ? 1 : 1 + std::max(0, c.pop_roundoff[race] + (days - 1) * std::max<int32_t>(0, c.pop_growth[race]) - 1) / 100;
                return left < takes ? done() : std::max(whole, done());
            }
            const auto fall = [&](double of_these, int32_t takes) {
                if (left < takes) return 0.0;
                const double fallen = visits[left] * of_these / targets;
                visits[left - takes] += fallen;
                return fallen;
            };
            const double killed = fall(mortal, 1), razed = fall(buildings, 1), shot = fall(marines, marine), burnt = fall(tanks, tank);
            fall(work, 1);
            if (people > 1) people = std::max(1.0, people - killed);
            buildings -= razed;
            marines -= shot;
            tanks -= burnt;
        }
        return done();
    }

    double Stay(int16_t player, int32_t colony, double hits) {
        return Share(player, MOX::colony[colony].owner) * (Damage(player, colony, hits, 1) + Blockade_(player, colony));
    }

    double Go(int16_t player, int32_t colony, double hits, int32_t turns, const war_odds::s_battle& battle, double cost, const troops_worth::s_landing& landing) {
        const double share = Share(player, MOX::colony[colony].owner), blockade = Blockade_(player, colony), third = Third_(player, colony);
        double best = 0;
        for (int32_t day = 1; day <= DAYS; ++day) {
            const double gain = battle.win * (share * (Damage(player, colony, hits, day) + blockade * day) + third + (day > landing.turns ? landing.worth : 0) - battle.lost * cost) - (1 - battle.win) * cost;
            best = std::max(best, gain / (turns + day));
        }
        return best;
    }
} // namespace raid_worth
