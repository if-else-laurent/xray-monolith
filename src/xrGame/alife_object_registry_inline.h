////////////////////////////////////////////////////////////////////////////
//	Module 		: alife_object_registry_inline.h
//	Created 	: 15.01.2003
//  Modified 	: 12.05.2004
//	Author		: Dmitriy Iassenev
//	Description : ALife object registry inline functions
////////////////////////////////////////////////////////////////////////////

#pragma once

// kt (Anomaly/Monolith, #543), alife_simulator_base.cpp
extern void kt_alife_double_id(LPCSTR registry, CSE_ALifeDynamicObject* coming, CSE_ALifeDynamicObject* held);

IC void CALifeObjectRegistry::add(CSE_ALifeDynamicObject* object)
{
	if (objects().find(object->ID) != objects().end())
	{
		THROW2((*(objects().find(object->ID))).second == object,
		       "The specified object is already presented in the Object Registry!");
		THROW2((*(objects().find(object->ID))).second != object,
		       "Object with the specified ID is already presented in the Object Registry!");
		// kt (Anomaly/Monolith, #543): the release build has no THROW2, and insert() below leaves the one that
		// holds the id: the object coming is then in no registry while it thinks it is. Told to the log.
		if ((*(objects().find(object->ID))).second != object)
			kt_alife_double_id("the registry of objects", object, (*(objects().find(object->ID))).second);
	}

	if ((*m_objects.insert(std::make_pair(object->ID, object)).first).second == object)
		object->kt_held = u8(object->kt_held | CSE_ALifeDynamicObject::kt_held_objects);
}

// kt (Anomaly/Monolith, #543): the object is being deleted - its record, if it is still here, goes
IC bool CALifeObjectRegistry::kt_forget(CSE_ALifeDynamicObject* object)
{
	OBJECT_REGISTRY::iterator I = m_objects.find(object->ID);
	if (I == m_objects.end() || (*I).second != object)
		return (false);

	m_objects.erase(I);
	return (true);
}

IC void CALifeObjectRegistry::remove(const ALife::_OBJECT_ID& id, bool no_assert)
{
	OBJECT_REGISTRY::iterator I = m_objects.find(id);
	if (I == m_objects.end())
	{
		THROW2(no_assert, "The specified object hasn't been found in the Object Registry!");
		return;
	}

	m_objects.erase(I);
}

IC CSE_ALifeDynamicObject* CALifeObjectRegistry::object(const ALife::_OBJECT_ID& id, bool no_assert) const
{
	START_PROFILE("ALife/objects::object", PROF_CAT(AI))
		OBJECT_REGISTRY::const_iterator I = objects().find(id);

		if (objects().end() == I)
		{
#ifdef DEBUG
		if (!no_assert)
			Msg					("There is no object with id %d!",id);
#endif
			THROW2(no_assert, "Specified object hasn't been found in the object registry!");
			return (0);
		}

		return ((*I).second);
	STOP_PROFILE
}

IC const CALifeObjectRegistry::OBJECT_REGISTRY& CALifeObjectRegistry::objects() const
{
	return (m_objects);
}

IC CALifeObjectRegistry::OBJECT_REGISTRY& CALifeObjectRegistry::objects()
{
	return (m_objects);
}
