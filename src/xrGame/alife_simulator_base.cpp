////////////////////////////////////////////////////////////////////////////
//	Module 		: alife_simulator_base.cpp
//	Created 	: 25.12.2002
//  Modified 	: 12.05.2004
//	Author		: Dmitriy Iassenev
//	Description : ALife Simulator base class
////////////////////////////////////////////////////////////////////////////

#include "pch_script.h"
#include "alife_simulator_base.h"
#include "../xrEngine/IGame_Level.h"
#include "alife_simulator_header.h"
#include "alife_time_manager.h"
#include "alife_spawn_registry.h"
#include "alife_object_registry.h"
#include "alife_graph_registry.h"
#include "alife_schedule_registry.h"
#include "alife_story_registry.h"
#include "alife_smart_terrain_registry.h"
#include "alife_group_registry.h"
#include "alife_registry_container.h"
#include "xrserver.h"
#include "level_graph.h"
#include "inventory_upgrade_manager.h"
#include "level.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "script_engine.h"

#pragma warning(push)
#pragma warning(disable:4995)
#include <malloc.h>
#pragma warning(pop)

using namespace ALife;

CALifeSimulatorBase::CALifeSimulatorBase(xrServer* server, LPCSTR section)
{
	m_server = server;
	m_initialized = false;
	m_header = 0;
	m_time_manager = 0;
	m_spawns = 0;
	m_objects = 0;
	m_graph_objects = 0;
	m_scheduled = 0;
	m_story_objects = 0;
	m_smart_terrains = 0;
	m_groups = 0;
	m_registry_container = 0;
	m_upgrade_manager = 0;

	random().seed(u32(CPU::QPC() & 0xffffffff));
	m_can_register_objects = true;
	kt_unloading = false;
}

CALifeSimulatorBase::~CALifeSimulatorBase()
{
	VERIFY(!m_initialized);
}

void CALifeSimulatorBase::destroy()
{
	unload();
}

void CALifeSimulatorBase::unload()
{
	// kt (#543): the registry of objects deletes every object while the other registries still hold them - that
	// is the order of the game, and they are deleted next: nothing to ask and nothing to tell here
	kt_unloading = true;
	xr_delete(m_objects);
	xr_delete(m_header);
	xr_delete(m_time_manager);
	xr_delete(m_spawns);
	xr_delete(m_graph_objects);
	xr_delete(m_scheduled);
	xr_delete(m_story_objects);
	xr_delete(m_smart_terrains);
	xr_delete(m_groups);
	xr_delete(m_registry_container);
	xr_delete(m_upgrade_manager);
	kt_unloading = false;
	m_initialized = false;

	if (g_pGameLevel)
		Level().OnAlifeSimulatorUnLoaded();
}

void CALifeSimulatorBase::reload(LPCSTR section)
{
	m_header = xr_new<CALifeSimulatorHeader>(section);
	m_time_manager = xr_new<CALifeTimeManager>(section);
	m_spawns = xr_new<CALifeSpawnRegistry>(section);
	m_objects = xr_new<CALifeObjectRegistry>(section);
	m_graph_objects = xr_new<CALifeGraphRegistry>();
	m_scheduled = xr_new<CALifeScheduleRegistry>();
	m_story_objects = xr_new<CALifeStoryRegistry>();
	m_smart_terrains = xr_new<CALifeSmartTerrainRegistry>();
	m_groups = xr_new<CALifeGroupRegistry>();
	m_registry_container = xr_new<CALifeRegistryContainer>();
	m_upgrade_manager = xr_new<inventory::upgrade::Manager>();
	m_initialized = true;
}

CSE_Abstract* CALifeSimulatorBase::spawn_item(LPCSTR section, const Fvector& position, u32 level_vertex_id,
                                              GameGraph::_GRAPH_ID game_vertex_id, u16 parent_id, bool registration)
{
	CSE_Abstract* abstract = F_entity_Create(section);
	R_ASSERT3(abstract, "Cannot find item with section", section);

	abstract->s_name = section;
	//.	abstract->s_gameid			= u8(GAME_SINGLE);
	abstract->s_RP = 0xff;
	abstract->ID = server().PerformIDgen(0xffff);
	abstract->ID_Parent = parent_id;
	abstract->ID_Phantom = 0xffff;
	abstract->o_Position = position;
	abstract->m_wVersion = SPAWN_VERSION;

	string256 s_name_replace;
	xr_strcpy(s_name_replace, *abstract->s_name);
	if (abstract->ID < 1000)
		xr_strcat(s_name_replace, "0");
	if (abstract->ID < 100)
		xr_strcat(s_name_replace, "0");
	if (abstract->ID < 10)
		xr_strcat(s_name_replace, "0");
	string16 S1;
	xr_strcat(s_name_replace, itoa(abstract->ID, S1, 10));
	abstract->set_name_replace(s_name_replace);

	CSE_ALifeDynamicObject* dynamic_object = smart_cast<CSE_ALifeDynamicObject*>(abstract);
	VERIFY(dynamic_object);

	//оружие спавним с полным магазинои
	CSE_ALifeItemWeapon* weapon = smart_cast<CSE_ALifeItemWeapon*>(dynamic_object);
	if (weapon)
		weapon->a_elapsed = weapon->get_ammo_magsize();

	dynamic_object->m_tNodeID = level_vertex_id;
	dynamic_object->m_tGraphID = game_vertex_id;
	dynamic_object->m_tSpawnID = u16(-1);

	if (registration)
		register_object(dynamic_object, true);

	dynamic_object->spawn_supplies();
	dynamic_object->on_spawn();

	//	Msg							("LSS : SPAWN : [%s],[%s], level %s",*dynamic_object->s_name,dynamic_object->name_replace(),*ai().game_graph().header().level(ai().game_graph().vertex(dynamic_object->m_tGraphID)->level_id()).name());
	return (dynamic_object);
}

CSE_Abstract* CALifeSimulatorBase::create(CSE_ALifeGroupAbstract* tpALifeGroupAbstract, CSE_ALifeDynamicObject* j)
{
	NET_Packet tNetPacket;
	LPCSTR S = pSettings->r_string(tpALifeGroupAbstract->base()->s_name, "monster_section");
	CSE_Abstract* l_tpAbstract = F_entity_Create(S);
	R_ASSERT2(l_tpAbstract, "Can't create entity.");
	CSE_ALifeDynamicObject* k = smart_cast<CSE_ALifeDynamicObject*>(l_tpAbstract);
	R_ASSERT2(k, "Non-ALife object in the 'game.spawn'");

	j->Spawn_Write(tNetPacket,TRUE);
	k->Spawn_Read(tNetPacket);
	tNetPacket.w_begin(M_UPDATE);
	j->UPDATE_Write(tNetPacket);
	u16 id;
	tNetPacket.r_begin(id);
	k->UPDATE_Read(tNetPacket);
	k->s_name = S;
	k->m_tSpawnID = j->m_tSpawnID;
	k->ID = server().PerformIDgen(0xffff);
	k->m_bDirectControl = false;
	k->m_bALifeControl = true;

	string256 s_name_replace;
	xr_strcpy(s_name_replace, *k->s_name);
	if (k->ID < 1000)
		xr_strcat(s_name_replace, "0");
	if (k->ID < 100)
		xr_strcat(s_name_replace, "0");
	if (k->ID < 10)
		xr_strcat(s_name_replace, "0");
	string16 S1;
	xr_strcat(s_name_replace, itoa(k->ID, S1, 10));
	k->set_name_replace(s_name_replace);

	register_object(k, true);
	k->spawn_supplies();
	k->on_spawn();
	return (k);
}

void CALifeSimulatorBase::create(CSE_ALifeDynamicObject*& i, CSE_ALifeDynamicObject* j, const _SPAWN_ID& tSpawnID)
{
	if (spawns().added_spawn(tSpawnID) && !server().free_id_count())
		Msg("! [spawn_overlays] added spawn %d needs an object id and none are free, the alife object limit was reached", tSpawnID);

	CSE_Abstract* tpSE_Abstract = F_entity_Create(*j->s_name);
	R_ASSERT3(tpSE_Abstract, "Cannot find item with section", *j->s_name);
	i = smart_cast<CSE_ALifeDynamicObject*>(tpSE_Abstract);
	R_ASSERT2(i, "Non-ALife object in the 'game.spawn'");

	NET_Packet tNetPacket;
	j->Spawn_Write(tNetPacket,TRUE);
	i->Spawn_Read(tNetPacket);
	tNetPacket.w_begin(M_UPDATE);
	j->UPDATE_Write(tNetPacket);
	u16 id;
	tNetPacket.r_begin(id);
	i->UPDATE_Read(tNetPacket);

	R_ASSERT3(!(i->used_ai_locations()) || (i->m_tNodeID != u32(-1)), "Invalid vertex for object ", i->name_replace());

	i->m_tSpawnID = tSpawnID;
	if (!graph().actor() && smart_cast<CSE_ALifeCreatureActor*>(i))
		i->ID = 0;
	else
		i->ID = server().PerformIDgen(0xffff);

	register_object(i, true);
	i->m_bALifeControl = true;

	CSE_ALifeMonsterAbstract* monster = smart_cast<CSE_ALifeMonsterAbstract*>(i);
	if (monster)
		graph().assign(monster);

	CSE_ALifeGroupAbstract* group = smart_cast<CSE_ALifeGroupAbstract*>(i);
	if (group)
	{
		group->m_tpMembers.resize(group->m_wCount);
		OBJECT_IT I = group->m_tpMembers.begin();
		OBJECT_IT E = group->m_tpMembers.end();
		for (; I != E; ++I)
		{
			CSE_Abstract* object = create(group, j);
			*I = object->ID;
		}
	}
	else
		i->spawn_supplies();

	i->on_spawn();
}

void CALifeSimulatorBase::create(CSE_ALifeObject* object)
{
	CSE_ALifeDynamicObject* dynamic_object = smart_cast<CSE_ALifeDynamicObject*>(object);
	if (!dynamic_object)
		return;

	if (!dynamic_object->can_save())
	{
		dynamic_object->m_bALifeControl = false;
		return;
	}
	VERIFY(dynamic_object->m_bOnline);

#ifdef DEBUG
	//	Msg							("Creating object from client spawn [%d][%d][%s][%s]",dynamic_object->ID,dynamic_object->ID_Parent,dynamic_object->name(),dynamic_object->name_replace());
#endif

	if (0xffff != dynamic_object->ID_Parent)
	{
		u16 id = dynamic_object->ID_Parent;
		CSE_ALifeDynamicObject* parent = objects().object(id);
		VERIFY(parent);
		dynamic_object->m_tGraphID = parent->m_tGraphID;
		dynamic_object->o_Position = parent->o_Position;
		dynamic_object->m_tNodeID = parent->m_tNodeID;
		dynamic_object->ID_Parent = 0xffff;
		register_object(dynamic_object, true);
		dynamic_object->ID_Parent = id;
	}
	else
		register_object(dynamic_object, true);
}

// kt (Anomaly/Monolith, #543): who is the caller. The stack walk of dbghelp may block for good under Wine (see
// xrDebugNew.cpp), so the return addresses are taken raw and written as offsets into the exe: the pdb of the build
// (archives/engine/seamless-<commit>-local) names them afterwards. The stack of Lua goes first.
static void kt_log_callers()
{
	ai().script_engine().print_stack();

	void* frames[40];
	const USHORT count = RtlCaptureStackBackTrace(1, 40, frames, nullptr);
	const size_t base = size_t(GetModuleHandle(nullptr));
	string1024 line;
	line[0] = 0;
	for (USHORT i = 0; i < count; ++i)
	{
		string32 one;
		xr_sprintf(one, " %Ix", size_t(frames[i]) - base);
		xr_strcat(line, one);
	}
	Msg("! [kt alife] callers, exe+%s, frame %u, thread %u", line, Device.dwFrame, u32(GetCurrentThreadId()));
}

// called by ~CSE_ALifeDynamicObject for an object a registry of A-Life has ever taken
void kt_alife_object_dying(CSE_ALifeDynamicObject* object)
{
	if (CALifeSimulator* alife = const_cast<CALifeSimulator*>(ai().get_alife()))
		alife->kt_object_dying(object);
}

void kt_alife_double_id(LPCSTR registry, CSE_ALifeDynamicObject* coming, CSE_ALifeDynamicObject* held)
{
	// with the world only, as the rest of this net
	if (!g_kt_chunk.active)
		return;

	// the line once an id: a loop of spawns would fill the log
	static xr_set<u16> told;
	if (told.size() >= 64 || !told.insert(coming->ID).second)
		return;

	Msg("! [kt alife] two objects under one id %u: %s (%s, parent %u, %s) comes into %s, where %s (%s, parent %u, %s) "
	    "holds the id - the one coming is not added (#543)",
	    u32(coming->ID), coming->name_replace(), *coming->s_name, u32(coming->ID_Parent),
	    coming->m_bOnline ? "online" : "offline", registry, held->name_replace(), *held->s_name, u32(held->ID_Parent),
	    held->m_bOnline ? "online" : "offline");
	kt_log_callers();
}

void CALifeSimulatorBase::kt_object_dying(CSE_ALifeDynamicObject* object)
{
	// with the world only: without it the game deletes and keeps its objects as it always did
	if (kt_unloading || !g_kt_chunk.active || !m_objects || !m_graph_objects)
		return;

	string128 where;
	where[0] = 0;
	if (m_objects->kt_forget(object))
		xr_strcat(where, " the registry of objects,");
	if (CALifeLevelRegistry* level = m_graph_objects->kt_level())
		if (level->kt_forget(object))
			xr_strcat(where, " the level's list (switch_object),");

	// an object released the usual way ends here: a search by its id in the registry of objects, nothing found
	if (!where[0])
		return;

	// not asked: the vertices other than the object's own, the registries of smart terrains and of squads (the
	// schedule is asked by kt_entity_destroying, while the object is whole)
	if (m_graph_objects->kt_forget(object))
		xr_strcat(where, " its vertex of the graph,");

	Msg("! [kt alife] %s (%s, id %u, parent %u, %s, %s) is deleted while still on:%s taken off (#543)",
	    object->name_replace(), *object->s_name, u32(object->ID), u32(object->ID_Parent),
	    object->m_bOnline ? "online" : "offline", object->m_bALifeControl ? "under A-Life" : "not under A-Life", where);
	kt_log_callers();
}

void CALifeSimulatorBase::kt_entity_destroying(CSE_Abstract* entity)
{
	if (kt_unloading || !g_kt_chunk.active || !m_scheduled)
		return;

	// the schedule holds the object by its other base: only here, while the object is whole, the two compare
	CSE_ALifeSchedulable* schedulable = smart_cast<CSE_ALifeSchedulable*>(entity);
	if (!schedulable)
		return;

	CALifeScheduleRegistry::_REGISTRY::const_iterator I = m_scheduled->objects().find(entity->ID);
	if (I == m_scheduled->objects().end() || (*I).second != schedulable)
		return;

	Msg("! [kt alife] %s (%s, id %u, parent %u, %s) is deleted while still on the schedule of A-Life: taken off (#543)",
	    entity->name_replace(), *entity->s_name, u32(entity->ID), u32(entity->ID_Parent),
	    entity->m_bALifeControl ? "under A-Life" : "not under A-Life");
	kt_log_callers();
	static_cast<CSafeMapIterator<ALife::_OBJECT_ID, CSE_ALifeSchedulable, std::less<ALife::_OBJECT_ID>, false>&>(*m_scheduled).remove(entity->ID, true);
}

void CALifeSimulatorBase::release(CSE_Abstract* abstract, bool alife_query)
{
#ifdef DEBUG
	if (psAI_Flags.test(aiALife)) {
		Msg							("[LSS] Releasing object [%s][%s][%d][%x]",abstract->name_replace(),*abstract->s_name,abstract->ID,smart_cast<void*>(abstract));
	}
#endif
	CSE_ALifeDynamicObject* object = objects().object(abstract->ID);
	VERIFY(object);

	// kt (#543): the registry is asked by the id, and under a doubled id it answers with another
	// object: that one was unregistered and left alone, and the one to release stayed in the lists it stood in.
	// (No object under the id at all was a crash on the next line.) The other is not touched; the one asked for
	// leaves A-Life, and its destructor takes it off whatever still holds it.
	// With the world only: the destructor's taking the object off the lists (kt_object_dying) works with it.
	if (g_kt_chunk.active && object != smart_cast<CSE_ALifeDynamicObject*>(abstract))
	{
		Msg("! [kt alife] release of %s (%s, id %u, parent %u): the registry of objects holds %s under this id - "
		    "the registry is left as it is (#543)",
		    abstract->name_replace(), *abstract->s_name, u32(abstract->ID), u32(abstract->ID_Parent),
		    object ? object->name_replace() : "nothing");
		kt_log_callers();
		abstract->m_bALifeControl = false;
		if (alife_query)
			server().entity_Destroy(abstract);
		return;
	}

	if (!object->children.empty())
	{
		u32 children_count = object->children.size();
		u32 bytes = children_count * sizeof(ALife::_OBJECT_ID);
		ALife::_OBJECT_ID* children = (ALife::_OBJECT_ID*)_alloca(bytes);
		CopyMemory(children, &*object->children.begin(), bytes);

		ALife::_OBJECT_ID* I = children;
		ALife::_OBJECT_ID* E = children + children_count;
		for (; I != E; ++I)
		{
			CSE_ALifeDynamicObject* child = objects().object(*I, true);
            if (!child)
            {
                Msg("! [CALifeSimulatorBase::release] Object [%d][%s] has non-existent child [%d]", object->ID, object->name_replace(), *I);
                continue;
            }

			release(child, alife_query);
		}
	}

	unregister_object(object, alife_query);

	object->m_bALifeControl = false;

	if (alife_query)
		server().entity_Destroy(abstract);
}

void CALifeSimulatorBase::append_item_vector(OBJECT_VECTOR& tObjectVector, ITEM_P_VECTOR& tItemList)
{
	OBJECT_IT I = tObjectVector.begin();
	OBJECT_IT E = tObjectVector.end();
	for (; I != E; ++I)
	{
		CSE_ALifeInventoryItem* l_tpALifeInventoryItem = smart_cast<CSE_ALifeInventoryItem*>(objects().object(*I));
		if (l_tpALifeInventoryItem)
			tItemList.push_back(l_tpALifeInventoryItem);
	}
}

void CALifeSimulatorBase::assign_death_position(CSE_ALifeCreatureAbstract* tpALifeCreatureAbstract,
                                                GameGraph::_GRAPH_ID tGraphID, CSE_ALifeSchedulable* tpALifeSchedulable)
{
	tpALifeCreatureAbstract->set_health(0.f);

	if (tpALifeSchedulable)
	{
		CSE_ALifeAnomalousZone* l_tpALifeAnomalousZone = smart_cast<CSE_ALifeAnomalousZone*>(tpALifeSchedulable);
		if (l_tpALifeAnomalousZone)
		{
			spawns().assign_artefact_position(l_tpALifeAnomalousZone, tpALifeCreatureAbstract);
			CSE_ALifeMonsterAbstract* l_tpALifeMonsterAbstract = smart_cast<CSE_ALifeMonsterAbstract*>(
				tpALifeCreatureAbstract);
			if (l_tpALifeMonsterAbstract)
				l_tpALifeMonsterAbstract->m_tPrevGraphID = l_tpALifeMonsterAbstract->m_tNextGraphID =
					l_tpALifeMonsterAbstract->m_tGraphID;
			return;
		}
	}

	CGameGraph::const_spawn_iterator i, e;
	ai().game_graph().begin_spawn(tGraphID, i, e);
	VERIFY(e == i + ai().game_graph().vertex(tGraphID)->death_point_count());
	i += (e != i) ? random().random(s32(e - i)) : 0;
	tpALifeCreatureAbstract->m_tGraphID = tGraphID;
#ifdef DEBUG
	if (psAI_Flags.test(aiALife)) {
		Msg									("[LSS] Generated death position %s[%f][%f][%f] -> [%f][%f][%f] : [%d]",tpALifeCreatureAbstract->name_replace(),VPUSH(tpALifeCreatureAbstract->o_Position),VPUSH((*i).level_point()),(*i).level_vertex_id());
	}
#endif
	tpALifeCreatureAbstract->o_Position = (*i).level_point();
	tpALifeCreatureAbstract->m_tNodeID = (*i).level_vertex_id();
	R_ASSERT2(
		(ai().game_graph().vertex(tGraphID)->level_id() != graph().level().level_id()) || ai().level_graph().
		valid_vertex_id(tpALifeCreatureAbstract->m_tNodeID), "Invalid vertex");
	tpALifeCreatureAbstract->m_fDistance = (*i).distance();
	CSE_ALifeMonsterAbstract* l_tpALifeMonsterAbstract = smart_cast<CSE_ALifeMonsterAbstract*>(tpALifeCreatureAbstract);
	if (l_tpALifeMonsterAbstract)
		l_tpALifeMonsterAbstract->m_tPrevGraphID = l_tpALifeMonsterAbstract->m_tNextGraphID = l_tpALifeMonsterAbstract->
			m_tGraphID;
}

shared_str CALifeSimulatorBase::level_name() const
{
	return (ai().game_graph().header().level(ai().level_graph().level_id()).name());
}
