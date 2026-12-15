////////////////////////////////////////////////////////////////////////////
//	Module 		: game_level_cross_table.h
//	Created 	: 20.02.2003
//  Modified 	: 13.11.2003
//	Author		: Dmitriy Iassenev
//	Description : Cross table between game and level graphs
////////////////////////////////////////////////////////////////////////////

#pragma once

#ifdef AI_COMPILER
#	include "../../xrEngine/xrLevel.h"
#else // AI_COMPILER
#	include "../xrEngine/xrLevel.h"
#endif // AI_COMPILER

#include "alife_space.h"
#include "game_graph_space.h"

#define CROSS_TABLE_NAME					"level.gct"

#define CROSS_TABLE_CHUNK_VERSION			0
#define CROSS_TABLE_CHUNK_DATA				1

class CGameLevelCrossTable
{
#ifdef AI_COMPILER
	friend class CLevelGameGraph;
	friend class CCrossTableBuilder;
	friend class CRenumbererConverter;
	friend class CGameGraphBuilder;
#endif // AI_COMPILER

public:
#pragma pack(push,2)
	class CHeader
	{
		u32 dwVersion;
		u32 dwNodeCount;
		u32 dwGraphPointCount;
		xrGUID m_level_guid;
		xrGUID m_game_guid;

	public:
		IC u32 version() const;
		IC u32 level_vertex_count() const;
		IC u32 game_vertex_count() const;
		IC const xrGUID& level_guid() const;
		IC const xrGUID& game_guid() const;

#ifndef AI_COMPILER
		friend class ::CGameGraphBuilder;
#else
		friend class CLevelGameGraph;
		friend class CCrossTableBuilder;
		friend class CRenumbererConverter;
		friend class CGameGraphBuilder;
#endif // AI_COMPILER
	};

	class CCell
	{
		GameGraph::_GRAPH_ID tGraphIndex;
		float fDistance;
	public:
		IC GameGraph::_GRAPH_ID game_vertex_id() const;
		IC float distance() const;
#ifndef AI_COMPILER
		friend class ::CGameGraphBuilder;
		void kt_set(GameGraph::_GRAPH_ID vertex, float distance) { tGraphIndex = vertex; fDistance = distance; }
#else
		friend class CLevelGameGraph;
		friend class CCrossTableBuilder;
		friend class CRenumbererConverter;
		friend class CGameGraphBuilder;
#endif // AI_COMPILER
	};
#pragma pack(pop)

private:
	CHeader m_tCrossTableHeader;
	CCell* m_tpaCrossTable;

#ifdef AI_COMPILER
private:
	IReader					*m_tpCrossTableVFS;
	IReader					*m_chunk;
#endif // AI_COMPILER

public:
	IC CGameLevelCrossTable(const void* buffer, const u32& buffer_size);
#ifdef AI_COMPILER
	IC						CGameLevelCrossTable	(LPCSTR fName);
#endif // AI_COMPILER

public:
	IC virtual ~CGameLevelCrossTable();
	IC const CCell& vertex(u32 level_vertex_id) const;
	IC const CHeader& header() const;

#ifndef AI_COMPILER
	// Seamless world experiment (kt): the AI map got the nodes of one more level appended; they
	// are told to belong to the same game vertex as the node `like_vertex` of this level.
	IC void kt_extend(u32 new_count, const CCell* added);
	// a node's cell set anew: only once the table is our own copy (kt_extend)
	void kt_cell(u32 level_vertex_id, GameGraph::_GRAPH_ID vertex, float distance)
	{
		if (m_kt_own && level_vertex_id < m_tCrossTableHeader.level_vertex_count()) m_kt_own[level_vertex_id].kt_set(vertex, distance);
	}
private:
	CCell* m_kt_own;
#endif
};

#include "game_level_cross_table_inline.h"
