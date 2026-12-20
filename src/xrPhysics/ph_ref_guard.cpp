#include "stdafx.h"
#include "ph_ref_guard.h"
#include "ExtendedGeom.h"
#include "iphysicsshellholder.h"

// kt (#1124, Anomaly/GAMMA/Monolith): see ph_ref_guard.h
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
// counters of the remembered addresses by hash: 0 - surely none of them; read without the lock (the writers - made
// and deleted objects - never run beside the physics step; a stale read only sends a contact to the locked check)
constexpr u32 hash_bits = 19;
u16 g_count[1u << hash_bits];

xrCriticalSection g_lock;
xr_vector<Grave> g_ring;
u32 g_head = 0;
xr_unordered_map<const IPhysicsShellHolder*, u32> g_slot_of;
u32 g_skipped = 0;

IC u32 hash_of(const IPhysicsShellHolder* holder)
{
	const u64 a = u64(size_t(holder)) >> 4;
	return u32((a * 0x9E3779B97F4A7C15ull) >> (64 - hash_bits));
}

IC bool maybe_freed(const IPhysicsShellHolder* holder)
{
	return holder && g_count[hash_of(holder)] != 0;
}

// the slot of a freed holder at this address, or -1; under the lock
u32 slot_of(const IPhysicsShellHolder* holder)
{
	if (!holder)
		return u32(-1);
	auto it = g_slot_of.find(holder);
	return it == g_slot_of.end() ? u32(-1) : it->second;
}

// under the lock
void forget(u32 slot)
{
	Grave& g = g_ring[slot];
	--g_count[hash_of(g.holder)];
	g_slot_of.erase(g.holder);
	g.holder = nullptr;
}
} // namespace

void ph_ref_born(const IPhysicsShellHolder* holder)
{
	if (!maybe_freed(holder))
		return;
	xrCriticalSectionGuard guard(&g_lock);
	const u32 slot = slot_of(holder);
	if (slot != u32(-1))
		forget(slot);
}

void ph_ref_gone(const IPhysicsShellHolder* holder, u16 id, const shared_str& section, const shared_str& name)
{
	if (!holder)
		return;
	xrCriticalSectionGuard guard(&g_lock);
	if (g_ring.empty())
	{
		g_ring.resize(ring_size);
		g_slot_of.reserve(ring_size);
	}
	const u32 old = slot_of(holder); // freed twice at one address without a holder made between: keep the last
	if (old != u32(-1))
		forget(old);
	if (g_ring[g_head].holder)
		forget(g_head);
	Grave& g = g_ring[g_head];
	g.holder = holder;
	g.time = GetTickCount();
	g.id = id;
	g.told = false;
	g.section = section;
	g.name = name;
	g_slot_of[holder] = g_head;
	++g_count[hash_of(holder)];
	g_head = (g_head + 1) % ring_size;
}

bool ph_ref_freed_pair(dxGeom* g1, const dxGeomUserData* ud1, dxGeom* g2, const dxGeomUserData* ud2)
{
	const IPhysicsShellHolder* r1 = ud1 ? ud1->ph_ref_object : nullptr;
	const IPhysicsShellHolder* r2 = ud2 ? ud2->ph_ref_object : nullptr;
	if (!maybe_freed(r1) && !maybe_freed(r2))
		return false;
	xrCriticalSectionGuard guard(&g_lock);
	const u32 s1 = slot_of(r1);
	const u32 s2 = slot_of(r2);
	if (s1 == u32(-1) && s2 == u32(-1))
		return false;
	++g_skipped;
	const bool first = s1 != u32(-1);
	Grave& g = g_ring[first ? s1 : s2];
	if (!g.told)
	{
		g.told = true;
		// only the geoms' classes (ODE data of geoms in the world) and the live side's name: no virtual call on what
		// may be freed together with the holder
		const IPhysicsShellHolder* o = first ? r2 : r1;
		const bool other_known = o && (first ? s2 : s1) == u32(-1);
		Msg("! [kt] #1124: a geom (class %d) still in the physics world names [%s] id %d section [%s], freed %u ms ago; "
		    "the contact with a geom (class %d) of [%s] id %d is skipped (%u so far)",
		    dGeomGetClass(first ? g1 : g2), g.name.c_str() ? g.name.c_str() : "?", g.id,
		    g.section.c_str() ? g.section.c_str() : "?", GetTickCount() - g.time, dGeomGetClass(first ? g2 : g1),
		    other_known ? o->ObjectName() : "-", other_known ? int(o->ObjectID()) : -1, g_skipped);
	}
	VERIFY2(false, "kt #1124: a geom in the physics world names a freed object, see the log");
	return true;
}
