////////////////////////////////////////////////////////////////////////////
//	Module 		: alife_switch_manager.cpp
//	Created 	: 25.12.2002
//  Modified 	: 12.05.2004
//	Author		: Dmitriy Iassenev
//	Description : ALife Simulator switch manager
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "../xrEngine/IGame_Level.h"
#include "alife_switch_manager.h"
#include "xrServer_Objects_ALife.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "alife_graph_registry.h"
#include "alife_object_registry.h"
#include "alife_schedule_registry.h"
#include "game_level_cross_table.h"
#include "xrserver.h"
#include "ai_space.h"
#include "level_graph.h"

#ifdef DEBUG
#	include "level.h"
#endif // DEBUG

using namespace ALife;

struct remove_non_savable_predicate
{
	xrServer* m_server;

	IC remove_non_savable_predicate(xrServer* server)
	{
		VERIFY(server);
		m_server = server;
	}

	IC bool operator()(const ALife::_OBJECT_ID& id) const
	{
		CSE_Abstract* object = m_server->game->get_entity_from_eid(id);
		VERIFY(object);
		CSE_ALifeObject* alife_object = smart_cast<CSE_ALifeObject*>(object);
		VERIFY(alife_object);
		return (!alife_object->can_save());
	}
};

CALifeSwitchManager::~CALifeSwitchManager()
{
}

void CALifeSwitchManager::add_online(CSE_ALifeDynamicObject* object, bool update_registries)
{
	START_PROFILE("ALife/switch/add_online")
		VERIFY((ai().game_graph().vertex(object->m_tGraphID)->level_id() == graph().level().level_id()));

		object->m_bOnline = true;

		NET_Packet tNetPacket;
		CSE_Abstract* l_tpAbstract = smart_cast<CSE_Abstract*>(object);
		server().entity_Destroy(l_tpAbstract);
		object->s_flags.or(M_SPAWN_UPDATE);
		ClientID clientID;
		clientID.set(server().GetServerClient() ? server().GetServerClient()->ID.value() : 0);
		server().Process_spawn(tNetPacket, clientID,FALSE, l_tpAbstract);
		object->s_flags.and(u16(-1) ^ M_SPAWN_UPDATE);

		//Alundaio: Knowing last object to spawn can be very useful to debugging
		if (Core.isDebug())
			Msg("[LSS] Spawning object [%s][%s][%d]", object->name_replace(), *object->s_name, object->ID);

		//Alundaio: Workaround for crash with corpses that end up outside AI map
		//R_ASSERT2(!object->used_ai_locations() || ai().level_graph().valid_vertex_id(object->m_tNodeID), make_string("Invalid vertex for object %s", object->name_replace()));

		object->add_online(update_registries);
	STOP_PROFILE
}

void CALifeSwitchManager::remove_online(CSE_ALifeDynamicObject* object, bool update_registries)
{
	START_PROFILE("ALife/switch/remove_online")
		object->m_bOnline = false;

		// kt (#352): an item named among the children but not the object's own would be made its own offline
		server().kt_drop_stray_children(object, "going offline");
		m_saved_chidren = object->children;
		CSE_ALifeTraderAbstract* inventory_owner = smart_cast<CSE_ALifeTraderAbstract*>(object);

		// kt (Anomaly/Monolith, #543): the children left out below, as they cannot be saved, are of two kinds. One
		// the client made (a missile in the hands): A-Life never took it (create() refuses what cannot be saved),
		// and Perform_destroy deletes it. The other A-Life made itself - a bolt a script put into an owner that
		// was offline (spawn_item registers it whatever can_save says). Perform_destroy takes that one off its
		// owner, destroys its entity and frees its id, and nobody told A-Life: it went on holding the bolt, online
		// by its flag, in the level's list, under an id that is free. Switched offline on the next pass, the bolt
		// freed the id a second time; the id was then given to two objects, and what is asked by the id answered
		// with the wrong one - a new squad's id naming a bolt to the scripts, an object deleted while the level's
		// list held it (the crash in switch_object). Those children are remembered here and leave A-Life below.
		xr_vector<ALife::_OBJECT_ID> kt_unsaved;
		if (inventory_owner)
		{
			xr_vector<ALife::_OBJECT_ID>::const_iterator kt_i = object->children.begin();
			for (; kt_i != object->children.end(); ++kt_i)
			{
				CSE_ALifeDynamicObject* child = objects().object(*kt_i, true);
				if (child && child->m_bALifeControl && !child->can_save() && server().ID_to_entity(*kt_i) == child)
					kt_unsaved.push_back(*kt_i);
			}
		}

		if (inventory_owner)
		{
			m_saved_chidren.erase(
				std::remove_if(
					m_saved_chidren.begin(),
					m_saved_chidren.end(),
					remove_non_savable_predicate(&server())
				),
				m_saved_chidren.end()
			);
		}

		server().Perform_destroy(object, net_flags(TRUE,TRUE));
		VERIFY(object->children.empty());

		_OBJECT_ID object_id = object->ID;
		object->ID = server().PerformIDgen(object_id);

		// kt (Anomaly/Monolith, #543): the owner's own children that cannot be saved leave A-Life with their
		// owner's going offline - what add_offline does to such children of a box and of a monster. The id is taken back
		// first: release() frees it, once. release() calls the scripts (on_unregister): the list add_offline is to
		// walk is kept apart from the member, which another remove_online would write over.
		xr_vector<ALife::_OBJECT_ID> kt_saved;
		if (!kt_unsaved.empty())
			kt_saved = m_saved_chidren;

		for (u32 kt_n = 0; kt_n < kt_unsaved.size(); ++kt_n)
		{
			const ALife::_OBJECT_ID kt_id = kt_unsaved[kt_n];
			CSE_ALifeDynamicObject* child = objects().object(kt_id, true);
			if (!child || !child->m_bALifeControl)
				continue;

			if (child->ID_Parent != 0xffff || server().ID_to_entity(kt_id) || !server().kt_id_is_free(kt_id))
			{
				Msg("! [kt alife] %s (%s, id %u, parent %u) cannot be saved and its owner %s goes offline, but %s: it "
				    "stays in A-Life (#543)",
				    child->name_replace(), *child->s_name, u32(kt_id), u32(child->ID_Parent), object->name_replace(),
				    child->ID_Parent != 0xffff
					    ? "it has an owner still"
					    : server().ID_to_entity(kt_id) ? "the server holds an entity under its id" : "its id is not free");
				continue;
			}

			Msg("* [kt alife] %s (%s, id %u) cannot be saved and its owner %s goes offline: it leaves A-Life (#543)",
			    child->name_replace(), *child->s_name, u32(kt_id), object->name_replace());
			child->ID = server().PerformIDgen(kt_id);
			release(child, true);
		}

#ifdef DEBUG
	if (psAI_Flags.test(aiALife))
		Msg						("[LSS] Destroying object [%s][%s][%d]",object->name_replace(),*object->s_name,object->ID);
#endif

		object->add_offline(kt_unsaved.empty() ? m_saved_chidren : kt_saved, update_registries);
	STOP_PROFILE
}

void kt_online_counted(CSE_ALifeDynamicObject* object); // seamless world experiment (kt), alife_dynamic_object.cpp

void CALifeSwitchManager::switch_online(CSE_ALifeDynamicObject* object)
{
	kt_online_counted(object);
	START_PROFILE("ALife/switch/switch_online")
#ifdef DEBUG
//	if (psAI_Flags.test(aiALife))
		Msg						("[LSS][%d] Going online [%d][%s][%d] ([%f][%f][%f] : [%f][%f][%f]), on '%s'",Device.dwFrame,Device.dwTimeGlobal,object->name_replace(), object->ID,VPUSH(graph().actor()->o_Position),VPUSH(object->o_Position), "*SERVER*");
#endif
		object->switch_online();
	STOP_PROFILE
}

void CALifeSwitchManager::switch_offline(CSE_ALifeDynamicObject* object)
{
	START_PROFILE("ALife/switch/switch_offline")
#ifdef DEBUG
//	if (psAI_Flags.test(aiALife))
		Msg							("[LSS][%d] Going offline [%d][%s][%d] ([%f][%f][%f] : [%f][%f][%f]), on '%s'",Device.dwFrame,Device.dwTimeGlobal,object->name_replace(), object->ID,VPUSH(graph().actor()->o_Position),VPUSH(object->o_Position), "*SERVER*");
#endif
		object->switch_offline();
	STOP_PROFILE
}

bool CALifeSwitchManager::synchronize_location(CSE_ALifeDynamicObject* I)
{
	START_PROFILE("ALife/switch/synchronize_location")
#ifdef DEBUG
	VERIFY3					(ai().level_graph().level_id() == ai().game_graph().vertex(I->m_tGraphID)->level_id(),*I->s_name,I->name_replace());
	if (!I->children.empty()) {
		u32					size = I->children.size();
		ALife::_OBJECT_ID	*test = (ALife::_OBJECT_ID*)_alloca(size*sizeof(ALife::_OBJECT_ID));
		Memory.mem_copy		(test,&*I->children.begin(),size*sizeof(ALife::_OBJECT_ID));
		std::sort			(test,test + size);
		for (u32 i=1; i<size; ++i) {
			VERIFY3			(test[i - 1] != test[i],"Child is registered twice in the child list",(*I).name_replace());
		}
	}
#endif // DEBUG

		// check if we do not use ai locations
		if (!I->used_ai_locations())
			return (true);

		// check if we are not attached
		if (0xffff != I->ID_Parent)
			return (true);

		// check if we are not online and have an invalid level vertex id
		if (!I->m_bOnline && !ai().level_graph().valid_vertex_id(I->m_tNodeID))
			return (true);

		return ((*I).synchronize_location());
	STOP_PROFILE
}

void CALifeSwitchManager::try_switch_online(CSE_ALifeDynamicObject* I)
{
	START_PROFILE("ALife/switch/try_switch_online")
		// so, the object is offline
		// checking if the object is not attached
		if (0xffff != I->ID_Parent)
		{
			// so, object is attached
			// checking if parent is offline too
#ifdef DEBUG
		if (psAI_Flags.test(aiALife)) {
			CSE_ALifeCreatureAbstract	*l_tpALifeCreatureAbstract = smart_cast<CSE_ALifeCreatureAbstract*>(objects().object(I->ID_Parent));
			if (l_tpALifeCreatureAbstract && (l_tpALifeCreatureAbstract->get_health() < EPS_L))
				Msg				("! uncontrolled situation [%d][%d][%s][%f]",I->ID,I->ID_Parent,l_tpALifeCreatureAbstract->name_replace(),l_tpALifeCreatureAbstract->get_health());
			VERIFY2				(!l_tpALifeCreatureAbstract || (l_tpALifeCreatureAbstract->get_health() >= EPS_L),"Parent online, item offline...");
			if (objects().object(I->ID_Parent)->m_bOnline)
				Msg				("! uncontrolled situation [%d][%d][%s][%f]",I->ID,I->ID_Parent,l_tpALifeCreatureAbstract->name_replace(),l_tpALifeCreatureAbstract->get_health());
		}
		VERIFY2					(!objects().object(I->ID_Parent)->m_bOnline,"Parent online, item offline...");
#endif
			return;
		}
#ifdef DEBUG
		VERIFY2(
			(
				ai().game_graph().vertex(I->m_tGraphID)->level_id()
				!=
				ai().level_graph().level_id()
			) ||
			!Level().Objects.net_Find(I->ID) ||
			Level().Objects.dump_all_objects(),
			make_string("frame [%d] time [%d] object [%s] with id [%d] is offline, but is on the level",Device.dwFrame,
				Device.dwTimeGlobal,I->name_replace(),I->ID)
		);
#endif
		I->try_switch_online();

		if (!I->m_bOnline && !I->keep_saved_data_anyway())
			I->clear_client_data();

	STOP_PROFILE
}

void CALifeSwitchManager::try_switch_offline(CSE_ALifeDynamicObject* I)
{
	START_PROFILE("ALife/switch/try_switch_offline")
		// checking if the object is not attached
		if (0xffff != I->ID_Parent)
		{
#ifdef DEBUG
		// checking if parent is online too
		CSE_ALifeCreatureAbstract	*l_tpALifeCreatureAbstract = smart_cast<CSE_ALifeCreatureAbstract*>(objects().object(I->ID_Parent));
		if (l_tpALifeCreatureAbstract && (l_tpALifeCreatureAbstract->get_health() < EPS_L))
			Msg				("! uncontrolled situation [%d][%d][%s][%f]",I->ID,I->ID_Parent,l_tpALifeCreatureAbstract->name_replace(),l_tpALifeCreatureAbstract->get_health());

		VERIFY2				(!smart_cast<CSE_ALifeCreatureAbstract*>(objects().object(I->ID_Parent)) || (smart_cast<CSE_ALifeCreatureAbstract*>(objects().object(I->ID_Parent))->get_health() >= EPS_L),"Parent offline, item online...");

		if (!objects().object(I->ID_Parent)->m_bOnline)
			Msg				("! uncontrolled situation [%d][%d][%s][%f]",I->ID,I->ID_Parent,l_tpALifeCreatureAbstract->name_replace(),l_tpALifeCreatureAbstract->get_health());

		VERIFY2				(objects().object(I->ID_Parent)->m_bOnline,"Parent offline, item online...");
#endif
			return;
		}

		I->try_switch_offline();
	STOP_PROFILE
}

void CALifeSwitchManager::switch_object(CSE_ALifeDynamicObject* I)
{
	// kt (#543), diagnostic only, with the world: an object online by its flag which the server does not hold
	// under its id - its entity was destroyed (the id freed, and given to another object afterwards) while A-Life
	// went on keeping it. A squad is online without an entity. A line once an id.
	if (g_kt_chunk.active && I->m_bOnline && server().ID_to_entity(I->ID) != I &&
		!smart_cast<CSE_ALifeOnlineOfflineGroup*>(I))
	{
		static xr_set<u16> kt_told;
		if (kt_told.size() < 64 && kt_told.insert(I->ID).second)
		{
			CSE_Abstract* held = server().ID_to_entity(I->ID);
			Msg("! [kt alife] %s (%s, id %u, parent %u, %s) is online for A-Life, while the server holds %s under its "
			    "id (#543)",
			    I->name_replace(), *I->s_name, u32(I->ID), u32(I->ID_Parent),
			    I->m_bALifeControl ? "under A-Life" : "not under A-Life", held ? held->name_replace() : "nothing");
		}
	}

	if (I->redundant())
	{
		release(I);
		return;
	}

	if (!synchronize_location(I))
		return;

	if (I->m_bOnline)
		try_switch_offline(I);
	else
		try_switch_online(I);

	if (I->redundant())
		release(I);
}
