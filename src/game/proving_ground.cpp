#include "pch.h"

#include "game/proving_ground.h"

#include "game/advisor.h"
#include "game/aidesign.h"
#include "game/battle_lessons.h"
#include "game/combinit.h"
#include "game/random.h"
#include "game/tactical_battles.h"
#include "game/techdata.h"
#include "game/timer.h"
#include "legacy_world.h"

#include <SDL3/SDL_log.h>

#include <vector>

namespace proving_ground {

    namespace {
        constexpr int32_t RIVAL_SHIPS = 6;
        constexpr int32_t MOST_SHIPS = 20;
        constexpr int16_t OWN_CHOICE = 8;
        constexpr int16_t OWN_CHOICE_TAUGHT = 9;
        constexpr int16_t FITS = 10;       // the kind the lessons choose: + 0 as the original fits it, + 1 the proven devices first,
                                           // + 2 those and no other defensive device
        constexpr int16_t DEVICES = 100;   // + the device: that kind with the device aboard; + 0: without
        constexpr int16_t HULLS[] = {HULL_DESTROYER, HULL_BATTLESHIP};

        struct s_fleet {
            std::vector<s_ship_design> ships;
            int32_t cost = 0;
        };

        void Join_(s_fleet* fleet, const s_ship_design& design) {
            fleet->ships.push_back(design);
            fleet->cost += design.cost;
        }

        void Launch_(const s_fleet& fleet, int8_t owner, int16_t star, std::vector<int16_t>* slots) {
            for (const s_ship_design& design : fleet.ships) {
                s_ship_data& ship = MOX::ship[MOX::NUM_SHIPS];
                ship = s_ship_data{};
                ship.d = design;
                ship.owner = owner;
                ship.location = star;
                ship.x = MOX::star[star].x;
                ship.y = MOX::star[star].y;
                ship.officer_index = -1;
                ship.crew_quality = CREW_QUALITY_REGULAR;
                slots->push_back(MOX::NUM_SHIPS++);
            }
        }

        int32_t Shield_(const s_fleet& fleet) {
            int32_t sum = 0;
            for (const s_ship_design& design : fleet.ships) sum += TECHDATA::shields[design.shield_type].shield_class;
            const int32_t n = static_cast<int32_t>(fleet.ships.size());
            return n > 0 ? (sum + n / 2) / n : 0;
        }

        lessons::s_power Power_(const s_fleet& fleet, int16_t owner, int32_t shield) {
            lessons::s_power power;
            const lessons::s_fighter_arms arms = {INITSHIP::Best_Point_Defense_Weapon(owner), INITSHIP::Best_Bomb_Weapon(owner)};
            for (const s_ship_design& design : fleet.ships) {
                const lessons::s_power one = lessons::Power(design, shield, arms);
                for (int32_t c = 0; c < lessons::WEAPON_CLASSES; ++c) power.volley[c] += one.volley[c];
                power.ammo = std::max(power.ammo, one.ammo);
                power.screen += one.screen;
            }
            return power;
        }

        void Duel_(int16_t player, int16_t rival, int16_t hull, int16_t design_class, const s_fleet& own, const s_fleet& other,
            bool attacks, int16_t star) {
            MOX::NUM_SHIPS = 0;
            std::vector<int16_t> own_slots;
            std::vector<int16_t> other_slots;
            Launch_(own, static_cast<int8_t>(player), star, &own_slots);
            Launch_(other, static_cast<int8_t>(rival), star, &other_slots);
            std::vector<int16_t>& first = attacks ? own_slots : other_slots;
            std::vector<int16_t>& second = attacks ? other_slots : own_slots;
            timer::headless = true;
            const int16_t result = COMBINIT::Tactical_Combat(first.data(), static_cast<int16_t>(first.size()), second.data(),
                static_cast<int16_t>(second.size()), star, -1, 0);
            timer::headless = false;
            const tacbattle::s_fleet own_left =
                tacbattle::Count_Survivors(own_slots.data(), static_cast<int16_t>(own_slots.size()), player);
            const tacbattle::s_fleet other_left =
                tacbattle::Count_Survivors(other_slots.data(), static_cast<int16_t>(other_slots.size()), rival);
            const lessons::s_power p = Power_(own, player, Shield_(other));
            const lessons::s_power q = Power_(other, rival, Shield_(own));
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                "duel: stardate %d, player %d, rival %d, hull %d, class %d, attacks %d, ships %d cost %d left %d, rival ships %d cost %d "
                "left %d, result %d, rounds %d, volley %d %d %d %d ammo %d screen %d, rival volley %d %d %d %d ammo %d screen %d, shields %d %d",
                (int)MOX::stardate, (int)player, (int)rival, (int)hull, (int)design_class, attacks ? 1 : 0, (int)own.ships.size(),
                (int)own.cost, (int)own_left.cost, (int)other.ships.size(), (int)other.cost, (int)other_left.cost, (int)result,
                (int)tacbattle::last_rounds, (int)p.volley[0], (int)p.volley[1], (int)p.volley[2], (int)p.volley[4], (int)p.ammo,
                (int)p.screen, (int)q.volley[0], (int)q.volley[1], (int)q.volley[2], (int)q.volley[4], (int)q.ammo, (int)q.screen,
                (int)Shield_(own), (int)Shield_(other));
        }
    } // namespace

    void Run(bool devices) {
        const game::s_view* world = &game::current;
        for (int16_t player = 0; player < MOX::NUM_PLAYERS && player < MAX_PLAYERS; ++player) {
            if (MOX::player[player].eliminated != 0) continue;
            int16_t rival = player;
            do {
                rival = static_cast<int16_t>((rival + 1) % MOX::NUM_PLAYERS);
            } while (rival != player && MOX::player[rival].eliminated != 0);
            if (rival == player) return;
            const int16_t star = MOX::player[player].home_planet_id >= 0 ? MOX::planet[MOX::player[player].home_planet_id].star_index : 0;
            for (const int16_t hull : HULLS) {
                s_fleet other;
                const bool lessons_on = advisor::rules_battle_lessons;
                advisor::rules_battle_lessons = false;   // the rival is the computer as it was: the dice
                for (int32_t i = 0; i < RIVAL_SHIPS; ++i) {
                    s_ship_design design;
                    aidesign::Auto_Design_Ship(world, legacy_world::Player_Id(rival), &design, hull);
                    Join_(&other, design);
                }
                advisor::rules_battle_lessons = lessons_on;
                const auto fight = [&](int16_t design_class, const s_fleet& own) {
                    if (own.ships.empty()) return;
                    Duel_(player, rival, hull, design_class, own, other, true, star);
                    Duel_(player, rival, hull, design_class, own, other, false, star);
                };
                // The game's own choice, before and after the duels taught it something.
                const auto own_choice = [&] {
                    s_fleet own;
                    while (own.cost < other.cost && static_cast<int32_t>(own.ships.size()) < MOST_SHIPS) {
                        s_ship_design design;
                        aidesign::Auto_Design_Ship(world, legacy_world::Player_Id(player), &design, hull);
                        if (design.cost <= 0 || own.cost + design.cost / 2 > other.cost) break;
                        Join_(&own, design);
                    }
                    return own;
                };
                fight(OWN_CHOICE, own_choice());
                for (int16_t design_class = 0; design_class <= aidesign::SHIP_DESIGN_ALLOCATION_SPECIAL_WEAPON; ++design_class) {
                    if (!aidesign::Class_Available(world, legacy_world::Player_Id(player), design_class)) continue;
                    s_ship_design design;
                    aidesign::Design_Ship_Of_Class(world, legacy_world::Player_Id(player), &design, hull, design_class);
                    if (design.cost <= 0) continue;
                    s_fleet own;
                    const int32_t count = std::clamp((other.cost + design.cost / 2) / design.cost, 1, MOST_SHIPS);
                    for (int32_t i = 0; i < count; ++i) Join_(&own, design);
                    fight(design_class, own);
                }
                fight(OWN_CHOICE_TAUGHT, own_choice());
                const int16_t kind = aidesign::Lesson_Class(world, legacy_world::Player_Id(player), hull, rival, 0);
                const uint32_t seed = game_random::Get_Random_Seed();
                const auto fleet_of = [&other](const s_ship_design& design) {
                    s_fleet own;
                    if (design.cost <= 0) return own;
                    const int32_t count = std::clamp((other.cost + design.cost / 2) / design.cost, 1, MOST_SHIPS);
                    for (int32_t i = 0; i < count; ++i) Join_(&own, design);
                    return own;
                };
                aidesign::s_fit fits[3];
                fits[1] = aidesign::Proven_Fit();
                fits[2] = fits[1];
                fits[2].defense = false;
                for (int16_t i = 0; i < 3; ++i) {
                    game_random::Set_Random_Seed(seed);   // the same draws for every fit
                    s_ship_design design;
                    aidesign::Design_Ship_Of_Class(world, legacy_world::Player_Id(player), &design, hull, kind, &fits[i]);
                    fight(static_cast<int16_t>(FITS + i), fleet_of(design));
                }
                if (!devices) continue;
                // What each device is worth to that kind of ship.
                const aidesign::s_fit bare;
                s_ship_design plain;
                game_random::Set_Random_Seed(seed);
                aidesign::Design_Ship_Of_Class(world, legacy_world::Player_Id(player), &plain, hull, kind, &bare);
                for (int16_t device = 0; device < SPECIAL_COUNT; ++device) {
                    const auto aboard = [device](const s_ship_design& design) {
                        return ((design.special_device_flags[device >> 3] >> (device & 7)) & 1) != 0;
                    };
                    if (device != 0 && aboard(plain)) continue;
                    game_random::Set_Random_Seed(seed);
                    const s_spcl first = {device, AI_SPECIAL_ITEM_SPECIAL};
                    const aidesign::s_fit fit = {.first = &first, .first_count = static_cast<int16_t>(device != 0 ? 1 : 0)};
                    s_ship_design design;
                    aidesign::Design_Ship_Of_Class(world, legacy_world::Player_Id(player), &design, hull, kind, &fit);
                    if (device != 0 && !aboard(design)) continue;
                    const s_fleet own = fleet_of(design);
                    fight(static_cast<int16_t>(DEVICES + device), own);
                    if (device == 0) fight(DEVICES, own);   // everything is compared with it: twice the battles
                }
            }
        }
    }

} // namespace proving_ground
