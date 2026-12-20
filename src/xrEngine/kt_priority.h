#pragma once

class ENGINE_API CObject;

// kt (Anomaly/GAMMA/Monolith, #772 step 3): the priority core - one map of what enters the world and leaves it
// (docs/world-priority.md of the zone repository). Two levels:
//  1. collections by kind (living, hazards, items, physics, lights, sound, world), each with a share of one frame
//     budget (-kt_frame_budget ms of the main thread for all that enters); what a collection leaves unspent goes to
//     the others in the same frame (a second pass); what is mandatory goes past the budget (it is counted, it does not
//     wait): an enemy closer than 30 m, a hazard within a step, the loading screen, a level that goes as a whole;
//  2. the order inside a collection - a key "class * 10^6 + nearness", more important - larger. Leaving takes the same
//     key the other way round (the least important first) and goes last, from what the frame left (at least
//     -kt_unload_min ms).
// The core counts and orders; who enters and leaves stays with the old mechanisms (A-Life's round, the client's spawn
// queue, the destroy queue), which now ask it. The old keys are overrides: -kt_spawn_budget sets the frame budget,
// -kt_online_per_frame the objects A-Life lets online in a frame (split by the shares too), -kt_destroy_budget a
// fixed unload budget instead of the frame's remainder. -kt_priority 0 - as before the core.
// Without the world keys (g_kt_chunk.active) nothing of it works: the game is as it was.

namespace kt_prio
{
enum Collection
{
	living = 0, // stalkers, monsters, squads; an owner's things come with him
	hazards, // anomalies, restrictors, smart terrains, level changers
	items, // things on the ground, weapons, stashes, boxes (placeable_*)
	physics, // physic objects, doors, cars, helicopters
	lights, // lamps, fires
	sound, // sound emitters of places
	world, // pieces of neighbours (visuals read ahead) - its share stays with the others until step 5
	count
};

// the order the remainder is handed out in (docs/world-priority.md 2.1, rule 2)
static const Collection rank[count] = {living, hazards, world, items, physics, lights, sound};

typedef u64 Key;
// class: larger - more important (0..17999); metres: the nearness counts 1 mm, up to 1 km
IC Key key(u32 cls, float metres)
{
	const float mm = metres <= 0.f ? 0.f : metres >= 999.999f ? 999999.f : metres * 1000.f;
	return Key(cls) * 1000000ull + Key(999999u - u32(mm));
}
IC u32 key_class(Key k) { return u32(k / 1000000ull); }

struct ENGINE_API Settings
{
	BOOL on; // -kt_priority <0|1> (1); console kt_priority
	float frame_ms; // -kt_frame_budget <ms>; -kt_spawn_budget too (8); console kt_frame_budget
	float share[count]; // percent of frame_ms, console kt_share_<collection>
	float unload_min_ms; // -kt_unload_min <ms> (0.5): leaving gets so much a frame even when entering took all
	float mandatory_m; // -kt_mandatory <m> (30): an enemy closer comes past the budget
	float ahead_m; // -kt_ahead_ring <m> (100): the living this far past the online radius have their models read ahead
	float gap_m; // -kt_gap <m> (50): the online and offline radii of the living are at least so far apart
	// #771 (step 2): going offline is a request too - the least important leave first, so many an A-Life update at most
	// (-kt_offline_per_frame, 64; 0 - all at once); one that came online stays at least -kt_online_hold s (10) unless
	// the player went past the offline radius and the gap
	float offline_per_frame;
	float hold_s;
	// #1106: the client's spawn queue lets at most so many physic objects enter a frame (heads; their own come with them)
	// (-kt_physics_per_frame, 4; 0 - by the time budget only). Objects the game makes online itself (a corpse broken
	// into a skeleton, CPHDestroyable::GenSpawnReplace; a skeleton split, CPHSkeleton::SpawnCopy) come past A-Life's
	// count (-kt_online_per_frame); their spawn is cheap (7 ms for 300), their cost is in the physics step of
	// seqFrameMT, which the time budget does not see: 200-300 a frame grew the frame to 37 s (#1103)
	float physics_per_frame;
};
extern ENGINE_API Settings g_settings;
extern ENGINE_API const char* names[count];

// read once from the command line (IGame_Level's world keys)
ENGINE_API void read_keys(LPCSTR params);
// a set of configs\kt_priority.ltx (#772 step 6); false - no such set, nothing changed
ENGINE_API bool apply_preset(LPCSTR name);
extern ENGINE_API string64 g_preset;
// the core is on for this frame: the world, -kt_priority, a frame budget
ENGINE_API bool active();

// the frame's account (main thread; reset by itself when Device.dwFrame changes)
// the ms a collection may still spend this frame in a pass: 1 - its own share, 2 - what the whole frame has left
ENGINE_API float allowance(Collection c, int pass);
ENGINE_API void spend(Collection c, float ms, u32 objects = 1);
ENGINE_API float spent(); // entering, this frame
// leaving: what the frame left to it - the larger of the remainder of this frame's or the last frame's entering (the
// destroy queue may run before or after the spawns of a frame), at least unload_min_ms; -kt_destroy_budget overrides
ENGINE_API float unload_allowance();
ENGINE_API void unload_spent(float ms, u32 objects);
// the frame's totals for the journal and the log: entering ms by collection, objects; leaving ms, objects
struct Account
{
	u32 frame;
	float ms[count];
	u32 n[count];
	u32 mandatory;
	u32 deferred[count];
	float unload_ms;
	u32 unload_n;
};
ENGINE_API const Account& account();
ENGINE_API void deferred(Collection c);
ENGINE_API void mandatory_one();

// how many objects of a collection A-Life may still let online this frame (-kt_online_per_frame split by the shares,
// a pass as in allowance); u32(-1) - no count
ENGINE_API u32 count_allowance(Collection c, int pass);
ENGINE_API void online_counted(Collection c); // A-Life let one online

// a section's cost of coming online, ms, a moving average (the spawn with its scripts, measured by the client);
// 0 - not seen yet
ENGINE_API float cost(const shared_str& section);
ENGINE_API void cost_seen(const shared_str& section, float ms);

// how the destroy queue (xrEngine) learns an object's collection and key: set by the game; null - no order
typedef void (*KeyOf)(CObject* O, Collection& c, Key& k);
extern ENGINE_API KeyOf g_key_of;
}
