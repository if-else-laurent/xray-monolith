////////////////////////////////////////////////////////////////////////////
//	Module 		: game_graph.h
//	Created 	: 18.02.2003
//  Modified 	: 13.11.2003
//	Author		: Dmitriy Iassenev
//	Description : Game graph class
////////////////////////////////////////////////////////////////////////////

#pragma once

#include "game_graph_space.h"
#include "script_export_space.h"
#include "game_level_cross_table.h"

class CGameGraph
{
private:
	friend class CRenumbererConverter;
	friend class CGameGraphBuilder;

public:
	typedef GameGraph::_GRAPH_ID _GRAPH_ID;
	typedef GameGraph::_LEVEL_ID _LEVEL_ID;
	typedef GameGraph::_LOCATION_ID _LOCATION_ID;
	typedef GameGraph::SLevel SLevel;
	typedef GameGraph::CEdge CEdge;
	typedef GameGraph::CVertex CVertex;
	typedef GameGraph::CHeader CHeader;
	typedef GameGraph::CLevelPoint CLevelPoint;

public:
	typedef const CEdge* const_iterator;
	typedef const CLevelPoint* const_spawn_iterator;
	typedef xr_vector<CLevelPoint> LEVEL_POINT_VECTOR;
	typedef xr_vector<bool> ENABLED;

private:
	CHeader m_header;
#ifdef AI_COMPILER
	IReader							*m_reader;
#endif // AI_COMPILER
	CVertex* m_nodes;
	mutable ENABLED m_enabled;
	_GRAPH_ID m_current_level_some_vertex_id;

private:
	u32* m_cross_tables;
	CGameLevelCrossTable* m_current_level_cross_table;

public:
#ifdef AI_COMPILER
	IC 								CGameGraph				(LPCSTR file_name, u32 current_version = XRAI_CURRENT_VERSION);
#endif // AI_COMPILER

public:
	IC CGameGraph(const IReader& stream);
	// nodes = vertices, edges and death points laid out contiguously as in a spawn chunk;
	// cross_tables may live in a different buffer. Neither is owned.
	IC CGameGraph(const CHeader& header, CVertex* nodes, u32* cross_tables);
	IC void save(IWriter& stream);
	IC const CGameLevelCrossTable& cross_table() const;

public:
	IC virtual ~CGameGraph();
	IC const CHeader& header() const;
	IC bool mask(const svector<_LOCATION_ID, GameGraph::LOCATION_TYPE_COUNT>& M,
	             const _LOCATION_ID E[GameGraph::LOCATION_TYPE_COUNT]) const;
	IC bool mask(const _LOCATION_ID M[GameGraph::LOCATION_TYPE_COUNT],
	             const _LOCATION_ID E[GameGraph::LOCATION_TYPE_COUNT]) const;
	IC float distance(const _GRAPH_ID tGraphID0, const _GRAPH_ID tGraphID1) const;
	IC bool accessible(u32 vertex_id) const;
	IC void accessible(u32 vertex_id, bool value) const;
	IC bool valid_vertex_id(u32 vertex_id) const;
	IC void begin(u32 vertex_id, const_iterator& start, const_iterator& end) const;
	IC void begin_spawn(u32 vertex_id, const_spawn_iterator& start, const_spawn_iterator& end) const;
	IC const _GRAPH_ID& value(u32 vertex_id, const_iterator& i) const;
	IC const float& edge_weight(const_iterator i) const;
	IC const CVertex* vertex(u32 vertex_id) const;
	// Nearest vertex of level_id by level_point; false when the level has no vertices (distance is then
	// undefined).
	IC bool nearest_vertex(_LEVEL_ID level_id, const Fvector& level_point, u32& vertex_id, float& distance) const;
	IC void set_invalid_vertex(_GRAPH_ID& vertex_id) const;
	IC _GRAPH_ID vertex_id(const CVertex* vertex) const;
	IC void set_current_level(u32 level_id);
	IC const _GRAPH_ID& current_level_vertex() const;

#ifdef XRGAME_EXPORTS
	// Seamless world experiment (kt). The levels that stand next to the base level (-kt_chunk with
	// -kt_chunk_base) become one place for the simulation: their vertices are told to be on the base
	// level (kt_claim, once the overlays' graph, objects and paths are in), and once the merged AI map is there their
	// points and nodes are moved into the world's coordinates and numbers (kt_place).
	void kt_claim();
	void kt_place(const class CLevelGraph& level_graph);
	void kt_unplace() { m_kt_placed = false; }
	// is the level being played the world's base, with the chunks' vertices moved into it
	bool kt_placed() const { return m_kt_placed; }
	// the chunk (the order of -kt_chunk keys) the vertex came from; -1: not a chunk's
	int kt_chunk(u32 vertex_id) const { return vertex_id < m_kt_chunk.size() ? int(m_kt_chunk[vertex_id]) : -1; }
	// The level the vertex is on by the file, whatever kt_claim told it. The simulation takes the
	// world for one place; names, maps and scripts want to know where in it a thing is.
	GameGraph::_LEVEL_ID kt_level(u32 vertex_id) const
	{
		return vertex_id < m_kt_level.size() ? m_kt_level[vertex_id] : (m_nodes + vertex_id)->level_id();
	}
	// is the level a part of the world put together: the base level or one standing next to it
	bool kt_in_world(u32 level_id) const { return level_id < m_kt_world.size() && m_kt_world[level_id]; }
	// cross table cells for the nodes added to the base level's AI map
	void kt_cross_cells(const class CLevelGraph& level_graph, xr_vector<CGameLevelCrossTable::CCell>& cells) const;
	// the vertices added by -kt_graph_vertex get the nodes along the lines of their edges, each node the
	// nearer end of its edge along the line (after kt_place and the cross table's kt_extend)
	void kt_way_cells(const class CLevelGraph& level_graph, CGameLevelCrossTable& cross);
	// the vertices of the file; those from here on are added by -kt_graph_vertex
	u32 kt_file_vertex_count() const { return m_kt_file_count; }
private:
	u32 m_kt_file_count;
	xr_vector<s8> m_kt_chunk;
	xr_vector<GameGraph::_LEVEL_ID> m_kt_level; // the vertices' levels as the file has them
	xr_vector<u8> m_kt_world; // by level id
	xr_vector<u32> m_kt_node; // the vertices' nodes as the file has them
	bool m_kt_placed;
public:
#endif
private:
	u8* m_kt_nodes; // our own copy of the vertices and edges, when they are changed
public:
DECLARE_SCRIPT_REGISTER_FUNCTION
};

#include "game_graph_inline.h"
