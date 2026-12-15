#include "stdafx.h"

// kt [wine] #925: module A in xrEngine - the fixes of the Win32 side for Wine, Rosetta and
// CrossOver. Each one starts with kt::wine("<name>") (xrCore/kt_env.h), so on Windows none of
// them does anything. The callers in the files of Monolith are one line each.

#include "../xrCore/kt_env.h"
#include "kt_wine_win32.h"

// ---------------------------------------------------------------------------------------------
// Pointing an import of a loaded module elsewhere (flush, dinput)

// Points every import of `function` in a loaded module at `replacement`; how many there were.
static int replace_import(HMODULE module, LPCSTR function, void* replacement)
{
	if (!module)
		return 0;

	BYTE* const base = (BYTE*)module;
	IMAGE_DOS_HEADER const* const dos = (IMAGE_DOS_HEADER const*)base;
	if (dos->e_magic != IMAGE_DOS_SIGNATURE)
		return 0;

	IMAGE_NT_HEADERS const* const nt = (IMAGE_NT_HEADERS const*)(base + dos->e_lfanew);
	if (nt->Signature != IMAGE_NT_SIGNATURE)
		return 0;

	IMAGE_DATA_DIRECTORY const& directory = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
	if (!directory.VirtualAddress)
		return 0;

	int count = 0;
	for (IMAGE_IMPORT_DESCRIPTOR* library = (IMAGE_IMPORT_DESCRIPTOR*)(base + directory.VirtualAddress);
	     library->Name; ++library)
	{
		if (!library->OriginalFirstThunk)
			continue;

		IMAGE_THUNK_DATA* names = (IMAGE_THUNK_DATA*)(base + library->OriginalFirstThunk);
		IMAGE_THUNK_DATA* slots = (IMAGE_THUNK_DATA*)(base + library->FirstThunk);
		for (; names->u1.AddressOfData; ++names, ++slots)
		{
			if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal))
				continue;

			IMAGE_IMPORT_BY_NAME const* const by_name = (IMAGE_IMPORT_BY_NAME const*)(base + names->u1.AddressOfData);
			if (0 != strcmp((LPCSTR)by_name->Name, function))
				continue;

			DWORD protection = 0;
			if (!VirtualProtect(&slots->u1.Function, sizeof(slots->u1.Function), PAGE_READWRITE, &protection))
				continue;

			slots->u1.Function = (ULONG_PTR)replacement;
			VirtualProtect(&slots->u1.Function, sizeof(slots->u1.Function), protection, &protection);
			++count;
		}
	}
	return count;
}

// ---------------------------------------------------------------------------------------------
// flush: FlushProcessWriteBuffers, one caller at a time (was e11950320, fd06fe2fc).
//
// The Concurrency Runtime (concrt140.dll, and msvcp140.dll) calls FlushProcessWriteBuffers from
// its worker threads. Wine on macOS does it by asking the kernel for the registers of every
// other thread (NtFlushProcessWriteBuffers -> thread_get_register_pointer_values ->
// thread_get_state). Under Rosetta two threads doing that to each other at the same moment
// never return, the rest of the workers pile up behind them, and the primary thread waits for
// its tasks for ever: the game stands still, seen at exit and while loading a save. Fresh
// Monolith hung so on 3 loads of 5, with this fix 0 of 6 (#904, #925, 15.12). The imports of
// the two libraries are pointed at a wrapper that lets one thread in at a time.
typedef VOID(WINAPI* flush_buffers_type)(VOID);
static flush_buffers_type s_flush_original = nullptr;
static CRITICAL_SECTION s_flush_guard;
// How many imports were replaced, for the log; -1: the fix is off.
static int s_flush_imports_replaced = -1;

static VOID WINAPI flush_process_write_buffers_serialized(VOID)
{
	EnterCriticalSection(&s_flush_guard);
	s_flush_original();
	LeaveCriticalSection(&s_flush_guard);
}

static void serialize_flush_process_write_buffers()
{
	if (!kt::wine("flush"))
		return;

	HMODULE const kernel32 = GetModuleHandleA("kernel32.dll");
	s_flush_original = kernel32 ? (flush_buffers_type)GetProcAddress(kernel32, "FlushProcessWriteBuffers") : nullptr;
	if (!s_flush_original)
		return;

	InitializeCriticalSection(&s_flush_guard);
	s_flush_imports_replaced = 0;
	static const char* const users[] = {"concrt140.dll", "msvcp140.dll"};
	for (const char* name : users)
		s_flush_imports_replaced += replace_import(GetModuleHandleA(name), "FlushProcessWriteBuffers",
		                                           (void*)&flush_process_write_buffers_serialized);
}

// ---------------------------------------------------------------------------------------------
// dinput: the notice of Wine's DirectInput to its worker is waited for 100 ms at most
// (was f38cd0f46, 7418ef196, e9d0f62ae).
//
// DirectInput of Wine keeps a worker thread with a hidden window. Whenever a window of the
// primary thread is activated or deactivated (its WH_CBT hook), and on every Acquire and
// Unacquire, dinput8.dll does SendMessageW(worker window, WM_USER + 0x10, 1, 0) - "look at the
// list of devices again" - and waits for the answer. With ReShade loaded the wait can last for
// ever: ReShade asks GetAsyncKeyState once a frame while holding the lock of its input state,
// Wine delivers a pending activation inside that call, the hook sends the notice, and the
// worker is at that moment waiting for the same lock of ReShade inside its hooked message
// functions (raw input arrives at the worker window). Seen as a game that stands still at zero
// CPU after being minimized and restored. The notice carries no data and needs no answer, so
// the import of dinput8.dll is pointed at a wrapper that waits for this one notice only a short
// time. Not waiting at all is wrong: at exit Unacquire is followed at once by Release, which
// holds the lock of dinput8 while it tells the worker to stop, and a worker that has only then
// got to the queued notice waits for that lock - the game hung at exit that way.
// For the case when a wait did time out and the notice is still queued, the engine lets the
// worker empty its queue before it releases a device (kt_wine::wait_for_dinput_worker, from
// ~CInput). The message number and its meaning are those of Wine: never on Windows.
typedef LRESULT(WINAPI* send_message_type)(HWND, UINT, WPARAM, LPARAM);
static send_message_type s_dinput_send_message = nullptr;
// How many imports were replaced, for the log; -1: the fix is off.
static int s_dinput_imports_replaced = -1;
// The window of the worker thread, known from the first notice.
static HWND s_dinput_worker_window = nullptr;

static LRESULT WINAPI dinput_send_message(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
	if (message == WM_USER + 0x10 && wparam == 1 && lparam == 0 &&
	    GetWindowThreadProcessId(window, nullptr) != GetCurrentThreadId())
	{
		s_dinput_worker_window = window;
		DWORD_PTR result = 0;
		SendMessageTimeoutW(window, message, wparam, lparam, SMTO_NORMAL, 100, &result);
		return (LRESULT)result;
	}

	return s_dinput_send_message(window, message, wparam, lparam);
}

static void dinput_notify_without_waiting()
{
	if (!kt::wine("dinput"))
		return;

	HMODULE const user32 = GetModuleHandleA("user32.dll");
	s_dinput_send_message = user32 ? (send_message_type)GetProcAddress(user32, "SendMessageW") : nullptr;
	if (!s_dinput_send_message)
		return;

	s_dinput_imports_replaced = replace_import(GetModuleHandleA("dinput8.dll"), "SendMessageW",
	                                           (void*)&dinput_send_message);
}

void kt_wine::wait_for_dinput_worker()
{
	if (!kt::wine("dinput"))
		return;
	if (!s_dinput_worker_window || !IsWindow(s_dinput_worker_window))
		return;

	DWORD_PTR result = 0;
	SendMessageTimeoutW(s_dinput_worker_window, WM_NULL, 0, 0, SMTO_NORMAL, 3000, &result);
}

// ---------------------------------------------------------------------------------------------
// d3dx: the D3D10 and D3DX libraries are loaded at start, not at the first save (was 6c86a6461).
//
// D3DX loads them on its own at the first game save (the preview picture of the save goes
// through D3DX11LoadTextureFromTexture and D3DX11SaveTextureToMemory). An injected hook library
// such as ReShade installs its hooks on these modules at the moment they are loaded; done in the
// middle of the game, with the worker threads running, that hung the process on every save under
// DXVK and DXMT. Here there is one thread. A library that is not there is simply not loaded.
// On Windows the order of loading is left as Monolith has it.
static void preload_d3dx()
{
	if (!kt::wine("d3dx"))
		return;

	static const char* const preload[] = {
		"d3d10.dll", "d3d10core.dll", "d3d10_1.dll", "d3dcompiler_43.dll", "d3dx10_43.dll", "d3dx11_43.dll",
	};
	for (const char* name : preload)
		LoadLibraryA(name);
}

// ---------------------------------------------------------------------------------------------
// exit: the process ends at the end of WinMain without the teardown of the runtime (was 4fb3c7b32).
//
// Everything is saved and the log is closed by then. Under Wine on macOS the PPL worker threads
// deadlocked in FlushProcessWriteBuffers while the scheduler shut down, and the game never
// exited. On Windows the static destructors and atexit of all libraries run as in Monolith.
void kt_wine::end_process()
{
	if (!kt::wine("exit"))
		return;

	TerminateProcess(GetCurrentProcess(), 0);
}

// ---------------------------------------------------------------------------------------------
// close: a close request while a level runs opens the main menu (was 46f5d150f).
//
// CrossOver sends WM_CLOSE when the window is minimized and on some shortcuts of macOS, and the
// game quit without asking, dropping the session. Under Wine a close request with a level
// running opens the main menu instead; with the main menu already open it quits as before.
// On Windows Alt+F4 and the cross quit as in Monolith.
#include "IGame_Level.h"
#include "IGame_Persistent.h"
#include "XR_IOConsole.h"

bool kt_wine::close_opens_menu()
{
	if (!kt::wine("close"))
		return false;

	IMainMenu* main_menu = g_pGamePersistent ? g_pGamePersistent->m_pMainMenu : NULL;
	if (!g_pGameLevel || !main_menu || main_menu->IsActive())
		return false;

	Msg("* kt [wine] close request during the game, opening the main menu instead of quitting");
	Console->Execute("main_menu on");
	return true;
}

// ---------------------------------------------------------------------------------------------

void kt_wine::before_threads()
{
	if (!kt::wine())
		return;
	preload_d3dx();
	serialize_flush_process_write_buffers();
	dinput_notify_without_waiting();
}

void kt_wine::log_win32()
{
	if (!kt::wine())
		return;
	Msg("* kt [wine] flush: FlushProcessWriteBuffers one caller at a time, imports replaced: %d", s_flush_imports_replaced);
	Msg("* kt [wine] dinput: the device refresh notice of Wine's DirectInput is waited for 100 ms at most, imports replaced: %d",
	    s_dinput_imports_replaced);
}
