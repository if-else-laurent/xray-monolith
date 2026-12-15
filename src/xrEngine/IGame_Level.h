#ifndef igame_level_h_defined
#define igame_level_h_defined

#pragma once

#include "iinputreceiver.h"
#include "xr_object_list.h"
#include "../xrcdb/xr_area.h"

// refs
class ENGINE_API CCameraManager;
class ENGINE_API CCursor;
class ENGINE_API CCustomHUD;
class ENGINE_API ISpatial;

namespace Feel
{
	class ENGINE_API Sound;
}

class ENGINE_API CServerInfo
{
private:
	struct SItem_ServerInfo
	{
		string128 name;
		u32 color;
	};

	enum { max_item = 15 };

	svector<SItem_ServerInfo, max_item> data;

public:
	u32 Size() { return data.size(); }
	void ResetData() { data.clear(); }

	void AddItem(LPCSTR name_, LPCSTR value_, u32 color_ = RGB(255, 255, 255));
	void AddItem(shared_str& name_, LPCSTR value_, u32 color_ = RGB(255, 255, 255));

	IC SItem_ServerInfo& operator[](u32 id)
	{
		VERIFY(id < max_item);
		return data[id];
	}

	CServerInfo()
	{
	};

	~CServerInfo()
	{
	};
};

//-----------------------------------------------------------------------------------------------------------
// Seamless world experiment (kt): more levels loaded next to the current one, shifted in space.
// Asked for on the command line: -kt_chunk <level folder>,<x>,<y>,<z>, any number of them.
// Their static geometry, collision mesh and AI map (if there is one) are taken; no objects, no details.
struct KtPiece
{
	string64 name;
	Fvector offset;
	u32 tri_base; // first triangle of the piece in the merged static collision model
	u32 tri_count;
	// Taking in and letting go on the move (-kt_stream, console kt_piece). `loaded`: its geometry and
	// collisions are there now; `wanted`: they should be. The AI map and the objects stay always.
	bool loaded, wanted, manual;
	bool has_walk; // the piece has an AI map, `walk` is its box in the world
	Fbox walk;
};

// True on the thread that reads a piece's files right now: the main thread putting a piece in, the
// streaming thread reading its buffers ahead. Was one flag for all threads: a model loaded on another
// thread meanwhile (an object going online, the spawn's prefetch) took the piece's numbers and shift.
struct ENGINE_API KtThreadFlag
{
	operator bool() const;
	KtThreadFlag& operator=(bool on);
};

// -kt_drop (a flag): what of a piece goes, by its own list levels\<name>\level.kt_drop ("KTDR", version 1), written
// by the build from a sketch's rules (#638): the middles of render triangles, the middles of collision triangles and
// the places of tree instances (gone whole), in centimetres of the piece's own frame - before its offset. A triangle
// goes when its middle's key, or one a centimetre off on any axis, is listed. Boxes and the mask could not cut out
// a sketch drawn face by face; numbers of visuals would not survive a rebuild of our pieces.
struct KtDrop
{
	enum { render, cform, tree, kinds };
	xr_vector<u64> keys[kinds]; // sorted, each once
	xr_vector<u8> found[kinds]; // by key: met while loading (a list met short is stale: the gate reads the log)
	u32 listed[kinds]; // entries in the file
	u32 reported[kinds]; // found at the last line of the log
	Fbox box[kinds]; // the own frame, metres, widened by the probes
	bool any;
	KtDrop() : any(false)
	{
		for (u32 k = 0; k < kinds; k++)
		{
			listed[k] = reported[k] = 0;
			box[k].invalidate();
		}
	}
};

struct ENGINE_API KtChunk
{
	xr_vector<KtPiece> pieces;
	bool configured; // asked for on the command line and found
	bool active; // and the level being played is the one it is to stand next to
	string64 base; // -kt_chunk_base <level>: the only level the chunk is added to; empty - any
	KtThreadFlag loading; // the renderer is reading the chunk's files right now, on this thread
	u32 online_per_frame; // -kt_online_per_frame <n>: objects A-Life lets online in one frame at most (0 - any number)
	float online_at_load; // -kt_online_load <m>: what is within so many metres of the player comes online on the loading screen, past the budgets (250); 0 - by the budgets
	float ahead_budget; // -kt_ahead_budget <ms>, console kt_ahead_budget: a neighbour's visuals read ahead so long a frame (4); 0 - one visual a frame (a check of the steps)
	float spawn_budget; // -kt_spawn_budget <ms>: objects coming online after their models, at most so long a frame (0 - all at once)
	// The loader icon in the corner (drawn by the game's HUD): the last moment something of the world
	// was on its way - a neighbour prepared aside, its objects coming online a few per frame, the actor
	// held over land that is not there yet. -kt_icon 0 hides it.
	float busy_time;
	bool icon;
	bool held; // the actor is held where he stands, the land under him is still on its way (CLevel, kt_hold_actor)
	void busy(); // now
	u32 current; // the piece being read
	string64 name; // of the piece being read
	Fvector offset;
	xr_vector<void*> sectors; // CSector* of the chunk, drawn whenever they are in view
	// -kt_cut <x0>,<y0>,<z0>,<x1>,<y1>,<z1>, any number of them: boxes in the world. A static triangle
	// with all three corners inside one is dropped from collisions and is not drawn: a doorway through
	// a wall that used to close the level. A seventh number 1 keeps the level's ground (flat, of a
	// ground material, or the terrain's picture) inside the box: a box square to the world's axes over
	// a fence that runs askew took the ground under it and the sky showed through.
	xr_vector<Fbox> cuts;
	xr_vector<u8> cut_keeps_ground;
	// occluders wholly inside these boxes are dropped: a place the level was never seen from, now walked through
	// -kt_graph_seams <level>[,<level>...]: between the base level and these the world graph keeps
	// only the edges whose ends meet in the world (the seams). The game's other passages between
	// them are not there to walk, and offline squads crossed by them in one jump.
	xr_vector<shared_str> graph_seams;
	// -kt_graph_way <vertex>,<vertex>,<metres>, any number: an edge of the world graph that is a seam's
	// way although its ends do not meet in the world - a sleeve of our own leads from one to the
	// other (the corridor along the joined railways). It is kept, with the length of the walk.
	struct GraphWay { u32 a, b; float length; };
	xr_vector<GraphWay> graph_ways;
	float graph_way(u32 a, u32 b) const // metres, or 0 when the edge is not such a way
	{
		for (u32 i = 0; i < graph_ways.size(); i++)
			if ((graph_ways[i].a == a && graph_ways[i].b == b) || (graph_ways[i].a == b && graph_ways[i].b == a)) return graph_ways[i].length;
		return 0.f;
	}
	// -kt_graph_at <vertex>,<x>,<y>,<z>, any number: a vertex of the world graph is put at this point of
	// the world (and gets the node there). The ends of a seam's way of our own: where the levels' old
	// passage was there is scenery now, and a squad that came to the vertex online stood there.
	struct GraphAt { u32 vertex; Fvector point; };
	xr_vector<GraphAt> graph_ats;
	// -kt_graph_vertex <vertex>,<like>,<x>,<y>,<z>, any number: a vertex added to the world graph, at this
	// point of the world, on the base level, its kinds of place those of <like>. Its number must be the
	// next after the file's vertices and those added before it (the keys say it, so that the edges and
	// lines of other keys can name it). A seam's way of hundreds of metres gets stops along it: offline
	// a squad changed its place only at the ends, online it had one vertex all the way (#244).
	struct GraphVertex { u32 vertex, like; Fvector point; };
	xr_vector<GraphVertex> graph_vertices;
	// -kt_graph_edge <vertex>,<vertex>,<metres>, any number: an edge of the world graph added both ways
	// (or its length set, when it is there). A vertex put elsewhere by -kt_graph_at keeps its old
	// neighbours: the end of the south entrance's edge moved to the collector's opening was still
	// joined only to the far end of Cordon's tunnel, and companions went there by the military base.
	// -kt_graph_drop <vertex>,<vertex>, any number: an edge taken out both ways.
	struct GraphEdge { u32 a, b; float length; };
	xr_vector<GraphEdge> graph_edges;
	xr_vector<GraphEdge> graph_drops;
	// -kt_graph_line <vertex>,<vertex>,<x>,<y>,<z>,<x>,<y>,<z>...: the line an edge of the world graph
	// goes along in the world, from the first vertex to the second. An offline squad walking such an
	// edge is put on the line as far as it has walked, not left at the vertex it set out from.
	struct GraphLine { u32 a, b; xr_vector<Fvector> points; float length; };
	xr_vector<GraphLine> graph_lines;
	const GraphLine* graph_line(u32 a, u32 b, bool& reversed) const
	{
		for (u32 i = 0; i < graph_lines.size(); i++)
		{
			if (graph_lines[i].a == a && graph_lines[i].b == b) { reversed = false; return &graph_lines[i]; }
			if (graph_lines[i].a == b && graph_lines[i].b == a) { reversed = true; return &graph_lines[i]; }
		}
		return 0;
	}
	xr_vector<Fbox> hom_cuts;
	bool hom_cut(const Fvector& a, const Fvector& b, const Fvector& c) const
	{
		for (u32 i = 0; i < hom_cuts.size(); i++)
			if (hom_cuts[i].contains(a) && hom_cuts[i].contains(b) && hom_cuts[i].contains(c)) return true;
		return false;
	}
	// -kt_open <x0>,<y0>,<z0>,<x1>,<y1>,<z1>, any number, and -kt_fake <material id>: a collision
	// triangle of that material (materials\fake, the walls only the actor runs into) wholly inside
	// such a box is dropped. A level stops the actor with them short of where its AI map ends; at a
	// seam that is exactly the passage.
	xr_vector<Fbox> opens;
	u32 fake_material;
	bool opened(u32 material, const Fvector& a, const Fvector& b, const Fvector& c) const
	{
		if (material != fake_material) return false;
		for (u32 i = 0; i < opens.size(); i++)
			if (opens[i].contains(a) && opens[i].contains(b) && opens[i].contains(c)) return true;
		return false;
	}
	// -kt_ai_piece <file under $game_levels$>, any number: small AI maps in the world's coordinates on
	// the level's grid, merged like the chunk's map. They fill the passage between the level and the chunk.
	xr_vector<shared_str> ai_pieces;

	void select(u32 piece)
	{
		current = piece;
		xr_strcpy(name, pieces[piece].name);
		offset = pieces[piece].offset;
	}
	bool has(LPCSTR level) const
	{
		for (u32 i = 0; i < pieces.size(); i++)
			if (0 == xr_strcmp(pieces[i].name, level)) return true;
		return false;
	}

	// -kt_mask <file under $game_levels$>: whose land is where. A grid over the world; a cell names the
	// one piece that may have geometry there (0 the level, 1.. the chunks in the order of the keys,
	// 255 anyone). Two levels put side by side overlap with the hills beyond their edges; the mask
	// gives every place to the level that is walked there. Pieces beyond `mask_pieces` (connectors of
	// our own) are not touched.
	float mask_x0, mask_z0, mask_cell;
	u32 mask_nx, mask_nz, mask_pieces;
	xr_vector<u8> mask;

	// A cell of the mask: 255 - anyone's; else the low seven bits name the owner, and the top bit
	// says the ground here is replaced by a strip of our own that blends the two neighbours' relief.
	u8 mask_at(float x, float z) const
	{
		if (mask.empty()) return 255;
		int ix = iFloor((x - mask_x0) / mask_cell), iz = iFloor((z - mask_z0) / mask_cell);
		if (ix < 0 || iz < 0 || ix >= int(mask_nx) || iz >= int(mask_nz)) return 255;
		return mask[u32(iz) * mask_nx + u32(ix)];
	}
	bool foreign(u32 piece, float x, float z) const
	{
		if (piece >= mask_pieces) return false;
		u8 cell = mask_at(x, z);
		return cell != 255 && u32(cell & 0x7f) != piece;
	}
	bool blended(u32 piece, float x, float z) const
	{
		if (piece >= mask_pieces) return false;
		u8 cell = mask_at(x, z);
		return cell != 255 && (cell & 0x80);
	}
	// Nobody's land: a cell whose owner is no piece at all. The land between two levels is given to
	// nobody and has ground of our own (tools/world_land.py of the build).
	bool nobody(float x, float z) const
	{
		u8 cell = mask_at(x, z);
		return cell != 255 && u32(cell & 0x7f) >= mask_pieces;
	}
	// -kt_land <file under $game_levels$>: the height of the ground of our own, on the mask's grid
	// (decimetres; -32768 where the ground is a level's). Grass is seated by a slot's own range of
	// heights, a level's; where the ground was made anew that range is taken from here.
	xr_vector<s16> land_y;
	float land_at(float x, float z) const // flt_max: no ground of ours there
	{
		if (land_y.empty()) return flt_max;
		int ix = iFloor((x - mask_x0) / mask_cell), iz = iFloor((z - mask_z0) / mask_cell);
		if (ix < 0 || iz < 0 || ix >= int(mask_nx) || iz >= int(mask_nz)) return flt_max;
		const s16 y = land_y[u32(iz) * mask_nx + u32(ix)];
		return y == -32768 ? flt_max : float(y) * .1f;
	}
	// The same file may go on with how far the ground of our own lies from the level's that was
	// there (decimetres, 0 where it does not): a tree of a level standing on ground laid anew is
	// moved up or down by that much, with its ground.
	xr_vector<s16> land_shift;
	float land_shift_at(float x, float z) const
	{
		if (land_shift.empty()) return 0.f;
		int ix = iFloor((x - mask_x0) / mask_cell), iz = iFloor((z - mask_z0) / mask_cell);
		if (ix < 0 || iz < 0 || ix >= int(mask_nx) || iz >= int(mask_nz)) return 0.f;
		return float(land_shift[u32(iz) * mask_nx + u32(ix)]) * .1f;
	}
	// A level's trees on nobody's land that names that level stay, and go up or down with the new
	// ground: the wood that stood between two levels stands on the slope made there.
	bool replanted(u32 piece, float x, float z) const
	{
		if (land_shift.empty()) return false;
		const u8 cell = mask_at(x, z);
		return cell != 255 && u32(cell & 0x7f) == u32(120) + piece;
	}
	// Whose grass grows on nobody's land: the owners from 120 up name a level - 120 the base one,
	// 121.. the attached ones as the mask numbers them; 126 and the like - nobody's, none.
	enum { grass_owner_base = 120 };
	// -kt_ground <id>,<id>,...: the game materials that are ground (earth, gravel...), for collisions
	xr_vector<u32> ground_materials;
	bool ground(u32 material) const
	{
		for (u32 i = 0; i < ground_materials.size(); i++)
			if (ground_materials[i] == material) return true;
		return false;
	}
	// -kt_static_radius <m>: the objects that never leave for offline on the player's level (anomalies,
	// lamps, things, zones) do it beyond this distance, as the living do beyond theirs. With several
	// levels as one place there are too many of them to keep online all at once. 0 - as it was.
	float static_radius;
	// -kt_stream <in>,<out>: a level standing next to this one is let go (geometry, collisions, grass)
	// when the camera is further than <out> metres from its walkable box and taken in again nearer
	// than <in>. 0 - everything stays loaded.
	float stream_in, stream_out;
	// -kt_reach <in>,<out>: within the distance of -kt_stream a level is held only when the player
	// can soon walk there or sees it. Metres of walking over the AI map from the player's node to
	// the nearest node of the level: nearer than <in> it is taken, beyond <out> it may go. A level
	// behind a hill with the only way in through a far tunnel is not wanted on this side. 0 - off.
	float reach_in, reach_out;
	// -kt_location_depth <metres>,<seconds>: when scripts hear that the actor went over to another
	// location of the world ("actor_on_location_change", CLevel::kt_watch_location). His location
	// by the world graph changes at once, where the vertices of the land between the levels do; the
	// event waits until he is further than <metres> of walking from the nearest node of the location
	// he left, or has stayed on the new one for <seconds>. A step back before that cancels it. 60 m
	// and 20 s if not given.
	float location_depth, location_wait;
	// -kt_sight <file under $game_levels$>,<in>,<out>: from where each level is seen, counted ahead
	// by the tools. A grid over the world; a cell holds, for the level and every level attached
	// (in the order of the keys), the metres to the nearest thing of it that is seen from there:
	// 0xffff - nothing is seen, 0xfffe - nobody looked from here (then the distance alone decides).
	float sight_in, sight_out, sight_x0, sight_z0, sight_cell;
	u32 sight_nx, sight_nz, sight_pieces;
	xr_vector<u16> sight;
	enum { sight_none = 0xffff, sight_unknown = 0xfffe };
	u16 sight_at(u32 piece, float x, float z) const // piece: 0 the level, 1.. the attached ones
	{
		if (sight.empty() || piece >= sight_pieces) return sight_unknown;
		int ix = iFloor((x - sight_x0) / sight_cell), iz = iFloor((z - sight_z0) / sight_cell);
		if (ix < 0 || iz < 0 || ix >= int(sight_nx) || iz >= int(sight_nz)) return sight_unknown;
		return sight[(u32(iz) * sight_nx + u32(ix)) * sight_pieces + piece];
	}
	// Is the land of a piece there for things to stand on: its geometry is read and is not about to
	// go. piece: 0 the level, 1.. the attached ones, as the AI map names them.
	bool present(u32 piece) const
	{
		if (piece == 0) return base_loaded && base_wanted;
		if (piece - 1 >= pieces.size()) return true;
		return pieces[piece - 1].loaded && pieces[piece - 1].wanted;
	}
	// -kt_trim <piece>,<px>,<pz>,<nx>,<nz>,<radius>, any number: the AI nodes of the piece (0 the level,
	// 1.. the attached levels) that lie beyond the line through (px, pz) on the side the normal
	// points to, within the radius, are taken out of the map: nothing leads to them. Two levels
	// joined road to road overlap with their tails; each is trimmed at the line of the joint.
	struct Trim
	{
		u32 piece;
		float px, pz, nx, nz, radius;
	};
	xr_vector<Trim> trims;
	bool trimmed(u32 piece, float x, float z) const
	{
		for (u32 i = 0; i < trims.size(); i++)
		{
			const Trim& T = trims[i];
			if (T.piece != piece) continue;
			const float dx = x - T.px, dz = z - T.pz;
			if (dx * T.nx + dz * T.nz > 0.f && dx * dx + dz * dz <= T.radius * T.radius) return true;
		}
		return false;
	}
	// The level itself is let go and taken in by the same rule, when the player is deep in a neighbour.
	bool base_loaded, base_wanted, base_manual, base_has_walk;
	Fbox base_walk;
	// the piece whose files are being read by the renderer: 0 the level, 1.. the chunks
	u32 reading() const { return loading ? current + 1 : 0; }

	// Is the triangle of the piece left out: wholly inside a cut box, or on another piece's land.
	// On whose land a triangle lies is told by its middle. `strict` is for what must not stick out
	// over the neighbour at all - the black planes that screen a level from outside, big far
	// triangles: one corner on foreign land is enough.
	bool cut(u32 piece, const Fvector& a, const Fvector& b, const Fvector& c, bool strict = false, bool is_ground = false) const
	{
		// the cut boxes take things out of the levels; a piece of our own (kt_...) laid in their place
		// is not theirs to cut: the box of a span of rails took the ground of ours beside it, a hole
		const bool ours = piece > 0 && piece - 1 < pieces.size() && 0 == strncmp(pieces[piece - 1].name, "kt_", 3);
		if (!ours)
			for (u32 i = 0; i < cuts.size(); i++)
				if (cuts[i].contains(a) && cuts[i].contains(b) && cuts[i].contains(c) && !(is_ground && i < cut_keeps_ground.size() && cut_keeps_ground[i]))
					return true;
		if (mask.empty() || piece >= mask_pieces) return false;
		const float mx = (a.x + b.x + c.x) / 3, mz = (a.z + b.z + c.z) / 3;
		if (foreign(piece, mx, mz)) return true;
		// nothing of a level reaches into nobody's land even with a corner: a big triangle of ground
		// or of water with its middle outside stood out of the relief made there
		if (nobody(a.x, a.z) || nobody(b.x, b.z) || nobody(c.x, c.z)) return true;
		if (is_ground && blended(piece, mx, mz)) return true;
		return strict && (foreign(piece, a.x, a.z) || foreign(piece, b.x, b.z) || foreign(piece, c.x, c.z));
	}

	// -kt_drop: the lists by piece (0 the level, 1.. the chunks), empty where the piece has none
	bool drop_on;
	xr_vector<KtDrop> drops;
	void drop_load();
	// a triangle of the piece (world coordinates) or a tree's place is listed to go
	bool dropped(u32 piece, u32 kind, const Fvector& a, const Fvector& b, const Fvector& c);
	bool dropped_at(u32 piece, u32 kind, const Fvector& p);
	// the box of a piece's list in the world: false when the piece has no such list
	bool drop_box(u32 piece, u32 kind, Fbox& world) const;
	// a line of the log for every list whose count of found entries changed since its last line
	void drop_report();

	KtChunk() : configured(false), active(false), online_per_frame(12), online_at_load(250.f), ahead_budget(4.f), spawn_budget(8.f), busy_time(-1.f), icon(true), held(false), current(0), fake_material(u32(-1)), static_radius(0), stream_in(0), stream_out(0), reach_in(0), reach_out(0), location_depth(60.f), location_wait(20.f), sight_in(0), sight_out(0), sight_x0(0), sight_z0(0), sight_cell(1), sight_nx(0), sight_nz(0), sight_pieces(0), base_loaded(true), base_wanted(true), base_manual(false), base_has_walk(false), mask_x0(0), mask_z0(0), mask_cell(1), mask_nx(0), mask_nz(0), mask_pieces(0), drop_on(false)
	{
		name[0] = 0;
		base[0] = 0;
		offset.set(0, 0, 0);
	}
};

extern ENGINE_API KtChunk g_kt_chunk;

// Seamless world experiment (kt): what a frame of the main thread went on. Every frame longer than
// `log_ms` (-kt_frame_log <ms>, 50 with the world keys, 0 off) is told to the log by stages, so a
// stall at a seam is seen by its parts. Counted on the main thread only; a stage inside another
// (models inside spawn) is counted in both.
struct ENGINE_API KtFrameCost
{
	enum Stage { logic, stream, server, spawn, destroy, models, textures, lua_gc, render, wait, stage_count };
	float ms[stage_count];
	u32 n[stage_count];
	// What the game thread (XRay::Engine::GameThread) went on: the main thread waits for it in `wait` (#521, #292).
	// Written by that thread (KtGameScope) between its start and the main thread's wait, read on the main thread
	// after the wait. alife and script_gc are parts of parallel and are counted in both; mt is seqFrameMT
	// (net_Update: the server's update with A-Life, the client's events); gc - the parallel Lua GC steps.
	enum GameStage { gt_hud, gt_sound, gt_sheduler, gt_parallel, gt_alife, gt_script_gc, gt_mt, gt_gc, gt_count };
	float gt_ms[gt_count];
	u32 gt_gc_steps;
	float gc_step_max_ms; // kt (#762): the longest single Lua GC step of the frame (the parallel steps or script_gc)
	u32 lua_kb; // the scripts' heap, set by the level on the main thread once a frame
	// kt (#685): what the frame journal adds - the time inside Present (m_pRender->End), the frame limiter's spin,
	// the moment the last Present returned, lights drawn with and without shadows, and what happened in the frame
	float present_ms, limit_ms;
	double present_at_ms; // since the journal's start, not reset by reset()
	u32 lights_shadowed, lights_plain;
	u32 destroy_objects; // kt (#771): objects the destroy queues let go this frame (n[destroy] counts the calls)
	enum Mark { m_shot_actor = 1, m_shot_other = 2, m_flash = 4, m_save = 8, m_stream = 16, m_gc_cycle = 32, m_note = 64, m_hit = 128, m_gc_atomic = 256 };
	volatile LONG marks; // set from any thread
	string64 note; // kt_mark <text> from the console or a script, main thread
	void mark(u32 m) { InterlockedOr(&marks, LONG(m)); }
	DWORD main_thread;
	float log_ms;
	float worst_spawn_ms; // the dearest single object that went online this frame
	u32 changed_frame; // the frame of the last swap of neighbours: what came online after it is summed for ten seconds
	string128 worst_spawn; // section:visual (#747)
	// kt (#745): the GPU's time of a frame (D3D11 timestamp queries, read some frames later - gpu_lag frames back); 0 -
	// no answer this frame (none ready, a disjoint interval, or a renderer without the queries)
	float gpu_ms;
	u32 gpu_lag;
	// kt (#744): shaders created this frame (CRender::shader_compile - the cache read or the compile, then
	// CreateXShader, where DXMT translates to Metal), from any thread; the dearest one's name - main thread only
	volatile LONG shader_n, shader_us;
	float shader_worst_ms;
	string128 shader_worst;
	// kt (#747): the dearest texture and model read on the main thread this frame
	float texture_worst_ms, model_worst_ms;
	string128 texture_worst, model_worst;
	// kt (#791): what the scheduler's update (CSheduler::ProcessStep, gt_sheduler) went on - only for the frame journal
	// (`journal`; the [kt frame] lines of -kt_frame_log do not print it) - objects updated, ms in the
	// scripts' binders (CScriptBinder::shedule_Update, inside the objects' ms), ms of the registration queue, the
	// dearest object (class:section) and the classes by ms. Written by the thread that runs the scheduler (the game
	// thread with mt_Scheduler) before the main thread's wait, like gt_ms; read and reset on the main thread after it.
	enum { sched_slots = 24 };
	// the thread inside ProcessStep's loop of objects, and inside UpdateRT (the realtime objects: the actor), 0 outside
	// - the binders' scripts and the stalkers' parts are counted only there (a binder's update runs from both)
	volatile DWORD sched_step_thread, sched_rt_thread;
	float rt_ms, rt_lua_ms; // UpdateRT (main thread) and the binders' scripts inside it (the actor's: actor_on_update)
	// the parts of CAI_Stalker::shedule_Update inside ProcessStep, summed over the frame's stalkers
	enum StalkerPart { sp_handler, sp_look_at, sp_vision, sp_memory, sp_inherited, sp_scripts, sp_brain, sp_movement,
	                   sp_touch, sp_inventory, sp_physics, sp_count };
	float stalker_ms[sp_count];
	u32 sched_n;
	float sched_ms, sched_lua_ms, sched_reg_ms, sched_worst_ms;
	string128 sched_worst;
	const char* sched_class[sched_slots]; // typeid names: static strings
	float sched_class_ms[sched_slots];
	u32 sched_class_n[sched_slots];
	void sched_add(const char* cls, float t)
	{
		sched_n++;
		sched_ms += t;
		for (int i = 0; i < sched_slots; i++)
		{
			if (sched_class[i] == cls || !sched_class[i])
			{
				sched_class[i] = cls;
				sched_class_ms[i] += t;
				sched_class_n[i]++;
				return;
			}
		}
		// more classes than slots in a frame: the last slot takes the rest, named so
		sched_class[sched_slots - 1] = "other";
		sched_class_ms[sched_slots - 1] += t;
		sched_class_n[sched_slots - 1]++;
	}
	// kt (#770): what `logic` went on - the dearest pureFrame of seqFrame (its class) and the dearest window of the UI
	// that updated this frame (class and window name: the inventory, a script's dialog), main thread only
	float frame_worst_ms, ui_worst_ms;
	string128 frame_worst, ui_worst;
	void worst(float ms, float& worst_ms, char* name, size_t size, LPCSTR what)
	{
		if (ms <= worst_ms) return;
		worst_ms = ms;
		strncpy_s(name, size, what ? what : "?", _TRUNCATE);
	}
	bool on_main() const { return main_thread && GetCurrentThreadId() == main_thread; }
	void add(Stage s, float t)
	{
		ms[s] += t;
		n[s]++;
	}
	void reset()
	{
		ZeroMemory(ms, sizeof(ms));
		ZeroMemory(n, sizeof(n));
		ZeroMemory(gt_ms, sizeof(gt_ms));
		gt_gc_steps = 0;
		gc_step_max_ms = 0.f;
		present_ms = limit_ms = 0.f;
		lights_shadowed = lights_plain = 0;
		destroy_objects = 0;
		// marks and note are taken by the journal itself (kt_journal_frame), atomically and under its lock
		worst_spawn_ms = 0.f;
		worst_spawn[0] = 0;
		gpu_ms = 0.f;
		gpu_lag = 0;
		// shader_n and shader_us are taken by the journal (InterlockedExchange): they are added to from any thread
		ZeroMemory(stalker_ms, sizeof(stalker_ms));
		rt_ms = rt_lua_ms = 0.f;
		sched_n = 0;
		sched_ms = sched_lua_ms = sched_reg_ms = sched_worst_ms = 0.f;
		sched_worst[0] = 0;
		ZeroMemory(sched_class, sizeof(sched_class));
		ZeroMemory(sched_class_ms, sizeof(sched_class_ms));
		ZeroMemory(sched_class_n, sizeof(sched_class_n));
		shader_worst_ms = texture_worst_ms = model_worst_ms = frame_worst_ms = ui_worst_ms = 0.f;
		shader_worst[0] = texture_worst[0] = model_worst[0] = frame_worst[0] = ui_worst[0] = 0;
		zones_reset();
	}
	KtFrameCost() : main_thread(0), log_ms(0.f), changed_frame(0), lua_kb(0), present_at_ms(0), marks(0), shader_n(0), shader_us(0), perf_s(60.f), journal(true), zones(true), zones_frame(false) { note[0] = 0; sched_step_thread = sched_rt_thread = 0; reset(); }
	float perf_s; // -kt_perf_log <s>: the [kt perf] line of all frames every so many seconds, 0 off
	bool journal; // -kt_frame_journal 0 turns the journal of every frame off (#685)
	// the stages are counted for the long-frame lines and for the journal: either keeps them on
	bool counting() const { return log_ms > 0.f || journal; }

	// kt (#942): all of `logic` (FrameMove on the main thread) by its parts, so that what is left without a name -
	// `other` = logic - the sum of the leaves - is under a millisecond. Leaves: the pureFrame consumers of seqFrame by
	// group (physics is CPHWorld, particles CParticleManager, sound the sound processor, ui the UI game, render the
	// renderer's OnFrame), CLevel::OnFrame by its parts (z_l_*, with the stage stream) and
	// CGamePersistent::OnFrame by its parts (z_p_*; the stage stream is one of CLevel's). z_level / z_persistent are those two consumers whole: their rest is
	// a part of `other`. Counted on the main thread in CPU::QPC ticks; -kt_logic_zones 0 turns it all off (then the
	// seqFrame loop is the old one).
	enum Zone
	{
		z_physics, z_particles, z_sound, z_ui, z_render, z_input, z_app, z_seq_misc, // seqFrame consumers by group
		z_level, z_persistent, // the two consumers broken down below, whole
		z_l_wallmarks, z_l_bullets, z_l_net, z_l_events, z_l_spawn, z_l_map, z_l_scripts, z_l_sounds, z_l_attach,
		z_l_objects, z_l_hud, z_l_world, z_l_lua_gc,
		z_p_env, z_p_sched, z_p_weather, z_p_dof,
		z_count
	};
	bool zones; // -kt_logic_zones 0: off
	// set by the main thread at the start of each frame: zones, -kt_frame_log on (the world keys) and a level, not a
	// loading frame - the frames the [kt logic] lines tell; the plain game without the world keys pays nothing
	bool zones_frame;
	u64 zone_t[z_count]; // this frame, main thread
	u64 seq_t; // all seqFrame consumers, this frame
	u32 objects_updated; // UpdateCL calls this frame
	u64 lua_t; // C++ -> Lua calls from the main thread (outermost only; a cross-cut, inside the leaves)
	u32 lua_calls;
	u32 probes; // the counter's own timed spots this frame (its price is about 2 QPC a probe)
	bool zones_on() const { return zones_frame && on_main(); }
	void zones_reset()
	{
		ZeroMemory(zone_t, sizeof(zone_t));
		seq_t = lua_t = 0;
		objects_updated = lua_calls = probes = 0;
	}
};
extern ENGINE_API KtFrameCost g_kt_frame;

// kt (#942): names with their time and calls, summed over the minute of the [kt perf] line, for its top 10: the
// seqFrame consumers by class, UpdateCL by class (calls / frames = objects a frame), the main thread's calls into Lua
// by function (file:line it is defined at). Keyed by a static pointer (a typeid name, a Lua chunk's source) and a line;
// open addressing, a full table puts the rest into `rest`. Main thread only.
struct ENGINE_API KtTally
{
	enum { slots = 128 };
	struct Slot
	{
		const void* key;
		int line;
		u64 t;
		u32 n;
		char name[80];
	};
	Slot s[slots];
	u32 used;
	u64 rest_t;
	u32 rest_n;
	KtTally() { clear(); }
	void clear()
	{
		ZeroMemory(s, sizeof(s));
		used = 0;
		rest_t = 0;
		rest_n = 0;
	}
	// the slot of the key, made with an empty name when new (the caller names it), null when full
	Slot* find(const void* key, int line)
	{
		u32 h = u32((size_t(key) >> 3) * 2654435761u) ^ u32(line * 40503);
		for (u32 i = 0; i < 16; i++)
		{
			Slot& x = s[(h + i) % slots];
			if (x.key == key && x.line == line) return &x;
			if (!x.key)
			{
				if (used >= slots * 3 / 4) return nullptr;
				used++;
				x.key = key;
				x.line = line;
				x.name[0] = 0;
				return &x;
			}
		}
		return nullptr;
	}
	void add(const void* key, int line, LPCSTR name, u64 t)
	{
		Slot* x = find(key, line);
		if (!x)
		{
			rest_t += t;
			rest_n++;
			return;
		}
		if (!x->name[0] && name)
		{
			if (!strncmp(name, "class ", 6)) name += 6;
			strncpy_s(x->name, sizeof(x->name), name, _TRUNCATE);
		}
		x->t += t;
		x->n++;
	}
	// "name ms/frame xN/frame; ..." of the dearest `top`, into out
	void top(char* out, size_t size, u32 top_n, u32 frames) const;
};
extern ENGINE_API KtTally g_kt_tally_frame, g_kt_tally_objects, g_kt_tally_lua;

// kt (#942): a part of `logic` (KtFrameCost::Zone), main thread only
struct KtZoneScope
{
	u64* slot;
	u64 start;
	KtZoneScope(KtFrameCost::Zone z) : slot(g_kt_frame.zones_on() ? &g_kt_frame.zone_t[z] : nullptr)
	{
		if (slot)
		{
			g_kt_frame.probes++;
			start = CPU::QPC();
		}
	}
	~KtZoneScope()
	{
		if (slot) *slot += CPU::QPC() - start;
	}
};

// kt (#685): the frame journal - a line for every frame of a level into logs\kt_frames_<date>_<time>.csv, written by
// its own thread. Called on the main thread once a frame with the frame's start-to-start time, before g_kt_frame.reset().
ENGINE_API void kt_journal_frame(float frame_ms, bool paused, bool menu, bool loading);
// the journal's clock, ms since its start
ENGINE_API double kt_journal_now();
// hand what is buffered to the disk now (the level goes away, the game ends)
ENGINE_API void kt_journal_flush();
// kt_mark <text>: a note at this frame, from any thread (under the journal's lock)
ENGINE_API void kt_journal_note(LPCSTR text);
// kt (#772 steps 3-4, 7): a comment line of its own between the frames ("# " + text), from any thread; the stand reads
// "# appear: ..." from it. g_kt_appear_every: the things' appear lines, one in so many (-kt_appear_every, 10; the living
// all), told in "# settings:"
ENGINE_API void kt_journal_line(LPCSTR text);
extern ENGINE_API int g_kt_appear_every;

// kt (#791): a part of a stalker's scheduled update, counted only inside the scheduler's loop of objects
struct KtStalkerScope
{
	float* slot;
	CTimer timer;
	KtStalkerScope(KtFrameCost::StalkerPart p)
		: slot(g_kt_frame.journal && g_kt_frame.sched_step_thread == GetCurrentThreadId() ? &g_kt_frame.stalker_ms[p] : nullptr)
	{
		if (slot) timer.Start();
	}
	~KtStalkerScope()
	{
		if (slot) *slot += timer.GetElapsed_sec() * 1000.f;
	}
};

// A part of the game thread's frame (KtFrameCost::GameStage); counts only off the main thread.
struct KtGameScope
{
	KtFrameCost::GameStage stage;
	bool on;
	CTimer timer;
	KtGameScope(KtFrameCost::GameStage s) : stage(s), on(g_kt_frame.counting() && g_kt_frame.main_thread && !g_kt_frame.on_main())
	{
		if (on) timer.Start();
	}
	~KtGameScope()
	{
		if (on) g_kt_frame.gt_ms[stage] += timer.GetElapsed_sec() * 1000.f;
	}
};

struct KtFrameScope
{
	KtFrameCost::Stage stage;
	bool on;
	CTimer timer;
	KtFrameScope(KtFrameCost::Stage s) : stage(s), on(g_kt_frame.counting() && g_kt_frame.on_main())
	{
		if (on) timer.Start();
	}
	float elapsed_ms() const { return on ? timer.GetElapsed_sec() * 1000.f : 0.f; }
	~KtFrameScope()
	{
		if (on) g_kt_frame.add(stage, timer.GetElapsed_sec() * 1000.f);
	}
};
// kt (#744): a shader made (read from the cache or compiled, then created): counted from any thread, named on the main
struct KtShaderScope
{
	LPCSTR name;
	bool on;
	CTimer timer;
	KtShaderScope(LPCSTR n) : name(n), on(g_kt_frame.counting())
	{
		if (on) timer.Start();
	}
	~KtShaderScope()
	{
		if (!on) return;
		const float ms = timer.GetElapsed_sec() * 1000.f;
		InterlockedIncrement(&g_kt_frame.shader_n);
		InterlockedExchangeAdd(&g_kt_frame.shader_us, LONG(ms * 1000.f));
		if (g_kt_frame.on_main()) g_kt_frame.worst(ms, g_kt_frame.shader_worst_ms, g_kt_frame.shader_worst, sizeof(g_kt_frame.shader_worst), name);
	}
};
// kt (#747): a stage of the main thread that also names its dearest item of the frame (a texture, a model)
struct KtNamedScope
{
	KtFrameScope scope;
	LPCSTR name;
	float& worst_ms;
	char* worst;
	size_t size;
	KtNamedScope(KtFrameCost::Stage s, LPCSTR n, float& w_ms, char* w, size_t sz) : scope(s), name(n), worst_ms(w_ms), worst(w), size(sz) {}
	~KtNamedScope()
	{
		if (scope.on) g_kt_frame.worst(scope.elapsed_ms(), worst_ms, worst, size, name);
	}
};
// Is the chunk to be added to the level that is being loaded now. Reads the keys on the first call.
// The AI map is read on its own thread next to the level, so it asks by itself and does not look at
// g_kt_chunk.active, which the level sets for the rest of the game.
ENGINE_API bool kt_chunk_wanted();
// Were the keys given at all, whatever level is being loaded (asked before the level is known).
ENGINE_API bool kt_chunk_keys();

class ENGINE_API IGame_Level :
	public DLL_Pure,
	public IInputReceiver,
	public pureRender,
	public pureFrame,
	public IEventReceiver
{
protected:
	// Network interface
	CObject* pCurrentEntity;
	CObject* pCurrentViewEntity;

	// Static sounds
	xr_vector<ref_sound> Sounds_Random;
	u32 Sounds_Random_dwNextTime;
	BOOL Sounds_Random_Enabled;
	CCameraManager* m_pCameras;

	// temporary
	xr_vector<ISpatialShared> snd_ER;
public:
	CObjectList Objects;
	CObjectSpace ObjectSpace;
	CCameraManager& Cameras() { return *m_pCameras; };

	BOOL bReady;

	CInifile* pLevel;
public: // deferred sound events
	struct _esound_delegate
	{
		Feel::Sound* dest;
		ref_sound_data_ptr source;
		float power;
	};

	xr_vector<_esound_delegate> snd_Events;
public:
	// Main, global functions
	IGame_Level();
	virtual ~IGame_Level();
	// Seamless world experiment (kt): the collision model and the piece buffers being built aside are
	// waited for and dropped. Called first thing by the game's level destructor: the build calls the
	// level's virtual Load_GameSpecific_CFORM, which is gone once ~CLevel has run (#715)
	void kt_stream_stop();

	virtual shared_str name() const = 0;
	virtual void GetLevelInfo(CServerInfo* si) = 0;

	virtual bool net_Start(const char* op_server, const char* op_client) = 0;
	virtual void net_Load(const char* name) = 0;
	virtual void net_Save(const char* name) = 0;
	virtual void net_Stop();
	virtual void net_Update() = 0;

	virtual bool Load(u32 dwNum);
	virtual bool Load_GameSpecific_Before() { return TRUE; }; // before object loading
	virtual bool Load_GameSpecific_After() { return TRUE; }; // after object loading
	virtual void Load_GameSpecific_CFORM(CDB::TRI* T, u32 count) = 0;

	virtual void _BCL OnFrame(void);
	void kt_stream_tick(); // seamless world experiment (kt): pieces taken in and let go on the move
	// kt: metres of walking from the player to the level (0) and to every attached piece (1..);
	// flt_max - further than -kt_reach looks. False: not known now, the distance alone decides.
	virtual bool kt_reach(xr_vector<float>& metres) { return false; }
	// kt: the name of the level, of those put together, the actor stands on; the played level's
	// name when there is no world
	virtual shared_str kt_location_name() const { return name(); }
	virtual void OnRender(void);

	virtual shared_str OpenDemoFile(const char* demo_file_name) = 0;
	virtual void net_StartPlayDemo() = 0;

	// Main interface
	CObject* CurrentEntity(void) const { return pCurrentEntity; }
	CObject* CurrentViewEntity(void) const { return pCurrentViewEntity; }
	void SetEntity(CObject* O); // { pCurrentEntity=pCurrentViewEntity=O; }
	void SetViewEntity(CObject* O); // { pCurrentViewEntity=O; }

	void SoundEvent_Register(ref_sound_data_ptr S, float range);
	void SoundEvent_Dispatch();
	void SoundEvent_OnDestDestroy(Feel::Sound*);

	// Loader interface
	//ref_shader LL_CreateShader (int S, int T, int M, int C);
	void LL_CheckTextures();
	virtual void SetEnvironmentGameTimeFactor(u64 const& GameTime, float const& fTimeFactor) = 0;
};

//-----------------------------------------------------------------------------------------------------------
extern ENGINE_API IGame_Level* g_pGameLevel;

template <typename _class_type>
void relcase_register(_class_type* self, void (xr_stdcall _class_type::* function_to_bind)(CObject*))
{
	g_pGameLevel->Objects.relcase_register(
		CObjectList::RELCASE_CALLBACK(
			self,
			function_to_bind)
	);
}

template <typename _class_type>
void relcase_unregister(_class_type* self, void (xr_stdcall _class_type::* function_to_bind)(CObject*))
{
	g_pGameLevel->Objects.relcase_unregister(
		CObjectList::RELCASE_CALLBACK(
			self,
			function_to_bind)
	);
}
#endif
