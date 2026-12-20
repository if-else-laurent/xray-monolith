#include "stdafx.h"
#include <typeinfo> // kt (#770, #942): the [kt logic] count names the pureFrame consumers
#include "../xrCDB/frustum.h"
#include "xr_ioconsole.h"
#include "xr_input.h"
#include "../xrCore/profiler.h"
#include "../xrCore/kt_env.h" // kt [perf] #925: -kt_debug

#pragma warning(disable:4995)
// mmsystem.h
#define MMNOSOUND
#define MMNOMIDI
#define MMNOAUX
#define MMNOMIXER
#define MMNOJOY
#include <mmsystem.h>
// d3dx9.h
#include <d3dx9.h>
#pragma warning(default:4995)

#include "x_ray.h"
#include "discord\discord.h"
#include "render.h"
#include "renderdoc_integration.h"
#include <chrono>

// must be defined before include of FS_impl.h
#define INCLUDE_FROM_ENGINE
#include "../xrCore/FS_impl.h"

#ifdef INGAME_EDITOR
# include "../include/editor/ide.hpp"
# include "engine_impl.hpp"
#endif // #ifdef INGAME_EDITOR

#include "xrSash.h"
#include "igame_persistent.h"
#include "shader_bus.h"

#include "CustomHUD.h"
#include "EngineThreading.h"
#include "IGame_Level.h"

#include "Rain.h"

#pragma comment( lib, "d3dx9.lib" )

ENGINE_API CRenderDevice Device;
ENGINE_API CLoadScreenRenderer load_screen_renderer;
ENGINE_API CRenderDevice* DevicePtr = nullptr;

ENGINE_API xr_atomic_bool g_bRendering = false;
#if XRCORE_PROFILER == PROFILER_OPTICK
// Frames left in a profiler capture started by prof_capture
ENGINE_API int g_prof_capture_frames = 0;
#endif
extern ENGINE_API float psHUD_FOV;
extern float psCAM_ATTACHED_FOV;
extern ENGINE_API float psCamAttachedFOV;

BOOL g_bLoaded = FALSE;
ref_light precache_light = 0;

BOOL mt_calc_bones = TRUE;
BOOL psLua_ParallelGC = TRUE;
BOOL psLua_ParallelGC_debug = FALSE;

extern discord::Core* discord_core;
extern bool use_discord;

extern Fvector4 ps_ssfx_grass_interactive;

#ifdef ECO_RENDER
std::chrono::high_resolution_clock::time_point tlastf = std::chrono::high_resolution_clock::now(), tcurrentf = std::
	                                               chrono::high_resolution_clock::now();
std::chrono::duration<float> time_span;
ENGINE_API float refresh_rate = 0;
#endif // ECO_RENDER


BOOL CRenderDevice::Begin()
{
	PROF_EVENT("Render: Begin", PROF_CAT(Rendering));

#ifndef DEDICATED_SERVER
	switch (m_pRender->GetDeviceState())
	{
	case IRenderDeviceRender::dsOK:
		break;

	case IRenderDeviceRender::dsLost:
		// If the device was lost, do not render until we get it back
		Sleep(33);
		return FALSE;
		break;

	case IRenderDeviceRender::dsNeedReset:
		// Check if the device is ready to be reset
		Reset();
		break;

	default:
		R_ASSERT(0);
	}

	m_pRender->Begin();

	FPU::m24r();
	g_bRendering = true;
#endif
	return TRUE;
}

void CRenderDevice::Clear()
{
	m_pRender->Clear();
}


void CRenderDevice::End(void)
{
	PROF_EVENT("Render: End", PROF_CAT(Rendering));

#ifndef DEDICATED_SERVER


#ifdef INGAME_EDITOR
    bool load_finished = false;
#endif // #ifdef INGAME_EDITOR
	if (dwPrecacheFrame)
	{
		::Sound->set_master_volume(0.f);
		dwPrecacheFrame--;

		if (!dwPrecacheFrame)
		{
#ifdef INGAME_EDITOR
            load_finished = true;
#endif // #ifdef INGAME_EDITOR

			m_pRender->updateGamma();

			if (precache_light)
			{
				precache_light->set_active(false);
				precache_light.destroy();
			}
			::Sound->set_master_volume(1.f);

			m_pRender->ResourcesDestroyNecessaryTextures();

			Msg("* [x-ray]: Handled Necessary Textures Destruction");
			Memory.mem_compact();
			//Msg("* MEMORY USAGE: %lld K", Memory.mem_usage() / 1024);
			//Msg("* End of synchronization A[%d] R[%d]", b_is_Active, b_is_Ready);

#ifdef FIND_CHUNK_BENCHMARK_ENABLE
            g_find_chunk_counter.flush();
#endif // FIND_CHUNK_BENCHMARK_ENABLE
		}
	}

	g_bRendering = false;
	// end scene
	// Present goes here, so call OA Frame end.
	if (g_SASH.IsBenchmarkRunning())
		g_SASH.DisplayFrame(Device.fTimeGlobal);
	{
		// kt (#685): Present is inside; under DXMT it may wait for a drawable, and the time between two of them is
		// closer to what the screen shows than the frame's start-to-start time
		const double at = kt_journal_now();
		m_pRender->End();
		g_kt_frame.present_at_ms = kt_journal_now();
		g_kt_frame.present_ms += float(g_kt_frame.present_at_ms - at);
	}

# ifdef INGAME_EDITOR
    if (load_finished && m_editor)
        m_editor->on_load_finished();
# endif // #ifdef INGAME_EDITOR
#endif
}

void CRenderDevice::PreCache(u32 amount, bool b_draw_loadscreen, bool b_wait_user_input)
{
#ifdef DEDICATED_SERVER
    amount = 0;
#else
	if (m_pRender->GetForceGPU_REF())
		amount = 0;
#endif

	dwPrecacheFrame = dwPrecacheTotal = amount;
	if (amount && !precache_light && g_pGameLevel && g_loading_events.empty())
	{
		precache_light = ::Render->light_create();
		precache_light->set_shadow(false);
		precache_light->set_position(vCameraPosition);
		precache_light->set_color(255, 255, 255);
		precache_light->set_range(5.0f);
		precache_light->set_active(true);
	}

	if (amount && b_draw_loadscreen && !load_screen_renderer.b_registered)
	{
		load_screen_renderer.start(b_wait_user_input);
	}
}

int g_svDedicateServerUpdateReate = 100;

ENGINE_API xr_list<LOADING_EVENT> g_loading_events;
// kt (#788): this frame ran a loading event (a level's start or change, a save's load) or was a precache frame - the
// frame journal writes it as load: the queue is empty again by the time the journal tells the frame, so a 14-22 s
// change of level went as play into the game's lows
static bool kt_frame_loaded = false;

extern bool IsMainMenuActive(); //ECO_RENDER add

static HMONITOR g_StartupMonitor = NULL;

#include "MonitorList.h"

static void InitMonitor()
{
	if (g_StartupMonitor)
		return;

	HMONITOR chosen = ResolveSelectedMonitor();
	if (chosen)
	{
		MONITORINFO mi;
		mi.cbSize = sizeof(mi);
		if (GetMonitorInfoA(chosen, &mi))
		{
			g_StartupMonitor = chosen;
			return;
		}
		Msg("! vid_monitor: resolved handle is invalid, using Auto");
	}

	POINT cursorPos;
	GetCursorPos(&cursorPos);
	g_StartupMonitor = MonitorFromPoint(cursorPos, MONITOR_DEFAULTTOPRIMARY);
}

ENGINE_API void ResetStartupMonitor()
{
	g_StartupMonitor = NULL;
}

ENGINE_API void SetStartupMonitor(HMONITOR h)
{
	g_StartupMonitor = h;
}

ENGINE_API HMONITOR GetStartupMonitor()
{
	InitMonitor();
	return g_StartupMonitor;
}

void GetMonitorResolution(u32& horizontal, u32& vertical)
{
	InitMonitor();

	MONITORINFO mi;
	mi.cbSize = sizeof(mi);
	if (GetMonitorInfoA(g_StartupMonitor, &mi))
	{
		horizontal = mi.rcMonitor.right - mi.rcMonitor.left;
		vertical = mi.rcMonitor.bottom - mi.rcMonitor.top;
	}
	else
	{
		RECT desktop;
		const HWND hDesktop = GetDesktopWindow();
		GetWindowRect(hDesktop, &desktop);
		horizontal = desktop.right - desktop.left;
		vertical = desktop.bottom - desktop.top;
	}
}

void GetMonitorPosition(int& x, int& y)
{
	InitMonitor();

	MONITORINFO mi;
	mi.cbSize = sizeof(mi);
	if (GetMonitorInfoA(g_StartupMonitor, &mi))
	{
		x = mi.rcMonitor.left;
		y = mi.rcMonitor.top;
	}
	else
	{
		x = 0;
		y = 0;
	}
}

float GetMonitorRefresh()
{
	DEVMODE lpDevMode;
	memset(&lpDevMode, 0, sizeof(DEVMODE));
	lpDevMode.dmSize = sizeof(DEVMODE);
	lpDevMode.dmDriverExtra = 0;

	if (EnumDisplaySettings(NULL, ENUM_CURRENT_SETTINGS, &lpDevMode) == 0)
	{
		return 1.f / 60.f;
	}
	else
		return 1.f / lpDevMode.dmDisplayFrequency;
}

extern int ps_framelimiter;
extern u32 g_screenmode;

CTimer FreezeTimer;
void mt_FreezeThread(void *ptr) {
	float freezetime = 0.f;
	float repeatcheck = 500.f;

	while (true)
	{
		PROF_EVENT(PROF_CAT(Debug));

		if (g_loading_events.size())
			freezetime = 25000.0f;
		else
			freezetime = 5000.0f;

		repeatcheck = 500.f;

		START_PROFILE("Check timer", PROF_CAT(Debug));
		if (FreezeTimer.GetElapsed_sec()*1000.f > freezetime)
		{
			xrLogger::FlushLog();
			repeatcheck = 5000.f;
		}
		STOP_PROFILE;

		Sleep(repeatcheck);
	}
}

// kt (#942): all of `logic` by its parts - one frame's or the minute's sum. Filled from g_kt_frame (main thread, before
// its reset). `other` = logic - the leaves: the seqFrame groups, CLevel's parts and CGamePersistent's parts.
struct KtLogicSum
{
	double z[KtFrameCost::z_count];
	double logic, seq, lua, stream, objects, lua_calls, probes;
	void clear() { ZeroMemory(this, sizeof(*this)); }
	void add(const KtFrameCost& C)
	{
		const double ms = 1000.0 / double(CPU::qpc_freq);
		for (int i = 0; i < KtFrameCost::z_count; i++) z[i] += double(C.zone_t[i]) * ms;
		logic += C.ms[KtFrameCost::logic];
		seq += double(C.seq_t) * ms;
		lua += double(C.lua_t) * ms;
		stream += C.ms[KtFrameCost::stream];
		objects += C.objects_updated;
		lua_calls += C.lua_calls;
		probes += C.probes;
	}
	// "logic 17.2 = physics ..., other 0.4 (...)" scaled by f (1 for a frame, 1/frames for the minute)
	void print(char* out, size_t size, double f) const
	{
		typedef KtFrameCost K;
		double level_parts = stream;
		for (int i = K::z_l_wallmarks; i <= K::z_l_lua_gc; i++) level_parts += z[i];
		double pers_parts = 0;
		for (int i = K::z_p_env; i <= K::z_p_dof; i++) pers_parts += z[i];
		double groups = 0;
		for (int i = K::z_physics; i <= K::z_seq_misc; i++) groups += z[i];
		const double leaves = groups + level_parts + pers_parts;
		const double level_rest = z[K::z_level] - level_parts, pers_rest = z[K::z_persistent] - pers_parts;
		_snprintf_s(out, size, _TRUNCATE,
		    "logic %.2f = physics %.2f, particles %.2f, sound %.2f, ui %.2f, render %.2f, input %.2f, app %.2f, misc %.2f; "
		    "level %.2f (objects %.2f x%.0f, hud %.2f, events %.2f, spawn %.2f, stream %.2f, net %.2f, scripts %.2f, sounds %.2f, "
		    "map %.2f, bullets %.2f, wallmarks %.2f, lua gc %.2f, attach %.2f, world %.2f); persistent %.2f (sheduler rt %.2f, "
		    "env %.2f, weather %.2f, dof %.2f); other %.2f (level rest %.2f, persistent rest %.2f, outside seqFrame %.2f); "
		    "lua %.2f x%.0f inside; probes %.0f",
		    logic * f, z[K::z_physics] * f, z[K::z_particles] * f, z[K::z_sound] * f, z[K::z_ui] * f, z[K::z_render] * f,
		    z[K::z_input] * f, z[K::z_app] * f, z[K::z_seq_misc] * f,
		    z[K::z_level] * f, z[K::z_l_objects] * f, objects * f, z[K::z_l_hud] * f, z[K::z_l_events] * f, z[K::z_l_spawn] * f,
		    stream * f, z[K::z_l_net] * f, z[K::z_l_scripts] * f, z[K::z_l_sounds] * f, z[K::z_l_map] * f, z[K::z_l_bullets] * f,
		    z[K::z_l_wallmarks] * f, z[K::z_l_lua_gc] * f, z[K::z_l_attach] * f, z[K::z_l_world] * f,
		    z[K::z_persistent] * f, z[K::z_p_sched] * f, z[K::z_p_env] * f, z[K::z_p_weather] * f, z[K::z_p_dof] * f,
		    (logic - leaves) * f, level_rest * f, pers_rest * f, (logic - seq) * f, lua * f, lua_calls * f, probes * f);
	}
};

void CRenderDevice::on_idle()
{
    slGetNewFrameToken(Device.PCL_currentFrame);

    if (Device.slDoPCL)
    {
        slPCLSetMarker(sl::PCLMarker::ePCLatencyPing, *Device.PCL_currentFrame);
        Device.slDoPCL = false;
    }

	FreezeTimer.Start();

	if (!b_is_Ready)
	{
		Sleep(100);
		return;
	}

	// kt [perf] #925: the log is written by its own thread into a buffered file and reaches the disk
	// when the buffer is full or a flush is asked for. When the game draws but its scripts are silent
	// (no actor_on_update, a loading that does not end) the last lines stood in the buffer and
	// whoever read the log from outside saw nothing of why. With -kt_debug the buffer is handed to the
	// disk once a second; without it the log is Monolith's.
	static const bool kt_debug = kt::param("-kt_debug");
	if (kt_debug)
	{
		static DWORD kt_log_flushed = 0;
		const DWORD now = GetTickCount();
		if (now - kt_log_flushed >= 1000)
		{
			kt_log_flushed = now;
			xrLogger::FlushLog();
		}
	}

	PROF_FRAME("Main Thread");

	// kt: a long frame told by its stages (KtFrameCost, -kt_frame_log), all frames summed (-kt_perf_log) and the frame
	// journal (#685); moved with the journal into kt_frame_cost.h (#905) - here without the world's "[kt online]" window
	{
		static CTimer kt_frame_timer;
		static bool kt_frame_started = false;
		if (!g_kt_frame.main_thread)
		{
			g_kt_frame.main_thread = GetCurrentThreadId();
			kt_frame_keys();
		}
		const float frame_ms = kt_frame_started ? kt_frame_timer.GetElapsed_sec() * 1000.f : 0.f;
		kt_frame_timer.Start();
		kt_frame_started = true;
		if (g_kt_frame.log_ms > 0.f && frame_ms > g_kt_frame.log_ms && g_pGameLevel && g_loading_events.empty())
		{
			const KtFrameCost& C = g_kt_frame;
			string256 worst = ""; // worst_spawn is up to 127 chars (#747): Debug's vsprintf_s would fail on 128
			if (C.worst_spawn[0]) xr_sprintf(worst, ", dearest %s %.0f", C.worst_spawn, C.worst_spawn_ms);
			Msg("* [kt frame] %u: %.0f ms - logic %.0f (stream %.0f, server %.0f, online %.0f x%u%s, offline %.0f x%u, models %.0f x%u, textures %.0f x%u, lua gc %.0f), render %.0f, wait %.0f (game thread: sheduler %.0f, parallel %.0f, alife %.0f, script gc %.0f, mt %.0f, gc %.0f x%u; tasks: pre %.0f, post %.0f, bones %.0f, vision %.0f x%u, longest %.0f)",
			    dwFrame, frame_ms, C.ms[KtFrameCost::logic], C.ms[KtFrameCost::stream], C.ms[KtFrameCost::server],
			    C.ms[KtFrameCost::spawn], C.n[KtFrameCost::spawn], worst, C.ms[KtFrameCost::destroy], C.destroy_objects,
			    C.ms[KtFrameCost::models], C.n[KtFrameCost::models], C.ms[KtFrameCost::textures], C.n[KtFrameCost::textures],
			    C.ms[KtFrameCost::lua_gc], C.ms[KtFrameCost::render], C.ms[KtFrameCost::wait],
			    C.gt_ms[KtFrameCost::gt_sheduler], C.gt_ms[KtFrameCost::gt_parallel], C.gt_ms[KtFrameCost::gt_alife],
			    C.gt_ms[KtFrameCost::gt_script_gc], C.gt_ms[KtFrameCost::gt_mt], C.gt_ms[KtFrameCost::gt_gc], C.gt_gc_steps,
			    C.task_us[KtFrameCost::tk_pre] / 1000.f, C.task_us[KtFrameCost::tk_post] / 1000.f,
			    C.task_us[KtFrameCost::tk_bones] / 1000.f, C.task_us[KtFrameCost::tk_vision] / 1000.f,
			    u32(C.task_n[KtFrameCost::tk_vision]),
			    _max(_max(LONG(C.task_max_us[KtFrameCost::tk_pre]), LONG(C.task_max_us[KtFrameCost::tk_post])),
			         _max(LONG(C.task_max_us[KtFrameCost::tk_bones]), LONG(C.task_max_us[KtFrameCost::tk_vision]))) / 1000.f);
			if (C.zones)
			{
				KtLogicSum one;
				one.clear();
				one.add(C);
				string2048 text;
				one.print(text, sizeof(text), 1.0);
				Msg("* [kt logic] %u: %s", dwFrame, text);
			}
			// kt (#1123): the frame's dearest scheduled objects (class:section/name ms, their binder's Lua inside)
			if (C.sched_top_used)
			{
				string1024 text;
				C.sched_top_print(text, sizeof(text));
				Msg("* [kt sched] %u: sheduler %.0f ms, %u objects %.0f ms (lua %.0f), registration %.0f, realtime %.0f (lua %.0f); dearest: %s",
				    dwFrame, C.gt_ms[KtFrameCost::gt_sheduler], C.sched_n, C.sched_ms, C.sched_lua_ms, C.sched_reg_ms, C.rt_ms,
				    C.rt_lua_ms, text);
			}
		}
		// kt (#521, #328, #112, #292): all frames, not only the long ones, summed and told every perf_s seconds -
		// how a long play slows down, and what the main thread waits for in `wait` (the game thread by its parts)
		if (g_kt_frame.perf_s > 0.f && g_kt_frame.log_ms > 0.f && frame_ms > 0.f && g_pGameLevel && g_loading_events.empty())
		{
			static CTimer window;
			static bool started = false;
			static u32 frames, over33, over50, gc_steps;
			static float sum, worst, logic, render, wait, gt[KtFrameCost::gt_count];
			static KtLogicSum zones; // kt (#942)
			const KtFrameCost& C = g_kt_frame;
			if (!started)
			{
				started = true;
				zones.clear();
				g_kt_tally_frame.clear();
				g_kt_tally_objects.clear();
				g_kt_tally_lua.clear();
				g_kt_sched_tally.clear(); // kt (#1123)
				frames = over33 = over50 = gc_steps = 0;
				sum = worst = logic = render = wait = 0.f;
				ZeroMemory(gt, sizeof(gt));
				window.Start();
			}
			frames++;
			sum += frame_ms;
			if (frame_ms > worst) worst = frame_ms;
			if (frame_ms > 33.f) over33++;
			if (frame_ms > 50.f) over50++;
			logic += C.ms[KtFrameCost::logic];
			render += C.ms[KtFrameCost::render];
			wait += C.ms[KtFrameCost::wait];
			for (int i = 0; i < KtFrameCost::gt_count; i++) gt[i] += C.gt_ms[i];
			gc_steps += C.gt_gc_steps;
			if (C.zones) zones.add(C);
			const float secs = window.GetElapsed_sec();
			if (secs >= C.perf_s)
			{
				size_t vm_free = 0, vm_reserved = 0, vm_committed = 0;
				vminfo(&vm_free, &vm_reserved, &vm_committed);
				const float f = 1.f / float(frames);
				Msg("* [kt perf] %u min of the game: %u frames in %.0f s, %.1f fps, frame %.1f ms (longest %.0f, over 33 ms %u, over 50 ms %u); "
				    "per frame logic %.1f, render %.1f, wait %.1f; game thread hud %.1f, sound %.1f, sheduler %.1f, parallel %.1f "
				    "(alife %.1f, script gc %.1f), mt %.1f, gc %.1f x%.1f; lua %u MB, committed %u MB, objects %u",
				    dwTimeContinual / 60000, frames, secs, float(frames) / secs, sum * f, worst, over33, over50,
				    logic * f, render * f, wait * f, gt[KtFrameCost::gt_hud] * f, gt[KtFrameCost::gt_sound] * f,
				    gt[KtFrameCost::gt_sheduler] * f, gt[KtFrameCost::gt_parallel] * f, gt[KtFrameCost::gt_alife] * f,
				    gt[KtFrameCost::gt_script_gc] * f, gt[KtFrameCost::gt_mt] * f, gt[KtFrameCost::gt_gc] * f, float(gc_steps) * f,
				    C.lua_kb / 1024, u32(vm_committed >> 20), g_pGameLevel->Objects.o_count());
				if (C.zones)
				{
					// kt (#942): the minute's logic by parts, then the top 10 of each tally (ms a frame, calls a frame)
					string2048 text;
					zones.print(text, sizeof(text), f);
					Msg("* [kt logic] per frame %s", text);
					g_kt_tally_frame.top(text, sizeof(text), 10, frames);
					Msg("* [kt logic] top frame: %s", text);
					g_kt_tally_objects.top(text, sizeof(text), 10, frames);
					Msg("* [kt logic] top objects: %s", text);
					g_kt_tally_lua.top(text, sizeof(text), 10, frames);
					Msg("* [kt logic] top lua: %s", text);
				}
				{
					// kt (#1123): the minute's dearest scheduled objects, each on its own: class:section/name, ms summed
					// over the minute, updates, the longest one, its binder's Lua inside
					const KtSchedTally& M = g_kt_sched_tally;
					const double tick_ms = 1000.0 / double(CPU::qpc_freq);
					char text[3072]; // the log's line is 4096 at most: a longer one is dropped whole
					M.top(text, sizeof(text), 10);
					Msg("* [kt sched] %u min: %.0f ms of %u objects in %.0f s; top 10: %s", dwTimeContinual / 60000,
					    double(M.all_t) * tick_ms, M.objects_n, secs, text[0] ? text : "-");
				}
				started = false;
			}
		}
		// [world] what came online and went offline in the ten seconds after a change of neighbours, however short its frames
		{
			static u32 since = 0, seen = 0, online = 0, offline = 0, frames = 0, last = 0;
			static float online_ms = 0.f, worst = 0.f;
			static CTimer window;
			if (g_kt_frame.changed_frame && g_kt_frame.changed_frame != seen)
			{
				since = seen = g_kt_frame.changed_frame;
				online = offline = frames = last = 0;
				online_ms = worst = 0.f;
				window.Start();
			}
			if (since)
			{
				const u32 n = g_kt_frame.n[KtFrameCost::spawn] + g_kt_frame.n[KtFrameCost::destroy];
				if (n)
				{
					online += g_kt_frame.n[KtFrameCost::spawn];
					offline += g_kt_frame.n[KtFrameCost::destroy];
					online_ms += g_kt_frame.ms[KtFrameCost::spawn] + g_kt_frame.ms[KtFrameCost::destroy];
					frames++;
					last = window.GetElapsed_ms();
					if (frame_ms > worst) worst = frame_ms;
				}
				if (window.GetElapsed_ms() > 10000)
				{
					if (frames)
						Msg("* [kt online] after the change at frame %u: %u objects online, %u batches offline, %.0f ms of it in %u frames over %u ms, the longest of those frames %.0f ms",
						    since, online, offline, online_ms, frames, last, worst);
					since = 0;
				}
			}
		}
		// kt (#1123): a level's loading starts the minute's tally of scheduled objects anew (pointers of the old level)
		if ((!g_loading_events.empty() || !g_pGameLevel) && (g_kt_sched_tally.used || g_kt_sched_tally.all_t)) g_kt_sched_tally.clear();
		kt_journal_frame(frame_ms, Device.Paused() != FALSE, IsMainMenuActive(), !g_loading_events.empty() || kt_frame_loaded);
		kt_frame_loaded = Device.dwPrecacheFrame != 0; // kt (#788): the frame about to run precaches - set before it runs
		g_kt_frame.reset();
		// kt (#942): this frame's parts of logic are counted only when its lines will tell them
		g_kt_frame.zones_frame = g_kt_frame.zones && g_kt_frame.log_ms > 0.f && g_pGameLevel && g_loading_events.empty();
	}

#if XRCORE_PROFILER == PROFILER_OPTICK
	if (g_prof_capture_frames > 0 && --g_prof_capture_frames == 0)
	{
		PROF_STOP_CAPTURE();
		string_path fn;
		FS.update_path(fn, "$logs$", "optick.opt");
		FILETIME before;
		GetSystemTimeAsFileTime(&before);
		PROF_SAVE_CAPTURE(fn);
		// Optick reports success even when it cannot open the file, so the file itself is checked
		WIN32_FILE_ATTRIBUTE_DATA fa;
		if (GetFileAttributesExA(fn, GetFileExInfoStandard, &fa) && CompareFileTime(&fa.ftLastWriteTime, &before) >= 0 && (fa.nFileSizeLow || fa.nFileSizeHigh))
			Msg("~ profiler capture saved to %s", fn);
		else
			Msg("! profiler capture could not be saved to %s", fn);
	}
#endif

#ifdef DEDICATED_SERVER
    u32 FrameStartTime = TimerGlobal.GetElapsed_ms();
#endif

	START_PROFILE("Set stat gathering", PROF_CAT(Debug));
	if (psDeviceFlags.test(rsStatistic))
		g_bEnableStatGather = TRUE;
	else g_bEnableStatGather = FALSE;
	STOP_PROFILE;

	if (g_loading_events.size())
	{
		// Loads lower the perf hub's gate, so the hub skips the frames they span
		frame_record_on = false;
		kt_frame_loaded = true; // kt (#788): the frame journal's load
		{
			PROF_EVENT("Loading...", PROF_CAT(UI));
			if (g_loading_events.front()())
				g_loading_events.pop_front();
		}
		PROF_EVENT("LoadDraw", PROF_CAT(UI));
		pApp->LoadDraw();
		return;
	}

	if (!Device.dwPrecacheFrame && !g_SASH.IsBenchmarkRunning() && g_bLoaded)
	{
		PROF_EVENT("Start xrSASH Benchmark", PROF_CAT(Debug));
		g_SASH.StartBenchmark();
	}

	if (Device.ModelDefferClear)
	{
		Device.ModelDefferClear();
	}

	{
		PROF_EVENT("seqParallelBeforRender", PROF_CAT(GameLogic));
		xrCriticalSectionGuard guard(&Device.seqParallelBeforRenderCS);

		// A callback invoked here can destroy an object that owns a particle
		// group, and PS::CParticleGroup::SItem::~SItem cancels its own pending
		// entry in this very vector. That cancellation clears the entry in
		// place instead of erasing it, so the vector never changes size while
		// we walk it. Skip the cleared entries; the clear() below drops them.
		// Index by position and copy each delegate before invoking it, so an
		// entry appended by a callback is still handled safely.
		for (size_t it = 0; it < Device.seqParallelBeforRender.size(); ++it)
		{
			auto Callback = Device.seqParallelBeforRender[it];
			if (Callback)
				Callback();
		}

		Device.seqParallelBeforRender.clear();
	}

	// The perf hub raises the gate in seqFrame, so it holds from FrameMove to the next
	if (frame_record_on)
		frame_record.start = CPU::QPC();
	{
		KtFrameScope kt_cost(KtFrameCost::logic);
		FrameMove();
	}
	const bool record = frame_record_on;

    if (g_pGamePersistent != nullptr)
    {
        PROF_EVENT("Update Particles", PROF_CAT(VFX));
        g_pGamePersistent->UpdateParticles();
    }
    secondary_tasks.run(&XRay::Engine::PreRenderThread);

	// Precache
	if (dwPrecacheFrame)
	{
		// Precache frames are part of the load for the perf hub too
		frame_record_on = false;
		PROF_EVENT("Precache frame", PROF_CAT(Rendering));
		float factor = float(dwPrecacheFrame) / float(dwPrecacheTotal);
		float angle = PI_MUL_2 * factor;
		vCameraDirection.set(_sin(angle), 0, _cos(angle));
		vCameraDirection.normalize();
		vCameraTop.set(0, 1, 0);
		vCameraRight.crossproduct(vCameraTop, vCameraDirection);

		mView.build_camera_dir(vCameraPosition, vCameraDirection, vCameraTop);
	}

	// Matrices
	START_PROFILE("Matrices", PROF_CAT(Camera));
	mFullTransform.mul(mProject, mView);
	mFullTransformHud.mul(mProjectHud, mView);
	mFullTransformCam.mul(mProjectCam, mView);
	mFullTransformCamAttached.mul(mProjectCamAttached, mView);
	mFullTransform3DIcons.mul(mProject3DIcons, mView);
	m_pRender->SetCacheXform(mView, mProject);

	mViewHud_prev = mViewHud;
	mProjectHud_prev = mProjectHud;
	mFullTransformHud_prev = mFullTransformHud;
	mViewCam_prev = mViewCam;
	mProjectCam_prev = mProjectCam;
	mFullTransformCam_prev = mFullTransformCam;

	// Previous frame data -- 
	mView_prev = mView_saved;
	mProject_prev = mProject_saved;
	mFullTransform_prev = mFullTransform_saved; // Unused?

	m_pRender->SetCacheXform_prev(mView_prev, mProject_prev);

	mProjectHud.build_projection(deg2rad(psHUD_FOV * 83.f), fASPECT, R_VIEWPORT_NEAR, g_pGamePersistent->Environment().CurrentEnv->far_plane);
	mProjectCam.build_projection(deg2rad(psCamAttachedFOV * psCAM_ATTACHED_FOV), fASPECT, R_VIEWPORT_NEAR, g_pGamePersistent->Environment().CurrentEnv->far_plane);
	mProjectCamAttached = mProjectCam;
	
	mViewHud.set(mView);
	mViewCam.set(mView);
	mFullTransformHud.mul(mProjectHud, mViewHud);
	mFullTransformCam.mul(mProjectCam, mViewCam);
	mFullTransformCamAttached = mFullTransformCam;

	// Save previous frame grass benders data
	IGame_Persistent::grass_data& GData = g_pGamePersistent->grass_shader_data;

	GData.prev_pos[0].set(Device.vCameraPosition.x, Device.vCameraPosition.y, Device.vCameraPosition.z, -1);
	GData.prev_dir[0].set(0.0f, -99.0f, 0.0f, 1.0f);

	for (int pBend = 1; pBend < _min(16, ps_ssfx_grass_interactive.y + 1); pBend++)
	{
		GData.prev_pos[pBend].set(GData.pos[pBend].x, GData.pos[pBend].y, GData.pos[pBend].z, GData.radius_curr[pBend]);
		GData.prev_dir[pBend].set(GData.dir[pBend].x, GData.dir[pBend].y, GData.dir[pBend].z, GData.str[pBend]);
	}

	// Save wind animation position
	wind_anim_prev = wind_anim_saved;
	wind_anim_saved = g_pGamePersistent->Environment().wind_anim;

	//RCache.set_xform_view ( mView );
	//RCache.set_xform_project ( mProject );
	D3DXMatrixInverse((D3DXMATRIX*)&mInvFullTransform, 0, (D3DXMATRIX*)&mFullTransform);

	vCameraPosition_saved = vCameraPosition;
	mFullTransform_saved = mFullTransform;
	mView_saved = mView;
	mProject_saved = mProject;

	STOP_PROFILE;

    // TODO: Try to move this upper
    secondary_tasks.run(&XRay::Engine::PreRenderPostTransformsThread);
	if (mt_calc_bones)
		secondary_tasks.run(&XRay::Engine::CalculateBonesThread);
	else
		XRay::Engine::CalculateBonesThread();

	Device.isRendering = true;
	Device.LuaGCDone = false;
	Device.LuaGCCount = 0;

    if (SL_FAILED(res, slReflexSleep(*Device.PCL_currentFrame))) {}

	secondary_tasks.run(&XRay::Engine::GameThread);
	
	if (record)
		frame_record.cap[0] = CPU::QPC();
#ifdef ECO_RENDER // ECO_RENDER START
	if (Device.Paused() || IsMainMenuActive() || ps_framelimiter)
	{
		PROF_EVENT("Eco Render", PROF_CAT(Wait));

		if (refresh_rate == 0)
			refresh_rate = GetMonitorRefresh();

		float rr;

		if (ps_framelimiter)
			rr = 1.f / ps_framelimiter;
		else
			rr = refresh_rate;

		time_span = std::chrono::duration_cast<std::chrono::duration<float>>(tcurrentf - tlastf);
		const double kt_limit_from = kt_journal_now(); // kt (#685): the limiter's spin, part of no stage
		while (time_span.count() < rr)
		{
			tcurrentf = std::chrono::high_resolution_clock::now();
			time_span = std::chrono::duration_cast<std::chrono::duration<float>>(tcurrentf - tlastf);
		}
		tlastf = std::chrono::high_resolution_clock::now();
		g_kt_frame.limit_ms += float(kt_journal_now() - kt_limit_from);
	}
#endif // ECO_RENDER END
	if (record)
		frame_record.cap[1] = CPU::QPC();

#ifndef DEDICATED_SERVER
    slPCLSetMarker(sl::PCLMarker::eRenderSubmitStart, *Device.PCL_currentFrame);

	Statistic->RenderTOTAL_Real.FrameStart();
	Statistic->RenderTOTAL_Real.Begin();

	{ // kt [perf] #925: the render stage of the frame cost, a scope on the stack (no allocation a frame)
	KtFrameScope kt_render_cost(KtFrameCost::render);
	if (b_is_Active && Begin())
	{
		START_PROFILE("Process seqRender", PROF_CAT(Rendering));
		seqRender.Process(rp_Render);
		STOP_PROFILE;

		if (psDeviceFlags.test(rsCameraPos) || psDeviceFlags.test(rsStatistic) || Statistic->errors.size())
		{
			PROF_EVENT("Draw statistics", PROF_CAT(Debug));
			RENDER_SCOPE(stats);
			Statistic->Show();
		}

		End();
	}
	}
	Statistic->RenderTOTAL_Real.End();
	Statistic->RenderTOTAL_Real.FrameEnd();
	Statistic->RenderTOTAL.accum = Statistic->RenderTOTAL_Real.accum;

    slPCLSetMarker(sl::PCLMarker::eRenderSubmitEnd, *Device.PCL_currentFrame);
#endif 
	Device.isRendering = false;

	if (record)
		frame_record.join[0] = CPU::QPC();
	{
		PROF_EVENT("secondary_tasks.wait", PROF_CAT(Wait));
		KtFrameScope kt_cost(KtFrameCost::wait);
		secondary_tasks.wait();
	}
	if (record)
	{
		frame_record.join[1] = CPU::QPC();
		frame_record.frame = dwFrame;
	}

	if (psLua_ParallelGC_debug && psLua_ParallelGC && Device.LuaGCDebug)
	{
		Device.LuaGCDebug();
	}

#ifdef DEDICATED_SERVER
    u32 FrameEndTime = TimerGlobal.GetElapsed_ms();
    u32 FrameTime = (FrameEndTime - FrameStartTime);
    u32 DSUpdateDelta = 1000 / g_svDedicateServerUpdateReate;
    if (FrameTime < DSUpdateDelta)
        Sleep(DSUpdateDelta - FrameTime);
#endif
	if (!b_is_Active)
		Sleep(1);
}

#ifdef INGAME_EDITOR
void CRenderDevice::message_loop_editor()
{
    m_editor->run();
    m_editor_finalize(m_editor);
    xr_delete(m_engine);
}
#endif // #ifdef INGAME_EDITOR

void CRenderDevice::Screenshot()
{
	PROF_EVENT(PROF_CAT(IO));
	Render->Screenshot();
}

void CRenderDevice::message_loop()
{
#ifdef INGAME_EDITOR
    if (editor())
    {
        message_loop_editor();
        return;
    }
#endif
	MSG msg;
	PeekMessage(&msg, NULL, 0U, 0U, PM_NOREMOVE);
	while (msg.message != WM_QUIT)
	{
		if (PeekMessage(&msg, NULL, 0U, 0U, PM_REMOVE))
		{
			TranslateMessage(&msg);

            sl::ReflexState state{};
            if (SL_SUCCEEDED(res, slReflexGetState(state)))
            {
                if (state.statsWindowMessage == msg.message && Device.PCL_currentFrame)
                {
                    Device.slDoPCL = true;
                }
            }

			DispatchMessage(&msg);
			continue;
		}
		on_idle();
	}
}

void mt_DiscordThread(void*)
{
	while (true)
	{
		if (!pApp)
		{
			Msg("[Discord] pApp destroyed, killing thread");
			return;
		}

		//Discord
		if (use_discord && psDeviceFlags2.test(rsDiscord))
		{
			START_PROFILE("Discord", PROF_CAT(Network));
			discord_core->RunCallbacks();
			updateDiscordPresence();
			STOP_PROFILE;
			Sleep(int(discord_update_rate * 1000));
		}
		else
		{
			Sleep(1000); // Sleep for 1 second if Discord is not used or disabled
		}
	}
}

void CRenderDevice::Run()
{
	// DUMP_PHASE;
	g_bLoaded = FALSE;
	Log("Starting engine...");
	thread_name("X-RAY Primary thread");
	// Startup timers and calculate timer delta
	dwTimeGlobal = 0;
	Timer_MM_Delta = 0;
	{
		u32 time_mm = timeGetTime();
		while (timeGetTime() == time_mm); // wait for next tick
		u32 time_system = timeGetTime();
		u32 time_local = TimerAsync();
		Timer_MM_Delta = time_system - time_local;
	}

	// Start extra threads
	thread_spawn(mt_FreezeThread, "Freeze detecting thread", 0, 0);
	thread_spawn(mt_DiscordThread, "X-RAY Discord thread", 0, 0);

	// Message cycle
	seqAppStart.Process(rp_AppStart);

	//m_pRender->ClearTarget();
	SetForegroundWindow(m_hWnd);
	message_loop();

	seqAppEnd.Process(rp_AppEnd);

	secondary_tasks.wait();
	ParticleWorkerCallback.clear();
}

u32 app_inactive_time = 0;
u32 app_inactive_time_start = 0;

// kt (#942): the group of a seqFrame consumer by its class name, looked up once per class
static KtFrameCost::Zone kt_frame_group(LPCSTR name)
{
	static const char* known[32];
	static KtFrameCost::Zone group[32];
	static u32 n = 0;
	for (u32 i = 0; i < n; i++)
		if (known[i] == name) return group[i];
	KtFrameCost::Zone z = KtFrameCost::z_seq_misc;
	if (strstr(name, "CPHWorld")) z = KtFrameCost::z_physics;
	else if (strstr(name, "Particle")) z = KtFrameCost::z_particles;
	else if (strstr(name, "Sound")) z = KtFrameCost::z_sound;
	else if (strstr(name, "CUI") || strstr(name, "UIGame") || strstr(name, "MainMenu")) z = KtFrameCost::z_ui;
	else if (strstr(name, "CRender")) z = KtFrameCost::z_render;
	else if (strstr(name, "CInput") || strstr(name, "Console")) z = KtFrameCost::z_input;
	else if (strstr(name, "CApplication") || strstr(name, "imgui") || strstr(name, "ImGui")) z = KtFrameCost::z_app;
	else if (strstr(name, "CGamePersistent")) z = KtFrameCost::z_persistent;
	else if (strstr(name, "CLevel")) z = KtFrameCost::z_level;
	if (n < 32)
	{
		known[n] = name;
		group[n++] = z;
	}
	return z;
}

void CRenderDevice::FrameMove()
{
	PROF_EVENT("Render: Frame Move", PROF_CAT(Rendering));

	if (InterlockedExchange(&g_monitor_list_dirty, 0))
		refresh_vid_monitor_list();

	dwFrame++;
	Core.dwFrame = dwFrame;
	renderdoc_poll_captures();
	dwTimeContinual = TimerMM.GetElapsed_ms() - app_inactive_time;
	if (psDeviceFlags.test(rsConstantFPS))
	{
		PROF_EVENT("Constant FPS", PROF_CAT(Debug));

		// 20ms = 50fps
		//fTimeDelta = 0.020f;
		//fTimeGlobal += 0.020f;
		//dwTimeDelta = 20;
		//dwTimeGlobal += 20;
		// 33ms = 30fps
		fTimeDelta = 0.033f;
		fTimeGlobal += 0.033f;
		dwTimeDelta = 33;
		dwTimeGlobal += 33;
	}
	else
	{
		PROF_EVENT("Timer FPS", PROF_CAT(Debug));

		// Timer
		float fPreviousFrameTime = Timer.GetElapsed_sec();
		Timer.Start(); // previous frame
		fTimeDelta = 0.1f * fTimeDelta + 0.9f * fPreviousFrameTime;
		// smooth random system activity - worst case ~7% error
		//fTimeDelta = 0.7f * fTimeDelta + 0.3f*fPreviousFrameTime; // smooth random system activity
		if (fTimeDelta > .1f)
			fTimeDelta = .1f; // limit to 15fps minimum
		if (fTimeDelta <= 0.f)
			fTimeDelta = EPS_S + EPS_S; // limit to 15fps minimum
		if (Paused())
			fTimeDelta = 0.0f;
		// u64 qTime = TimerGlobal.GetElapsed_clk();
		fTimeGlobal = TimerGlobal.GetElapsed_sec(); //float(qTime)*CPU::cycles2seconds;
		u32 _old_global = dwTimeGlobal;
		dwTimeGlobal = TimerGlobal.GetElapsed_ms();
		dwTimeDelta = dwTimeGlobal - _old_global;
	}

	// Frame move
	Statistic->EngineTOTAL.Begin();

	ShaderBus::frame_latch();
	
	START_PROFILE("Process seqFrame", PROF_CAT(GameLogic));
	if (g_kt_frame.zones_on())
	{
		// kt (#942): every pureFrame timed, put to its group (KtFrameCost::Zone) and summed by class for the minute
		Device.seqFrame.ProcessEach(rp_Frame, [](RP_FUNC* f, void* o)
		{
			LPCSTR name = typeid(*static_cast<pureFrame*>(o)).name(); // before the call (engine-contract 13.12)
			const u64 start = CPU::QPC();
			f(o);
			const u64 t = CPU::QPC() - start;
			g_kt_frame.probes++;
			g_kt_frame.seq_t += t;
			g_kt_frame.zone_t[kt_frame_group(name)] += t;
			g_kt_tally_frame.add(name, 0, name, t);
			const float ms = float(double(t) * 1000.0 / double(CPU::qpc_freq));
			if (ms > g_kt_frame.frame_worst_ms)
				g_kt_frame.worst(ms, g_kt_frame.frame_worst_ms, g_kt_frame.frame_worst, sizeof(g_kt_frame.frame_worst), strncmp(name, "class ", 6) ? name : name + 6);
		});
	}
	else
		Device.seqFrame.Process(rp_Frame);
	ShaderBus::frame_latch_late();
	STOP_PROFILE;
	
	g_bLoaded = TRUE;
	
	Statistic->EngineTOTAL.End();
}

ENGINE_API BOOL bShowPauseString = TRUE;

void CRenderDevice::Pause(BOOL bOn, BOOL bTimer, BOOL bSound, LPCSTR reason)
{
	PROF_EVENT(PROF_CAT(GameLogic));

	static int snd_emitters_ = -1;

	if (g_bBenchmark)
		return;
#ifndef DEDICATED_SERVER
	if (bOn)
	{
		if (!Paused())
			bShowPauseString =
#ifdef INGAME_EDITOR
                editor() ? FALSE :
#endif // #ifdef INGAME_EDITOR
#ifdef DEBUG
                !xr_strcmp(reason, "li_pause_key_no_clip") ? FALSE :
#endif // DEBUG
				TRUE;

		if (bTimer && (!g_pGamePersistent || g_pGamePersistent->CanBePaused()))
		{
			g_pauseMngr().Pause(true);
#ifdef DEBUG
            if (!xr_strcmp(reason, "li_pause_key_no_clip"))
                TimerGlobal.Pause(FALSE);
#endif // DEBUG
		}

		if (bSound && ::Sound)
		{
			snd_emitters_ = ::Sound->pause_emitters(true);
#ifdef DEBUG
			// Log("snd_emitters_[true]",snd_emitters_);
#endif // DEBUG
		}
	}
	else
	{
		if (bTimer && g_pauseMngr().Paused())
		{
			fTimeDelta = EPS_S + EPS_S;
			g_pauseMngr().Pause(false);
		}

		if (bSound)
		{
			if (snd_emitters_ > 0) //avoid crash
			{
				snd_emitters_ = ::Sound->pause_emitters(false);
#ifdef DEBUG
				// Log("snd_emitters_[false]",snd_emitters_);
#endif
			}
			else
			{
#ifdef DEBUG
                Log("Sound->pause_emitters underflow");
#endif
			}
		}
	}

#endif
}

bool CRenderDevice::Paused()
{
	return g_pauseMngr().Paused();
}

void CRenderDevice::OnWM_Activate(WPARAM wParam, LPARAM lParam)
{
	u16 fActive = LOWORD(wParam);
	BOOL fMinimized = (BOOL)HIWORD(wParam);
	BOOL bActive = ((fActive != WA_INACTIVE) && (!fMinimized)) ? TRUE : FALSE;

	if (psDeviceFlags2.test(rsAlwaysActive) && g_screenmode != 2)
	{
		Device.b_is_Active = TRUE;

		if (Device.b_hide_cursor != bActive)
		{
			Device.b_hide_cursor = bActive;

			if (Device.b_hide_cursor)
			{
				ShowCursor(FALSE);
				if (m_hWnd)
				{
					RECT winRect;
					GetClientRect(m_hWnd, &winRect);
					MapWindowPoints(m_hWnd, nullptr, reinterpret_cast<LPPOINT>(&winRect), 2);
					ClipCursor(&winRect);
				}
				pInput->OnAppActivate();
			}
			else
			{
				ShowCursor(TRUE);
				ClipCursor(NULL);
				pInput->OnAppDeactivate();
			}
		}

		return;
	}

	if (bActive != Device.b_is_Active)
	{
		Device.b_is_Active = bActive;

		if (Device.b_is_Active)
		{
			Device.seqAppActivate.Process(rp_AppActivate);
			app_inactive_time += TimerMM.GetElapsed_ms() - app_inactive_time_start;

#ifndef DEDICATED_SERVER
# ifdef INGAME_EDITOR
            if (!editor())
# endif // #ifdef INGAME_EDITOR
			ShowCursor(FALSE);
			if (m_hWnd)
			{
				RECT winRect;
				GetClientRect(m_hWnd, &winRect);
				MapWindowPoints(m_hWnd, nullptr, reinterpret_cast<LPPOINT>(&winRect), 2);
				ClipCursor(&winRect);
			}
#endif // #ifndef DEDICATED_SERVER
		}
		else
		{
			app_inactive_time_start = TimerMM.GetElapsed_ms();
			Device.seqAppDeactivate.Process(rp_AppDeactivate);
			ShowCursor(TRUE);
			ClipCursor(NULL);
		}
	}
}

void CRenderDevice::AddSeqFrame(pureFrame* f, bool mt)
{
	PROF_EVENT(PROF_CAT(GameLogic));

	if (mt)
		seqFrameMT.Add(f, REG_PRIORITY_HIGH);
	else
		seqFrame.Add(f, REG_PRIORITY_LOW);
}

void CRenderDevice::RemoveSeqFrame(pureFrame* f)
{
	PROF_EVENT(PROF_CAT(GameLogic));

	seqFrameMT.Remove(f);
	seqFrame.Remove(f);
}

CLoadScreenRenderer::CLoadScreenRenderer()
	: b_registered(false)
{
}

void CLoadScreenRenderer::start(bool b_user_input)
{
	PROF_EVENT(PROF_CAT(UI));

	Device.seqRender.Add(this, 0);
	b_registered = true;
	b_need_user_input = b_user_input;
}

void CLoadScreenRenderer::stop()
{
	PROF_EVENT(PROF_CAT(UI));

	if (!b_registered)
		return;
	Device.seqRender.Remove(this);
	pApp->destroy_loading_shaders();
	b_registered = false;
	b_need_user_input = false;
}

void CLoadScreenRenderer::OnRender()
{
	PROF_EVENT(PROF_CAT(UI));
	RENDER_SCOPE(load_screen);

	pApp->load_draw_internal();
}

void CRenderDevice::CSecondVPParams::SetSVPActive(bool bState) //--#SM+#-- +SecondVP+
{
	isActive = bState;
	if (g_pGamePersistent != NULL)
		g_pGamePersistent->m_pGShaderConstants->m_blender_mode.z = (isActive ? 1.0f : 0.0f);
}

bool CRenderDevice::CSecondVPParams::IsSVPFrame() //--#SM+#-- +SecondVP+
{
	return IsSVPActive() && Device.dwFrame % frameDelay == 0;
}
