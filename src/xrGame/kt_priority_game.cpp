#include "stdafx.h"
#include "kt_priority_game.h"
#include "../xrEngine/IGame_Level.h"
#include "../xrEngine/xr_object.h"
#include "../xrEngine/Render.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "xrServer_Objects_ALife_Items.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "alife_graph_registry.h"
#include "relation_registry.h"

// kt (Anomaly/GAMMA/Monolith, #772 steps 3-4): see kt_priority_game.h

namespace kt_prio
{
static bool kt_hostile(CSE_ALifeDynamicObject* o)
{
	CSE_ALifeTraderAbstract* npc = smart_cast<CSE_ALifeTraderAbstract*>(o);
	if (!npc)
		return smart_cast<CSE_ALifeMonsterAbstract*>(o) != nullptr; // a monster
	CSE_ALifeTraderAbstract* actor = ai().get_alife() ? smart_cast<CSE_ALifeTraderAbstract*>(ai().alife().graph().actor()) : nullptr;
	if (!actor)
		return false;
	// the attitude of the stalker to the actor as RELATION_REGISTRY::GetAttitude sums it, without the rank and the
	// reputation (reading them makes the specific character of an offline NPC); NO_COMMUNITY_INDEX gives 0
	static const int threshold = pSettings->r_s16("game_relations", "attitude_neutal_threshold");
	const int attitude = int(RELATION_REGISTRY().GetGoodwill(o->ID, actor->object_id())) +
		int(RELATION_REGISTRY().GetCommunityGoodwill(npc->Community(), actor->object_id())) +
		int(RELATION_REGISTRY().GetCommunityRelation(npc->Community(), actor->Community()));
	return attitude < threshold;
}

// nearness with a look: in the camera's cone an object counts half as far, behind it half as far again
static float kt_seen_metres(const Fvector& p, bool& in_view)
{
	Fvector to;
	to.sub(p, Device.vCameraPosition);
	const float d = to.magnitude();
	if (d < 1.f)
	{
		in_view = true;
		return d;
	}
	to.div(d);
	const float cosine = to.dotproduct(Device.vCameraDirection);
	in_view = cosine > .5f; // 60 degrees each side
	return in_view ? d * .5f : cosine < -.3f ? d * 1.5f : d;
}

Collection collection_of(CSE_ALifeDynamicObject* o)
{
	if (smart_cast<CSE_ALifeCreatureAbstract*>(o) || smart_cast<CSE_ALifeOnlineOfflineGroup*>(o))
		return living;
	if (smart_cast<CSE_ALifeCustomZone*>(o) || smart_cast<CSE_ALifeSpaceRestrictor*>(o))
		return hazards;
	if (smart_cast<CSE_ALifeInventoryItem*>(o) || smart_cast<CSE_ALifeInventoryBox*>(o))
		return items;
	if (smart_cast<CSE_ALifeObjectHangingLamp*>(o))
		return lights;
	return physics;
}

void judge(CSE_ALifeDynamicObject* o, Verdict& v)
{
	v.c = collection_of(o);
	v.mandatory = false;
	v.hostile = false;
	bool in_view = false;
	const float distance = Device.vCameraPosition.distance_to(o->o_Position);
	float metres = kt_seen_metres(o->o_Position, in_view);
	u32 cls = 1;
	switch (v.c)
	{
	case living:
		{
			CSE_ALifeDynamicObject* who = o;
			float nearest = distance;
			if (CSE_ALifeOnlineOfflineGroup* squad = smart_cast<CSE_ALifeOnlineOfflineGroup*>(o))
			{
				// a squad: its nearest member speaks for it, its first one for its side
				who = squad->squad_members().empty() ? o : (*squad->squad_members().begin()).second;
				for (const auto& member : squad->squad_members())
				{
					const float d = Device.vCameraPosition.distance_to(member.second->o_Position);
					if (d < nearest)
					{
						nearest = d;
						metres = kt_seen_metres(member.second->o_Position, in_view);
					}
				}
			}
			CSE_ALifeCreatureAbstract* creature = smart_cast<CSE_ALifeCreatureAbstract*>(who);
			if (creature && !creature->g_Alive())
			{
				cls = lc_dead;
				break;
			}
			v.hostile = kt_hostile(who);
			if (v.hostile && nearest < g_settings.mandatory_m)
			{
				cls = lc_hostile_near;
				v.mandatory = true;
			}
			else if (v.hostile)
				cls = in_view ? lc_hostile_view : lc_hostile;
			else
				cls = in_view ? lc_neutral_view : lc_neutral;
			break;
		}
	case hazards:
		{
			// from the edge of the zone: an anomaly the actor steps into comes past the budget
			float edge = distance;
			if (CSE_Shape* shape = smart_cast<CSE_Shape*>(o))
			{
				float extent = 0.f;
				for (u32 i = 0; i < shape->shapes.size(); i++)
				{
					const CShapeData::shape_def& def = shape->shapes[i];
					const float reach = (def.type == CShapeData::cfSphere)
						                    ? def.data.sphere.P.magnitude() + def.data.sphere.R
						                    : def.data.box.c.magnitude() + def.data.box.i.magnitude() + def.data.box.j.magnitude() + def.data.box.k.magnitude();
					if (reach > extent) extent = reach;
				}
				edge = _max(0.f, distance - extent);
			}
			metres = edge;
			v.mandatory = edge < 5.f && smart_cast<CSE_ALifeCustomZone*>(o) != nullptr;
			cls = v.mandatory ? 4 : in_view ? 3 : 2;
			break;
		}
	case items:
		{
			const bool placeable = !strncmp(o->s_name.c_str(), "placeable", 9);
			if (placeable)
				cls = 2; // the boxes and the furniture (#771)
			else if (smart_cast<CSE_ALifeItemWeapon*>(o) || smart_cast<CSE_ALifeInventoryBox*>(o))
				cls = 4;
			else if (in_view && distance < 30.f)
				cls = 5;
			else
				cls = 3;
			break;
		}
	default:
		cls = in_view ? 3 : 2;
		break;
	}
	v.metres = distance;
	v.key = key(cls, metres);
}

// the destroy queue asks for a client object's collection and key. It runs on the main thread while A-Life may run on
// the game thread (mtALife): no server object is read there - the collection and the class are those the object came
// online with (remember, the client's spawn), the nearness is its place now; one never remembered goes with the least
// important things.
static u8 s_client_c[0x10000];
static u16 s_client_cls[0x10000];
void remember(u16 id, const Verdict& v)
{
	s_client_c[id] = u8(v.c) + 1;
	s_client_cls[id] = u16(_min(key_class(v.key), 65535u));
}
static void kt_key_of(CObject* O, Collection& c, Key& k)
{
	const u16 id = O->ID();
	const float d = Device.vCameraPosition.distance_to(O->Position());
	if (!s_client_c[id])
	{
		c = items;
		k = key(0, d);
		return;
	}
	c = Collection(s_client_c[id] - 1);
	k = key(s_client_cls[id], d);
}
static struct kt_key_of_set
{
	kt_key_of_set() { g_key_of = kt_key_of; }
} kt_key_of_set_;

// --- the ring ahead (#251) ---
static xrCriticalSection s_ahead_lock;
static xr_vector<shared_str> s_ahead_asked; // for the prefetch thread
static xr_vector<std::pair<shared_str, u32>> s_ahead_read; // read by it, their textures wait; the time it was read
static xr_map<u16, u32> s_ahead_when; // an object's models asked for at; again after 60 s
static u32 s_ahead_models = 0, s_ahead_textures_done = 0;

static void kt_ahead_one(LPCSTR visual, xr_vector<shared_str>& to)
{
	if (!visual || !visual[0])
		return;
	string_path name;
	xr_strcpy(name, visual);
	xr_strlwr(name);
	if (strext(name)) *strext(name) = 0;
	to.push_back(shared_str(name));
}

void ahead(CSE_ALifeDynamicObject* o)
{
	if (!active() || g_settings.ahead_m <= 0.f)
		return;
	const u32 now = Device.dwTimeGlobal;
	xrCriticalSection::raii guard(&s_ahead_lock);
	auto when = s_ahead_when.find(o->ID);
	if (when != s_ahead_when.end() && now < when->second + 60000)
		return;
	if (s_ahead_asked.size() > 256)
		return;
	s_ahead_when[o->ID] = now;
	if (CSE_ALifeOnlineOfflineGroup* squad = smart_cast<CSE_ALifeOnlineOfflineGroup*>(o))
	{
		for (const auto& member : squad->squad_members())
			if (member.second->visual())
			{
				kt_ahead_one(member.second->visual()->get_visual(), s_ahead_asked);
				if (pSettings->line_exist(member.second->s_name.c_str(), "visual"))
					kt_ahead_one(pSettings->r_string(member.second->s_name.c_str(), "visual"), s_ahead_asked);
			}
	}
	else if (o->visual())
		kt_ahead_one(o->visual()->get_visual(), s_ahead_asked);
	if (s_ahead_when.size() > 4096)
		s_ahead_when.clear();
}

bool ahead_waiting()
{
	xrCriticalSection::raii guard(&s_ahead_lock);
	return !s_ahead_asked.empty();
}

bool ahead_take(xr_vector<shared_str>& models)
{
	xrCriticalSection::raii guard(&s_ahead_lock);
	models.swap(s_ahead_asked);
	s_ahead_asked.clear();
	// the same model asked by several members once
	std::sort(models.begin(), models.end(), [](const shared_str& a, const shared_str& b) { return a._get() < b._get(); });
	models.erase(std::unique(models.begin(), models.end()), models.end());
	return !models.empty();
}

void ahead_read(const xr_vector<shared_str>& models)
{
	xrCriticalSection::raii guard(&s_ahead_lock);
	for (const shared_str& m : models)
		if (s_ahead_read.size() < 512)
			s_ahead_read.emplace_back(m, Device.dwTimeGlobal);
	s_ahead_models += models.size();
}

void ahead_textures(float budget_ms)
{
	if (budget_ms <= 0.f || !::Render)
		return;
	xr_vector<std::pair<shared_str, u32>> work;
	{
		xrCriticalSection::raii guard(&s_ahead_lock);
		if (s_ahead_read.empty())
			return;
		work.swap(s_ahead_read);
	}
	CTimer timer;
	timer.Start();
	u32 i = 0;
	for (; i < work.size(); ++i)
	{
		const float left = budget_ms - timer.GetElapsed_sec() * 1000.f;
		if (left <= 0.f)
			break;
		const int done = ::Render->kt_textures_ahead(work[i].first.c_str(), left);
		if (done == 0)
			break; // the budget is spent inside this model: it goes on next frame
		if (done == 1)
			s_ahead_textures_done++;
		// -1: the model is no longer in the pool (let go as idle) - nothing to do
	}
	const float ms = timer.GetElapsed_sec() * 1000.f;
	if (ms > 0.f)
		spend(living, ms, 0);
	if (i < work.size())
	{
		xrCriticalSection::raii guard(&s_ahead_lock);
		s_ahead_read.insert(s_ahead_read.begin(), work.begin() + i, work.end());
	}
}

// --- the time to appear ---
static u32 s_wanted[0x10000];
static float s_wanted_metres[0x10000]; // its distance to the camera when it first asked (d_enter of "# appear")
struct AppearStats
{
	xr_vector<float> ms;
	u32 in_view_near; // came online in view closer than 50 m (living) - "in front of the nose"
};
static AppearStats s_appear[count];
static u32 s_report_at = 0;

static u32 s_asked_last[0x10000]; // when it asked last: the wait is one that goes on, asked every round

void wanted(u16 id)
{
	// a new wait when it did not ask for 10 s (a round of A-Life over the level is shorter): it went out of the radius (the actor turned away) and came back - the
	// first measure (10.12) counted 50 s for a flesh at 180 m that asked once on the way there and again on the way back
	const u32 now = _max(1u, Device.dwTimeGlobal);
	const bool again = !s_wanted[id] || now - s_asked_last[id] > 10000;
	s_asked_last[id] = now;
	if (again)
	{
		s_wanted[id] = now;
		CSE_ALifeDynamicObject* o = ai().get_alife() ? ai().alife().objects().object(id, true) : nullptr;
		s_wanted_metres[id] = o ? Device.vCameraPosition.distance_to(o->o_Position) : -1.f;
		// a squad asks for its members: they appear by their own ids (the stand, 10.12: no npc_enemy line at all -
		// the hostile come in squads)
		if (CSE_ALifeOnlineOfflineGroup* squad = smart_cast<CSE_ALifeOnlineOfflineGroup*>(o))
			for (const auto& member : squad->squad_members())
			{
				s_wanted[member.first] = now;
				s_asked_last[member.first] = now;
				s_wanted_metres[member.first] = Device.vCameraPosition.distance_to(member.second->o_Position);
			}
	}
}
void forget(u16 id) { s_wanted[id] = 0; }

void appeared(u16 id, CSE_ALifeDynamicObject* o, float spawn_ms)
{
	const u32 at = s_wanted[id];
	s_wanted[id] = 0;
	if (!at || !o || !active())
		return;
	Verdict v;
	judge(o, v);
	const float waited = float(Device.dwTimeGlobal - at);
	AppearStats& S = s_appear[v.c];
	if (S.ms.size() < 20000)
		S.ms.push_back(waited);
	bool in_view = false;
	kt_seen_metres(o->o_Position, in_view);
	if (v.c == living)
	{
		if (in_view && v.metres < 50.f)
			S.in_view_near++;
		Msg("[kt appear] %s %s, %.0f m%s, %s: waited %.0f ms, spawn %.1f ms", v.hostile ? "hostile" : "other", o->name_replace(),
		    v.metres, in_view ? " in view" : "", v.mandatory ? "mandatory" : "by the budget", waited, spawn_ms);
	}
	// the stand's line (#772 step 7): # appear: t_ms,id,class,wait_ms,d_enter,d_appear,view - the living all, the
	// rest one in -kt_appear_every
	static u32 s_rest = 0;
	if (v.c != living && (g_kt_appear_every <= 0 || (s_rest++ % u32(g_kt_appear_every)) != 0))
		return;
	LPCSTR cls = "other";
	switch (v.c)
	{
	case living: cls = key_class(v.key) == lc_dead ? "npc_dead" : v.hostile ? "npc_enemy" : "npc_friend"; break;
	case items: cls = "item"; break;
	case hazards: cls = "hazard"; break;
	case physics: cls = "physics"; break;
	case lights: cls = "light"; break;
	default: break;
	}
	string256 line;
	xr_sprintf(line, "appear: %.1f,%u,%s,%.0f,%.1f,%.1f,%d", kt_journal_now(), u32(id), cls, waited, s_wanted_metres[id],
	           v.metres, in_view ? 1 : 0);
	kt_journal_line(line);
}

void report()
{
	if (!active())
		return;
	const u32 now = Device.dwTimeGlobal;
	if (!s_report_at)
		s_report_at = now + 60000;
	if (now < s_report_at)
		return;
	s_report_at = now + 60000;
	string1024 line = "";
	for (int c = 0; c < count; ++c)
	{
		AppearStats& S = s_appear[c];
		if (S.ms.empty())
			continue;
		std::sort(S.ms.begin(), S.ms.end());
		string64 close_by = "";
		if (c == living && S.in_view_near)
			xr_sprintf(close_by, ", %u in view within 50 m", S.in_view_near);
		string128 one;
		xr_sprintf(one, " %s %u: p50 %.0f, p95 %.0f, max %.0f ms%s;", names[c], u32(S.ms.size()), S.ms[S.ms.size() / 2],
		           S.ms[S.ms.size() * 95 / 100], S.ms.back(), close_by);
		xr_strcat(line, one);
		S.ms.clear();
		S.in_view_near = 0;
	}
	u32 models, textures;
	{
		xrCriticalSection::raii guard(&s_ahead_lock); // ahead_read counts the models under it
		models = s_ahead_models;
		textures = s_ahead_textures_done;
		s_ahead_models = s_ahead_textures_done = 0;
	}
	Msg("[kt prio] 60 s, the time to appear:%s models ahead %u, their textures queued %u", line[0] ? line : " nothing came", models,
	    textures);
}

void forget_all()
{
	ZeroMemory(s_wanted, sizeof(s_wanted));
	ZeroMemory(s_wanted_metres, sizeof(s_wanted_metres));
	ZeroMemory(s_asked_last, sizeof(s_asked_last));
	ZeroMemory(s_client_c, sizeof(s_client_c));
	ZeroMemory(s_client_cls, sizeof(s_client_cls));
	for (int c = 0; c < count; ++c)
	{
		s_appear[c].ms.clear();
		s_appear[c].in_view_near = 0;
	}
	xrCriticalSection::raii guard(&s_ahead_lock);
	s_ahead_when.clear();
	s_ahead_read.clear();
	s_ahead_asked.clear();
	// the sections' costs (kt_prio::cost) stay: a section costs the same after a load
}
}
