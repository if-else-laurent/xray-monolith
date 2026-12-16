////////////////////////////////////////////////////////////////////////////
//	Module 		: vertex_allocator_fixed.h
//	Created 	: 21.03.2002
//  Modified 	: 27.02.2004
//	Author		: Dmitriy Iassenev
//	Description : Fixed vertex allocator
////////////////////////////////////////////////////////////////////////////

#pragma once

// kt [world] #948: kt_world_vertex_count, when not 0, is the count reserved instead under the world's keys only
// (kt_chunk_keys); without them the allocator reserves reserved_vertex_count, as upstream's.
template <u32 reserved_vertex_count, u32 kt_world_vertex_count = 0>
struct CVertexAllocatorFixed
{
	template <typename _vertex>
	class CDataStorage
	{
	public:
		typedef _vertex CGraphVertex;
		typedef typename CGraphVertex::_index_type _index_type;
		typedef xr_vector<CGraphVertex> VERTICES;

	protected:
		u32 m_vertex_count;
		u32 m_kt_reserved; // kt [world] #948: reserved_vertex_count, or kt_world_vertex_count under the world's keys
		VERTICES m_vertices;

	public:
		IC CDataStorage();
		virtual ~CDataStorage();
		IC void init();
		IC u32 get_visited_node_count() const;
		IC CGraphVertex& create_vertex();
	};
};

#include "vertex_allocator_fixed_inline.h"
