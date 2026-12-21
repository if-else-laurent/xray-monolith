// kt (#784, Anomaly/GAMMA/Monolith): one Lua object per C++ instance, and a census of what luabind makes.
//
// Every push of a C++ pointer or reference makes a new userdata (pointer_converter, ref_converter): the engine
// object is one, its Lua wrappers are as many as the pushes, each one garbage for the next GC cycle and walked by
// its atomic phase. For a class that asks for it the first wrapper is kept in a registry table keyed by the
// object's address and handed out again; the engine drops the entry when the object dies, before its memory is
// freed (a new object at the same address must not get the dead one's wrapper, nor what scripts keyed by it).
//
// The table holds its wrappers strongly: a weak table is cleared in the atomic phase, the very phase this is to
// shorten. The entry lives exactly as long as the C++ object; the table dies with its lua_State.
//
// Seen from scripts: two pushes of one object are the same userdata - rawequal, ==, the same table key. Before,
// == of two wrappers of one object ran luabind's __eq dispatcher, which has no __eq for these classes: an error.
//
// The census (console lua_wrap_stats 1): how many userdata luabind made per class and kind, and how many pushes
// the cache answered; a report a minute in the log.
#pragma once

#include <luabind/config.hpp>
#include <luabind/lua_include.hpp>
#include <luabind/detail/class_registry.hpp>
#include <luabind/detail/class_rep.hpp>

namespace luabind { namespace detail
{
	// console lua_wrap_cache: 1 - the cache answers (default), 0 - every push makes a new userdata as before
	LUABIND_API extern int g_kt_instance_cache;
	// console lua_wrap_stats: 1 - count what is made, by class
	LUABIND_API extern int g_kt_push_stats;

	enum kt_push_kind
	{
		kt_push_ref = 0,   // a wrapper of an existing C++ object (pointer or reference): new userdata
		kt_push_owned = 1, // a userdata that owns its object: by value, a copy, a constructor (vector(), a Lua class)
		kt_push_hit = 2,   // a pointer push answered from the cache: no userdata made
		kt_push_kinds = 3
	};

	LUABIND_API void kt_count_push(const class_rep* crep, kt_push_kind kind);
	inline void kt_note_push(const class_rep* crep, kt_push_kind kind)
	{
		if (g_kt_push_stats) kt_count_push(crep, kind);
	}

	// Pushes the cached wrapper of ptr and returns true; false (stack unchanged) when the class does not cache,
	// the cache is off or there is none for ptr yet.
	LUABIND_API bool push_cached_instance(lua_State* L, const class_rep* crep, void* ptr);
	// The wrapper just made for ptr is on the top of the stack: keep it (stack unchanged).
	LUABIND_API void store_cached_instance(lua_State* L, const class_rep* crep, void* ptr);
	// The C++ object at ptr dies: forget its wrapper. Safe to call for any pointer, cached or not, cache on or off.
	LUABIND_API void drop_cached_instance(lua_State* L, void* ptr);
	// Marks the class as cached and makes the table in this lua_State. Also resets the census (a new state).
	LUABIND_API void enable_instance_cache(lua_State* L, class_rep* crep);

	template <class T>
	bool enable_instance_cache(lua_State* L)
	{
		class_rep* crep = class_registry::get_registry(L)->find_class(LUABIND_TYPEID(T));
		if (!crep) return false;
		enable_instance_cache(L, crep);
		return true;
	}

	// The census since the last report, to out() line by line (the top classes by userdata made), then reset.
	LUABIND_API void kt_push_report(void (*out)(const char*), double seconds, int top);

	// kt [perf] #1179 (Anomaly/GAMMA/Monolith): the call census - how often scripts call into C++ through luabind,
	// by exported method ("class:method", class_rep::function_dispatcher) and free function ("name()",
	// free_functions::function_dispatcher). Constructors and properties are not counted. Console lua_call_stats:
	// 0 - off (default; a call pays one test of this int), 1 - every call is counted by its rep (a hash lookup).
	// Lua runs on one thread at a time, like the push census above; the total alone is atomic, for the journal.
	LUABIND_API extern int g_kt_call_stats;
	// key - the method_rep or function_rep (never dereferenced after this call); cls - the class name or nullptr for
	// a free function
	LUABIND_API void kt_count_call(const void* key, const char* cls, const char* name);
	struct method_rep;
	namespace free_functions { struct function_rep; }
	// the names are read only once the census is on: off, a call pays the test of the int alone
	LUABIND_API void kt_count_method_call(const method_rep* rep);
	LUABIND_API void kt_count_free_call(const free_functions::function_rep* rep);
	inline void kt_note_call(const method_rep* rep)
	{
		if (g_kt_call_stats) kt_count_method_call(rep);
	}
	inline void kt_note_call(const free_functions::function_rep* rep)
	{
		if (g_kt_call_stats) kt_count_free_call(rep);
	}
	// calls counted since the last take (the frame journal's lb_calls, once a frame); 0 while the census is off
	LUABIND_API unsigned long call_census_take();
	// The call census since the last report, to out() line by line (the top names by calls), then reset; out
	// nullptr or seconds 0 - only reset.
	LUABIND_API void call_census_report(void (*out)(const char*), double seconds, int top);
}}
