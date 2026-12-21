////////////////////////////////////////////////////////////////////////////
//	Module 		: object_item_script.cpp
//	Created 	: 27.05.2004
//  Modified 	: 30.06.2004
//	Author		: Dmitriy Iassenev
//	Description : Object item script class
////////////////////////////////////////////////////////////////////////////

#include "pch_script.h"
#include "object_item_script.h"
#include "object_factory.h"
#include "ai_space.h"
#include "script_engine.h"

#ifndef NO_XR_GAME
#	include "attachable_item.h"

// kt (#1157, Anomaly/GAMMA/Monolith): xrGame and luabind are built without /EH, so the catch (...) that stood here
// swallowed structured exceptions too - an access violation inside the Lua constructor (LuaJIT's pcall takes its own
// errors and C++ exceptions first, never an access violation) - and the caller went on with a null object (the main
// menu: a write to 0x8 in xrFactory_Create, 20.12 23:04: the place of the real fault lost). The creator now runs
// under __try: the filter logs the code, the address and the Lua stack at that moment; a C++ exception still gives
// a null object, any other exception goes on to the crash handler, whose dump names the real place - going on after
// an access violation without unwinding (no /EH) would leave locks and half-made objects behind.
static DWORD factory_code = 0;
static void* factory_address = nullptr;

static int factory_filter(EXCEPTION_POINTERS* info)
{
	factory_code = info->ExceptionRecord->ExceptionCode;
	factory_address = info->ExceptionRecord->ExceptionAddress;
	__try
	{
		Msg("! [kt] script class factory: exception 0x%08x at 0x%p (exe base 0x%p), the Lua stack:", factory_code,
		    factory_address, (void*)GetModuleHandle(NULL));
		ai().script_engine().print_stack();
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
	}
	return factory_code == 0xE06D7363 ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH;
}

static __declspec(noinline) ObjectFactory::CLIENT_SCRIPT_BASE_CLASS* factory_create(const ::luabind::object& creator)
{
	return ::luabind::object_cast<ObjectFactory::CLIENT_SCRIPT_BASE_CLASS*>(
		creator(), ::luabind::adopt<::luabind::result>());
}

static ObjectFactory::CLIENT_SCRIPT_BASE_CLASS* factory_create_guarded(const ::luabind::object& creator, bool& failed)
{
	__try
	{
		return factory_create(creator);
	}
	__except (factory_filter(GetExceptionInformation()))
	{
		failed = true;
		return nullptr;
	}
}

ObjectFactory::CLIENT_BASE_CLASS* CObjectItemScript::client_object() const
{
	bool failed = false;
	ObjectFactory::CLIENT_SCRIPT_BASE_CLASS* object = factory_create_guarded(m_client_creator, failed);
	if (failed || !object)
	{
		string16 clsid_text;
		CLSID2TEXT(clsid(), clsid_text);
		if (failed)
			Msg("! [kt] script class [%s] (%s): its constructor threw a C++ exception (0x%08x), no object made",
			    *script_clsid(), clsid_text, factory_code);
		else
			Msg("! [kt] script class [%s] (%s): its constructor gave no object", *script_clsid(), clsid_text);
		return (0);
	}
	return (object->_construct());
}

#endif

ObjectFactory::SERVER_BASE_CLASS* CObjectItemScript::server_object(LPCSTR section) const
{
	typedef ObjectFactory::SERVER_SCRIPT_BASE_CLASS SERVER_SCRIPT_BASE_CLASS;
	typedef ObjectFactory::SERVER_BASE_CLASS SERVER_BASE_CLASS;
	SERVER_SCRIPT_BASE_CLASS* object;

	try
	{
		::luabind::object* instance = 0;
		try
		{
			instance = xr_new<::luabind::object>((::luabind::object)(m_server_creator(section)));
		}
		catch (const std::exception& e)
		{
			Msg("Exception [%s] raised while creating server object from section [%s]", e.what(), section);
			return (0);
		}
		catch (...)
		{
			Msg("Exception raised while creating server object from section [%s]", section);
			return (0);
		}
		object = ::luabind::object_cast<ObjectFactory::SERVER_SCRIPT_BASE_CLASS*>(
			*instance, ::luabind::adopt<::luabind::result>());
		xr_delete(instance);
	}
	catch (const std::exception& e)
	{
		Msg("Exception [%s] raised while casting and adopting script server object from section [%s]", e.what(),
		    section);
		return (0);
	}
	catch (...)
	{
		Msg("Exception raised while creating script server object from section [%s]", section);
		return (0);
	}

	R_ASSERT(object);
	SERVER_BASE_CLASS* o = object->init();
	R_ASSERT(o);
	return (o);
}

CObjectItemScript::CObjectItemScript(
#ifndef NO_XR_GAME
	::luabind::object client_creator,
#endif
	::luabind::object server_creator,
	const CLASS_ID& clsid,
	LPCSTR script_clsid
) :
	inherited(clsid, script_clsid)
{
#ifndef NO_XR_GAME
	m_client_creator = client_creator;
#endif
	m_server_creator = server_creator;
}

#ifndef NO_XR_GAME

CObjectItemScript::CObjectItemScript(
	::luabind::object unknown_creator,
	const CLASS_ID& clsid,
	LPCSTR script_clsid
) :
	inherited(clsid, script_clsid)
{
	m_client_creator = m_server_creator = unknown_creator;
}

#endif
