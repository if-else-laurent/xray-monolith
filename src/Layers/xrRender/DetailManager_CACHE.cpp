#include "stdafx.h"
#include "DetailManager.h"

void CDetailManager::cache_Initialize()
{
	// Centroid
	cache_cx = 0;
	cache_cz = 0;

	// Initialize cache-grid
	Slot* slt = cache_pool;
	for (u32 i = 0; i < dm_cache_line; i++)
		for (u32 j = 0; j < dm_cache_line; j++, slt++)
		{
			cache[i][j] = slt;
			cache_Task(j, i, slt);
		}
	VERIFY(cache_Validate());

	for (u32 _mz1 = 0; _mz1 < dm_cache1_line; _mz1++)
	{
		for (u32 _mx1 = 0; _mx1 < dm_cache1_line; _mx1++)
		{
			CacheSlot1& MS = cache_level1[_mz1][_mx1];
			for (int _z = 0; _z < dm_cache1_count; _z++)
				for (int _x = 0; _x < dm_cache1_count; _x++)
					MS.slots[_z * dm_cache1_count + _x] = &cache[_mz1 * dm_cache1_count + _z][_mx1 * dm_cache1_count +
						_x];
		}
	}
}

CDetailManager::Slot* CDetailManager::cache_Query(int r_x, int r_z)
{
	int gx = w2cg_X(r_x + cache_cx);
	VERIFY(gx>=0 && gx<dm_cache_line);
	int gz = w2cg_Z(r_z + cache_cz);
	VERIFY(gz>=0 && gz<dm_cache_line);
	return cache[gz][gx];
}

void CDetailManager::cache_Task(int gx, int gz, Slot* D)
{
	int sx = cg2w_X(gx);
	int sz = cg2w_Z(gz);
	DetailSlot& DS = QueryDB(sx, sz);

	D->empty = (DS.id0 == DetailSlot::ID_Empty) &&
		(DS.id1 == DetailSlot::ID_Empty) &&
		(DS.id2 == DetailSlot::ID_Empty) &&
		(DS.id3 == DetailSlot::ID_Empty);

	// Unpacking
	u32 old_type = D->type;
	D->type = stPending;
	D->sx = sx;
	D->sz = sz;

	D->vis.box.min.set(sx * dm_slot_size, DS.r_ybase(), sz * dm_slot_size);
	D->vis.box.max.set(D->vis.box.min.x + dm_slot_size, DS.r_ybase() + DS.r_yheight(), D->vis.box.min.z + dm_slot_size);
	D->vis.box.grow(EPS_L);

	for (u32 i = 0; i < dm_obj_in_slot; i++)
	{
		D->G[i].id = kt_wide(DS.r_id(i));
		for (u32 clr = 0; clr < D->G[i].items.size(); clr++)
			poolSI.destroy(D->G[i].items[clr]);
		D->G[i].items.clear();
	}

	if (old_type != stPending)
	{
		VERIFY(stPending == D->type);
		cache_task.push_back(D);
	}
}


BOOL CDetailManager::cache_Validate()
{
	for (u32 z = 0; z < dm_cache_line; z++)
	{
		for (u32 x = 0; x < dm_cache_line; x++)
		{
			int w_x = cg2w_X(x);
			int w_z = cg2w_Z(z);
			Slot* D = cache[z][x];

			if (D->sx != w_x) return FALSE;
			if (D->sz != w_z) return FALSE;
		}
	}
	return TRUE;
}

void CDetailManager::cache_Update(int v_x, int v_z, Fvector& view, int limit)
{
	bool bNeedMegaUpdate = (cache_cx != v_x) || (cache_cz != v_z);
	// *****	Cache shift
	while (cache_cx != v_x)
	{
		if (v_x > cache_cx)
		{
			// shift matrix to left
			cache_cx ++;
			for (u32 z = 0; z < dm_cache_line; z++)
			{
				Slot* S = cache[z][0];
				for (u32 x = 1; x < dm_cache_line; x++) cache[z][x - 1] = cache[z][x];
				cache[z][dm_cache_line - 1] = S;
				cache_Task(dm_cache_line - 1, z, S);
			}
			// R_ASSERT	(cache_Validate());
		}
		else
		{
			// shift matrix to right
			cache_cx --;
			for (u32 z = 0; z < dm_cache_line; z++)
			{
				Slot* S = cache[z][dm_cache_line - 1];
				for (u32 x = dm_cache_line - 1; x > 0; x--) cache[z][x] = cache[z][x - 1];
				cache[z][0] = S;
				cache_Task(0, z, S);
			}
			// R_ASSERT	(cache_Validate());
		}
	}
	while (cache_cz != v_z)
	{
		if (v_z > cache_cz)
		{
			// shift matrix down a bit
			cache_cz ++;
			for (u32 x = 0; x < dm_cache_line; x++)
			{
				Slot* S = cache[dm_cache_line - 1][x];
				for (u32 z = dm_cache_line - 1; z > 0; z--) cache[z][x] = cache[z - 1][x];
				cache[0][x] = S;
				cache_Task(x, 0, S);
			}
			// R_ASSERT	(cache_Validate());
		}
		else
		{
			// shift matrix up
			cache_cz --;
			for (u32 x = 0; x < dm_cache_line; x++)
			{
				Slot* S = cache[0][x];
				for (u32 z = 1; z < dm_cache_line; z++) cache[z - 1][x] = cache[z][x];
				cache[dm_cache_line - 1][x] = S;
				cache_Task(x, dm_cache_line - 1, S);
			}
			// R_ASSERT	(cache_Validate());
		}
	}

	// Task performer
	if(ps_r2_ls_flags.test(R2FLAG_FAST_DETAILS_UPDATE))
	{
		for (u32 iteration=0; iteration<cache_task.size(); iteration++)
		{
			// Decompress and remove task
			cache_Decompress	(cache_task[iteration]);
			cache_task.erase	(iteration);
		}
	}
	else
	{
		BOOL bFullUnpack = FALSE;
		if (cache_task.size() == dm_cache_size)
		{
			limit = dm_cache_size;
			bFullUnpack = TRUE;
		}

		for (int iteration = 0; cache_task.size() && (iteration < limit); iteration++)
		{
			u32 best_id = 0;
			float best_dist = flt_max;

			if (bFullUnpack)
			{
				best_id = cache_task.size() - 1;
			}
			else
			{
				for (u32 entry = 0; entry < cache_task.size(); entry++)
				{
					// Gain access to data
					Slot* S = cache_task[entry];
					VERIFY(stPending == S->type);

					// Estimate
					Fvector C;
					S->vis.box.getcenter(C);
					float D = view.distance_to_sqr(C);

					// Select
					if (D < best_dist)
					{
						best_dist = D;
						best_id = entry;
					}
				}
			}

			// Decompress and remove task
			cache_Decompress(cache_task[best_id]);
			cache_task.erase(best_id);
		}
	}

	if (bNeedMegaUpdate)
	{
		for (u32 _mz1 = 0; _mz1 < dm_cache1_line; _mz1++)
		{
			for (u32 _mx1 = 0; _mx1 < dm_cache1_line; _mx1++)
			{
				CacheSlot1& MS = cache_level1[_mz1][_mx1];
				MS.empty = TRUE;
				MS.vis.clear();
				for (int _i = 0; _i < dm_cache1_count * dm_cache1_count; _i++)
				{
					Slot* PS = *MS.slots[_i];
					Slot& S = *PS;
					MS.vis.box.merge(S.vis.box);
					if (!S.empty) MS.empty = FALSE;
				}
				MS.vis.box.getsphere(MS.vis.sphere.P, MS.vis.sphere.R);
			}
		}
	}
}

// kt: the base of the models' numbers for the slot QueryDB gave last on this thread (0: the level's own)
static thread_local u32 kt_query_base = 0;
static thread_local int kt_query_piece = -1;
// kt: the slot QueryDB gave last on this thread takes its range of heights from the ground laid anew
static thread_local bool kt_query_land = false;

int CDetailManager::kt_slot_piece()
{
	return kt_query_piece;
}

// kt: does the slot QueryDB gave last on this thread take its range of heights from the ground laid anew
bool CDetailManager::kt_slot_land()
{
	return kt_query_land;
}

// kt: may grass be seated on this triangle of the slot QueryDB gave last. Where the slot's range of
// heights is the new ground's (-1..+2 m around it), not the level's own narrow one, the trunk of a
// level's tree inside that range was a seat: grass hung on trunks up to 2.7 m at Marsh's seam
// (#502). There only ground (-kt_ground) and the pieces of our own carry grass.
bool CDetailManager::kt_seat(u32 tri, u32 material)
{
	if (!kt_query_land || g_kt_chunk.ground_materials.empty() || g_kt_chunk.ground(material)) return true;
	for (u32 p = 0; p < g_kt_chunk.pieces.size(); p++)
	{
		const KtPiece& P = g_kt_chunk.pieces[p];
		if (tri >= P.tri_base && tri < P.tri_base + P.tri_count) return 0 == strncmp(P.name, "kt_", 3);
	}
	return false;
}

bool CDetailManager::kt_other_level(int piece, u32 tri) const
{
	if (piece < 0) return false;
	for (u32 p = 0; p < g_kt_chunk.pieces.size(); p++)
	{
		const KtPiece& P = g_kt_chunk.pieces[p];
		if (tri < P.tri_base || tri >= P.tri_base + P.tri_count) continue;
		if (int(p) == piece) return false;
		// a level has grass of its own; a piece of ours has none, and the grass grows on it
		for (const KtGrass& G : kt_grass)
			if (G.piece == p) return true;
		return false;
	}
	return true; // the level's own ground
}

u32 CDetailManager::kt_wide(u32 id)
{
	if (id == u32(DetailSlot::ID_Empty)) return id;
	u32 wide = id + kt_query_base;
	// number 63 means "no model" everywhere; the models that would get it and above stand one further
	if (kt_query_base < u32(DetailSlot::ID_Empty) && wide >= u32(DetailSlot::ID_Empty)) wide++;
	return wide;
}

// kt: the slot of an extra level's grass that covers the world point; false when it has none there
bool CDetailManager::kt_slot(const KtGrass& G, float wx, float wz, DetailSlot& DS)
{
	int db_x = iFloor((wx - G.offset.x) / dm_slot_size) + G.H.offs_x;
	int db_z = iFloor((wz - G.offset.z) / dm_slot_size) + G.H.offs_z;
	if (!((db_x >= 0) && (db_x < int(G.H.size_x)) && (db_z >= 0) && (db_z < int(G.H.size_z)))) return false;
	DS = G.slots[db_z * G.H.size_x + db_x];
	if ((DS.id0 == DetailSlot::ID_Empty) && (DS.id1 == DetailSlot::ID_Empty) && (DS.id2 == DetailSlot::ID_Empty) && (DS.id3 == DetailSlot::ID_Empty)) return false;
	// the models' numbers stay the file's own: a slot has six bits for one, and the models of all
	// the levels together are more than that. Whoever takes the slot adds the base (kt_wide).
	kt_query_base = G.id_base;
	kt_query_piece = int(G.piece);
	DS.w_y(DS.r_ybase() + G.offset.y, DS.r_yheight() + .3f);
	return true;
}

DetailSlot& CDetailManager::QueryDB(int sx, int sz)
{
	kt_query_base = 0;
	kt_query_piece = -1;
	kt_query_land = false;
	// Seamless world experiment (kt): on an extra level's land its own grass is shown. The slot is
	// taken from its file at the place this world slot covers there, its models renumbered and its
	// height moved with the level. The grids of slots do not coincide, so the grass lies up to a
	// metre off its place; it is seated on the ground by a ray anyway.
	if (!kt_grass.empty())
	{
		static thread_local DetailSlot DS;
		const float wx = (float(sx) + .5f) * dm_slot_size, wz = (float(sz) + .5f) * dm_slot_size;
		const u8 cell = g_kt_chunk.mask_at(wx, wz);
		u32 owner = (cell == 255) ? 0 : u32(cell & 0x7f);
		// nobody's land (the land between two levels, ground of our own): the grass of the level
		// the cell names, or none
		if (cell != 255 && owner >= g_kt_chunk.mask_pieces)
			owner = owner >= u32(g_kt_chunk.grass_owner_base) ? owner - u32(g_kt_chunk.grass_owner_base) : u32(-2);
		// where the ground was made anew the slot's range of heights is the new ground's
		const float land = g_kt_chunk.land_at(wx, wz);
		if (owner != 0)
		{
			// the mask gives the place to an extra level: its grass or none
			for (u32 i = 0; i < kt_grass.size(); i++)
				if (kt_grass[i].piece + 1 == owner && g_kt_chunk.pieces[kt_grass[i].piece].loaded && kt_slot(kt_grass[i], wx, wz, DS))
				{
					if (land != flt_max) { DS.w_y(land - 1.f, 3.f); kt_query_land = true; }
					return DS;
				}
			DS.w_id(0, DetailSlot::ID_Empty);
			DS.w_id(1, DetailSlot::ID_Empty);
			DS.w_id(2, DetailSlot::ID_Empty);
			DS.w_id(3, DetailSlot::ID_Empty);
			return DS;
		}
		// the level's own land, or nobody's: an extra level's grass only where the level has none
		// and the mask does not know that level (a level joined through a tunnel)
		int own_x = sx + dtH.offs_x, own_z = sz + dtH.offs_z;
		if (land != flt_max && g_kt_chunk.base_loaded && (own_x >= 0) && (own_x < int(dtH.size_x)) && (own_z >= 0) && (own_z < int(dtH.size_z)))
		{
			// the level's own grass over ground of ours
			DS = dtSlots[own_z * dtH.size_x + own_x];
			DS.w_y(land - 1.f, 3.f);
			kt_query_land = true;
			return DS;
		}
		bool bare = !((own_x >= 0) && (own_x < int(dtH.size_x)) && (own_z >= 0) && (own_z < int(dtH.size_z)));
		if (!bare)
		{
			DetailSlot& own = dtSlots[own_z * dtH.size_x + own_x];
			bare = (own.id0 == DetailSlot::ID_Empty) && (own.id1 == DetailSlot::ID_Empty) && (own.id2 == DetailSlot::ID_Empty) && (own.id3 == DetailSlot::ID_Empty);
		}
		if (bare)
			for (u32 i = 0; i < kt_grass.size(); i++)
				if (kt_grass[i].piece + 1 >= g_kt_chunk.mask_pieces && g_kt_chunk.pieces[kt_grass[i].piece].loaded && kt_slot(kt_grass[i], wx, wz, DS)) return DS;
	}
	if (g_kt_chunk.active && !g_kt_chunk.base_loaded)
	{
		// the level itself is let go on the move: no grass of its own
		static thread_local DetailSlot none;
		none.w_id(0, DetailSlot::ID_Empty);
		none.w_id(1, DetailSlot::ID_Empty);
		none.w_id(2, DetailSlot::ID_Empty);
		none.w_id(3, DetailSlot::ID_Empty);
		return none;
	}
	int db_x = sx + dtH.offs_x;
	int db_z = sz + dtH.offs_z;
	if ((db_x >= 0) && (db_x < int(dtH.size_x)) && (db_z >= 0) && (db_z < int(dtH.size_z)))
	{
		u32 linear_id = db_z * dtH.size_x + db_x;
		return dtSlots[linear_id];
	}
	else
	{
		// Empty slot
		DS_empty.w_id(0, DetailSlot::ID_Empty);
		DS_empty.w_id(1, DetailSlot::ID_Empty);
		DS_empty.w_id(2, DetailSlot::ID_Empty);
		DS_empty.w_id(3, DetailSlot::ID_Empty);
		return DS_empty;
	}
}
