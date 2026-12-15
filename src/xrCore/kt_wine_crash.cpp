#include "stdafx.h"
#pragma hdrstop

// kt [wine] #925: crash - a crash report that hangs ends the process (was the watchdog of 373cb44bc).
//
// Writing a crash report goes through dbghelp (the stack walk and the minidump), and under Wine
// that can block for ever: on 2026-10-08 the game sat as a dead window with no error, its log
// ending with "stack trace:" and the two StackWalker init lines. A watchdog thread ends the
// process if the report is not finished in 60 seconds. On Windows no thread is started.
// (The other half of 373cb44bc - the address of the exception logged first, without dbghelp -
// is a fix for Windows too and goes with module B.)

#include "kt_env.h"
#include "kt_wine_crash.h"

extern bool shared_str_initialized;

namespace
{
const DWORD crash_report_timeout_ms = 60000;
volatile LONG crash_report_generation = 0;

DWORD WINAPI crash_report_watchdog(LPVOID parameter)
{
	const LONG generation = (LONG)(LONG_PTR)parameter;
	for (DWORD waited = 0; waited < crash_report_timeout_ms; waited += 100)
	{
		Sleep(100);
		// The report this thread was started for is done
		if (InterlockedCompareExchange(&crash_report_generation, 0, 0) != generation)
			return 0;
	}

	if (shared_str_initialized)
		Msg("! kt [wine] crash report did not finish in %u seconds, terminating the process",
		    (unsigned int)(crash_report_timeout_ms / 1000));
	xrLogger::FlushLog();
	TerminateProcess(GetCurrentProcess(), 1);
	return 0;
}
} // namespace

void* kt_wine::crash_report_begin()
{
	if (!kt::wine("crash"))
		return nullptr;

	const LONG generation = InterlockedIncrement(&crash_report_generation);
	return CreateThread(NULL, 0, crash_report_watchdog, (LPVOID)(LONG_PTR)generation, 0, NULL);
}

void kt_wine::crash_report_end(void* watchdog)
{
	if (!kt::wine("crash"))
		return;
	if (!watchdog)
		return;

	InterlockedIncrement(&crash_report_generation);
	CloseHandle((HANDLE)watchdog);
}
