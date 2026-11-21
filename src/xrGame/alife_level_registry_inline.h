////////////////////////////////////////////////////////////////////////////
//	Module 		: alife_level_registry_inline.h
//	Created 	: 15.01.2003
//  Modified 	: 12.05.2004
//	Author		: Dmitriy Iassenev
//	Description : ALife level registry inline functions
////////////////////////////////////////////////////////////////////////////

#pragma once

#include "ai_space.h"

// kt (Anomaly/Monolith, #543), alife_simulator_base.cpp
extern void kt_alife_double_id(LPCSTR registry, CSE_ALifeDynamicObject* coming, CSE_ALifeDynamicObject* held);

IC CALifeLevelRegistry::CALifeLevelRegistry(const GameGraph::_LEVEL_ID& level_id)
{
	m_level_id = level_id;
}

IC GameGraph::_LEVEL_ID CALifeLevelRegistry::level_id() const
{
	return (m_level_id);
}

IC void CALifeLevelRegistry::add(CSE_ALifeDynamicObject* object)
{
	if (ai().game_graph().vertex(object->m_tGraphID)->level_id() != level_id())
		return;

#ifdef DEBUG
	if (psAI_Flags.test(aiALife)) {
		Msg				("[LSS] adding object [%s][%d] to current level",object->name_replace(),object->ID);
	}
#endif
	// kt (Anomaly/Monolith, #543): add() below does nothing when the id is held; held by another object, that is
	// two objects under one id - told to the log
	_REGISTRY::const_iterator kt_record = objects().find(object->ID);
	if (kt_record != objects().end() && (*kt_record).second != object)
		kt_alife_double_id("the level's list", object, (*kt_record).second);
	else
		object->kt_held = u8(object->kt_held | CSE_ALifeDynamicObject::kt_held_level);

	inherited::add(object->ID, object);
}

// kt (#543): the object is being deleted with the bit of this list set - its record, if it is still here, goes:
// found by the id, and, as ids may have doubled or changed, by the pointer under another id. remove() clears the
// bit, so the whole list is walked for an object that is in trouble only, not for each one deleted.
IC bool CALifeLevelRegistry::kt_forget(CSE_ALifeDynamicObject* object)
{
	if (!(object->kt_held & CSE_ALifeDynamicObject::kt_held_level))
		return (false);

	_REGISTRY::const_iterator I = objects().find(object->ID);
	if (I == objects().end() || (*I).second != object)
	{
		for (I = objects().begin(); I != objects().end(); ++I)
			if ((*I).second == object)
				break;

		if (I == objects().end())
			return (false);
	}

	const ALife::_OBJECT_ID id = (*I).first;
	inherited::remove(id, true);
	return (true);
}

IC void CALifeLevelRegistry::remove(CSE_ALifeDynamicObject* object, bool no_assert)
{
#ifdef DEBUG
	if (psAI_Flags.test(aiALife)) {
		Msg				("[LSS] removing object [%s][%d] from current level",object->name_replace(),object->ID);
	}
#endif
	// kt (#543): the record goes by the id, as it did; the bit goes when the record was this object's
	_REGISTRY::const_iterator kt_record = objects().find(object->ID);
	if (kt_record != objects().end() && (*kt_record).second == object)
		object->kt_held = u8(object->kt_held & ~CSE_ALifeDynamicObject::kt_held_level);

	inherited::remove(object->ID, no_assert);
}

template <typename _update_predicate>
IC void CALifeLevelRegistry::update(const _update_predicate& predicate, bool const iterate_as_first_time_next_time)
{
	//	u32					object_count = 
	inherited::update(predicate, iterate_as_first_time_next_time);
#ifdef FULL_LEVEL_UPDATE
	m_first_update		= true;
#endif
#ifdef DEBUG
	if (psAI_Flags.test(aiALife)) {
//		Msg				("[LSS][OOS][%d : %d]",object_count, objects().size());
	}
#endif
}

IC CSE_ALifeDynamicObject* CALifeLevelRegistry::object(const ALife::_OBJECT_ID& id, bool no_assert) const
{
	_REGISTRY::const_iterator I = objects().find(id);
	if (I == objects().end())
	{
		THROW2(no_assert, "The spesified object hasn't been found in the current level!");
		return (0);
	}
	return ((*I).second);
}
