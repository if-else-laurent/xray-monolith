#pragma once

// kt [wine] #925: module A in xrCore - the watchdog of a crash report (crash), see kt_wine_crash.cpp.
namespace kt_wine
{
// Before the part of a crash report that may hang under Wine (the stack walk, the minidump).
// Returns the watchdog to pass to crash_report_end, or nullptr: not under Wine, nothing started.
void* crash_report_begin();
// After that part; null is fine.
void crash_report_end(void* watchdog);
} // namespace kt_wine
