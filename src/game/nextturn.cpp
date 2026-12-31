#include "pch.h"

#include "game/decision_log.h"

#include "legacy_world.h"
#include "game/advisor.h"
#include "game/council_ai.h"
#include "game/loyalty.h"
#include "game/stability.h"
#include "game/crises.h"
#include "game/world_events.h"
#include "game/projects.h"
#include "game/wanderers.h"
#include "game/incidents.h"
#include "game/overtures.h"
#include "game/pirate_world.h"
#include "game/beasts.h"
#include "game/discoveries.h"
#include "game/heroes.h"
#include "game/moo_world.h"

#include "lua/lua_game.h"

namespace NEXTTURN {

    bool Validate_Turn_Inputs(const game::s_view* world) {
        if (const char* reason = AIDATA::Validate_Inputs(world)) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Cannot calculate next turn: %s", reason);
            AIDATA::Reset(&AIDATA::state);
            return false;
        }
        return true;
    }


    bool Next_Turn_Calc() {
        game::current = legacy_world::World();
        const auto* world = &game::current;
        if (!Validate_Turn_Inputs(world)) return false;
        if (MOX::game_type >= 0 && MOX::game_type <= 1) {
            EVENTS::Clear_Deferred_Monster_Event_Target();
            fields::Assign_Auto_Function(SCORE::nullsub, 1);
        }

        MSG_::Allocate_Msg_Slots();

        if (MOX::settings.xenons_exist != 0 && MOX::antarans.field6_0x3c == 0) {
            antarans::Antaran_Invasion_Check();
        }

        AIDATA::s_state* ai = &AIDATA::state;
        RUSS::Mox_Update();
        if (!AIDATA::Compute_AI_Data(ai, world)) return false;
        decision_log::Turn_Starts();
        advisor::Run_Turn(world);
        DIP_SCRN::Resolve_Delayed_Diplomacy_Orders();
        DIP_SCRN::Set_Opportunity_Attacks();
        diplomac::Clear_Diplomacy_Messages();
        npcdiplo::NPC_Diplomacy();
        diplomac::Diplomacy_Growth();
        aileader::Do_AI_Leaders(ai, world);
        AIBUILD::Compute_Empire_Building_Needs(ai, world);
        aidudes::All_Colony_AI(ai, world);
        AIMOVE::Move_All_AI(ai, world);
        COLONIZE::All_AI_Colonize();
        aitech::All_AI_Tech_Select(ai, world);
        decision_log::Turn_Is_Decided();
        RUSS::Mox_Update();
        maintain::Make_Scrap_Ships_Dead();
        REPORT::Initialize_Reports();
        TRADE::Process_Trade_And_Research_Agreements();
        SHIPMOVE::Move_All_Ships_Toward_Stars();
        spy::Resolve_Spies(ai->players.data());
        {
            orion2re::lua::game::s_authoritative_population_growth_scope
                population_growth_scope(
                    MOX::game_type != 2 && MOX::game_type != 3 ||
                    NETMOX::net.local_net_id != -1 &&
                        NETMOX::net.local_net_id ==
                            NETMOX::net.net_host_id);
            COLCALC::All_Colony_Calculations();
        }
        decision_log::Treasury_Before();
        COLCALC::Apply_All_Player_Changes();
        decision_log::Treasury_After();
        COLCALC::Apply_All_Colony_Changes();
        COLCALC::Do_Surrenders();
        AIDATA::Complete_Turn(ai);
        COMBFIND::Search_For_Battles();
        aitech::Apply_Evolutionary_Upgrades(world);
        EVENTS::Determine_Event();
        SHIPMOVE::Unmark_Just_Built_AI_Ships();
        ERICNET::Do_All_Ships_XP_Check();
        EVENTS::Event_Twiddle();
        // New events (off by default): modifiers, the bankruptcy scale, galaxy, empire and race events.
        world_events::Turn();
        // Heroes (off by default): a crisis manager, mind control, leaders' quirks, rival heroes.
        heroes::Turn();
        // World events (off by default): the pirate king, a fleet epidemic, a spy scandal.
        moo_world::Turn();
        // Research projects and wanderers (off by default): studies are checked, storms and traders move.
        projects::Turn();
        wanderers::Turn();
        // Incidents (off by default): a disease, a drug, a treasury, a deposit, a general, a governor.
        incidents::Turn();
        // Overtures (off by default): an outstretched hand, a leaked discovery, a mediator, paid offensives.
        overtures::Turn();
        // The pirate world (off by default): tribute, privateers, slavers, a syndicate, a smuggler, lairs and havens.
        pirate_world::Turn();
        // Beasts (off by default): harvesters, an ambush in a belt, a stolen flagship, a wormhole.
        beasts::Turn();
        // Discoveries (off by default): a power plant, symbionts, natives, vaults, tombs with guardians.
        discoveries::Turn();
        // Crises (off by default): checks of the choices made, follow-ups, new crises.
        crises::Turn();
        lostship::Lose_Out_Of_Range_Ships();
        COLCALC::Compute_Blockades();
        SETTLER::Move_Settlers();
        COLCALC::All_Colony_Calculations();
        SHIPMOVE::Allocate_New_Ship_Slots();
        OFFICER::Check_For_Officer_Level();
        OFFICER::Decrement_Officer_ETA();
        // Colony stability (off by default): worked out before the classic rebellion check.
        stability::Turn();
        // Leader loyalty (off by default): service, promotions, idleness and the empire's mood.
        loyalty::Turn();
        invasion::Check_All_Rebellions();
        INITSHIP::Repair_Ships_At_Colonies();
        COLONIZE::Allocate_New_Colony_Slots();
        CONTACT::Compute_Contacts();
        diplomac::Determine_First_Contacts();
        SHIPMOVE::Reset_Needless_Ignore_Combat_Ships_Flags();
        diplomac::Determine_Diplomacy_Messages();
        diplomac::End_Of_Turn_Diplomacy_Adjustments();

        // The original never convenes the council without a human player; gameplay
        // council_without_humans lets self-play reach a council victory (council_ai.h).
        if (MOX::game_type == 0 && (RUSS::all_ai_game == 0 || council::meetings_without_humans)) {
            council::Check_For_Council_Meeting();
        }

        uint8_t checked_players[MAX_PLAYERS] = {};
        for (int16_t checked_count = 0;
             checked_count < MOX::NUM_PLAYERS;
             ++checked_count) {
            int16_t unchecked_rank = (int16_t)game_random::Random(
                (uint32_t)(MOX::NUM_PLAYERS - checked_count));

            for (int16_t player_idx = 0;
                 player_idx < MOX::NUM_PLAYERS;
                 ++player_idx) {
                if (checked_players[player_idx] != 0) {
                    continue;
                }

                --unchecked_rank;
                if (unchecked_rank != 0) {
                    continue;
                }

                OFFICER::Random_Officer_Check(player_idx);
                checked_players[player_idx] = 1;
                break;
            }
        }

        MSG_::Add_Ongoing_Event_Msgs();

        if (capture::Check_Release_Version() == 0) {
            OFFICER::Assert_Marooned_Leaders();
        }

        BILL::Record_History();
        MOX::stardate++;

        if (MAINSCR::in_auto_next_turn_mode == 0) {
            mouse::Set_Mouse_List(&MOX::mouse_list_arrow, 1);
        }
        return true;
    }

} // namespace NEXTTURN