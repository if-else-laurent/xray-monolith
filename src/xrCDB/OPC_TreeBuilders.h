///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/*
 *	OPCODE - Optimized Collision Detection
 *	Copyright (C) 2001 Pierre Terdiman
 *	Homepage: http://www.codercorner.com/Opcode.htm
 */
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/**
 *	Contains code for tree builders.
 *	\file		OPC_TreeBuilders.h
 *	\author		Pierre Terdiman
 *	\date		March, 20, 2001
 */
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Include Guard
#ifndef __OPC_TREEBUILDERS_H__
#define __OPC_TREEBUILDERS_H__

#include "opc_aabbtree.h"
#include "../xrCore/xrPool.h"

//! Tree splitting rules
enum SplittingRules
{
	// Tree
	SPLIT_COMPLETE = (1 << 0),
	//!< Build a complete tree (2*N-1 nodes)
	// Primitive split
	SPLIT_LARGESTAXIS = (1 << 1),
	//!< Split along the largest axis
	SPLIT_SPLATTERPOINTS = (1 << 2),
	//!< Splatter primitive centers (QuickCD-style)
	SPLIT_BESTAXIS = (1 << 3),
	//!< Try largest axis, then second, then last
	SPLIT_BALANCED = (1 << 4),
	//!< Try to keep a well-balanced tree
	SPLIT_FIFTY = (1 << 5),
	//!< Arbitrary 50-50 split
	// Node split
	SPLIT_GEOMCENTER = (1 << 6),
	//!< Split at geometric center (else split in the middle)
	//
	SPLIT_FORCE_DWORD = 0x7fffffff
};


class OPCODE_API AABBTreeBuilder
{
public:
	//! Constructor
	AABBTreeBuilder() :
		mLimit(0),
		mRules(SPLIT_FORCE_DWORD),
		mNbPrimitives(0),
		mCount(),
		mNbInvalidSplits()
	{
	}

	//! Destructor
	virtual ~AABBTreeBuilder()
	{
	}

	///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
	/**
	 *	Computes the AABB of a set of primitives.
	 *	\param		primitives		[in] list of indices of primitives
	 *	\param		nb_prims		[in] number of indices
	 *	\param		global_box		[out] global AABB enclosing the set of input primitives
	 *	\return		true if success
	 */
	///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
	virtual bool ComputeGlobalBox(const udword* primitives, udword nb_prims, AABB& global_box) const = 0;

	///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
	/**
	 *	Computes the splitting value along a given axis for a given primitive.
	 *	\param		index			[in] index of the primitive to split
	 *	\param		axis			[in] axis index (0,1,2)
	 *	\return		splitting value
	 */
	///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
	virtual float GetSplittingValue(udword index, udword axis) const = 0;

	///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
	/**
	 *	Computes the splitting value along a given axis for a given node.
	 *	\param		primitives		[in] list of indices of primitives
	 *	\param		nb_prims		[in] number of indices
	 *	\param		global_box		[in] global AABB enclosing the set of input primitives
	 *	\param		axis			[in] axis index (0,1,2)
	 *	\return		splitting value
	 */
	///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
	virtual float GetSplittingValueEx(const udword* primitives, udword nb_prims, const AABB& global_box,
	                                  udword axis) const
	{
		// Default split value = middle of the axis (using only the box)
		return global_box.GetCenter(axis);
	}

	udword mLimit; //!< Limit number of primitives / node
	udword mRules; //!< Building/Splitting rules (a combination of flags)
	udword mNbPrimitives; //!< Total number of primitives.
	// Stats
	// kt #816: the hierarchy is built by several threads at once, each in its own lane - a subtree of
	// the top kLaneDepth levels with its own node pool and its own counters. The tree is the same node
	// for node as the serial one: a subtree only reorders its own range of the index list. The counts
	// are summed over the lanes; the lanes' pools live as long as the builder, as the one pool did.
	enum { kLaneDepth = 2, kLanes = 1 << kLaneDepth };
	inline_ void SetCount(udword nb) { for (udword l = 0; l < kLanes; l++) mCount[l] = 0; mCount[0] = nb; }
	inline_ void IncreaseCount(udword nb, udword lane = 0) { mCount[lane] += nb; }
	inline_ udword GetCount() const { udword n = 0; for (udword l = 0; l < kLanes; l++) n += mCount[l]; return n; }
	inline_ void SetNbInvalidSplits(udword nb) { for (udword l = 0; l < kLanes; l++) mNbInvalidSplits[l] = 0; mNbInvalidSplits[0] = nb; }
	inline_ void IncreaseNbInvalidSplits(udword lane = 0) { mNbInvalidSplits[lane]++; }
	inline_ udword GetNbInvalidSplits() const { udword n = 0; for (udword l = 0; l < kLanes; l++) n += mNbInvalidSplits[l]; return n; }

private:
	udword mCount[kLanes]; //!< Stats: number of nodes created
	udword mNbInvalidSplits[kLanes]; //!< Stats: number of invalid splits
public:
	poolSS<AABBTreeNode, 16 * 1024> mPOOL[kLanes];
	inline_ AABBTreeNode* node_alloc(udword lane = 0) { return mPOOL[lane].create(); }
	// single-threaded (AABBTreeNode::destroy): a node of any lane goes back to the first pool's list;
	// all the pools' blocks are freed with the builder
	inline_ void node_destroy(AABBTreeNode* & n) { return mPOOL[0].destroy(n); }
};

class OPCODE_API AABBTreeOfAABBsBuilder : public AABBTreeBuilder
{
public:
	//! Constructor
	AABBTreeOfAABBsBuilder() : mAABBList(null)
	{
	}

	//! Destructor
	virtual ~AABBTreeOfAABBsBuilder()
	{
	}

	override(AABBTreeBuilder) bool ComputeGlobalBox(const udword* primitives, udword nb_prims, AABB& global_box) const;
	virtual float GetSplittingValue(udword index, udword axis) const;

	const AABB* mAABBList; //!< Shortcut to an app-controlled list of AABBs.
};

#pragma warning(disable:4512)
class OPCODE_API AABBTreeOfTrianglesBuilder : public AABBTreeBuilder
{
public:
	//! Constructor
	AABBTreeOfTrianglesBuilder() : mTriList(null), mVerts(null), mNbTriangles(0)
	{
	}

	//! Destructor
	virtual ~AABBTreeOfTrianglesBuilder()
	{
	}

	override(AABBTreeBuilder) bool ComputeGlobalBox(const udword* primitives, udword nb_prims, AABB& global_box) const;
	override(AABBTreeBuilder) float GetSplittingValue(udword index, udword axis) const;
	override(AABBTreeBuilder) float GetSplittingValue(const udword* primitives, udword nb_prims, const AABB& global_box,
	                                                  udword axis) const;

	const IndexedTriangle* mTriList; //!< Shortcut to an app-controlled list of triangles.
	const Point* mVerts; //!< Shortcut to an app-controlled list of vertices.
	const udword mNbTriangles; //!< Total number of triangles.
};
#pragma warning(default:4512)

#endif // __OPC_TREEBUILDERS_H__
