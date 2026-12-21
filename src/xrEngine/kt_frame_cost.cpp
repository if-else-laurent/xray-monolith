#include "stdafx.h"
#include "kt_frame_cost.h"
#include "../xrCore/kt_env.h" // kt [perf] #925: -kt_debug
#include "igame_level.h"
#include "igame_persistent.h"
#include "Environment.h"
#include "x_ray.h"

// kt (#905): the frame journal and the long-frame counters, moved out of IGame_Level.cpp (the world's file) unchanged.
ENGINE_API KtFrameCost g_kt_frame;
ENGINE_API KtTally g_kt_tally_frame, g_kt_tally_objects, g_kt_tally_lua; // kt (#942)

void KtTally::top(char* out, size_t size, u32 top_n, u32 frames) const
{
	out[0] = 0;
	const Slot* best[16];
	u32 n = 0;
	if (top_n > 16) top_n = 16;
	for (u32 i = 0; i < slots; i++)
	{
		const Slot* x = &s[i];
		if (!x->key || !x->n) continue;
		u32 at;
		if (n < top_n)
			at = n++;
		else if (!top_n || x->t <= best[top_n - 1]->t)
			continue;
		else
			at = top_n - 1;
		while (at > 0 && best[at - 1]->t < x->t)
		{
			best[at] = best[at - 1];
			at--;
		}
		best[at] = x;
	}
	const double ms = 1000.0 / double(CPU::qpc_freq) / double(frames ? frames : 1);
	const double per = 1.0 / double(frames ? frames : 1);
	size_t used = 0;
	for (u32 i = 0; i < n && used + 1 < size; i++)
	{
		const int w = _snprintf_s(out + used, size - used, _TRUNCATE, "%s%s %.2f x%.1f", i ? ", " : "", best[i]->name[0] ? best[i]->name : "?",
		                          double(best[i]->t) * ms, double(best[i]->n) * per);
		if (w < 0) break;
		used += size_t(w);
	}
	if (rest_n && used + 1 < size)
		_snprintf_s(out + used, size - used, _TRUNCATE, "%sthe rest %.2f x%.1f", used ? ", " : "", double(rest_t) * ms, double(rest_n) * per);
}

ENGINE_API KtSchedTally g_kt_sched_tally; // kt (#1123)

void KtSchedTally::top(char* out, size_t size, u32 top_n) const
{
	out[0] = 0;
	const Slot* best[16];
	u32 n = 0;
	if (top_n > 16) top_n = 16;
	for (u32 i = 0; i < slots; i++)
	{
		const Slot* x = &s[i];
		if (!x->key || !x->n) continue;
		u32 at;
		if (n < top_n)
			at = n++;
		else if (!top_n || x->t <= best[top_n - 1]->t)
			continue;
		else
			at = top_n - 1;
		while (at > 0 && best[at - 1]->t < x->t)
		{
			best[at] = best[at - 1];
			at--;
		}
		best[at] = x;
	}
	const double ms = 1000.0 / double(CPU::qpc_freq);
	size_t used = 0;
	for (u32 i = 0; i < n && used + 1 < size; i++)
	{
		const Slot& x = *best[i];
		int w = _snprintf_s(out + used, size - used, _TRUNCATE, "%s%s %.1f x%u max %.1f", i ? "; " : "", x.name[0] ? x.name : "?",
		                    double(x.t) * ms, x.n, double(x.max_t) * ms);
		if (w >= 0 && x.lua_t)
		{
			used += size_t(w);
			w = _snprintf_s(out + used, size - used, _TRUNCATE, " lua %.1f", double(x.lua_t) * ms);
		}
		if (w < 0) break;
		used += size_t(w);
	}
	if (rest_t && used + 1 < size)
		_snprintf_s(out + used, size - used, _TRUNCATE, "%sthe rest (table full) %.1f", used ? "; " : "", double(rest_t) * ms);
}

// kt (#685): the frame journal. The player sees 70-80 fps on the counter and still feels the game stutter: an average
// hides single long frames and uneven ones. So every frame of a level is a line: its start-to-start time, the time
// between two Presents (closer to what reaches the screen), the main thread by stages, the game thread by parts, the
// limiter's spin, lights with shadows, the Lua heap, where the camera is, and marks of what happened in it (a shot, its
// flash, a save, a change of neighbours, the end of a Lua GC cycle, a kt_mark from the console). tools/frame_journal.py
// in the zone's repository reads it. The main thread only formats a line into a buffer; a thread of its own takes the
// buffer four times a second and writes it, so the disk never stands in a frame. ~100 bytes a frame, ~30 MB an hour.
namespace
{
struct KtJournal
{
	xrCriticalSection lock; // the buffer
	xrCriticalSection writing; // the file: the thread and a flush at a level's end write in turn, in order
	xr_string front; // filled by the main thread
	FILE* file = nullptr;
	bool tried = false, thread = false;
	LARGE_INTEGER freq = {}, start = {};
	string_path path = "";
	u32 rows = 0;
	string512 settings = "";
};
KtJournal kt_journal;

void kt_journal_write()
{
	xrCriticalSectionGuard in_turn(kt_journal.writing);
	xr_string back;
	{
		xrCriticalSectionGuard guard(kt_journal.lock);
		back.swap(kt_journal.front);
	}
	if (!back.empty() && kt_journal.file)
	{
		fwrite(back.data(), 1, back.size(), kt_journal.file);
		fflush(kt_journal.file);
	}
}

void kt_journal_thread(void*)
{
	for (;;)
	{
		Sleep(250);
		kt_journal_write();
	}
}

void kt_journal_open()
{
	kt_journal.tried = true;
	QueryPerformanceFrequency(&kt_journal.freq);
	QueryPerformanceCounter(&kt_journal.start);
	SYSTEMTIME t;
	GetLocalTime(&t);
	string64 name;
	xr_sprintf(name, "kt_frames_%04u-%02u-%02u_%02u-%02u-%02u.csv", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
	FS.update_path(kt_journal.path, "$logs$", name);
	{
		// ~30 MB an hour: only the newest journals stay (the name sorts by time), the new one makes the fifth
		string_path mask;
		FS.update_path(mask, "$logs$", "kt_frames_*.csv");
		xr_vector<xr_string> old;
		WIN32_FIND_DATA found;
		HANDLE h = FindFirstFile(mask, &found);
		if (h != INVALID_HANDLE_VALUE)
		{
			do old.push_back(found.cFileName); while (FindNextFile(h, &found));
			FindClose(h);
		}
		std::sort(old.begin(), old.end());
		for (size_t i = 0; i + 4 < old.size(); i++)
		{
			string_path gone;
			FS.update_path(gone, "$logs$", old[i].c_str());
			DeleteFile(gone);
		}
	}
	kt_journal.file = fopen(kt_journal.path, "wb");
	if (!kt_journal.file)
	{
		Msg("! [kt journal] cannot open %s, no frame journal this time", kt_journal.path);
		return;
	}
	string4096 head;
	xr_sprintf(head, "# kt frame journal 5 (#685, #744, #745, #747, #762, #771, #791, #770, #794, #880, #793, #802, #1179); started %04u-%02u-%02u %02u:%02u:%02u; keys %s\n"
	                 "frame,t,dt,present_dt,logic,render,present,limit,wait,stream,server,spawn,spawn_n,offline_n,destroy_ms,destroy_n,models,textures,lua_gc,"
	                 "gt_hud,gt_sound,gt_sheduler,gt_parallel,gt_alife,gt_script_gc,gt_mt,gt_gc,gc_steps,lua_mb,objects,lights_s,lights_u,gpu,gpu_lag,shaders,shader_ms,lua_kb,gc_max,x,y,z,state,marks,note,spawn_what,texture_what,model_what,shader_what,frame_what,ui_what,sched_n,sched_ms,sched_lua,sched_reg,sched_what,sched_classes,rt_ms,rt_lua,stalker_parts,draws,tris,details,shadow_draws,"
	                 "task_pre,task_post,task_bones,task_vision,vision_n,task_max,"
	                 "ph_ms,ph_steps,ph_active,ph_bodies,ph_dozing,"
	                 "tex_n,tex_ms,tex_mb,tex_held_mb,tex_held_n,"
	                 "lua_calls\n",
	           t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, Core.Params);
	fwrite(head, 1, xr_strlen(head), kt_journal.file);
	fflush(kt_journal.file);
	thread_spawn(kt_journal_thread, "kt frame journal", 0, nullptr);
	kt_journal.thread = true;
	Msg("* [kt journal] every frame of a level goes to %s", kt_journal.path);
}

// a number for the journal: whole when it is, one decimal otherwise; "0" for nothing
void kt_num(xr_string& out, float v)
{
	char b[32];
	if (v < 0.05f && v > -0.05f)
		out += "0";
	else
	{
		xr_sprintf(b, "%.1f", v);
		out += b;
	}
	out += ',';
}
void kt_int(xr_string& out, u32 v)
{
	char b[16];
	xr_sprintf(b, "%u,", v);
	out += b;
}
} // namespace

ENGINE_API double kt_journal_now()
{
	if (!kt_journal.freq.QuadPart) return 0;
	LARGE_INTEGER now;
	QueryPerformanceCounter(&now);
	return double(now.QuadPart - kt_journal.start.QuadPart) * 1000.0 / double(kt_journal.freq.QuadPart);
}

ENGINE_API void kt_journal_note(LPCSTR text)
{
	xrCriticalSectionGuard guard(kt_journal.lock);
	char* note = g_kt_frame.note;
	const size_t used = xr_strlen(note);
	if (used + 2 < sizeof(g_kt_frame.note))
	{
		if (used) note[used] = ' ';
		strncpy_s(note + used + (used ? 1 : 0), sizeof(g_kt_frame.note) - used - (used ? 1 : 0), text, _TRUNCATE);
	}
	g_kt_frame.mark(KtFrameCost::m_note);
}

ENGINE_API int g_kt_appear_every = 10;
ENGINE_API void kt_journal_line(LPCSTR text)
{
	if (!g_kt_frame.journal || !kt_journal.file)
		return;
	xrCriticalSectionGuard guard(kt_journal.lock);
	kt_journal.front += "# ";
	kt_journal.front += text;
	kt_journal.front += "\n";
}

ENGINE_API void kt_journal_flush()
{
	if (kt_journal.file) kt_journal_write();
}

extern int ps_framelimiter;
extern BOOL psLua_ParallelGC;

ENGINE_API void kt_journal_frame(float frame_ms, bool paused, bool menu, bool loading)
{
	KtFrameCost& C = g_kt_frame;
	if (!C.journal || !g_pGameLevel || frame_ms <= 0.f) return;
	if (!kt_journal.tried) kt_journal_open();
	if (!kt_journal.file) return;
	xr_string line;
	line.reserve(256);
	// what the frame was made under: a line of its own whenever it changes, so two parts of a session are compared
	// only under the same limiter, vsync and Lua GC
	if (kt_journal.rows % 64 == 0)
	{
		string512 now;
		xr_sprintf(now, "# settings: level %s, %ux%u, r__framelimit %d, rs_v_sync %s, lua_parallel_gc %d, weather %s, appear_every %d",
		           g_pGameLevel->name().c_str(), Device.dwWidth, Device.dwHeight, ps_framelimiter,
		           psDeviceFlags.test(rsVSync) ? "on" : "off", int(psLua_ParallelGC),
		           g_pGamePersistent ? g_pGamePersistent->Environment().GetWeather().c_str() : "?", g_kt_appear_every);
		if (xr_strcmp(now, kt_journal.settings))
		{
			xr_strcpy(kt_journal.settings, now);
			line += now;
			line += "\n";
		}
	}
	kt_journal.rows++;
	static double last_present = 0;
	const float present_dt = last_present > 0 && C.present_at_ms > last_present ? float(C.present_at_ms - last_present) : 0.f;
	last_present = C.present_at_ms;
	char b[64];
	xr_sprintf(b, "%u,%.1f,", Device.dwFrame, kt_journal_now());
	line += b;
	kt_num(line, frame_ms);
	kt_num(line, present_dt);
	kt_num(line, C.ms[KtFrameCost::logic]);
	kt_num(line, C.ms[KtFrameCost::render]);
	kt_num(line, C.present_ms);
	kt_num(line, C.limit_ms);
	kt_num(line, C.ms[KtFrameCost::wait]);
	kt_num(line, C.ms[KtFrameCost::stream]);
	kt_num(line, C.ms[KtFrameCost::server]);
	kt_num(line, C.ms[KtFrameCost::spawn]);
	kt_int(line, C.n[KtFrameCost::spawn]);
	kt_int(line, C.n[KtFrameCost::destroy]);
	// kt (#771): the destroy queues' time and objects; the plain queue runs in seqParallelBeforRender, outside logic
	kt_num(line, C.ms[KtFrameCost::destroy]);
	kt_int(line, C.destroy_objects);
	kt_num(line, C.ms[KtFrameCost::models]);
	kt_num(line, C.ms[KtFrameCost::textures]);
	kt_num(line, C.ms[KtFrameCost::lua_gc]);
	for (int i = 0; i < KtFrameCost::gt_count; i++) kt_num(line, C.gt_ms[i]);
	kt_int(line, C.gt_gc_steps);
	kt_int(line, C.lua_kb / 1024);
	kt_int(line, g_pGameLevel->Objects.o_count());
	kt_int(line, C.lights_shadowed);
	kt_int(line, C.lights_plain);
	// kt (#745, #744, #747): the GPU's time of a frame gpu_lag frames back; shaders made in this frame and their time;
	// the scripts' heap in KB (lua_mb is too coarse to see it grow over hours, #521)
	kt_num(line, C.gpu_ms);
	kt_int(line, C.gpu_lag);
	kt_int(line, u32(InterlockedExchange(&C.shader_n, 0)));
	kt_num(line, float(InterlockedExchange(&C.shader_us, 0)) / 1000.f);
	kt_int(line, C.lua_kb);
	kt_num(line, C.gc_step_max_ms); // #762
	xr_sprintf(b, "%.0f,%.0f,%.0f,%s,", Device.vCameraPosition.x, Device.vCameraPosition.y, Device.vCameraPosition.z,
	           loading ? "load" : menu ? "menu" : paused ? "pause" : "play");
	line += b;
	static const char* names[] = {"shot", "npc_shot", "flash", "save", "stream", "gc_cycle", "note", "hit", "gc_atomic"};
	bool first = true;
	const LONG marks = InterlockedExchange(&C.marks, 0); // a mark set between the read and reset() is not lost
	for (int i = 0; i < 9; i++)
		if (marks & (1 << i))
		{
			if (!first) line += '|';
			line += names[i];
			first = false;
		}
	line += ',';
	xrCriticalSectionGuard guard(kt_journal.lock); // kt_mark writes the note under the same lock, from any thread
	for (const char* c = C.note; *c; c++) line += (*c == ',' || *c == '\n' || *c == '\r') ? ' ' : *c;
	C.note[0] = 0;
	// the dearest object that went online (section:visual, #251), texture, model and shader of the frame, the dearest
	// pureFrame and UI window of `logic` (#770), with ms
	const struct { const char* name; float ms; } what[] = {
		{C.worst_spawn, C.worst_spawn_ms}, {C.texture_worst, C.texture_worst_ms}, {C.model_worst, C.model_worst_ms},
		{C.shader_worst, C.shader_worst_ms}, {C.frame_worst, C.frame_worst_ms}, {C.ui_worst, C.ui_worst_ms}};
	for (const auto& w : what)
	{
		line += ',';
		if (!w.name[0]) continue;
		for (const char* c = w.name; *c; c++) line += (*c == ',' || *c == '\n' || *c == '\r' || *c == ' ') ? '_' : *c;
		xr_sprintf(b, " %.1f", w.ms);
		line += b;
	}
	// kt (#791): the scheduler's update by objects - count, ms, ms of the binders' scripts, of the registration queue,
	// the dearest object "class:section ms" and the classes "class ms/n" by ms, ';' between them
	xr_sprintf(b, ",%u,", C.sched_n);
	line += b;
	kt_num(line, C.sched_ms); // kt_num ends each with ','
	kt_num(line, C.sched_lua_ms);
	kt_num(line, C.sched_reg_ms);
	if (C.sched_worst[0])
	{
		for (const char* c = C.sched_worst; *c; c++) line += (*c == ',' || *c == '\n' || *c == '\r' || *c == ' ') ? '_' : *c;
		xr_sprintf(b, " %.1f", C.sched_worst_ms);
		line += b;
	}
	line += ',';
	{
		int order[KtFrameCost::sched_slots], n = 0;
		for (int i = 0; i < KtFrameCost::sched_slots && C.sched_class[i]; i++) order[n++] = i;
		std::sort(order, order + n, [&C](int a, int b) { return C.sched_class_ms[a] > C.sched_class_ms[b]; });
		for (int k = 0; k < n && k < 8; k++)
		{
			const int i = order[k];
			if (k) line += ';';
			const char* name = C.sched_class[i];
			if (!strncmp(name, "class ", 6)) name += 6;
			for (const char* c = name; *c; c++) line += (*c == ',' || *c == ';' || *c == ' ' || *c == '\n') ? '_' : *c;
			xr_sprintf(b, " %.2f/%u", C.sched_class_ms[i], C.sched_class_n[i]);
			line += b;
		}
	}
	// the realtime objects (the actor) and their binders' scripts; the stalkers' update by parts "part ms;..."
	line += ',';
	kt_num(line, C.rt_ms);
	kt_num(line, C.rt_lua_ms);
	{
		static const char* parts[KtFrameCost::sp_count] = {"handler", "look_at", "vision", "memory", "inherited", "scripts",
		                                                   "brain", "movement", "touch", "inventory", "physics"};
		bool first = true;
		for (int p = 0; p < KtFrameCost::sp_count; p++)
		{
			if (C.stalker_ms[p] < 0.05f) continue;
			xr_sprintf(b, "%s%s %.1f", first ? "" : ";", parts[p], C.stalker_ms[p]);
			line += b;
			first = false;
		}
	}
	// kt (#794): what the renderer drew - draw calls, triangles, the grass's draw calls, the shadow maps' draw calls
	xr_sprintf(b, ",%u,%u,%u,%u", C.draws, C.tris, C.details_draws, C.shadow_draws);
	line += b;
	// kt (#880): the other tasks the main thread's `wait` waits for, ms; the longest single one of them
	line += ',';
	LONG worst_us = 0;
	for (int t = 0; t < KtFrameCost::task_count; t++)
	{
		kt_num(line, C.task_us[t] / 1000.f);
		worst_us = _max(worst_us, LONG(C.task_max_us[t]));
	}
	kt_int(line, u32(C.task_n[KtFrameCost::tk_vision]));
	xr_sprintf(b, "%.1f", worst_us / 1000.f);
	line += b;
	// kt (#793): physics of the frame - ms of its steps, steps, awake objects, their bodies, recently disabled objects;
	// last, so the readers of the older columns keep their places
	line += ',';
	if (C.physics_take) C.physics_take(C);
	// hundredths: the decision of #793 is about a millisecond, tenths would round half of it away
	xr_sprintf(b, "%.2f,%u,%u,%u,%u", C.ph_ms, C.ph_steps, C.ph_awake, C.ph_bodies, C.ph_dozing);
	line += b;
	// kt (#802): textures read this frame from any thread - count, ms, MB; the textures held now - MB and count
	line += ',';
	kt_int(line, u32(InterlockedExchange(&C.texture_n, 0)));
	kt_num(line, float(InterlockedExchange(&C.texture_us, 0)) / 1000.f);
	kt_num(line, float(InterlockedExchange(&C.texture_kb, 0)) / 1024.f);
	kt_num(line, float(double(InterlockedCompareExchange64(&C.texture_live, 0, 0)) / (1024.0 * 1024.0)));
	xr_sprintf(b, "%u", u32(C.texture_live_n));
	line += b;
	// kt (#1179): calls from Lua into C++ through luabind this frame (0 unless lua_call_stats 1); not the [kt logic]
	// line's "lua xN", which counts the other way, C++ into Lua
	xr_sprintf(b, ",%u", C.luabind_take ? u32(C.luabind_take()) : 0u);
	line += b;
	line += '\n';
	// kt (#1123): a frame whose scheduled objects took 20 ms or more - its dearest ones on a line of their own
	if (C.sched_top_used && C.sched_ms >= 20.f)
	{
		string1024 top;
		C.sched_top_print(top, sizeof(top));
		line += "# sched ";
		xr_sprintf(b, "%u: %.1f ms x%u: ", Device.dwFrame, C.sched_ms, C.sched_n);
		line += b;
		for (const char* c = top; *c; c++) line += (*c == '\n' || *c == '\r') ? ' ' : *c;
		line += '\n';
	}
	kt_journal.front += line;
}

ENGINE_API float g_kt_texture_line_ms = 10.f;
ENGINE_API void journal_texture_loaded(LPCSTR name, float ms, u32 bytes)
{
	KtFrameCost& C = g_kt_frame;
	InterlockedIncrement(&C.texture_n);
	InterlockedExchangeAdd(&C.texture_us, LONG(ms * 1000.f));
	InterlockedExchangeAdd(&C.texture_kb, LONG(bytes / 1024));
	const bool main = C.on_main();
	if (main) C.worst(ms, C.texture_worst_ms, C.texture_worst, sizeof(C.texture_worst), name);
	if (g_kt_texture_line_ms > 0.f && ms >= g_kt_texture_line_ms)
	{
		string256 text;
		xr_sprintf(text, "texture: %s %.1f ms %u KB %s", name ? name : "?", ms, bytes / 1024, main ? "main" : "worker");
		kt_journal_line(text);
	}
}
ENGINE_API void textures_held_add(s64 bytes)
{
	InterlockedExchangeAdd64(&g_kt_frame.texture_live, bytes);
	if (bytes > 0) InterlockedIncrement(&g_kt_frame.texture_live_n);
	else if (bytes < 0) InterlockedDecrement(&g_kt_frame.texture_live_n);
}

ENGINE_API void kt_frame_keys()
{
	static bool read = false;
	if (read) return;
	read = true;
	LPCSTR params = Core.Params;
	// kt [perf] #925: module B is given to players on Windows too - the journal writes a file of every frame only
	// with our debug key (-kt_debug) or when asked for by -kt_frame_journal 1; -kt_frame_journal 0 wins over -kt_debug
	g_kt_frame.journal = kt::param("-kt_debug");
	if (LPCSTR k = strstr(params, "-kt_frame_journal "))
	{
		int on = 1;
		sscanf(k + 18, "%d", &on);
		g_kt_frame.journal = on != 0;
	}
	if (LPCSTR k = strstr(params, "-kt_appear_every ")) sscanf(k + 17, "%d", &g_kt_appear_every); // kt (#772 step 7)
	if (LPCSTR k = strstr(params, "-kt_frame_log ")) sscanf(k + 14, "%f", &g_kt_frame.log_ms);
	if (LPCSTR k = strstr(params, "-kt_perf_log ")) sscanf(k + 13, "%f", &g_kt_frame.perf_s);
	if (LPCSTR k = strstr(params, "-kt_texture_line ")) sscanf(k + 17, "%f", &g_kt_texture_line_ms);
	if (g_kt_frame.log_ms > 0.f) Msg("* [kt frame] frames longer than %.0f ms are told to the log by stages", g_kt_frame.log_ms);
	if (g_kt_frame.log_ms > 0.f && g_kt_frame.perf_s > 0.f) Msg("* [kt perf] all frames are summed and told every %.0f s", g_kt_frame.perf_s);
	if (g_kt_frame.journal) Msg("* [kt journal] on (-kt_debug or -kt_frame_journal 1)");
	if (LPCSTR k = strstr(params, "-kt_logic_zones "))
	{
		int on = 1;
		sscanf(k + 16, "%d", &on);
		g_kt_frame.zones = on != 0;
	}
	if (g_kt_frame.log_ms > 0.f && g_kt_frame.zones) Msg("* [kt logic] logic is told by its parts in the [kt frame] lines, and with the top 10 in [kt logic] lines next to [kt perf] (-kt_logic_zones 0: off, #942)");
}
