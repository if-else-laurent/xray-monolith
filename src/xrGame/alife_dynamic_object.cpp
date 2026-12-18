////////////////////////////////////////////////////////////////////////////
//	Module 		: alife_dynamic_object.cpp
//	Created 	: 27.10.2005
//  Modified 	: 27.10.2005
//	Author		: Dmitriy Iassenev
//	Description : ALife dynamic object class
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "xrServer_Objects_ALife.h"
#include "xrServer_Objects_ALife_Monsters.h" // kt (#332): the squad of an object already offline
#include "alife_simulator.h"
#include "alife_schedule_registry.h"
#include "alife_graph_registry.h"
#include "alife_object_registry.h"
#include "level_graph.h"
#include "game_level_cross_table.h"
#include "game_graph.h"
#include "xrServer.h"
#include "script_engine.h" // kt (#332): the Lua stack of a second switch_offline
#include "ai_space.h"
#include "level.h"
#include "map_manager.h"
#include "ai_space.h"
#include "../xrEngine/IGame_Level.h"
#include "Actor.h"
#include "holder_custom.h"
#include "alife_switch_manager.h" // kt (#772): kt_online_first
#include "alife_level_registry.h"
#include "kt_priority_game.h" // kt (#772 steps 3-4)

void CSE_ALifeDynamicObject::on_spawn()
{
#ifdef DEBUG
	//	Msg			("[LSS] spawning object [%d][%d][%s][%s]",ID,ID_Parent,name(),name_replace());
#endif
}

void CSE_ALifeDynamicObject::on_register()
{
	CSE_ALifeObject* object = this;
	while (object->ID_Parent != ALife::_OBJECT_ID(-1))
	{
		object = ai().alife().objects().object(object->ID_Parent);
		VERIFY(object);
	}

	if (!alife().graph().level().object(object->ID, true))
		clear_client_data();

    ::luabind::functor<void> funct;
    if (ai().script_engine().functor("_G.CSE_ALifeDynamicObject_on_register", funct))
        funct((u16)ID);
}

void CSE_ALifeDynamicObject::on_before_register()
{
}

void CSE_ALifeDynamicObject::on_unregister()
{
	::luabind::functor<void> funct;
	if (ai().script_engine().functor("_G.CSE_ALifeDynamicObject_on_unregister", funct))
		funct((u16)ID);
	Level().MapManager().OnObjectDestroyNotify(ID);
}

void CSE_ALifeDynamicObject::switch_online()
{
	R_ASSERT(!m_bOnline);
	m_bOnline = true;
	alife().add_online(this);
}

void CSE_ALifeDynamicObject::switch_offline()
{
	// kt (Anomaly): safe_release_manager.script checks se_obj.online and then calls switch_offline; once an
	// object already offline came here (#332, GAMMA, after a companion squad was dismissed) and the assert
	// closed the game. Switching it offline twice would remove it twice: told of, left as it is.
	// The Lua stack printed shows where the outermost call came from, not a call nested in C++ under another
	// object's switch_offline (remove_online, Perform_destroy): that one, and the squad, are told as well.
	static CSE_ALifeDynamicObject* kt_switching = nullptr;
	if (!m_bOnline)
	{
		const CSE_ALifeMonsterAbstract* monster = smart_cast<const CSE_ALifeMonsterAbstract*>(this);
		const u16 group = monster ? monster->m_group_id : u16(0xffff);
		const CSE_ALifeDynamicObject* squad = group != 0xffff ? ai().alife().objects().object(group, true) : nullptr;
		Msg("! [kt] switch_offline of an object already offline: [%s] id %u, parent %u, section [%s], squad %u (%s), "
		    "inside switch_offline of %s %u (#332)",
		    name_replace(), u32(ID), u32(ID_Parent), s_name.c_str(), u32(group),
		    squad ? (squad->m_bOnline ? "online" : "offline") : "none",
		    kt_switching ? kt_switching->name_replace() : "nothing", kt_switching ? u32(kt_switching->ID) : 0u);
		ai().script_engine().print_stack();
		return;
	}
	// kt (Anomaly, #441): a member of an online squad switched offline on its own - teleport_object of a man online,
	// safe_release_manager handed a living member, the logic's switch_offline - went through remove_online with the
	// registries: onto the schedule of A-Life and the vertex of the graph, though its squad stands for it there
	// (register_member). The squad, still online, brought it back at its next update with the line "was on the
	// schedule of A-Life while offline" (nights of v0.0.19 and v0.0.20: simulation squads, a man at a time, the same
	// man twice in a row while the release waited). It goes offline as its squad takes its members offline: without
	// the registries. The squad brings it back (kt_bring_members_online) or the release lets it go as before.
	// The Lua stack, or the outer switch_offline in C++, names who did it.
	if (g_kt_chunk.active)
		if (const CSE_ALifeMonsterAbstract* monster = smart_cast<const CSE_ALifeMonsterAbstract*>(this))
			if (monster->m_group_id != 0xffff)
				if (const CSE_ALifeOnlineOfflineGroup* squad = smart_cast<const CSE_ALifeOnlineOfflineGroup*>(ai().alife().objects().object(monster->m_group_id, true)))
					if (squad->m_bOnline)
					{
						Msg("* [kt alife] member [%s] id %u of the online squad [%s] goes offline on its own, off the schedule as with its squad, inside switch_offline of %s %u (#441)",
						    name_replace(), u32(ID), squad->name_replace(),
						    kt_switching ? kt_switching->name_replace() : "nothing", kt_switching ? u32(kt_switching->ID) : 0u);
						// the stack once a man: a release or a logic that takes him offline at every update
						// while his squad brings him back would print it every update
						static xr_set<u16> kt_told;
						if (kt_told.insert(ID).second)
							ai().script_engine().print_stack();
						CSE_ALifeDynamicObject* outer = kt_switching;
						kt_switching = this;
						m_bOnline = false;
						alife().remove_online(this, false);
						clear_client_data();
						kt_switching = outer;
						return;
					}
	CSE_ALifeDynamicObject* outer = kt_switching;
	kt_switching = this;
	m_bOnline = false;
	alife().remove_online(this);

	clear_client_data();
	kt_switching = outer;
}

void CSE_ALifeDynamicObject::add_online(const bool& update_registries)
{
	if (!update_registries)
		return;

	alife().scheduled().remove(this);
	alife().graph().remove(this, m_tGraphID, false);
}

void CSE_ALifeDynamicObject::add_offline(const xr_vector<ALife::_OBJECT_ID>& saved_children,
                                         const bool& update_registries)
{
	if (!update_registries)
		return;

	alife().scheduled().add(this);
	alife().graph().add(this, m_tGraphID, false);
}

bool CSE_ALifeDynamicObject::synchronize_location()
{
	if (!ai().level_graph().valid_vertex_id(m_tNodeID)) return false;

	if (!ai().level_graph().valid_vertex_position(o_Position) || ai().level_graph().inside(
		ai().level_graph().vertex(m_tNodeID),
		o_Position))
		return (true);

	u32 const new_vertex_id = ai().level_graph().vertex(m_tNodeID, o_Position);
	if (!m_bOnline && !ai().level_graph().inside(new_vertex_id, o_Position))
		return (true);

	m_tNodeID = new_vertex_id;
	GameGraph::_GRAPH_ID tGraphID = ai().cross_table().vertex(m_tNodeID).game_vertex_id();
	if (tGraphID != m_tGraphID)
	{
		if (!m_bOnline)
		{
			Fvector position = o_Position;
			u32 level_vertex_id = m_tNodeID;
			alife().graph().change(this, m_tGraphID, tGraphID);
			if (ai().level_graph().inside(ai().level_graph().vertex(level_vertex_id), position))
			{
				m_tNodeID = level_vertex_id;
				o_Position = position;
			}
		}
		else
		{
			VERIFY(ai().game_graph().vertex(tGraphID)->level_id() == alife().graph().level().level_id());
			m_tGraphID = tGraphID;
		}
	}

	m_fDistance = ai().cross_table().vertex(m_tNodeID).distance();

	return (true);
}

// Seamless world experiment (kt): how far the object is from the player for the second radius, the
// one of the objects that never leave by themselves. A zone counts from its edge, not its middle.
// A negative answer: the radius is off.
// kt (#771, #772 step 2): the radii of what stays online on its level (-kt_static_radius): 0.9 and 1.1 of it as
// before, with the priority core at least -kt_gap metres apart
static float kt_static_half_gap()
{
	const float r = g_kt_chunk.static_radius;
	return kt_prio::active() ? _max(r * .1f, kt_prio::g_settings.gap_m * .5f) : r * .1f;
}
static float kt_static_in() { return _max(0.f, g_kt_chunk.static_radius - kt_static_half_gap()); }
static float kt_static_out() { return g_kt_chunk.static_radius + kt_static_half_gap(); }
static float kt_static_distance(CSE_ALifeDynamicObject* object, const Fvector& actor)
{
	if (g_kt_chunk.static_radius <= 0.f || !ai().game_graph().kt_placed())
		return (-1.f);
	if (object->ID == 0)
		return (-1.f);
	float distance = actor.distance_to(object->o_Position);
	if (CSE_Shape* shape = smart_cast<CSE_Shape*>(object))
	{
		float extent = 0.f;
		for (u32 i = 0; i < shape->shapes.size(); i++)
		{
			const CShapeData::shape_def& def = shape->shapes[i];
			float reach = (def.type == CShapeData::cfSphere)
				              ? def.data.sphere.P.magnitude() + def.data.sphere.R
				              : def.data.box.c.magnitude() + def.data.box.i.magnitude() + def.data.box.j.magnitude() + def.data.box.k.magnitude();
			if (reach > extent) extent = reach;
		}
		distance -= extent;
	}
	return (_max(distance, 0.f));
}

// Seamless world experiment (kt): the land the object stands on is not there - the geometry of its
// level is let go or is about to be. Nothing comes online over nothing, and what is online leaves.
// Until now only the distances kept that true: a level went further away than anything stays online.
bool kt_land_absent(const CSE_ALifeDynamicObject* object)
{
	if (!g_kt_chunk.active || object->ID == 0 || object->ID_Parent != 0xffff || !ai().get_level_graph())
		return (false);
	const CLevelGraph& graph = ai().level_graph();
	if (!graph.kt_own_vertex_count() || !graph.valid_vertex_id(object->m_tNodeID))
		return (false);
	const u8 piece = graph.kt_piece_of(object->m_tNodeID);
	return (piece != 255 && !g_kt_chunk.present(piece));
}

// kt: how many objects went online this frame (CALifeSwitchManager::switch_online counts them). A neighbour
// taken in let 200-570 objects of its land online in one update - anomalies, restrictors, things, 220-270 ms
// of the client spawning them in one frame. With the world at most -kt_online_per_frame (12; 32 cost 60-100 ms) go in a
// frame; the rest stay offline till the next update, which comes the next frame.
static u32 kt_online_frame = u32(-1), kt_online_count = 0;
static u32 kt_load_near_frame = 0, kt_load_update_frame = 0;
// kt (#771, #772 step 2): when an object came online (Device.dwTimeGlobal; 0 - not known): it stays -kt_online_hold s
static u32 kt_online_at[0x10000];
static void kt_online_since(ALife::_OBJECT_ID id) { kt_online_at[id] = _max(1u, Device.dwTimeGlobal); }
void kt_online_counted(CSE_ALifeDynamicObject* object)
{
	if (object && g_kt_chunk.active)
	{
		kt_prio::online_counted(kt_prio::collection_of(object)); // kt (#772): by collections
		kt_online_since(object->ID);
	}
	// only what really went: an object that passes the budget and fails further on (762 frames of the screen on a
	// save of the own build) must not hold the screen
	if (Device.dwPrecacheFrame)
		kt_load_near_frame = Device.dwFrame;
	if (kt_online_frame != Device.dwFrame)
	{
		kt_online_frame = Device.dwFrame;
		kt_online_count = 0;
	}
	kt_online_count++;
}
// kt (#314): on the loading screen what is within -kt_online_load of the player comes online at once, the rest
// waits for the game and its budget. Without this the living near the player came after ~1000 other objects, 20-30 s
// into the game. It also keeps a squad from the rule of the scripts that bans coming online within excl_dist
// of the player (sim_squad_scripted:check_online_status, #319): a squad that missed the first update, which is
// before the first check of the scripts, stayed offline in front of the player until he walked away.
void kt_load_updated() { if (Device.dwPrecacheFrame) kt_load_update_frame = Device.dwFrame; }
bool kt_load_pending()
{
	// a clean update after the last near object, and that object's way to the client
	return (!kt_load_update_frame || kt_load_update_frame <= kt_load_near_frame || Device.dwFrame <= kt_load_near_frame + 3);
}
void kt_online_wait(ALife::_OBJECT_ID id);
static bool kt_online_request(const CSE_ALifeDynamicObject* object);
// kt (#772): the core decides now - on, and not on the load screen (there the old path: -kt_online_load, the budget)
bool kt_core_now() { return kt_prio::active() && !Device.dwPrecacheFrame; }
// kt: true - the object does not come online now. Asked only of an object that wants to and may (in its radius, over
// its land, its rules passed).
bool kt_online_full(const CSE_ALifeDynamicObject* object)
{
	if (g_kt_chunk.active && object->ID != 0 && Device.dwPrecacheFrame && g_kt_chunk.online_at_load > 0.f)
	{
		if (object->alife().graph().actor()->o_Position.distance_to(object->o_Position) > g_kt_chunk.online_at_load)
			return (true);
		return (false);
	}
	if (!g_kt_chunk.active || object->ID == 0)
		return (false);
	if (kt_core_now())
		return (kt_online_request(object));
	if (!g_kt_chunk.online_per_frame || kt_online_frame != Device.dwFrame)
		return (false);
	if (kt_online_count < g_kt_chunk.online_per_frame)
		return (false);
	g_kt_chunk.busy();
	kt_online_wait(object->ID);
	return (true);
}

// kt (#772, the priority map, docs/world-priority.md 2.2 - its first piece): an object the frame's budget turned away
// waited for the whole round of the level's registry (900 us of A-Life a frame - many frames on a level of thousands),
// while the round let online whatever came next by id. The turned away are kept here, and the next update lets them
// online first, the living before things and the near before the far (kt_online_first). At most 4096 kept; an id
// that is no longer an offline object of the player's level is dropped.
static xr_vector<ALife::_OBJECT_ID> kt_waiting;
static xr_set<ALife::_OBJECT_ID> kt_waiting_set;
// kt (#772 step 3, the priority core): an object that wants to come online is a request; the requests of an update
// go online at its end by their collections' counts (-kt_online_per_frame split by the shares, the remainder to the
// others) and by the key, the most important first. Mandatory ones (an enemy within -kt_mandatory, a hazard within a
// step) go at once. The rest stay requests for the next update; each is checked anew when its turn comes.
struct KtRequest
{
	ALife::_OBJECT_ID id;
	kt_prio::Collection c;
	kt_prio::Key key;
};
static xr_vector<KtRequest> kt_requests;
static xr_set<ALife::_OBJECT_ID> kt_requests_set;
static ALife::_OBJECT_ID kt_admitting = ALife::_OBJECT_ID(-1);
static bool kt_online_request(const CSE_ALifeDynamicObject* object)
{
	CSE_ALifeDynamicObject* o = const_cast<CSE_ALifeDynamicObject*>(object);
	kt_prio::wanted(o->ID);
	if (o->ID == kt_admitting)
		return (false); // its turn
	kt_prio::Verdict v;
	kt_prio::judge(o, v);
	if (v.mandatory)
	{
		kt_prio::mandatory_one();
		return (false);
	}
	if (kt_requests.size() < 4096 && kt_requests_set.insert(o->ID).second)
		kt_requests.push_back({o->ID, v.c, v.key});
	g_kt_chunk.busy();
	return (true);
}
static u32 kt_rank_of(kt_prio::Collection c)
{
	for (u32 r = 0; r < kt_prio::count; ++r)
		if (kt_prio::rank[r] == c)
			return r;
	return kt_prio::count;
}
void kt_online_admit(CALifeSwitchManager& manager)
{
	if (kt_requests.empty() || !kt_prio::active() || Device.dwPrecacheFrame)
		return;
	xr_vector<KtRequest> asked;
	asked.swap(kt_requests);
	kt_requests_set.clear();
	// checked and judged anew: the camera has turned, the object may have gone (the level registry - the actor's
	// level only, a valid vertex; a member of a squad is left to its squad, #206)
	xr_vector<std::pair<CSE_ALifeDynamicObject*, KtRequest>> live;
	live.reserve(asked.size());
	for (const KtRequest& r : asked)
	{
		CSE_ALifeDynamicObject* o = ai().alife().graph().level().object(r.id, true);
		if (!o || o->m_bOnline || o->ID_Parent != 0xffff)
			continue;
		CSE_ALifeMonsterAbstract* monster = smart_cast<CSE_ALifeMonsterAbstract*>(o);
		if (monster && monster->m_group_id != 0xffff)
			continue;
		kt_prio::Verdict v;
		kt_prio::judge(o, v);
		live.push_back({o, {r.id, v.c, v.key}});
	}
	std::sort(live.begin(), live.end(), [](const auto& a, const auto& b) {
		const u32 ra = kt_rank_of(a.second.c), rb = kt_rank_of(b.second.c);
		return ra != rb ? ra < rb : a.second.key > b.second.key;
	});
	xr_vector<u32> later;
	for (int pass = 1; pass <= 2; ++pass)
	{
		const u32 n = pass == 1 ? u32(live.size()) : u32(later.size());
		for (u32 k = 0; k < n; ++k)
		{
			const u32 i = pass == 1 ? k : later[k];
			auto& one = live[i];
			if (kt_prio::count_allowance(one.second.c, pass) == 0)
			{
				if (pass == 1)
					later.push_back(i);
				else if (kt_requests_set.insert(one.second.id).second)
				{
					kt_requests.push_back(one.second); // the next update, in this order
					kt_prio::deferred(one.second.c);
				}
				continue;
			}
			// taken anew by its id: a script called by an earlier one's switch_online may have released it
			CSE_ALifeDynamicObject* o = ai().alife().graph().level().object(one.second.id, true);
			if (!o || o->m_bOnline)
				continue;
			const ALife::_OBJECT_ID before = kt_admitting; // a nested switch_object keeps the outer one's
			kt_admitting = one.second.id;
			manager.switch_object(o);
			kt_admitting = before;
		}
	}
	if (!kt_requests.empty())
		g_kt_chunk.busy();
}
// kt (#771, #772 step 2): going offline by distance is a request too. The requests of an update leave at its end,
// the least important first (the reverse of coming online: the rank of the collection backwards, then the key upwards
// - the dead, the far, the unseen before the near), at most -kt_offline_per_frame an update; the rest stay requests,
// each checked anew. One that came online less than -kt_online_hold s ago stays, unless the player is past its
// offline radius and the gap. A level that goes as a whole, an object that may not stay online - past it all (#786).
static xr_vector<KtRequest> kt_off_requests;
static xr_set<ALife::_OBJECT_ID> kt_off_set;
static ALife::_OBJECT_ID kt_releasing = ALife::_OBJECT_ID(-1);
static u32 kt_off_held = 0, kt_off_deferred = 0;
bool kt_offline_request(CSE_ALifeDynamicObject* object, float distance, float out_radius)
{
	if (!kt_prio::active() || Device.dwPrecacheFrame || object->ID == kt_releasing)
		return (true);
	const u32 at = kt_online_at[object->ID];
	if (kt_prio::g_settings.hold_s > 0.f && at && Device.dwTimeGlobal - at < u32(kt_prio::g_settings.hold_s * 1000.f) &&
	    distance <= out_radius + kt_prio::g_settings.gap_m)
	{
		kt_off_held++;
		return (false);
	}
	if (kt_prio::g_settings.offline_per_frame <= 0.f)
		return (true);
	if (kt_off_requests.size() < 0x10000 && kt_off_set.insert(object->ID).second)
	{
		kt_prio::Verdict v;
		kt_prio::judge(object, v);
		kt_off_requests.push_back({object->ID, v.c, v.key});
	}
	return (false);
}
void kt_offline_admit(CALifeSwitchManager& manager)
{
	if (kt_off_requests.empty())
		return;
	xr_vector<KtRequest> asked;
	asked.swap(kt_off_requests);
	kt_off_set.clear();
	if (!kt_prio::active() || Device.dwPrecacheFrame)
		return; // the next update decides again, past the core
	std::stable_sort(asked.begin(), asked.end(), [](const KtRequest& a, const KtRequest& b) {
		const u32 ra = kt_rank_of(a.c), rb = kt_rank_of(b.c);
		return ra != rb ? ra > rb : a.key < b.key;
	});
	const u32 most = u32(kt_prio::g_settings.offline_per_frame);
	u32 taken = 0;
	for (const KtRequest& r : asked)
	{
		CSE_ALifeDynamicObject* o = ai().alife().objects().object(r.id, true);
		if (!o || !o->m_bOnline)
			continue;
		if (taken >= most)
		{
			if (kt_off_set.insert(r.id).second)
				kt_off_requests.push_back(r);
			kt_off_deferred++;
			continue;
		}
		// asked anew: the player may have come back; a member of an online squad is its squad's
		const ALife::_OBJECT_ID before = kt_releasing;
		kt_releasing = r.id;
		manager.switch_object(o); // may release it (redundant: a dead monster past its time, an empty squad)
		kt_releasing = before;
		CSE_ALifeDynamicObject* after = ai().alife().objects().object(r.id, true);
		if (!after || !after->m_bOnline)
			taken++;
	}
	static u32 told_at = 0;
	if (Device.dwTimeGlobal > told_at + 60000 && (kt_off_held || kt_off_deferred))
	{
		told_at = Device.dwTimeGlobal;
		Msg("* [kt prio] going offline, 60 s: %u held by -kt_online_hold, %u waited for the next update", kt_off_held,
		    kt_off_deferred);
		kt_off_held = kt_off_deferred = 0;
	}
}
void kt_online_forget() // a new A-Life or a load: the ids kept name nothing of it
{
	kt_off_requests.clear();
	kt_off_set.clear();
	kt_prio::forget_all();
	ZeroMemory(kt_online_at, sizeof(kt_online_at));
	kt_waiting.clear();
	kt_waiting_set.clear();
	kt_requests.clear();
	kt_requests_set.clear();
}
void kt_online_wait(ALife::_OBJECT_ID id)
{
	if (kt_waiting.size() < 4096 && kt_waiting_set.insert(id).second) // a set, not a search of up to 4096 a refusal
		kt_waiting.push_back(id);
}
static bool kt_living(CSE_ALifeDynamicObject* o)
{
	return (smart_cast<CSE_ALifeCreatureAbstract*>(o) || smart_cast<CSE_ALifeOnlineOfflineGroup*>(o));
}
void kt_online_first(CALifeSwitchManager& manager)
{
	if (kt_waiting.empty() || !g_kt_chunk.active || Device.dwPrecacheFrame)
		return;
	xr_vector<ALife::_OBJECT_ID> ids;
	ids.swap(kt_waiting);
	kt_waiting_set.clear();
	const Fvector& actor = ai().alife().graph().actor()->o_Position;
	struct Item
	{
		ALife::_OBJECT_ID id; // not the object: switch_object of an earlier one may release it (engine-contract 09.12)
		float key;
	};
	xr_vector<Item> items;
	items.reserve(ids.size());
	for (const ALife::_OBJECT_ID id : ids)
	{
		// kt (engine-contract 09.12): the level registry - the set the ordinary round goes over, so the actor's level
		// only, with a valid vertex - not all objects (an id kept from before a load could be another object now, a
		// member of a squad among them: it would go online alone, #206). A member of a squad is left to its squad.
		CSE_ALifeDynamicObject* o = ai().alife().graph().level().object(id, true);
		if (!o || o->m_bOnline || o->ID_Parent != 0xffff)
			continue;
		CSE_ALifeMonsterAbstract* monster = smart_cast<CSE_ALifeMonsterAbstract*>(o);
		if (monster && monster->m_group_id != 0xffff)
			continue;
		// the key: the living first (a class of their own), then by distance
		items.push_back({o->ID, (kt_living(o) ? 0.f : 1.e6f) + actor.distance_to(o->o_Position)});
	}
	std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.key < b.key; });
	for (u32 i = 0; i < items.size(); ++i)
	{
		if (g_kt_chunk.online_per_frame && kt_online_frame == Device.dwFrame && kt_online_count >= g_kt_chunk.online_per_frame)
		{
			for (u32 j = i; j < items.size(); ++j)
				kt_online_wait(items[j].id); // still first next time, in this order
			break;
		}
		CSE_ALifeDynamicObject* o = ai().alife().graph().level().object(items[i].id, true);
		if (o && !o->m_bOnline)
			manager.switch_object(o);
	}
}

void CSE_ALifeDynamicObject::try_switch_online()
{
	CSE_ALifeSchedulable* schedulable = smart_cast<CSE_ALifeSchedulable*>(this);
	// checking if the abstract monster has just died
	if (schedulable)
	{
		if (!schedulable->need_update(this))
		{
			if (alife().scheduled().object(ID, true))
				alife().scheduled().remove(this);
		}
		else if (!alife().scheduled().object(ID, true))
			alife().scheduled().add(this);
	}

	// without the core (or on the load screen) the budget is asked here, as before it (kt_online_wait of all turned
	// away); with it - once the object is in its radius, below
	if (!can_switch_online() || kt_land_absent(this) || (!kt_core_now() && kt_online_full(this)))
	{
		on_failed_switch_online();
		return;
	}

	// kt (#772 step 3): the frame's budget is asked once the object is in its radius - before, every offline object
	// the round went over was turned away and kept as waiting. Turned away by the priority core the object keeps its
	// client data (its state saved when it went offline, a corpse's pose): it only waits; without the core as before.
	if (!can_switch_offline())
	{
		const float kt_distance = kt_static_distance(this, alife().graph().actor()->o_Position);
		if (kt_distance > kt_static_in())
		{
			on_failed_switch_online();
			return;
		}
		if (kt_core_now() && kt_online_full(this))
			return;
		alife().switch_online(this);
		return;
	}

	const float kt_distance = alife().graph().actor()->o_Position.distance_to(o_Position);
	if (kt_distance > alife().online_distance())
	{
		// kt (#772 step 4, #251): the ring ahead - a living one's models read before it comes
		if (g_kt_chunk.active && kt_distance <= alife().online_distance() + kt_prio::g_settings.ahead_m &&
		    kt_prio::collection_of(this) == kt_prio::living)
			kt_prio::ahead(this);
		on_failed_switch_online();
		return;
	}

	if (kt_core_now() && kt_online_full(this))
		return;

	alife().switch_online(this);
}

// Seamless world experiment (kt, #366): a car (it stays online, as a physic object does) has its place
// moved on the client only - its net_Export carries no position in a single game, so o_Position stays where
// it was spawned or saved. The radius of such objects measured from there: a GAMMA car in Darkscape, driven
// 385 m from its spawn (-kt_static_radius 350 x 1.1), went offline under the player and came back online at
// its spawn with him (2026-11-04). The client's place, angle and AI node are taken here.
// Returns true when the actor sits in it: what he drives does not go offline.
static bool kt_static_from_client(CSE_ALifeDynamicObject* object)
{
	if (!g_kt_chunk.active || object->ID == 0 || object->ID_Parent != 0xffff || !g_pGameLevel)
		return (false);
	CObject* client = Level().Objects.net_Find(object->ID);
	// only what the actor can drive; the rest are left as they were
	CHolderCustom* holder = client ? smart_cast<CHolderCustom*>(client) : nullptr;
	if (!holder)
		return (false);
	CActor* actor = Actor();
	const bool held = actor && actor->Holder() == holder;
	const Fvector& position = client->Position();
	if (object->o_Position.similar(position, 1.f))
		return (held);
	object->o_Position.set(position);
	client->XFORM().getXYZ(object->o_Angle);
	// the AI node under it too: the node kept from the spawn took the car offline once the actor got out of it far
	// away - the land of the spawn's level let go (kt_land_absent), the car vanished in front of him (GAMMA copy,
	// Darkscape to Cordon by the road, 2026-11-06). Off the AI map the node of its last place on it stays. The
	// node by the cell only (vertex_id is O(log N)): CLevelGraph::vertex falls back to a search of all the world's
	// nodes when nothing is under the place. Online it is in no graph registry: add_offline takes the new one.
	if (ai().get_level_graph() && ai().level_graph().valid_vertex_position(position))
	{
		const u32 node = ai().level_graph().vertex_id(position);
		if (ai().level_graph().valid_vertex_id(node))
		{
			object->m_tNodeID = node;
			object->m_tGraphID = ai().cross_table().vertex(node).game_vertex_id();
			object->m_fDistance = ai().cross_table().vertex(node).distance();
		}
	}
	return (held);
}

void CSE_ALifeDynamicObject::try_switch_offline()
{
	if (!can_switch_offline() && kt_static_from_client(this))
		return;

	// seamless world experiment (kt): a member of a squad that is online does not go offline on its
	// own - the squad switches its members. The escort ecologist's squad, held online by the scripts,
	// had its member taken offline by the distance alone, over and over (2026-10-14).
	if (g_kt_chunk.active)
		if (CSE_ALifeMonsterAbstract* monster = smart_cast<CSE_ALifeMonsterAbstract*>(this))
			if (monster->m_group_id != 0xffff)
				if (CSE_ALifeOnlineOfflineGroup* squad = smart_cast<CSE_ALifeOnlineOfflineGroup*>(ai().alife().objects().object(monster->m_group_id, true)))
					if (squad->m_bOnline)
						return;

	if (kt_land_absent(this))
	{
		alife().switch_offline(this);
		return;
	}

	if (!can_switch_offline())
	{
		if (g_kt_chunk.static_radius > 0.f && can_switch_online())
		{
			const float kt_distance = kt_static_distance(this, alife().graph().actor()->o_Position);
			if (kt_distance > kt_static_out() && kt_offline_request(this, kt_distance, kt_static_out()))
				alife().switch_offline(this);
		}
		return;
	}

	if (!can_switch_online())
	{
		alife().switch_offline(this);
		return;
	}

	const float kt_distance = alife().graph().actor()->o_Position.distance_to(o_Position);
	if (kt_distance <= alife().offline_distance())
		return;

	if (!kt_offline_request(this, kt_distance, alife().offline_distance()))
		return;
	alife().switch_offline(this);
}

bool CSE_ALifeDynamicObject::redundant() const
{
	return (false);
}

/// ---------------------------- CSE_ALifeInventoryBox ---------------------------------------------

void CSE_ALifeInventoryBox::add_online(const bool& update_registries)
{
	CSE_ALifeDynamicObjectVisual* object = (this);

	NET_Packet tNetPacket;
	ClientID clientID;
	clientID.set(
		object->alife().server().GetServerClient() ? object->alife().server().GetServerClient()->ID.value() : 0);

	ALife::OBJECT_IT I = object->children.begin();
	ALife::OBJECT_IT E = object->children.end();
	for (; I != E; ++I)
	{
		CSE_ALifeDynamicObject* l_tpALifeDynamicObject = ai().alife().objects().object(*I);
		CSE_ALifeInventoryItem* l_tpALifeInventoryItem = smart_cast<CSE_ALifeInventoryItem*>(l_tpALifeDynamicObject);
		R_ASSERT2(l_tpALifeInventoryItem, "Non inventory item object has parent?!");
		l_tpALifeInventoryItem->base()->s_flags.or(M_SPAWN_UPDATE);
		CSE_Abstract* l_tpAbstract = smart_cast<CSE_Abstract*>(l_tpALifeInventoryItem);
		object->alife().server().entity_Destroy(l_tpAbstract);

#ifdef DEBUG
		//		if (psAI_Flags.test(aiALife))
//			Msg					("[LSS] Spawning item [%s][%s][%d]",l_tpALifeInventoryItem->base()->name_replace(),*l_tpALifeInventoryItem->base()->s_name,l_tpALifeDynamicObject->ID);
		Msg						(
			"[LSS][%d] Going online [%d][%s][%d] with parent [%d][%s] on '%s'",
			Device.dwFrame,
			Device.dwTimeGlobal,
			l_tpALifeInventoryItem->base()->name_replace(),
			l_tpALifeInventoryItem->base()->ID,
			ID,
			name_replace(),
			"*SERVER*"
		);
#endif

		l_tpALifeDynamicObject->o_Position = object->o_Position;
		l_tpALifeDynamicObject->m_tNodeID = object->m_tNodeID;
		object->alife().server().Process_spawn(tNetPacket, clientID,FALSE, l_tpALifeInventoryItem->base());
		l_tpALifeDynamicObject->s_flags.and(u16(-1) ^ M_SPAWN_UPDATE);
		l_tpALifeDynamicObject->m_bOnline = true;
	}

	CSE_ALifeDynamicObjectVisual::add_online(update_registries);
}

void CSE_ALifeInventoryBox::add_offline(const xr_vector<ALife::_OBJECT_ID>& saved_children,
                                        const bool& update_registries)
{
	CSE_ALifeDynamicObjectVisual* object = (this);

	for (u32 i = 0, n = saved_children.size(); i < n; ++i)
	{
		CSE_ALifeDynamicObject* child = smart_cast<CSE_ALifeDynamicObject*>(
			ai().alife().objects().object(saved_children[i], true));
		// R_ASSERT(child);
		if (!child)
		{
			Msg("[DO] can't switch child [%d] offline, it's null", saved_children[i]);
			continue;
		}
		child->m_bOnline = false;

		CSE_ALifeInventoryItem* inventory_item = smart_cast<CSE_ALifeInventoryItem*>(child);
		VERIFY2(inventory_item, "Non inventory item object has parent?!");
#ifdef DEBUG
		//		if (psAI_Flags.test(aiALife))
//			Msg					("[LSS] Destroying item [%s][%s][%d]",inventory_item->base()->name_replace(),*inventory_item->base()->s_name,inventory_item->base()->ID);
		Msg						(
			"[LSS][%d] Going offline [%d][%s][%d] with parent [%d][%s] on '%s'",
			Device.dwFrame,
			Device.dwTimeGlobal,
			inventory_item->base()->name_replace(),
			inventory_item->base()->ID,
			ID,
			name_replace(),
			"*SERVER*"
		);
#endif

		ALife::_OBJECT_ID item_id = inventory_item->base()->ID;
		inventory_item->base()->ID = object->alife().server().PerformIDgen(item_id);

		if (!child->can_save())
		{
			// kt [perf] #549: the list walked is a copy the release does not shorten; stepping back looked at the
			// released child again and left the last child out - online by its flag, in the level's list, under a
			// freed id (two objects under one id later, as in #543). Upstream dropped the same step in add_offline_impl.
			object->alife().release(child);
			continue;
		}
		child->clear_client_data();
		object->alife().graph().add(child, child->m_tGraphID, false);
		//		object->alife().graph().attach	(*object,inventory_item,child->m_tGraphID,true);
		alife().graph().remove(child, child->m_tGraphID);
		children.push_back(child->ID);
		child->ID_Parent = ID;
	}


	CSE_ALifeDynamicObjectVisual::add_offline(saved_children, update_registries);
}

void CSE_ALifeDynamicObject::clear_client_data()
{
#ifdef DEBUG
	if (!client_data.empty())
		Msg						("CSE_ALifeDynamicObject::switch_offline: client_data is cleared for [%d][%s]",ID,name_replace());
#endif // DEBUG
	if (!keep_saved_data_anyway())
		client_data.clear();
}

void CSE_ALifeDynamicObject::on_failed_switch_online()
{
	clear_client_data();
}
