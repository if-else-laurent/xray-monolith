#pragma once
#include "../xrEngine/kt_priority.h"

// kt (Anomaly/GAMMA/Monolith, #772 steps 3-4): the game's side of the priority core (xrEngine/kt_priority.h) - what
// an A-Life object is to it: its collection, its key, whether it is mandatory. Used by A-Life's requests to come
// online, the client's spawn queue and the destroy queue; the ring "ahead" (#251) and the time an object took to
// appear are here too.

class CSE_ALifeDynamicObject;

namespace kt_prio
{
struct Verdict
{
	Collection c;
	Key key;
	bool mandatory; // past the budget: an enemy closer than -kt_mandatory, a hazard within a step
	bool hostile; // living only
	float metres;
};

// classes of the living, larger - more important (docs/world-priority.md 2.2; the user's order 08.12: the hostile
// first, then the friendly; in view before out of view; the dead and the rest last)
enum LivingClass
{
	lc_dead = 2,
	lc_far = 3,
	lc_neutral = 5,
	lc_neutral_view = 6,
	lc_hostile = 7,
	lc_hostile_view = 8,
	lc_hostile_near = 9,
};

Collection collection_of(CSE_ALifeDynamicObject* o);
void judge(CSE_ALifeDynamicObject* o, Verdict& v);
// the client spawned it: its collection and class for its leaving (the destroy queue reads no server object)
void forget_all(); // a new A-Life or a load (kt_online_forget): what is kept by id names nothing of it
void remember(u16 id, const Verdict& v);

// the ring ahead (#251): a living object this far past the online radius has its models read on the prefetch thread
// and, once read, its textures loaded by the living's share of the frame - before it comes online
void ahead(CSE_ALifeDynamicObject* o);
// the prefetch thread takes the models asked for (true - some taken)
bool ahead_take(xr_vector<shared_str>& models);
// the prefetch thread read them: their textures may now go
void ahead_read(const xr_vector<shared_str>& models);
// main thread, after the spawns: the textures of the models read, for at most budget_ms
void ahead_textures(float budget_ms);
bool ahead_waiting(); // something for the prefetch thread

// the time to appear: from the moment an object wanted to come online (in the radius, all the rules passed) to its
// spawn on the client; told by collection every 60 s ([kt prio]) and for each living one ([kt appear])
void wanted(u16 id);
void appeared(u16 id, CSE_ALifeDynamicObject* o, float spawn_ms);
void forget(u16 id);
void report(); // main thread, once a frame
}
