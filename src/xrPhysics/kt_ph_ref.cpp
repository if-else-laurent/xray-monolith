#include "stdafx.h"
#include "kt_ph_ref.h"
#include "ExtendedGeom.h"
#include "PHObject.h"
#include "iphysicsshellholder.h"

// kt (#1124, Anomaly/GAMMA/Monolith): see kt_ph_ref.h
namespace
{
struct Grave
{
	const IPhysicsShellHolder* holder;
	u32 time;
	u16 id;
	bool told;
	shared_str section;
	shared_str name;
};

constexpr u32 ring_size = 1u << 15;
xrCriticalSection g_lock;
xr_vector<Grave> g_ring;
u32 g_head = 0;
xr_unordered_map<const IPhysicsShellHolder*, u32> g_slot_of;
u32 g_skipped = 0;

// the slot of a freed holder at this address, or -1; under the lock
u32 slot_of(const IPhysicsShellHolder* holder)
{
	auto it = g_slot_of.find(holder);
	return it == g_slot_of.end() ? u32(-1) : it->second;
}

LPCSTR type_of(const dxGeomUserData* ud)
{
	if (!ud || !ud->ph_object)
		return "no object";
	switch (ud->ph_object->CastType())
	{
	case CPHObject::tpCharacter: return "character";
	case CPHObject::tpShell: return "shell";
	case CPHObject::tpStaticShell: return "static shell";
	default: return "other";
	}
}
} // namespace

void kt_ph_ref_born(const IPhysicsShellHolder* holder)
{
	if (!holder)
		return;
	xrCriticalSectionGuard guard(&g_lock);
	const u32 slot = slot_of(holder);
	if (slot == u32(-1))
		return;
	g_ring[slot].holder = nullptr;
	g_slot_of.erase(holder);
}

void kt_ph_ref_gone(const IPhysicsShellHolder* holder, u16 id, const shared_str& section, const shared_str& name)
{
	if (!holder)
		return;
	xrCriticalSectionGuard guard(&g_lock);
	if (g_ring.empty())
	{
		g_ring.resize(ring_size);
		g_slot_of.reserve(ring_size);
	}
	Grave& g = g_ring[g_head];
	if (g.holder)
	{
		auto it = g_slot_of.find(g.holder);
		if (it != g_slot_of.end() && it->second == g_head)
			g_slot_of.erase(it);
	}
	g.holder = holder;
	g.time = GetTickCount();
	g.id = id;
	g.told = false;
	g.section = section;
	g.name = name;
	g_slot_of[holder] = g_head;
	g_head = (g_head + 1) % ring_size;
}

bool kt_ph_ref_freed_pair(const dxGeomUserData* ud1, const dxGeomUserData* ud2)
{
	const IPhysicsShellHolder* r1 = ud1 ? ud1->ph_ref_object : nullptr;
	const IPhysicsShellHolder* r2 = ud2 ? ud2->ph_ref_object : nullptr;
	if (!r1 && !r2)
		return false;
	xrCriticalSectionGuard guard(&g_lock);
	if (g_slot_of.empty())
		return false;
	const u32 s1 = r1 ? slot_of(r1) : u32(-1);
	const u32 s2 = r2 ? slot_of(r2) : u32(-1);
	if (s1 == u32(-1) && s2 == u32(-1))
		return false;
	++g_skipped;
	const bool first = s1 != u32(-1);
	Grave& g = g_ring[first ? s1 : s2];
	if (!g.told)
	{
		g.told = true;
		const dxGeomUserData* dead = first ? ud1 : ud2;
		const dxGeomUserData* other = first ? ud2 : ud1;
		const IPhysicsShellHolder* o = first ? r2 : r1;
		const bool other_dead = first ? s2 != u32(-1) : s1 != u32(-1);
		Msg("! [kt] #1124: a %s geom still in the physics world names [%s] id %d section [%s], freed %u ms ago; the contact "
		    "with a %s geom of [%s] id %d is skipped (%u so far)",
		    type_of(dead), g.name.c_str() ? g.name.c_str() : "?", g.id, g.section.c_str() ? g.section.c_str() : "?",
		    GetTickCount() - g.time, type_of(other), o && !other_dead ? o->ObjectName() : "-",
		    o && !other_dead ? int(o->ObjectID()) : -1, g_skipped);
	}
	VERIFY2(false, "kt #1124: a geom in the physics world names a freed object, see the log");
	return true;
}
