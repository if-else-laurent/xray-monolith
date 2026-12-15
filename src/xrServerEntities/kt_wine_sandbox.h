#pragma once

// kt [wine] #925: script sandbox - what the scripts of the game and of its mods may open.
// The rules and the reasons are in kt_wine_sandbox.cpp. On by itself under Wine only; on
// Windows only with -lua_sandbox or -lua_sandbox_audit, and then each call below allows all.

struct lua_State;

// what is LUAL_GUARD_READ (0) or LUAL_GUARD_WRITE (1). Returns false to refuse.
bool script_path_allowed(const char* path, int what);
// The same for a path given the way CLocatorAPI takes one: a root alias and a name.
bool script_path_allowed(const char* initial, const char* name, int what);
// Tells LuaJIT and lfs to ask the above. Safe to call more than once.
void script_sandbox_install();
// Takes from a Lua machine what runs native code; nothing when the sandbox is off.
void script_sandbox_restrict(lua_State* L);
