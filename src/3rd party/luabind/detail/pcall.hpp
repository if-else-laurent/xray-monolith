// Copyright (c) 2003 Daniel Wallin and Arvid Norberg

// Permission is hereby granted, free of charge, to any person obtaining a
// copy of this software and associated documentation files (the "Software"),
// to deal in the Software without restriction, including without limitation
// the rights to use, copy, modify, merge, publish, distribute, sublicense,
// and/or sell copies of the Software, and to permit persons to whom the
// Software is furnished to do so, subject to the following conditions:

// The above copyright notice and this permission notice shall be included
// in all copies or substantial portions of the Software.

// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF
// ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED
// TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A
// PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT
// SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR
// ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN
// ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE
// OR OTHER DEALINGS IN THE SOFTWARE.

#pragma once

#include <luabind/config.hpp>

struct lua_State;

namespace luabind { namespace detail
{
	LUABIND_API int pcall(lua_State *L, int nargs, int nresults);
	LUABIND_API int resume_impl(lua_State *L, int nargs, int nresults);

	// kt (#942): the engine's count of its calls into Lua - set by the game (CScriptEngine), called around every pcall
	// with the function still on the stack under its nargs arguments
	struct kt_pcall_probe
	{
		unsigned long long start;
		const void* key;
		int line;
		void* slot;
		bool entered;
	};
	typedef void (*kt_pcall_enter_fn)(lua_State* L, int nargs, kt_pcall_probe& p);
	typedef void (*kt_pcall_leave_fn)(lua_State* L, kt_pcall_probe& p);
	extern kt_pcall_enter_fn kt_pcall_enter;
	extern kt_pcall_leave_fn kt_pcall_leave;
}}
