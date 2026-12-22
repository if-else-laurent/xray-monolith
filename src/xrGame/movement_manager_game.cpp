////////////////////////////////////////////////////////////////////////////
//	Module 		: movement_manager_game.cpp
//	Created 	: 03.12.2003
//  Modified 	: 03.12.2003
//	Author		: Dmitriy Iassenev
//	Description : Movement manager for game paths
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "movement_manager.h"
#include "alife_simulator.h"
#include "alife_graph_registry.h"
#include "alife_level_registry.h"
#include "profiler.h"
#include "game_location_selector.h"
#include "game_path_manager.h"
#include "level_location_selector.h"
#include "level_path_manager.h"
#include "detail_path_manager.h"
#include "ai_object_location.h"
#include "custommonster.h"
#include "level_path_builder.h"
#include "detail_path_builder.h"
#include "mt_config.h"
#include "../xrEngine/IGame_Level.h"
#include "../../script_game_object.h"

void CMovementManager::show_game_path_info()
{
	Msg("! Cannot build GAME path! (object %s)", *object().cName());
	Msg("! CURRENT LEVEL : %s", *Level().name());
	Fvector temp = ai().game_graph().vertex(object().ai_location().game_vertex_id())->level_point();
	Msg("! CURRENT game point position : [%f][%f][%f]",VPUSH(temp));
	const GameGraph::CVertex* vertex = ai().game_graph().vertex(game_dest_vertex_id());
	Msg("! TARGET LEVEL : %s", *ai().game_graph().header().level(vertex->level_id()).name());
	temp = vertex->level_point();
	Msg("! TARGET  game point position : [%f][%f][%f]",VPUSH(temp));
	const u8* target_vertex_type = ai().game_graph().vertex(game_dest_vertex_id())->vertex_type();
	Msg(
		"! Target point mask [%d][%d][%d][%d]",
		target_vertex_type[0],
		target_vertex_type[1],
		target_vertex_type[2],
		target_vertex_type[3]
	);

	Msg("! Object masks (%d) :", m_location_manager->vertex_types().size());

	typedef GameGraph::TERRAIN_VECTOR::const_iterator const_iterator;
	const_iterator I = m_location_manager->vertex_types().begin();
	const_iterator E = m_location_manager->vertex_types().end();
	for (; I != E; ++I)
		Msg("!   [%d][%d][%d][%d]", (*I).tMask[0], (*I).tMask[1], (*I).tMask[2], (*I).tMask[3]);
}

void CMovementManager::process_game_path()
{
	START_PROFILE("Build Path/Process Game Path", PROF_CAT(Navigation))
		;

		if (m_path_state != ePathStateTeleport)
		{
			// kt (#870, engine-contract 22.12): the stop at the world's edge waits in PathCompleted with the game path's next
			// vertex off the world; a level path made inactual while it stands there (a load, a new restriction, the path
			// built anew from the edge) must not send it to build a level path to that vertex - its level_vertex_id is a
			// node of another level.ai, not of the world's merged one. A new destination still drops the game path below.
			const bool kt_edge_stop = g_kt_chunk.active && (m_path_state == ePathStatePathCompleted) && game_path().actual() &&
				(game_path().intermediate_index() < game_path().path().size()) &&
				(ai().game_graph().vertex(game_path().intermediate_vertex_id())->level_id() !=
					ai().game_graph().vertex(object().ai_location().game_vertex_id())->level_id());
			if (!kt_edge_stop && !level_path().actual() && (m_path_state > ePathStateBuildLevelPath))
				m_path_state = ePathStateBuildLevelPath;

			if (!game_path().actual() && (m_path_state > ePathStateBuildGamePath))
				m_path_state = ePathStateBuildGamePath;
		}

		switch (m_path_state)
		{
		case ePathStateSelectGameVertex:
			{
				u32 current = game_path().m_dest_vertex_id;
				game_selector().select_location(object().ai_location().game_vertex_id(), game_path().m_dest_vertex_id);
				if ((current == game_path().m_dest_vertex_id) && game_selector().used())
				{
					m_path_state = ePathStatePathCompleted;
					break;
				}

				if (game_selector().failed())
					break;

				m_path_state = ePathStateBuildGamePath;
			}
		case ePathStateBuildGamePath:
			{
				game_path().build_path(
					object().ai_location().game_vertex_id(),
					game_dest_vertex_id()
				);

				if (game_path().failed())
				{
					::luabind::functor<bool> funct;
					if (ai().script_engine().functor("_G.CAI_Stalker__PathBuildFailCallback", funct))
					{
						if (funct(object().lua_game_object()))
							show_game_path_info();
					}
					else
					{
						show_game_path_info();
					}
					
					break;
				}

				m_path_state = ePathStateContinueGamePath;
			}
		case ePathStateContinueGamePath:
			{
				game_path().select_intermediate_vertex();
				if (ai().game_graph().vertex(object().ai_location().game_vertex_id())->level_id() != ai()
				                                                                                     .game_graph().
				                                                                                     vertex(
					                                                                                     game_path().
					                                                                                     intermediate_vertex_id())
				                                                                                     ->level_id())
				{
					// kt (#404, #441, #870): in the world the levels of the world are one level of the graph; a path that
					// leads off them (a target on Agroprom) used to teleport the object to the next level's vertex, as the
					// game does: an online member then stood off the world, was brought back by its squad (#349) and went
					// again (#866, 211 returns in 26 s). Now the path ends on the last vertex of the world: the object
					// stands at the edge, online, until its destination changes (set_dest_vertex drops the path's
					// actuality, the state goes back to building) or the squad goes offline and walks on by the graph.
					if (g_kt_chunk.active)
					{
						// the target too: one in the world behind a path through another level stands here for good
						const u32 kt_dest = game_dest_vertex_id();
						const bool kt_dest_in = ai().game_graph().vertex(kt_dest)->level_id() ==
							ai().game_graph().vertex(object().ai_location().game_vertex_id())->level_id();
						Msg("* [kt path] [%s] id %u: the game path goes off the world at vertex %u (%s), from vertex %u - stops at the edge (#870); target %u (%s, %s)",
						    object().cName().c_str(), u32(object().ID()), u32(game_path().intermediate_vertex_id()),
						    ai().game_graph().header().level(ai().game_graph().vertex(game_path().intermediate_vertex_id())->level_id()).name().c_str(),
						    u32(object().ai_location().game_vertex_id()), kt_dest,
						    ai().game_graph().header().level(ai().game_graph().kt_level(kt_dest)).name().c_str(),
						    kt_dest_in ? "in the world" : "off the world");
						m_path_state = ePathStatePathCompleted;
						break;
					}
					m_path_state = ePathStateTeleport;
					VERIFY(ai().get_alife());
					VERIFY(
						ai().alife().graph().level().level_id() == ai().game_graph().vertex(object().ai_location().
							game_vertex_id())->level_id());
					teleport(game_path().intermediate_vertex_id());
					break;
				}

				m_path_state = ePathStateBuildLevelPath;
			}
		case ePathStateBuildLevelPath:
			{
				VERIFY(
					ai().game_graph().vertex(object().ai_location().game_vertex_id())->level_id()
					==
					ai().game_graph().vertex(game_path().intermediate_vertex_id())->level_id()
				);

				u32 dest_level_vertex_id = ai().game_graph().vertex(
					game_path().intermediate_vertex_id()
				)->level_vertex_id();

                if (!ai().level_graph().valid_vertex_id(dest_level_vertex_id))
                {
                    Msg("! [CMovementManager::process_game_path::ePathStateBuildLevelPath] cannot build path, invalid dest_level_vertex_id %lu, object %s", dest_level_vertex_id, object().cName().c_str());
                    break;
                }

				if (!accessible(dest_level_vertex_id))
				{
					Fvector dest_pos;
					dest_level_vertex_id = restrictions().accessible_nearest(
						ai().level_graph().vertex_position(dest_level_vertex_id),
						dest_pos
					);
				}

                if (!ai().level_graph().valid_vertex_id(dest_level_vertex_id))
                {
                    Msg("! [CMovementManager::process_game_path::ePathStateBuildLevelPath] cannot build path after accessible_nearest check, invalid dest_level_vertex_id %lu, object %s", dest_level_vertex_id, object().cName().c_str());
                    break;
                }

				Fvector temp = ai().level_graph().vertex_position(
					dest_level_vertex_id/**level_path().intermediate_vertex_id()/**/);
				level_path_builder().setup(
					object().ai_location().level_vertex_id(),
					dest_level_vertex_id,
					true,
					&temp
				);

				if (can_use_distributed_computations(mtLevelPath))
				{
					level_path_builder().register_to_process();
					break;
				}

				build_level_path();

				break;
			}
		case ePathStateContinueLevelPath:
			{
				VERIFY(!level_path().failed());

				level_path().select_intermediate_vertex();

				m_path_state = ePathStateBuildDetailPath;
			}
		case ePathStateBuildDetailPath:
			{
				detail().set_state_patrol_path(true);
				detail().set_start_position(object().Position());
				detail().set_start_direction(Fvector().setHP(-m_body.current.yaw, 0));
				detail().set_dest_position(
					ai().level_graph().vertex_position(
						level_path().intermediate_vertex_id()
					)
				);

				detail_path_builder().setup(
					level_path().path(),
					level_path().intermediate_index()
				);

				if (can_use_distributed_computations(mtDetailPath))
				{
					detail_path_builder().register_to_process();
					break;
				}

				detail_path_builder().process();

				break;
			}
		case ePathStatePathVerification:
			{
				if (!game_selector().actual(object().ai_location().game_vertex_id(), path_completed()))
					m_path_state = ePathStateSelectGameVertex;
				else if (!game_path().actual())
					m_path_state = ePathStateBuildGamePath;
				else if (!level_path().actual())
					m_path_state = ePathStateBuildLevelPath;
				else if (!detail().actual())
					m_path_state = ePathStateBuildLevelPath;
				else if (detail().completed(object().Position(), !detail().state_patrol_path()))
				{
					m_path_state = ePathStateContinueLevelPath;
					if (level_path().completed())
					{
						m_path_state = ePathStateContinueGamePath;
						if (game_path().completed())
							m_path_state = ePathStatePathCompleted;
					}
				}
				break;
			}
		case ePathStatePathCompleted:
			{
				if (!game_selector().actual(object().ai_location().game_vertex_id(), path_completed()))
					m_path_state = ePathStateSelectGameVertex;
				break;
			}
		case ePathStateTeleport:
			{
				break;
			}
		default: NODEFAULT;
		}

	STOP_PROFILE
}
