#include "stdafx.h"
#include "../../xrEngine/fmesh.h"
#include "flod.h"

struct _hw
{
	Fvector p0;
	Fvector p1;
	Fvector n0;
	Fvector n1;
	u32 sun_af;
	Fvector2 t0;
	Fvector2 t1;
	u32 rgbh0;
	u32 rgbh1;
};

static D3DVERTEXELEMENT9 dwDecl[] =
{
	{0, 0, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0}, // pos-0
	{0, 12, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 1}, // pos-1
	{0, 24, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_NORMAL, 0}, // nrm-0
	{0, 36, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_NORMAL, 1}, // nrm-1
	{0, 48, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_COLOR, 0}, // factors
	{0, 52, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0}, // uv
	{0, 60, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 1}, // uv
	{0, 68, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 2}, // rgbh-0
	{0, 72, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 3}, // rgbh-1
	D3DDECL_END()
};

void FLOD::Load(LPCSTR N, IReader* data, u32 dwFlags)
{
	inherited::Load(N, data, dwFlags);

	// seamless world experiment (kt): hidden on another piece's land; kept on nobody's land that names
	// this level, and moved with the ground made there, as the trees it stands for are
	float kt_shift = 0.f;
	if (g_kt_chunk.active)
	{
		kt_hidden = g_kt_chunk.foreign(g_kt_chunk.reading(), vis.sphere.P.x, vis.sphere.P.z) &&
			!g_kt_chunk.replanted(g_kt_chunk.reading(), vis.sphere.P.x, vis.sphere.P.z);
		// -kt_drop: the trees it stands for went, it goes with them (#638)
		if (g_kt_chunk.drop_on && !children.empty())
		{
			bool all = true;
			for (u32 i = 0; i < children.size() && all; i++)
				all = ((dxRender_Visual*)children[i])->kt_dropped;
			if (all) kt_hidden = kt_dropped = true;
		}
		kt_shift = g_kt_chunk.land_shift_at(vis.sphere.P.x, vis.sphere.P.z);
		vis.sphere.P.y += kt_shift;
		vis.box.min.y += kt_shift;
		vis.box.max.y += kt_shift;
	}
	// LOD-def
	R_ASSERT(data->find_chunk(OGF_LODDEF2));
	for (int f = 0; f < 8; f++)
	{
		data->r(facets[f].v, sizeof(facets[f].v));
		_vertex* v = facets[f].v;
		if (g_kt_chunk.loading) // seamless world experiment (kt)
			for (int k = 0; k < 4; k++) v[k].v.add(g_kt_chunk.offset);
		if (kt_shift != 0.f)
			for (int k = 0; k < 4; k++) v[k].v.y += kt_shift;

		Fvector N, T;
		N.set(0, 0, 0);
		T.mknormal(v[0].v, v[1].v, v[2].v);
		N.add(T);
		T.mknormal(v[1].v, v[2].v, v[3].v);
		N.add(T);
		T.mknormal(v[2].v, v[3].v, v[0].v);
		N.add(T);
		T.mknormal(v[3].v, v[0].v, v[1].v);
		N.add(T);
		N.div(4.f);
		facets[f].N.normalize(N);
		facets[f].N.invert();
	}

	// VS
	geom.create(dwDecl, RCache.Vertex.Buffer(), RCache.QuadIB);

	// lod correction
	Fvector3 S;
	vis.box.getradius(S);
	float r = vis.sphere.R;
	std::sort(&S.x, &S.x + 3);
	float a = S.y;
	float Sf = 4.f * (0.5f * (r * r * asin(a / r) + a * _sqrt(r * r - a * a)));
	float Ss = M_PI * r * r;
	lod_factor = Sf / Ss;
}

void FLOD::Copy(dxRender_Visual* pFrom)
{
	inherited::Copy(pFrom);

	FLOD* F = (FLOD*)pFrom;
	geom = F->geom;
	lod_factor = F->lod_factor;
	CopyMemory(facets, F->facets, sizeof(facets));
}

void FLOD::Render(float LOD)
{
	/*
	Fvector				Ldir;
	Ldir.sub			(vis.sphere.P,Device.vCameraPosition);
	Ldir.normalize		();

	int					best_id		= 0;
	float				best_dot	= Ldir.dotproduct(facets[0].N);
	float				dot;

	dot	= Ldir.dotproduct	(facets[1].N); if (dot>best_dot) { best_id=1; best_dot=dot; }
	dot	= Ldir.dotproduct	(facets[2].N); if (dot>best_dot) { best_id=2; best_dot=dot; }
	dot	= Ldir.dotproduct	(facets[3].N); if (dot>best_dot) { best_id=3; best_dot=dot; }
	dot	= Ldir.dotproduct	(facets[4].N); if (dot>best_dot) { best_id=4; best_dot=dot; }
	dot	= Ldir.dotproduct	(facets[5].N); if (dot>best_dot) { best_id=5; best_dot=dot; }
	dot	= Ldir.dotproduct	(facets[6].N); if (dot>best_dot) { best_id=6; best_dot=dot; }
	dot	= Ldir.dotproduct	(facets[7].N); if (dot>best_dot) { best_id=7; best_dot=dot; }

#pragma todo("Smooth transitions")
#pragma todo("5-coloring")

	// Fill VB
	_face&		F					= facets[best_id];
	u32			vOffset				= 0;
	_hw*		V					= (_hw*) RCache.Vertex.Lock(4,geom->vb_stride,vOffset);
	V[0].set	(F.v[0].v,F.N,F.v[0].c_rgb_hemi,F.v[0].t.x,F.v[0].t.y);
	V[1].set	(F.v[1].v,F.N,F.v[1].c_rgb_hemi,F.v[1].t.x,F.v[1].t.y);
	V[2].set	(F.v[2].v,F.N,F.v[2].c_rgb_hemi,F.v[2].t.x,F.v[2].t.y);
	V[3].set	(F.v[3].v,F.N,F.v[3].c_rgb_hemi,F.v[3].t.x,F.v[3].t.y);
	RCache.Vertex.Unlock			(4,geom->vb_stride);

	// Draw IT
	RCache.set_Geometry		(geom);
	RCache.Render			(D3DPT_TRIANGLEFAN,vOffset,2);
	*/
}
