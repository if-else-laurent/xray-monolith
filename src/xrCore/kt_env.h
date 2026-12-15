#pragma once

// kt [kt] #925: what the engine runs on and which of our modules are on.
//
// Module A (files kt_wine_*, commits [wine]) holds the fixes for Wine, Rosetta, DXMT and
// CrossOver. Each of them starts with kt::wine("<name>"), so on Windows none of them does
// anything: the build given to friends on Windows is fresh Monolith there.
//
// Under Wine the module is on by itself. Keys of the command line:
//   -kt_nowine                  module A is off as a whole, also under Wine (to compare with
//                               fresh Monolith on a Mac and to look for a fix of A that gets in
//                               the way);
//   -kt_wine_no:<name>[,<name>] one fix of A is off, by its name in the log line of kt::log_env().
// There is no key to switch module A on under Windows: the import patches of dinput8 rely on
// message numbers of Wine and are wrong on Windows.
//
// Everything here reads the keys itself - GetCommandLineA() and commandline.txt, as Core.Params
// has them - and may be called before Core is initialized (WinMain patches imports before the
// first worker thread exists).

namespace kt
{
// The names of the fixes of module A, as the log line and -kt_wine_no: give them.
// layout (a draw without a fitting vertex layout is skipped) is not here: it is not gated,
// Direct3D on Windows drops such a draw as well.
inline constexpr const char* wine_fixes[] = {"flush", "dinput", "d3dx", "exit", "close", "crash", "sandbox", "tess"};

// The process runs under Wine: ntdll exports wine_get_version. Keys are not looked at.
XRCORE_API bool under_wine();
// Module A is on: under Wine and no -kt_nowine.
XRCORE_API bool wine();
// One fix of module A is on: wine() and its name is not in -kt_wine_no:.
XRCORE_API bool wine(const char* fix);
// The command line has this key as a whole word, case ignored ("-lua_sandbox" is not found in
// "-lua_sandbox_off").
XRCORE_API bool param(const char* key);
// One line in the log: Wine's version and host, and which fixes of module A are on.
// Call once the log is open.
XRCORE_API void log_env();
} // namespace kt
