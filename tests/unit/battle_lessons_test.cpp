#include "pch.h"

#include "doctest/doctest.h"

#include "game/battle_lessons.h"
#include "game/cmbtfire.h"
#include "game/cmbtmis.h"
#include "game/serialization.h"
#include "game/techdata.h"

#include <memory>
#include <vector>

DOCTEST_TEST_SUITE("unit") {

namespace {
    lessons::s_record Record_(uint32_t possible, uint32_t dealt) {
        lessons::s_record r;
        r.possible[lessons::BEAM] = possible;
        r.dealt[lessons::BEAM] = dealt;
        r.ship_rounds = 12;
        r.ships = 3;
        r.shield_rounds = 4;
        r.rounds = 4;
        r.battles = 1;
        return r;
    }

    struct s_clean {
        s_clean() { lessons::Clear(); }
        ~s_clean() { lessons::Clear(); }
    };
} // namespace

DOCTEST_TEST_CASE("battle lessons: the damage of a volley past a shield") {
    const lessons::s_fighter_arms arms = {WEAPON_LASER_CANNON, WEAPON_NUCLEAR_BOMB};
    const s_tech_weapon_data& laser = TECHDATA::weapons[WEAPON_LASER_CANNON];
    const int32_t average = (laser.min_damage + laser.max_damage) * 5;  // tenths
    DOCTEST_CHECK(lessons::Volley_Damage({WEAPON_LASER_CANNON, 4, 0}, 0, arms) == 4 * average);
    DOCTEST_CHECK(lessons::Volley_Damage({WEAPON_LASER_CANNON, 4, 0}, 1, arms) == 4 * (average - 10));
    DOCTEST_CHECK(lessons::Volley_Damage({WEAPON_LASER_CANNON, 4, 0}, 50, arms) == 0);
    DOCTEST_CHECK(lessons::Volley_Damage({WEAPON_LASER_CANNON, 4, WEAPON_MOD_FLAG_SHIELD_PIERCING}, 50, arms) == 4 * average);
    DOCTEST_CHECK(lessons::Volley_Damage({WEAPON_LASER_CANNON, 4, WEAPON_MOD_FLAG_AUTO_FIRE}, 0, arms) == 12 * average);
    // Point defence and anti-missile rockets are a screen; bombs do nothing to ships.
    DOCTEST_CHECK(lessons::Volley_Damage({WEAPON_LASER_CANNON, 4, WEAPON_MOD_FLAG_POINT_DEFENSE}, 0, arms) == 0);
    DOCTEST_CHECK(lessons::Volley_Damage({WEAPON_ANTI_MISSILE_ROCKET, 4, 0}, 0, arms) == 0);
    DOCTEST_CHECK(lessons::Volley_Damage({WEAPON_NUCLEAR_BOMB, 4, 0}, 0, arms) == 0);
    DOCTEST_CHECK(lessons::Volley_Damage({0, 4, 0}, 0, arms) == 0);
    // Four craft in a bay, each with its shots.
    DOCTEST_CHECK(lessons::Volley_Damage({WEAPON_INTERCEPTOR, 1, 0}, 0, arms) > 0);
    DOCTEST_CHECK(lessons::Volley_Damage({WEAPON_NUCLEAR_MISSILE, 2, WEAPON_MOD_FLAG_MIRV}, 0, arms) ==
        4 * lessons::Volley_Damage({WEAPON_NUCLEAR_MISSILE, 2, 0}, 0, arms));
}

DOCTEST_TEST_CASE("battle lessons: the volleys of a battle") {
    DOCTEST_CHECK(lessons::Volley_Quarters(lessons::BEAM, 6, 0) == 24);
    DOCTEST_CHECK(lessons::Volley_Quarters(lessons::MISSILE, 6, 5) == 20);
    DOCTEST_CHECK(lessons::Volley_Quarters(lessons::MISSILE, 3, 5) == 12);
    DOCTEST_CHECK(lessons::Volley_Quarters(lessons::TORPEDO, 6, 0) == 12);
    DOCTEST_CHECK(lessons::Volley_Quarters(lessons::FIGHTER, 6, 0) == 6);
    DOCTEST_CHECK(lessons::Volley_Quarters(lessons::BEAM, 0, 0) == 0);
}

DOCTEST_TEST_CASE("battle lessons: the memory adds, halves before it overflows and fades") {
    s_clean clean;
    DOCTEST_CHECK(lessons::Empty());
    lessons::Add(1, 2, Record_(1000, 300));
    lessons::Add(1, 2, Record_(1000, 100));
    lessons::Add(1, 1, Record_(1000, 100));   // oneself and monsters are not remembered
    lessons::Add(1, 9, Record_(1000, 100));
    DOCTEST_CHECK(lessons::Record(1, 2).possible[lessons::BEAM] == 2000);
    DOCTEST_CHECK(lessons::Record(1, 2).dealt[lessons::BEAM] == 400);
    DOCTEST_CHECK(lessons::Record(1, 2).battles == 2);
    DOCTEST_CHECK(lessons::Record(2, 1).battles == 0);
    DOCTEST_CHECK(lessons::Record(1, 9).battles == 0);
    lessons::Fade(35011);
    DOCTEST_CHECK(lessons::Record(1, 2).dealt[lessons::BEAM] == 400);
    lessons::Fade(35010);
    DOCTEST_CHECK(lessons::Record(1, 2).dealt[lessons::BEAM] == 300);
    DOCTEST_CHECK(lessons::Record(1, 2).possible[lessons::BEAM] == 1500);

    lessons::Clear();
    lessons::Add(3, 4, Record_(lessons::LIMIT / 2, lessons::LIMIT / 4));
    lessons::Add(3, 4, Record_(lessons::LIMIT / 2, lessons::LIMIT / 4));
    lessons::Add(3, 4, Record_(1000, 0));
    DOCTEST_CHECK(lessons::Record(3, 4).possible[lessons::BEAM] == lessons::LIMIT / 2 + 1000);
    DOCTEST_CHECK(lessons::Record(3, 4).dealt[lessons::BEAM] == lessons::LIMIT / 4);
}

DOCTEST_TEST_CASE("battle lessons: the yield starts at the usual one and moves with the battles") {
    s_clean clean;
    DOCTEST_CHECK(lessons::Yield(lessons::BEAM, 1, 2) == lessons::USUAL_YIELD[lessons::BEAM]);
    DOCTEST_CHECK(lessons::Yield(lessons::BEAM, 1, -1) == lessons::USUAL_YIELD[lessons::BEAM]);
    DOCTEST_CHECK(lessons::Yield(-1, 1, 2) == 0);
    DOCTEST_CHECK(lessons::Seen_Shield(1, 2) == -1);
    DOCTEST_CHECK(lessons::Rival(1) == -1);
    lessons::Add(1, 2, Record_(1000, 900));
    const int32_t taught = lessons::Yield(lessons::BEAM, 1, 2);
    DOCTEST_CHECK(taught > lessons::USUAL_YIELD[lessons::BEAM]);
    DOCTEST_CHECK(taught < 900);
    // Battles with one rival teach a little about the others, and nothing to another empire.
    DOCTEST_CHECK(lessons::Yield(lessons::BEAM, 1, 3) > lessons::USUAL_YIELD[lessons::BEAM]);
    DOCTEST_CHECK(lessons::Yield(lessons::BEAM, 1, 3) < taught);
    DOCTEST_CHECK(lessons::Yield(lessons::BEAM, 3, 1) == lessons::USUAL_YIELD[lessons::BEAM]);
    for (int i = 0; i < 100; ++i) lessons::Add(1, 2, Record_(1000, 900));
    DOCTEST_CHECK(lessons::Yield(lessons::BEAM, 1, 2) > 850);
    DOCTEST_CHECK(lessons::Seen_Shield(1, 2) == 1);
    lessons::Add(1, 5, Record_(1000, 900));
    DOCTEST_CHECK(lessons::Rival(1) == 2);
    DOCTEST_CHECK(lessons::Battles(1) == 102);
}

DOCTEST_TEST_CASE("battle lessons: a design is weighed by what its weapons would do over a battle") {
    s_clean clean;
    const lessons::s_fighter_arms arms = {WEAPON_LASER_CANNON, WEAPON_NUCLEAR_BOMB};
    s_ship_design design = {};
    DOCTEST_CHECK(lessons::Main_Class(lessons::Power(design, 0, arms), 1, 2) == -1);
    DOCTEST_CHECK(lessons::Battle_Damage(lessons::Power(design, 0, arms), 1, 2) == 0);
    design.ship_weapon[0].type = WEAPON_LASER_CANNON;
    design.ship_weapon[0].count = 4;
    const lessons::s_power beams = lessons::Power(design, 0, arms);
    DOCTEST_CHECK(lessons::Main_Class(beams, 1, 2) == lessons::BEAM);
    DOCTEST_CHECK(lessons::Battle_Damage(beams, 1, 2) == lessons::Battle_Worth(beams, 1, 2));
    design.ship_weapon[1].type = WEAPON_NUCLEAR_MISSILE;
    design.ship_weapon[1].count = 8;
    design.ship_weapon[1].ammo = 5;
    const lessons::s_power both = lessons::Power(design, 0, arms);
    DOCTEST_CHECK(both.ammo == 5);
    DOCTEST_CHECK(lessons::Main_Class(both, 1, 2) == lessons::MISSILE);
    DOCTEST_CHECK(lessons::Battle_Damage(both, 1, 2) > lessons::Battle_Worth(both, 1, 2));
    // Missiles that the rival shoots down count less and less.
    lessons::s_record shot_down;
    shot_down.possible[lessons::MISSILE] = 1000;
    shot_down.battles = 1;
    for (int i = 0; i < 200; ++i) lessons::Add(1, 2, shot_down);
    DOCTEST_CHECK(lessons::Main_Class(both, 1, 2) == lessons::BEAM);
}

DOCTEST_TEST_CASE("battle lessons: the save section round-trips and refuses bad input") {
    s_clean clean;
    lessons::Add(1, 2, Record_(1000, 300));
    lessons::Add(7, 0, Record_(500, 20));
    std::vector<uint8_t> buffer(lessons::Save_Size());
    SERIAL::Writer_ writer(buffer.data(), static_cast<uint32_t>(buffer.size()), "test overflow");
    lessons::Write_Save(&writer);
    DOCTEST_REQUIRE(writer.Length() == buffer.size());

    lessons::Clear();
    std::string error;
    {
        SERIAL::Reader_ reader(buffer.data(), static_cast<uint32_t>(buffer.size()), "test underflow", true);
        DOCTEST_REQUIRE(lessons::Parse_Save(&reader, &error));
        DOCTEST_CHECK(lessons::Empty());   // parsing alone changes nothing
    }
    lessons::Commit_Save();
    DOCTEST_CHECK(lessons::Record(1, 2).dealt[lessons::BEAM] == 300);
    DOCTEST_CHECK(lessons::Record(7, 0).possible[lessons::BEAM] == 500);
    DOCTEST_CHECK(lessons::Record(7, 0).ships == 3);
    {
        SERIAL::Reader_ reader(buffer.data(), static_cast<uint32_t>(buffer.size() - 4), "test underflow", true);
        DOCTEST_CHECK_FALSE(lessons::Parse_Save(&reader, &error));
    }
    {
        std::vector<uint8_t> bad = buffer;
        bad[0] = 9;
        SERIAL::Reader_ reader(bad.data(), static_cast<uint32_t>(bad.size()), "test underflow", true);
        DOCTEST_CHECK_FALSE(lessons::Parse_Save(&reader, &error));
    }
    {
        std::vector<uint8_t> bad = buffer;
        for (int i = 2; i < 6; ++i) bad[i] = 0xFF;
        SERIAL::Reader_ reader(bad.data(), static_cast<uint32_t>(bad.size()), "test underflow", true);
        DOCTEST_CHECK_FALSE(lessons::Parse_Save(&reader, &error));
    }
    lessons::Commit_Save();   // nothing pending after a refusal
    DOCTEST_CHECK(lessons::Record(1, 2).dealt[lessons::BEAM] == 300);
}

} // DOCTEST_TEST_SUITE
