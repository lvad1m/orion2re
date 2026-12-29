#pragma once

#include "world_view.h"
#include "game/advisor_intel.h"
#include <cstdint>

struct s_tech_specials_data;

namespace aidesign {

    enum e_ship_design_allocation_profile {
        SHIP_DESIGN_ALLOCATION_STANDARD_BEAM_MISSILE_X2,
        SHIP_DESIGN_ALLOCATION_HYBRID_BEAM_CARRIER,
        SHIP_DESIGN_ALLOCATION_HYBRID_BEAM_MISSILE_X5,
        SHIP_DESIGN_ALLOCATION_STANDARD_MISSILE_X10,
        SHIP_DESIGN_ALLOCATION_STANDARD_CARRIER,
        SHIP_DESIGN_ALLOCATION_SPECIAL_DEVICE,
        SHIP_DESIGN_ALLOCATION_SPECIAL_WEAPON,
        SHIP_DESIGN_ALLOCATION_SPECIAL_WEAPON_2,
        SHIP_DESIGN_ALLOCATION_PROFILE_COUNT,
    };

    struct s_allocation_profile {
        int16_t theme_special;
        int16_t beam_special;
        int16_t missile_special;
        int16_t defense_special;
        int16_t special_weapon;
        int16_t special_device;
        int16_t fighters;
        int16_t missile_weapon;
        int16_t heavy_beams;
        int16_t beams;
        int16_t point_defense_beams;
        int16_t bombs;
    };

    struct s_ship_design_allocations {
        s_allocation_profile profiles
            [SHIP_DESIGN_ALLOCATION_PROFILE_COUNT][SHIP_SIZE_COUNT];
    };

    struct s_ship_defense_priority {
        s_spcl human_non_beams[19];
        s_spcl human_beams[19];
    };

    struct s_ship_special_priority {
        s_spcl bio_weapon[5];
        s_spcl capture[5];
        s_spcl cloaking[3];
        s_spcl beam_defense[4];
        s_spcl missile_defense[8];
        s_spcl armor[3];
        s_spcl shield[3];
        s_spcl beam_offense[7];
        s_spcl missile_offense[2];
        s_spcl special_weapon[5];
    };

    struct s_ship_design_config {
        s_ship_special_priority special_priority;
        s_spcl special_device_priority[12];
        s_ship_defense_priority defense_priority;
    };

    extern const s_ship_design_allocations default_ship_design_allocations;

    inline constexpr int16_t MIN_WEAPON_COUNTS[SHIP_SIZE_COUNT] = {1, 2, 3, 5, 7, 10};
    inline constexpr int32_t DESIGN_WEAPON_CODE_COUNT = WEAPON_TRACTOR_BEAM + 1;

    struct s_rules {
        bool allow_stealth_field = false;
        uint8_t black_hole_generator_chance = 3;
        uint8_t stellar_converter_chance = 3;
        s_ship_design_config priorities = {};
        s_ship_design_allocations allocations = default_ship_design_allocations;
    };

    extern s_rules rules;

    /**
     * Adds legal learned specials or special weapons to a ship design until the available space is exhausted.
     * @param list Special-item table to scan.
     * @param count Number of entries in the table.
     * @param player_idx Player whose unlocked tech is used.
     * @param design Ship design being populated.
     * @param space Available space budget for additions.
     * @param weapon_index_ptr In/out weapon slot index for added weapon entries.
     */
    // Intel memory (advisor rules_seen_ships): the defensive-special table with the answer to
    // `threat` moved to the front (items of the answer missing from `base` are added) and the
    // rest of `base` in its order. `out` holds SEEN_DEFENSE_TABLE_CAPACITY items. Returns the
    // item count; SEEN_THREAT_NONE gives `base` unchanged.
    constexpr int16_t DEFENSE_TABLE_SIZE = 19;
    constexpr int16_t SEEN_DEFENSE_TABLE_CAPACITY = DEFENSE_TABLE_SIZE + 8;
    int16_t Seen_Defense_Table(advisor::e_seen_threat threat, const struct s_spcl* base, int16_t base_count, struct s_spcl* out);

    int32_t Add_Specials_To_Design(const game::s_view* world, const struct s_spcl* list, int16_t count, game::id_player player_idx, struct s_ship_design* design, int32_t space, int16_t* weapon_index_ptr);

    /**
     * Adds specials that match the player's current ship-special theme.
     * @param player_idx Player whose theme is applied.
     * @param design Ship design being populated.
     * @param space Available space budget for additions.
     * @param weapon_index_ptr In/out weapon slot index for added weapon entries.
     */
    int32_t Add_Theme_Special_To_Design(const game::s_view* world, game::id_player player_idx, struct s_ship_design* design, int32_t space, int16_t* weapon_index_ptr);

    /**
     * Chooses an AI ship-class template for the player's next auto-designed hull.
     * @param player_idx Player requesting the design.
     */
    int16_t Get_Ship_Class(const game::s_view* world, game::id_player player_idx);

    /**
     * Reports whether the player has access to any fighter-bay weapon.
     * @param player Player to inspect.
     */
    int16_t __cdecl Fighters_Available(const s_player* player);

    /**
     * Reports whether the player has access to any special offensive weapon.
     * @param player Player to inspect.
     */
    int16_t __cdecl Special_Weapons_Available(const s_player* player);

    /**
     * Reports whether the player has access to any themed special device entry.
     * @param priorities Special-device priority list.
     * @param player Player to inspect.
     */
    int16_t __cdecl Special_Devices_Available(const s_ship_design_config* priorities, const s_player* player);

    /**
     * Returns the best AI-group value the player has reached for a technology category.
     * @param player Player whose tech is inspected.
     * @param tech_type AI-group category to compare.
     */
    int16_t __cdecl Get_Competition_Player_Tech_Values(const s_player* player, int16_t tech_type);

    /**
     * Compares beam technology against competing weapon technology for the supplied player.
     */
    bool __cdecl Best_Weapons_Are_Beams(const s_player* player);

    /**
     * Fills weapon slots with the best available fighter-bay weapon for the allotted space.
     * @param player_idx Player whose tech is used.
     * @param design Ship design being populated.
     * @param weapon_index_ptr In/out weapon slot index for added entries.
     * @param space Available space budget for fighters.
     */
    int32_t Add_Fighters_To_Design(const game::s_view* world, game::id_player player_idx, struct s_ship_design* design, int16_t* weapon_index_ptr, int32_t space);

    /**
     * Adds one class of beam weapon using the selected beam modifications for the hull.
     * @param player_idx Player whose tech is used.
     * @param design Ship design being populated.
     * @param weapon_index_ptr In/out weapon slot index for added entries.
     * @param space Available space budget for beams.
     * @param weapon_class Beam role selector for point defense, standard, or heavy beams.
     */
    int32_t Add_Beam_Weapon_To_Design(const game::s_view* world, game::id_player player_idx, struct s_ship_design* design, int16_t* weapon_index_ptr, int32_t space, int16_t weapon_class);

    /**
     * Chooses up to three beam weapon configurations and firing arcs for the hull.
     * @param player_idx Player whose tech is used.
     * @param hull_size Hull size being configured.
     * @param type0 Out point-defense beam weapon id.
     * @param spec0 Out point-defense beam modifiers.
     * @param arc0 Out point-defense firing arc.
     * @param type1 Out main beam weapon id.
     * @param spec1 Out main beam modifiers.
     * @param arc1 Out main beam firing arc.
     * @param type2 Out heavy beam weapon id.
     * @param spec2 Out heavy beam modifiers.
     * @param arc2 Out heavy beam firing arc.
     */
    void Determine_Beam_Weapon_Modifications(const game::s_view* world, game::id_player player_idx, int16_t hull_size, int16_t* type0, int16_t* spec0, int16_t* arc0, int16_t* type1, int16_t* spec1, int16_t* arc1, int16_t* type2, int16_t* spec2, int16_t* arc2);

    /**
     * Chooses a missile weapon, its modifiers, and an ammo count that fit the current budget.
     * @param player_idx Player whose tech is used.
     * @param out_weapon_id Out selected missile weapon id.
     * @param out_weapon_mods Out selected missile modifiers.
     * @param weapon_count_table_idx Hull-size index for minimum missile counts.
     * @param available_space Space budget for the missile weapon.
     * @param out_weapon_count In/out ammo count for the selected missile.
     */
    void Determine_Missile_Weapon_Modifications(
        const game::s_view* world,
        game::id_player player_idx,
        uint16_t* out_weapon_id,
        uint16_t* out_weapon_mods,
        int16_t weapon_count_table_idx,
        int32_t available_space,
        int16_t* out_weapon_count);

    /**
     * Adds a missile weapon loadout to the current design.
     * @param player_idx Player whose tech is used.
     * @param design Ship design being populated.
     * @param weapon_index_ptr In/out weapon slot index for added entries.
     * @param space Available space budget for missiles.
     * @param ammo Requested ammo setting before budget adjustments.
     */
    int32_t Add_Missile_Weapon_To_Design(const game::s_view* world, game::id_player player_idx, struct s_ship_design* design, int16_t* weapon_index_ptr, int32_t space, int16_t ammo);

    /**
     * Chooses the bomb weapon that best matches the player's tech and the current opposition.
     * @param player_idx Player whose tech is used.
     * @param bomb_type Out selected bomb weapon id.
     */
    void Determine_Bomb_Weapon(const game::s_view* world, game::id_player player_idx, int16_t* bomb_type);

    /**
     * Adds bomb weapons to the current design until the allotted space is consumed.
     * @param player_idx Player whose tech is used.
     * @param design Ship design being populated.
     * @param weapon_slot_idx In/out weapon slot index for added entries.
     * @param space_available Available space budget for bombs.
     */
    int32_t Add_Bomb_Weapon_To_Design(const game::s_view* world, game::id_player player_idx, struct s_ship_design* design, int16_t* weapon_slot_idx, int32_t space_available);

    /**
     * Builds an automated ship design for the selected player and hull.
     * @param player_idx Player receiving the design.
     * @param design Output ship design structure.
     * @param hull_idx Hull size/type index to build.
     */
    void Auto_Design_Ship(const game::s_view* world, game::id_player player_idx, s_ship_design* design, int16_t hull_idx);
    // advisor rules_battle_lessons: the kind of design whose weapons would do the most damage to `enemy` over a battle for
    // the money, by the yields of past battles (battle_lessons.h); `drawn`, the kind the dice gave, while the rule is off.
    int16_t Lesson_Class(const game::s_view* world, game::id_player player_idx, int16_t hull_idx, int16_t enemy, int16_t drawn);
    constexpr int16_t DESIGN_CLASS_SCOUT = 7;
    // What goes aboard a warship before its kind's table of shares, and whether the table's defensive devices follow.
    struct s_fit {
        const struct s_spcl* first = nullptr;
        int16_t first_count = 0;
        bool defense = true;
    };
    // The devices that proved worth their space on the proving ground against every kind of arms (advisor rules_devices,
    // docs/LocalLLM/tactical.md 5a): the reinforced hull, then the heavy armor. Nothing first without the rule.
    s_fit Proven_Fit();
    s_fit Usual_Fit(int16_t player);
    // The two halves of it: whether the player has the weapons for a kind of design (e_ship_design_allocation), and the
    // design of a given kind (7: a scout). `named` false: a trial that nobody builds; the name is read from the disk, which takes
    // twenty times as long as the design. The draw for the picture is made either way.
    bool Class_Available(const game::s_view* world, game::id_player player_idx, int16_t ship_class);
    void Design_Ship_Of_Class(const game::s_view* world, game::id_player player_idx, s_ship_design* design, int16_t hull_idx,
        int16_t ship_class, const s_fit* fit = nullptr, bool named = true);

    /**
     * Checks whether a special can be added without violating exclusion rules on the design.
     * @param design Ship design being inspected.
     * @param tech_id Special id to validate.
     */
    int16_t __cdecl Special_Legal_For_Design(const s_tech_specials_data* specials, const s_ship_design* design, int16_t tech_id);
} // namespace aidesign