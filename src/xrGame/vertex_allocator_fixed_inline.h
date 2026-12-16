////////////////////////////////////////////////////////////////////////////
//	Module 		: vertex_allocator_fixed_inline.h
//	Created 	: 21.03.2002
//  Modified 	: 27.02.2004
//	Author		: Dmitriy Iassenev
//	Description : Fixed vertex allocator inline functions
////////////////////////////////////////////////////////////////////////////

#pragma once

#define TEMPLATE_SPECIALIZATION \
	template<u32 reserved_vertex_count, u32 kt_world_vertex_count>\
	template<typename _vertex>

#define CFixedVertexAllocator	CVertexAllocatorFixed<reserved_vertex_count, kt_world_vertex_count>::CDataStorage<_vertex>

#ifndef AI_COMPILER
ENGINE_API bool kt_chunk_keys(); // kt [world] #948: xrEngine, IGame_Level.cpp
#endif

TEMPLATE_SPECIALIZATION
IC CFixedVertexAllocator::CDataStorage()
{
	u32 memory_usage = 0;
	u32 byte_count;

	// kt [world] #948: the world's count only under the world's keys
	m_kt_reserved = reserved_vertex_count;
#ifndef AI_COMPILER
	if (kt_world_vertex_count && kt_chunk_keys())
	{
		m_kt_reserved = kt_world_vertex_count;
		Msg("* [kt world] the path search reserves %u vertices", m_kt_reserved);
	}
#endif
	byte_count = m_kt_reserved * sizeof(CGraphVertex);
	//	m_vertices				= xr_alloc<CGraphVertex>(reserved_vertex_count);
	//	ZeroMemory				(m_vertices,byte_count);
	m_vertices.resize(m_kt_reserved);
	memory_usage += byte_count;
}

TEMPLATE_SPECIALIZATION
CFixedVertexAllocator::~CDataStorage()
{
	//	xr_free					(m_vertices);
}

TEMPLATE_SPECIALIZATION
IC void CFixedVertexAllocator::init()
{
	m_vertex_count = 0;
}

TEMPLATE_SPECIALIZATION
IC u32 CFixedVertexAllocator::get_visited_node_count() const
{
	return (m_vertex_count);
}

TEMPLATE_SPECIALIZATION
IC typename CFixedVertexAllocator::CGraphVertex&CFixedVertexAllocator::create_vertex()
{
	VERIFY(m_vertex_count < m_kt_reserved - 1); // kt [world] #948: the count reserved, world or not
	return (*(m_vertices.begin() + m_vertex_count++));
}

#undef TEMPLATE_SPECIALIZATION
#undef CFixedVertexAllocator
