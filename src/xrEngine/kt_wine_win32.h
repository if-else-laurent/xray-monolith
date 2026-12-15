#pragma once

// kt [wine] #925: module A in xrEngine, see kt_wine_win32.cpp. Each function does nothing unless
// kt::wine("<its fix>") (xrCore/kt_env.h): on Windows they all return at once.
namespace kt_wine
{
// From WinMain before anything starts a worker thread: patches imports (flush, dinput) and
// loads the D3D10 and D3DX libraries (d3dx).
void before_threads();
// Once the log is open: what before_threads did.
void log_win32();
// Before a DirectInput device is released (~CInput): lets the worker of Wine's DirectInput
// empty its queue (dinput).
void wait_for_dinput_worker();
// At the end of WinMain: ends the process without the teardown of the runtime (exit).
void end_process();
// On WM_CLOSE: true when the request opened the main menu instead of quitting (close).
bool close_opens_menu();
} // namespace kt_wine
