////////////////////////////////////////////////////////////////////////////
//	Module 		: alife_online_offline_group.cpp
//	Created 	: 25.10.2005
//  Modified 	: 25.10.2005
//	Author		: Dmitriy Iassenev
//	Description : ALife Online Offline Group class
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "../xrEngine/IGame_Level.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "kt_priority_game.h" // kt (#772)
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "alife_graph_registry.h"
#include "alife_schedule_registry.h"
#include "game_level_cross_table.h"
#include "game_graph.h"
#include "alife_online_offline_group_brain.h"
#include "level_graph.h"
#include "alife_monster_movement_manager.h"
#include "alife_monster_detail_path_manager.h"

#pragma warning(push)
#pragma warning(disable:4995)
#include <malloc.h>
#pragma warning(pop)

extern void setup_location_types_line(GameGraph::TERRAIN_VECTOR& m_vertex_types, LPCSTR string);

CSE_ALifeItemWeapon* CSE_ALifeOnlineOfflineGroup::tpfGetBestWeapon(ALife::EHitType& tHitType, float& fHitPower)
{
	return (0);
}

ALife::EMeetActionType CSE_ALifeOnlineOfflineGroup::tfGetActionType(CSE_ALifeSchedulable* tpALifeSchedulable,
                                                                    int iGroupIndex, bool bMutualDetection)
{
	return (ALife::eMeetActionTypeIgnore);
}

bool CSE_ALifeOnlineOfflineGroup::bfActive()
{
	return (!m_bOnline && !m_members.empty());
}

CSE_ALifeDynamicObject* CSE_ALifeOnlineOfflineGroup::tpfGetBestDetector()
{
	return (0);
}

bool CSE_ALifeOnlineOfflineGroup::need_update(CSE_ALifeDynamicObject* object)
{
	return true;
}

void CSE_ALifeOnlineOfflineGroup::update()
{
    try
    {
        if (m_bOnline && !m_members.empty())
        {
            MEMBER* commander = (*m_members.begin()).second;
            if (commander)
            {
                o_Position = commander->o_Position;
                m_tNodeID = commander->m_tNodeID;
                m_tGraphID = commander->m_tGraphID;
            }
        }
        if (!bfActive())
            return;

        brain().update();

        MEMBERS::iterator I = m_members.begin();
        MEMBERS::iterator E = m_members.end();
        for (; I != E; ++I)
        {
            MEMBER* ptr = ((*I).second);
            if (ptr)
            {
                ptr->o_Position = o_Position;
                ptr->m_tNodeID = m_tNodeID;
                ptr->m_tGraphID = m_tGraphID;
                ptr->m_fDistance = m_fDistance;
            }

        }
    }
    catch (...)
    {

    }
}

void CSE_ALifeOnlineOfflineGroup::on_location_change() const
{
	brain().on_location_change();
}


void CSE_ALifeOnlineOfflineGroup::register_member(ALife::_OBJECT_ID member_id)
{
	VERIFY(m_members.find(member_id) == m_members.end());
	CSE_ALifeDynamicObject* object = ai().alife().objects().object(member_id);
	CSE_ALifeMonsterAbstract* monster = smart_cast<CSE_ALifeMonsterAbstract*>(object);
	VERIFY(monster);
	VERIFY(monster->g_Alive());

	bool empty = m_members.empty();
	if (!object->m_bOnline)
	{
		if (m_bOnline)
		{
			object->switch_online();
			VERIFY(object->ID_Parent == 0xffff);
			alife().graph().level().remove(object);
		}
		else
		{
			alife().graph().remove(object, object->m_tGraphID);
			alife().scheduled().remove(object);
		}
	}
	else
	{
		if (!m_bOnline)
		{
			switch_online();
		}
		VERIFY(object->ID_Parent == 0xffff);
		alife().graph().level().remove(object);
	}
	VERIFY((monster->m_group_id == 0xffff) || (monster->m_group_id == ID));
	monster->m_group_id = ID;
	m_members.insert(std::make_pair(member_id, monster));

	if (!empty)
		return;

	o_Position = monster->o_Position;
	m_tNodeID = monster->m_tNodeID;
	m_tGraphID = monster->m_tGraphID;
	m_fGoingSpeed = monster->m_fGoingSpeed;
	m_fCurrentLevelGoingSpeed = monster->m_fCurrentLevelGoingSpeed;
	m_flags.set(flUsedAI_Locations,TRUE);
	alife().graph().update(this);
}

void CSE_ALifeOnlineOfflineGroup::unregister_member(ALife::_OBJECT_ID member_id)
{
	CALifeGraphRegistry& graph = alife().graph();
	//	CALifeLevelRegistry			&level = graph.level();

	MEMBERS::iterator I = m_members.find(member_id);
	VERIFY(I != m_members.end());
	VERIFY((*I).second->m_group_id == ID);
	(*I).second->m_group_id = 0xffff;

	graph.update((*I).second);
	alife().scheduled().add((*I).second);
	m_members.erase(I);

	if (m_members.empty())
	{
		m_flags.set(flUsedAI_Locations,FALSE);
	}
}

CSE_ALifeOnlineOfflineGroup::MEMBER* CSE_ALifeOnlineOfflineGroup::member(ALife::_OBJECT_ID member_id, bool no_assert)
{
	MEMBERS::iterator I = m_members.find(member_id);
	if (I == m_members.end())
	{
		if (!no_assert)
			Msg("! There is no member with id %d in the OnlineOfflineGroup id %d", member_id, ID);
		VERIFY(no_assert);
		return (0);
	}
	return ((*I).second);
}

bool CSE_ALifeOnlineOfflineGroup::synchronize_location()
{
	if (m_bOnline && !m_members.empty())
	{
		// Seamless world experiment (kt): the members of a squad are not looked at by the switch on
		// their own, so online they kept the node and the vertex of the world graph they came online
		// with, and the squad copied them. On one level nobody noticed; in the world a squad that
		// walked over a seam stayed "on the level it came from" for scripts and for the map.
		// Only in the world: without its keys the squad copies its first member as in the game.
		// Only the members that are online: for one offline synchronize_location moves it from one
		// vertex of the world graph to the next by the graph's registry (change), and that puts it
		// on the level's list - a member nobody but its squad may switch was then tried online on
		// its own, put on the schedule of A-Life, brought online with the squad's registries
		// (kt_bring_members_online) and released online still on the schedule: the schedule
		// called a deleted object, "pure virtual function call" (soak of v0.0.5, 2026-10-23).
		if (g_kt_chunk.active)
			for (MEMBERS::iterator I = m_members.begin(); I != m_members.end(); ++I)
				if ((*I).second->m_bOnline && ai().level_graph().valid_vertex_id((*I).second->m_tNodeID))
					(*I).second->CSE_ALifeDynamicObject::synchronize_location();

		MEMBER* member = (*m_members.begin()).second;
		o_Position = member->o_Position;
		m_tNodeID = member->m_tNodeID;
		m_tGraphID = member->m_tGraphID;
		m_fDistance = member->m_fDistance;
	}

	return (true);
}

bool kt_land_absent(const CSE_ALifeDynamicObject* object); // seamless world experiment (kt), alife_dynamic_object.cpp
bool kt_online_full(const CSE_ALifeDynamicObject* object); // the same
bool kt_core_now(); // kt (#772): the priority core decides now, alife_dynamic_object.cpp

void CSE_ALifeOnlineOfflineGroup::try_switch_online()
{
	if (m_members.empty())
		return;

	if (!can_switch_online())
		return;

	// kt (#772 step 3): with the core the frame's budget (kt_online_full) is asked by the squad's own try_switch_online
	// below, once a member is in the radius; without it here, as before
	if (kt_land_absent(this) || (!kt_core_now() && kt_online_full(this)))
	{
		on_failed_switch_online();
		return;
	}

	if (!can_switch_offline())
	{
		inherited1::try_switch_online();
		return;
	}
	MEMBERS::iterator I = m_members.begin();
	MEMBERS::iterator E = m_members.end();
	for (; I != E; ++I)
	{
		VERIFY3((*I).second->g_Alive(), "Incorrect situation : some of the OnlineOffline group members is dead",
		        (*I).second->name_replace());
		VERIFY3((*I).second->can_switch_online(),
		        "Incorrect situation : some of the OnlineOffline group members cannot be switched online due to their personal properties",
		        (*I).second->name_replace());
		VERIFY3((*I).second->can_switch_offline(),
		        "Incorrect situation : some of the OnlineOffline group members cannot be switched online due to their personal properties",
		        (*I).second->name_replace());
		if (alife().graph().actor()->o_Position.distance_to((*I).second->o_Position) > alife().online_distance())
		{
			continue;
		}
		inherited1::try_switch_online();
		return;
	}
	// kt (#772 step 4, #251): no member in the radius - one within the ring ahead has the squad's models read
	if (g_kt_chunk.active)
		for (I = m_members.begin(); I != E; ++I)
			if (alife().graph().actor()->o_Position.distance_to((*I).second->o_Position) <= alife().online_distance() + kt_prio::g_settings.ahead_m)
			{
				kt_prio::ahead(this);
				break;
			}
	on_failed_switch_online();
}

// Seamless world experiment (kt): an online squad with a member offline. switch_online brings the
// members online only when the squad itself comes online; a squad held online by the scripts (a
// companion) loaded from a save made with its member beyond the online distance stayed online
// with the member offline - no object in the game, never walked by the squad's offline brain
// either: the escort ecologist south of Cordon stood for good (2026-10-14).
// Only a squad that stays online brings them: one brought online and sent offline with the squad in
// the same call was spawned on the client after its destroy (the spawn waits for the models) and
// lived there with no server object (soak, 2026-10-18).
// kt (Anomaly, #866): the members brought back from a vertex off the world - the time of the last return, and whether its
// wait was logged. A member whose own game path leads off the world (a target on Agroprom) teleports there again as soon
// as it is online (movement_manager_game, #404): brought back and teleported ~8 times a second for 26 s (soak 13.12,
// 211 times). A member off the world again within KT_OFF_WORLD_AGAIN of its return waits there until that time is
// out, then is brought again: at most one return a minute and one line, and never left for good (a squad that does
// not go offline, a companion, would stand without it as in #349). Forgotten on a new A-Life or a load.
struct kt_off_world_return
{
	u32 at;
	bool told;
};
static xr_map<u16, kt_off_world_return> kt_off_world_returns;
static const u32 KT_OFF_WORLD_AGAIN = 60000; // ms

void kt_off_world_returns_forget() // kt (#866): alife_update_manager.cpp, with kt_online_forget
{
	kt_off_world_returns.clear();
}

static void kt_bring_members_online(CSE_ALifeOnlineOfflineGroup* squad)
{
	if (!g_kt_chunk.active || !squad->m_bOnline)
		return;
	const CSE_ALifeOnlineOfflineGroup::MEMBERS& members = squad->squad_members();
	for (CSE_ALifeOnlineOfflineGroup::MEMBERS::const_iterator I = members.begin(); I != members.end(); ++I)
	{
		CSE_ALifeDynamicObject* member = (*I).second;
		if (member->m_bOnline)
		{
			// kept while online: brought back, it is online at once and its path takes it off the world again in a
			// fraction of a second - forgotten online, the minute never counted (Mac 1, 14.12: 10 returns a minute)
			if (!kt_off_world_returns.empty())
			{
				xr_map<u16, kt_off_world_return>::iterator kt_r = kt_off_world_returns.find(member->ID);
				if (kt_r != kt_off_world_returns.end() && Device.dwTimeGlobal - kt_r->second.at >= KT_OFF_WORLD_AGAIN)
					kt_off_world_returns.erase(kt_r);
			}
			continue;
		}
		// kt (#866): a member on a vertex of a level off the world whose return came back there within a minute waits
		const bool kt_off_world = !kt_land_absent(member) && ai().game_graph().valid_vertex_id(member->m_tGraphID) &&
			!ai().game_graph().kt_in_world(ai().game_graph().kt_level(member->m_tGraphID));
		if (kt_off_world)
		{
			xr_map<u16, kt_off_world_return>::iterator kt_r = kt_off_world_returns.find(member->ID);
			kt_off_world_return* kt_last = kt_r != kt_off_world_returns.end() ? &kt_r->second : nullptr;
			if (kt_last && Device.dwTimeGlobal - kt_last->at < KT_OFF_WORLD_AGAIN)
			{
				if (!kt_last->told)
				{
					kt_last->told = true;
					Msg("* [kt alife] %s: member %s of the online squad is off the world again at vertex %u (%s) %u ms after it was brought back: waits there till a minute is out, its own path leads off the world (#866)",
					    squad->name_replace(), member->name_replace(), u32(member->m_tGraphID),
					    ai().game_graph().header().level(ai().game_graph().vertex(member->m_tGraphID)->level_id()).name().c_str(),
					    Device.dwTimeGlobal - kt_last->at);
				}
				continue;
			}
		}
		// kt (Anomaly, #349, #441): a member offline where the land is not loaded, or on a vertex off the world (its own
		// game path took it there: GE_TELEPORT_OBJECT puts it on the other level's vertex and that level's node), was left
		// there for good: nobody walks it - the squad is online and stands for it on no schedule. A companion stood
		// offline 660 m off through a whole sleep (#349). It is brought to a member of its squad online, as squads keep
		// their members together offline (update); with none online it waits as before.
		if (kt_land_absent(member) || !ai().game_graph().valid_vertex_id(member->m_tGraphID) ||
			!ai().game_graph().kt_in_world(ai().game_graph().kt_level(member->m_tGraphID)) ||
			!ai().level_graph().valid_vertex_id(member->m_tNodeID))
		{
			const CSE_ALifeDynamicObject* kt_with = nullptr;
			for (CSE_ALifeOnlineOfflineGroup::MEMBERS::const_iterator J = members.begin(); J != members.end(); ++J)
				if ((*J).second->m_bOnline && ai().level_graph().valid_vertex_id((*J).second->m_tNodeID))
				{
					kt_with = (*J).second;
					break;
				}
			if (!kt_with)
				continue;
			if (kt_off_world)	// kt (#866): the time of a real return - one with nobody online to bring it to is none
			{
				kt_off_world_return& kt_last = kt_off_world_returns[member->ID];
				kt_last.at = _max(1u, Device.dwTimeGlobal);
				kt_last.told = false;
			}
			Msg("* [kt alife] %s: member %s of the online squad is offline at [%.1f %.1f %.1f] vertex %u, %s: brought to %s at [%.1f %.1f %.1f] (#349)",
			    squad->name_replace(), member->name_replace(), VPUSH(member->o_Position), u32(member->m_tGraphID),
			    kt_land_absent(member) ? "its land not loaded" : "off the world", kt_with->name_replace(), VPUSH(kt_with->o_Position));
			// off the graph at the old vertex first: switch_online takes it off the graph at the vertex it has then,
			// and one put there alone (switch_offline with registries) would stay at the old one, a dangling entry
			if (ai().game_graph().valid_vertex_id(member->m_tGraphID))	// m_objects is indexed by the vertex
				squad->alife().graph().remove(member, member->m_tGraphID, false);
			member->o_Position = kt_with->o_Position;
			member->m_tNodeID = kt_with->m_tNodeID;
			member->m_tGraphID = kt_with->m_tGraphID;
			if (CSE_ALifeMonsterAbstract* monster = smart_cast<CSE_ALifeMonsterAbstract*>(member))
				monster->m_tNextGraphID = kt_with->m_tGraphID;
		}
		Msg("* [kt alife] %s: member %s of the online squad is offline, brought online", squad->name_replace(), member->name_replace());
		// as register_member brings an offline member into an online squad: off the schedule and
		// the graph (switch_online), off the level's list. add_online(member, false), as the squad's
		// own switch_online does for members that were never anywhere but in the squad, left one
		// that had got onto the schedule there while online - and its release left the schedule a
		// deleted object (soak of v0.0.5, "pure virtual function call")
		if (squad->alife().scheduled().object(member->ID, true))
			Msg("! [kt alife] %s: member %s of the online squad was on the schedule of A-Life while offline", squad->name_replace(), member->name_replace());
		member->switch_online();
		squad->alife().graph().level().remove(member, true);
	}
}

bool kt_offline_request(CSE_ALifeDynamicObject* object, float distance, float out_radius); // kt (#771), alife_dynamic_object.cpp

void CSE_ALifeOnlineOfflineGroup::try_switch_offline()
{
	if (m_members.empty())
		return;

	if (kt_land_absent(this))
	{
		alife().switch_offline(this);
		return;
	}

	if (!can_switch_offline())
	{
		kt_bring_members_online(this);
		return;
	}

	if (!can_switch_online())
	{
		alife().switch_offline(this);
		return;
	}

	MEMBERS::iterator I = m_members.begin();
	MEMBERS::iterator E = m_members.end();
	float kt_nearest = flt_max;
	for (; I != E; ++I)
	{
		VERIFY3((*I).second->g_Alive(), "Incorrect situation : some of the OnlineOffline group members is dead",
		        (*I).second->name_replace());
		VERIFY3((*I).second->can_switch_offline(),
		        "Incorrect situation : some of the OnlineOffline group members cannot be switched online due to their personal properties",
		        (*I).second->name_replace());
		VERIFY3((*I).second->can_switch_online(),
		        "Incorrect situation : some of the OnlineOffline group members cannot be switched online due to their personal properties",
		        (*I).second->name_replace());

		const float kt_distance = alife().graph().actor()->o_Position.distance_to((*I).second->o_Position);
		if (kt_distance <= alife().offline_distance())
		{
			kt_bring_members_online(this);
			return;
		}
		kt_nearest = _min(kt_nearest, kt_distance);
	}

	// kt (#771, #772 step 2): by the request, as one object, its nearest member's distance
	if (!kt_offline_request(this, kt_nearest, alife().offline_distance()))
		return;
	alife().switch_offline(this);
}

void CSE_ALifeOnlineOfflineGroup::switch_online()
{
	R_ASSERT(!m_bOnline);
	m_bOnline = true;

	MEMBERS::iterator I = m_members.begin();
	MEMBERS::iterator E = m_members.end();
	for (; I != E; ++I)
	{
		if ((*I).second->m_bOnline == false)
			alife().add_online((*I).second, false);
	}

	alife().scheduled().remove(this);
	alife().graph().remove(this, m_tGraphID, false);
}

void CSE_ALifeOnlineOfflineGroup::switch_offline()
{
	R_ASSERT(m_bOnline);
	m_bOnline = false;

	// seamless world experiment (kt): the squad walks offline by its own brain, which was never told
	// of the squad going offline; see CALifeMonsterDetailPathManager::on_switch_offline
	if (g_kt_chunk.active) brain().on_switch_offline();

	if (!m_members.empty())
	{
		MEMBER* member = (*m_members.begin()).second;

		member->synchronize_location();

		o_Position = member->o_Position;
		m_tNodeID = member->m_tNodeID;
		m_tGraphID = member->m_tGraphID;
		m_fDistance = member->m_fDistance;
	}

	MEMBERS::iterator I = m_members.begin();
	MEMBERS::iterator E = m_members.end();
	for (; I != E; ++I)
	{
		if ((*I).second->m_bOnline == true)
		{
			(*I).second->clear_client_data();
			alife().remove_online((*I).second, false);
		}
	}

	alife().scheduled().add(this);
	alife().graph().add(this, m_tGraphID, false);
}

bool CSE_ALifeOnlineOfflineGroup::redundant() const
{
	return (m_members.empty());
}

void CSE_ALifeOnlineOfflineGroup::notify_on_member_death(MEMBER* member)
{
	unregister_member(member->ID);
}

void CSE_ALifeOnlineOfflineGroup::on_before_register()
{
	m_tGraphID = GameGraph::_GRAPH_ID(-1);
	m_flags.set(flUsedAI_Locations,FALSE);
}

void CSE_ALifeOnlineOfflineGroup::on_after_game_load()
{
	if (m_members.empty())
		return;

	ALife::_OBJECT_ID* temp = (ALife::_OBJECT_ID*)_alloca(m_members.size() * sizeof(ALife::_OBJECT_ID));
	ALife::_OBJECT_ID *i = temp, *e = temp + m_members.size();

	{
		MEMBERS::const_iterator I = m_members.begin();
		MEMBERS::const_iterator E = m_members.end();
		for (; I != E; ++I, ++i)
		{
			VERIFY(!(*I).second);
			*i = (*I).first;
		}
	}

	m_members.clear();

	for (i = temp; i != e; ++i)
		register_member(*i);
}

ALife::_OBJECT_ID CSE_ALifeOnlineOfflineGroup::commander_id()
{
	if (!m_members.empty())
		return (*m_members.begin()).first;
	return 0xffff;
}

CSE_ALifeOnlineOfflineGroup::MEMBERS const& CSE_ALifeOnlineOfflineGroup::squad_members() const
{
	return m_members;
}

u32 CSE_ALifeOnlineOfflineGroup::npc_count() const
{
	return m_members.size();
}

void CSE_ALifeOnlineOfflineGroup::clear_location_types()
{
	m_tpaTerrain.clear();
	MEMBERS::iterator I = m_members.begin();
	MEMBERS::iterator E = m_members.end();
	for (; I != E; ++I)
	{
		(*I).second->m_tpaTerrain.clear();
	}
}


void CSE_ALifeOnlineOfflineGroup::add_location_type(LPCSTR mask)
{
	setup_location_types_line(m_tpaTerrain, mask);
	MEMBERS::iterator I = m_members.begin();
	MEMBERS::iterator E = m_members.end();
	for (; I != E; ++I)
	{
		setup_location_types_line((*I).second->m_tpaTerrain, mask);
	}
}

void CSE_ALifeOnlineOfflineGroup::force_change_position(Fvector position)
{
	u32 new_level_vertex = ai().level_graph().vertex_id(position);
	if (!ai().level_graph().valid_vertex_id(new_level_vertex))
	{
		Msg("! [kt] force_change_position: [%s] to a point without an AI node [%f;%f;%f], stays", name_replace(), position.x, position.y, position.z);
		return;
	}
	GameGraph::_GRAPH_ID new_graph_vertex = ai().cross_table().vertex(new_level_vertex).game_vertex_id();
	o_Position = position;
	m_tNodeID = new_level_vertex;
	if (m_tGraphID != new_graph_vertex)
	{
		alife().graph().change(this, m_tGraphID, new_graph_vertex);
	}

	//m_tGraphID				= new_graph_vertex;
}

void CSE_ALifeOnlineOfflineGroup::on_failed_switch_online()
{
	MEMBERS::const_iterator I = m_members.begin();
	MEMBERS::const_iterator E = m_members.end();
	for (; I != E; ++I)
	{
		(*I).second->clear_client_data();
	}
}
