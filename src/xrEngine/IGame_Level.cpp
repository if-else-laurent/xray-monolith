#include "stdafx.h"
#include "igame_level.h"
#include "igame_persistent.h"
#include "kt_priority.h" // kt (#772)

#include "x_ray.h"
#include "std_classes.h"
#include "customHUD.h"
#include "render.h"
#include "gamefont.h"
#include "xrLevel.h"
#include "CameraManager.h"
#include "xr_object.h"
#include "feel_sound.h"

#include "../xrCore/profiler.h"

//#include "securom_api.h"

ENGINE_API IGame_Level* g_pGameLevel = NULL;
ENGINE_API KtChunk g_kt_chunk;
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
	xr_sprintf(head, "# kt frame journal 3 (#685, #744, #745, #747, #762, #771, #791, #770); started %04u-%02u-%02u %02u:%02u:%02u; keys %s\n"
	                 "frame,t,dt,present_dt,logic,render,present,limit,wait,stream,server,spawn,spawn_n,offline_n,destroy_ms,destroy_n,models,textures,lua_gc,"
	                 "gt_hud,gt_sound,gt_sheduler,gt_parallel,gt_alife,gt_script_gc,gt_mt,gt_gc,gc_steps,lua_mb,objects,lights_s,lights_u,gpu,gpu_lag,shaders,shader_ms,lua_kb,gc_max,x,y,z,state,marks,note,spawn_what,texture_what,model_what,shader_what,frame_what,ui_what,sched_n,sched_ms,sched_lua,sched_reg,sched_what,sched_classes,rt_ms,rt_lua,stalker_parts\n",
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
	line += '\n';
	kt_journal.front += line;
}

void KtChunk::busy() { busy_time = Device.fTimeGlobal; }

static thread_local bool kt_thread_loading = false;
KtThreadFlag::operator bool() const { return kt_thread_loading; }
KtThreadFlag& KtThreadFlag::operator=(bool on)
{
	kt_thread_loading = on;
	return *this;
}

// Reads -kt_chunk <level>,<x>,<y>,<z> and checks that the level has what is needed.
// The keys do not change while the game runs, and the AI map is read on another thread at the same
// time as the level, so they are read once, under a lock.
static xrCriticalSection kt_setup_lock;
static bool kt_setup_done = false;

static void kt_chunk_setup();

ENGINE_API bool kt_chunk_keys()
{
	xrCriticalSectionGuard guard(kt_setup_lock);
	if (!kt_setup_done) kt_chunk_setup();
	kt_setup_done = true;
	return g_kt_chunk.configured;
}

ENGINE_API bool kt_chunk_wanted()
{
	{
		xrCriticalSectionGuard guard(kt_setup_lock);
		if (!kt_setup_done) kt_chunk_setup();
		kt_setup_done = true;
	}
	if (!g_kt_chunk.configured) return false;
	if (!g_kt_chunk.base[0]) return true;
	string_path level, wanted;
	FS.update_path(level, "$level$", "");
	strlwr(level);
	strconcat(sizeof(wanted), wanted, "\\", g_kt_chunk.base, "\\");
	return 0 != strstr(level, wanted);
}

// -kt_drop (#638): the keys of a list are three centimetre numbers in 21 bits each (+-10 km)
static const int kt_drop_reach = 1 << 20;
static u64 kt_drop_key(int x, int y, int z)
{
	return (u64(u32(x + kt_drop_reach) & 0x1fffff) << 42) | (u64(u32(y + kt_drop_reach) & 0x1fffff) << 21) | u64(u32(z + kt_drop_reach) & 0x1fffff);
}

static Fvector kt_drop_offset(u32 piece)
{
	Fvector o;
	o.set(0, 0, 0);
	if (piece > 0 && piece - 1 < g_kt_chunk.pieces.size()) o = g_kt_chunk.pieces[piece - 1].offset;
	return o;
}

static LPCSTR kt_drop_name(u32 piece)
{
	if (piece == 0) return g_kt_chunk.base[0] ? g_kt_chunk.base : "the level";
	return piece - 1 < g_kt_chunk.pieces.size() ? g_kt_chunk.pieces[piece - 1].name : "?";
}

void KtChunk::drop_load()
{
	drops.clear();
	drops.resize(pieces.size() + 1);
	u32 lists = 0;
	for (u32 piece = 0; piece < drops.size(); piece++)
	{
		string_path file;
		if (piece == 0)
		{
			if (!base[0]) continue; // the level the pieces stand by is named by -kt_chunk_base
			FS.update_path(file, "$game_levels$", base);
		}
		else FS.update_path(file, "$game_levels$", pieces[piece - 1].name);
		xr_strcat(file, "\\level.kt_drop");
		if (!FS.exist(file)) continue;
		IReader* R = FS.r_open(file);
		KtDrop& D = drops[piece];
		bool good = R && R->length() >= 8 && R->r_u32() == 0x5244544b && R->r_u32() == 1; // "KTDR", version 1
		for (u32 k = 0; good && k < KtDrop::kinds; k++)
		{
			if (R->elapsed() < 4) { good = false; break; }
			const u32 n = R->r_u32();
			if (n > u32(R->elapsed()) / 12) { good = false; break; }
			D.listed[k] = n;
			D.keys[k].reserve(n);
			for (u32 i = 0; i < n; i++)
			{
				int v[3];
				R->r(v, sizeof(v));
				if (_abs(v[0]) >= kt_drop_reach - 1 || _abs(v[1]) >= kt_drop_reach - 1 || _abs(v[2]) >= kt_drop_reach - 1) continue;
				D.keys[k].push_back(kt_drop_key(v[0], v[1], v[2]));
				Fvector p;
				p.set(v[0] * .01f, v[1] * .01f, v[2] * .01f);
				D.box[k].modify(p);
			}
			std::sort(D.keys[k].begin(), D.keys[k].end());
			D.keys[k].erase(std::unique(D.keys[k].begin(), D.keys[k].end()), D.keys[k].end());
			D.found[k].assign(D.keys[k].size(), 0);
			if (!D.keys[k].empty()) D.box[k].grow(.03f);
		}
		if (R) FS.r_close(R);
		if (!good)
		{
			drops[piece] = KtDrop();
			Msg("! [kt drop] cannot read %s (expected \"KTDR\", version 1, three lists)", file);
			continue;
		}
		D.any = !D.keys[KtDrop::render].empty() || !D.keys[KtDrop::cform].empty() || !D.keys[KtDrop::tree].empty();
		if (D.any) lists++;
		Msg("* [kt drop] %s: listed render %u, cform %u, tree %u", kt_drop_name(piece), D.listed[KtDrop::render], D.listed[KtDrop::cform], D.listed[KtDrop::tree]);
	}
	Msg("* [kt drop] %u lists of what goes", lists);
}

bool KtChunk::dropped_at(u32 piece, u32 kind, const Fvector& world)
{
	// the lists are for the world: a level played without it (not the base) keeps all it has
	if (!active || piece >= drops.size() || !drops[piece].any) return false;
	KtDrop& D = drops[piece];
	const xr_vector<u64>& keys = D.keys[kind];
	if (keys.empty()) return false;
	Fvector p;
	p.sub(world, kt_drop_offset(piece));
	if (!D.box[kind].contains(p)) return false;
	const int x = iFloor(p.x * 100.f), y = iFloor(p.y * 100.f), z = iFloor(p.z * 100.f);
	bool any = false;
	for (int dx = -1; dx <= 1; dx++)
		for (int dy = -1; dy <= 1; dy++)
			for (int dz = -1; dz <= 1; dz++)
			{
				xr_vector<u64>::const_iterator it = std::lower_bound(keys.begin(), keys.end(), kt_drop_key(x + dx, y + dy, z + dz));
				if (it == keys.end() || *it != kt_drop_key(x + dx, y + dy, z + dz)) continue;
				D.found[kind][u32(it - keys.begin())] = 1;
				any = true;
			}
	return any;
}

bool KtChunk::dropped(u32 piece, u32 kind, const Fvector& a, const Fvector& b, const Fvector& c)
{
	if (piece >= drops.size() || !drops[piece].any) return false;
	Fvector m;
	m.set((a.x + b.x + c.x) / 3.f, (a.y + b.y + c.y) / 3.f, (a.z + b.z + c.z) / 3.f);
	return dropped_at(piece, kind, m);
}

bool KtChunk::drop_box(u32 piece, u32 kind, Fbox& world) const
{
	if (!active || piece >= drops.size() || drops[piece].keys[kind].empty()) return false;
	world = drops[piece].box[kind];
	world.offset(kt_drop_offset(piece));
	return true;
}

static xrCriticalSection kt_drop_report_lock;

void KtChunk::drop_report()
{
	// called from the streaming thread, the collision worker and the main thread: one at a time, so
	// that a line with fewer found is never the last of a piece
	xrCriticalSectionGuard guard(kt_drop_report_lock);
	for (u32 piece = 0; piece < drops.size(); piece++)
	{
		KtDrop& D = drops[piece];
		if (!D.any) continue;
		u32 found[KtDrop::kinds];
		bool changed = false;
		for (u32 k = 0; k < KtDrop::kinds; k++)
		{
			found[k] = 0;
			for (u32 i = 0; i < D.found[k].size(); i++) found[k] += D.found[k][i];
			if (found[k] != D.reported[k]) changed = true;
			D.reported[k] = found[k];
		}
		if (changed)
			Msg("* [kt drop] %s: render %u/%u, cform %u/%u, tree %u/%u found", kt_drop_name(piece), found[KtDrop::render], u32(D.keys[KtDrop::render].size()),
			    found[KtDrop::cform], u32(D.keys[KtDrop::cform].size()), found[KtDrop::tree], u32(D.keys[KtDrop::tree].size()));
	}
}

static void kt_chunk_setup()
{
	g_kt_chunk = KtChunk();
	// The keys of the world: the command line and, with -kt_world <file>, a file of the same keys
	// under the levels' folder. The engine reads the command line into 2048 characters, and the
	// description of four levels with their seams had come to 1200.
	static xr_string keys;
	keys = Core.Params;
	if (LPCSTR k = strstr(Core.Params, "-kt_world "))
	{
		string_path name = "", file;
		sscanf(k + 10, "%259[^ ]", name);
		FS.update_path(file, "$game_levels$", name);
		IReader* R = FS.exist(file) ? FS.r_open(file) : nullptr;
		if (R)
		{
			keys += " ";
			keys.append((LPCSTR)R->pointer(), R->length());
			keys += " ";
			for (size_t c = 0; c < keys.size(); c++)
				if (keys[c] == '\r' || keys[c] == '\n' || keys[c] == '\t') keys[c] = ' ';
			Msg("* [kt chunk] the world's keys: %s, %d characters", file, R->length());
			FS.r_close(R);
		}
		else Msg("! [kt chunk] cannot read the world's keys %s", file);
	}
	LPCSTR const params = keys.c_str();
	for (LPCSTR key = strstr(params, "-kt_chunk "); key; key = strstr(key + 1, "-kt_chunk "))
	{
		KtPiece piece;
		piece.name[0] = 0;
		piece.tri_base = piece.tri_count = 0;
		piece.loaded = piece.wanted = piece.manual = false;
		piece.has_walk = false;
		if (4 != sscanf(key + 10, "%63[^, ],%f,%f,%f", piece.name, &piece.offset.x, &piece.offset.y, &piece.offset.z))
		{
			Msg("! [kt chunk] cannot read the key, expected -kt_chunk <level>,<x>,<y>,<z>");
			continue;
		}
		string_path file;
		FS.update_path(file, "$game_levels$", piece.name);
		xr_strcat(file, "\\level.cform");
		if (!FS.exist(file))
		{
			Msg("! [kt chunk] no such level: %s", file);
			continue;
		}
		{
			// the box of its AI map, if it has one: the header of level.ai
			string_path ai;
			FS.update_path(ai, "$game_levels$", piece.name);
			xr_strcat(ai, "\\level.ai");
			if (FS.exist(ai))
			{
				IReader* R = FS.r_open(ai);
				if (R && R->length() >= 40)
				{
					R->advance(16);
					R->r(&piece.walk, sizeof(Fbox));
					piece.walk.min.add(piece.offset);
					piece.walk.max.add(piece.offset);
					piece.has_walk = true;
				}
				if (R) FS.r_close(R);
			}
		}
		g_kt_chunk.pieces.push_back(piece);
		Msg("* [kt chunk] level %s is added at %.2f, %.2f, %.2f", piece.name, piece.offset.x, piece.offset.y, piece.offset.z);
	}
	// kt (#685): the frame journal is for every game, with the world or without: its key is read before the world's end
	if (LPCSTR k = strstr(params, "-kt_frame_journal "))
	{
		int on = 1;
		sscanf(k + 18, "%d", &on);
		g_kt_frame.journal = on != 0;
	}
	if (LPCSTR k = strstr(params, "-kt_appear_every ")) sscanf(k + 17, "%d", &g_kt_appear_every); // kt (#772 step 7)
	if (g_kt_chunk.pieces.empty()) return;
	g_kt_chunk.select(0);
	g_kt_chunk.configured = true;
	if (LPCSTR k = strstr(params, "-kt_chunk_base "))
	{
		sscanf(k + 15, "%63[^ ]", g_kt_chunk.base);
		strlwr(g_kt_chunk.base);
	}

	for (LPCSTR k = strstr(params, "-kt_cut "); k; k = strstr(k + 1, "-kt_cut "))
	{
		Fvector a, b;
		int keep_ground = 0;
		const int read = sscanf(k + 8, "%f,%f,%f,%f,%f,%f,%d", &a.x, &a.y, &a.z, &b.x, &b.y, &b.z, &keep_ground);
		if (read < 6)
		{
			Msg("! [kt chunk] cannot read the key, expected -kt_cut <x0>,<y0>,<z0>,<x1>,<y1>,<z1>[,<keep ground>]");
			continue;
		}
		Fbox box;
		box.invalidate();
		box.modify(a);
		box.modify(b);
		g_kt_chunk.cuts.push_back(box);
		g_kt_chunk.cut_keeps_ground.push_back(u8(read == 7 && keep_ground ? 1 : 0));
		Msg("* [kt chunk] cut: %.2f, %.2f, %.2f - %.2f, %.2f, %.2f%s", box.min.x, box.min.y, box.min.z, box.max.x, box.max.y, box.max.z,
		    read == 7 && keep_ground ? ", the ground kept" : "");
	}
	for (LPCSTR k = strstr(params, "-kt_graph_way "); k; k = strstr(k + 1, "-kt_graph_way "))
	{
		KtChunk::GraphWay W;
		if (3 == sscanf(k + 14, "%u,%u,%f", &W.a, &W.b, &W.length)) g_kt_chunk.graph_ways.push_back(W);
	}
	for (LPCSTR k = strstr(params, "-kt_graph_edge "); k; k = strstr(k + 1, "-kt_graph_edge "))
	{
		KtChunk::GraphEdge G;
		if (3 == sscanf(k + 15, "%u,%u,%f", &G.a, &G.b, &G.length)) g_kt_chunk.graph_edges.push_back(G);
	}
	for (LPCSTR k = strstr(params, "-kt_graph_line "); k; k = strstr(k + 1, "-kt_graph_line "))
	{
		KtChunk::GraphLine L;
		int read = 0;
		if (2 != sscanf(k + 15, "%u,%u%n", &L.a, &L.b, &read)) continue;
		LPCSTR p = k + 15 + read;
		L.length = 0.f;
		for (Fvector v; *p == ','; )
		{
			int used = 0;
			if (3 != sscanf(p, ",%f,%f,%f%n", &v.x, &v.y, &v.z, &used)) break;
			p += used;
			if (!L.points.empty()) L.length += L.points.back().distance_to(v);
			L.points.push_back(v);
		}
		if (L.points.size() < 2) continue;
		Msg("* [kt world] the world graph: edge %u - %u goes along a line of %u points, %.0f m", L.a, L.b, L.points.size(), L.length);
		g_kt_chunk.graph_lines.push_back(L);
	}
	for (LPCSTR k = strstr(params, "-kt_graph_drop "); k; k = strstr(k + 1, "-kt_graph_drop "))
	{
		KtChunk::GraphEdge G;
		G.length = 0.f;
		if (2 == sscanf(k + 15, "%u,%u", &G.a, &G.b)) g_kt_chunk.graph_drops.push_back(G);
	}
	for (LPCSTR k = strstr(params, "-kt_graph_at "); k; k = strstr(k + 1, "-kt_graph_at "))
	{
		KtChunk::GraphAt A;
		if (4 == sscanf(k + 13, "%u,%f,%f,%f", &A.vertex, &A.point.x, &A.point.y, &A.point.z)) g_kt_chunk.graph_ats.push_back(A);
	}
	for (LPCSTR k = strstr(params, "-kt_graph_vertex "); k; k = strstr(k + 1, "-kt_graph_vertex "))
	{
		KtChunk::GraphVertex V;
		if (5 == sscanf(k + 17, "%u,%u,%f,%f,%f", &V.vertex, &V.like, &V.point.x, &V.point.y, &V.point.z)) g_kt_chunk.graph_vertices.push_back(V);
	}
	if (LPCSTR k = strstr(params, "-kt_graph_seams "))
	{
		string256 list = "";
		sscanf(k + 16, "%255[^ ]", list);
		strlwr(list);
		string64 name;
		for (int i = 0, n = _GetItemCount(list); i < n; i++)
			g_kt_chunk.graph_seams.push_back(_GetItem(list, i, name));
	}
	for (LPCSTR k = strstr(params, "-kt_hom_cut "); k; k = strstr(k + 1, "-kt_hom_cut "))
	{
		Fvector a, b;
		if (6 != sscanf(k + 12, "%f,%f,%f,%f,%f,%f", &a.x, &a.y, &a.z, &b.x, &b.y, &b.z))
		{
			Msg("! [kt chunk] cannot read the key, expected -kt_hom_cut <x0>,<y0>,<z0>,<x1>,<y1>,<z1>");
			continue;
		}
		Fbox box;
		box.invalidate();
		box.modify(a);
		box.modify(b);
		g_kt_chunk.hom_cuts.push_back(box);
	}
	for (LPCSTR k = strstr(params, "-kt_open "); k; k = strstr(k + 1, "-kt_open "))
	{
		Fvector a, b;
		if (6 != sscanf(k + 9, "%f,%f,%f,%f,%f,%f", &a.x, &a.y, &a.z, &b.x, &b.y, &b.z)) continue;
		Fbox box;
		box.invalidate();
		box.modify(a);
		box.modify(b);
		g_kt_chunk.opens.push_back(box);
	}
	if (LPCSTR k = strstr(params, "-kt_ground "))
	{
		string256 list = "";
		sscanf(k + 11, "%255[^ ]", list);
		for (int i = 0, n = _GetItemCount(list); i < n; i++)
		{
			string32 item;
			g_kt_chunk.ground_materials.push_back(u32(atoi(_GetItem(list, i, item))));
		}
	}
	g_kt_frame.log_ms = 50.f;
	if (LPCSTR k = strstr(params, "-kt_frame_log ")) sscanf(k + 14, "%f", &g_kt_frame.log_ms);
	if (LPCSTR k = strstr(params, "-kt_spawn_budget ")) sscanf(k + 17, "%f", &g_kt_chunk.spawn_budget);
	if (LPCSTR k = strstr(params, "-kt_ahead_budget ")) sscanf(k + 17, "%f", &g_kt_chunk.ahead_budget);
	if (LPCSTR k = strstr(params, "-kt_online_per_frame ")) sscanf(k + 21, "%u", &g_kt_chunk.online_per_frame);
	if (LPCSTR k = strstr(params, "-kt_online_load ")) sscanf(k + 16, "%f", &g_kt_chunk.online_at_load);
	Msg("* [kt spawn] at most %u objects go online in a frame%s", g_kt_chunk.online_per_frame, g_kt_chunk.online_per_frame ? "" : " (off: any number)");
	if (LPCSTR k = strstr(params, "-kt_icon "))
	{
		int on = 1;
		sscanf(k + 9, "%d", &on);
		g_kt_chunk.icon = on != 0;
	}
	Msg("* [kt spawn] objects come online after their models by %.0f ms a frame at most%s", g_kt_chunk.spawn_budget, g_kt_chunk.spawn_budget > 0.f ? "" : " (off: all at once)");
	kt_prio::read_keys(params); // kt (#772 step 3): the priority core, after -kt_spawn_budget (its override)
	if (g_kt_frame.log_ms > 0.f) Msg("* [kt frame] frames longer than %.0f ms are told to the log by stages", g_kt_frame.log_ms);
	if (LPCSTR k = strstr(params, "-kt_perf_log ")) sscanf(k + 13, "%f", &g_kt_frame.perf_s);
	if (g_kt_frame.log_ms > 0.f && g_kt_frame.perf_s > 0.f) Msg("* [kt perf] all frames are summed and told every %.0f s", g_kt_frame.perf_s);
	if (LPCSTR k = strstr(params, "-kt_logic_zones "))
	{
		int on = 1;
		sscanf(k + 16, "%d", &on);
		g_kt_frame.zones = on != 0;
	}
	if (g_kt_frame.log_ms > 0.f && g_kt_frame.zones) Msg("* [kt logic] logic is told by its parts in the [kt frame] lines, and with the top 10 in [kt logic] lines next to [kt perf] (-kt_logic_zones 0: off, #942)");
	if (LPCSTR k = strstr(params, "-kt_static_radius "))
	{
		sscanf(k + 18, "%f", &g_kt_chunk.static_radius);
		Msg("* [kt world] objects that stay online on the level leave beyond %.0f m", g_kt_chunk.static_radius);
	}
	for (LPCSTR k = strstr(params, "-kt_trim "); k; k = strstr(k + 1, "-kt_trim "))
	{
		KtChunk::Trim T;
		if (6 != sscanf(k + 9, "%u,%f,%f,%f,%f,%f", &T.piece, &T.px, &T.pz, &T.nx, &T.nz, &T.radius))
		{
			Msg("! [kt chunk] cannot read the key, expected -kt_trim <piece>,<px>,<pz>,<nx>,<nz>,<radius>");
			continue;
		}
		g_kt_chunk.trims.push_back(T);
	}
	if (LPCSTR k = strstr(params, "-kt_stream "))
	{
		sscanf(k + 11, "%f,%f", &g_kt_chunk.stream_in, &g_kt_chunk.stream_out);
		if (g_kt_chunk.stream_out < g_kt_chunk.stream_in) g_kt_chunk.stream_out = g_kt_chunk.stream_in;
		Msg("* [kt stream] neighbours are taken in nearer than %.0f m and let go beyond %.0f m", g_kt_chunk.stream_in, g_kt_chunk.stream_out);
	}
	if (LPCSTR k = strstr(params, "-kt_reach "))
	{
		sscanf(k + 10, "%f,%f", &g_kt_chunk.reach_in, &g_kt_chunk.reach_out);
		if (g_kt_chunk.reach_out < g_kt_chunk.reach_in) g_kt_chunk.reach_out = g_kt_chunk.reach_in;
		Msg("* [kt stream] within that, a neighbour is held when it is nearer than %.0f m of walking (let go beyond %.0f m) or is seen", g_kt_chunk.reach_in, g_kt_chunk.reach_out);
	}
	if (LPCSTR k = strstr(params, "-kt_location_depth "))
		sscanf(k + 19, "%f,%f", &g_kt_chunk.location_depth, &g_kt_chunk.location_wait);
	Msg("* [kt location] scripts hear of another location when the actor is %.0f m of walking from the one he left or has stayed %.0f s",
	    g_kt_chunk.location_depth, g_kt_chunk.location_wait);
	if (LPCSTR k = strstr(params, "-kt_sight "))
	{
		string_path name = "", file;
		sscanf(k + 10, "%259[^, ],%f,%f", name, &g_kt_chunk.sight_in, &g_kt_chunk.sight_out);
		if (g_kt_chunk.sight_out < g_kt_chunk.sight_in) g_kt_chunk.sight_out = g_kt_chunk.sight_in;
		FS.update_path(file, "$game_levels$", name);
		IReader* R = FS.exist(file) ? FS.r_open(file) : 0;
		if (R && R->length() >= 28 && R->r_u32() == 0x5453544b) // "KTST"
		{
			g_kt_chunk.sight_pieces = R->r_u32();
			g_kt_chunk.sight_x0 = R->r_float();
			g_kt_chunk.sight_z0 = R->r_float();
			g_kt_chunk.sight_cell = R->r_float();
			g_kt_chunk.sight_nx = R->r_u32();
			g_kt_chunk.sight_nz = R->r_u32();
			u32 size = g_kt_chunk.sight_nx * g_kt_chunk.sight_nz * g_kt_chunk.sight_pieces;
			if (size && u32(R->elapsed()) >= size * sizeof(u16))
			{
				g_kt_chunk.sight.resize(size);
				R->r(&g_kt_chunk.sight[0], size * sizeof(u16));
				Msg("* [kt stream] sight: %u x %u cells of %.1f m from %.1f, %.1f for %u levels; a neighbour seen nearer than %.0f m is taken, let go when nothing of it is seen within %.0f m",
				    g_kt_chunk.sight_nx, g_kt_chunk.sight_nz, g_kt_chunk.sight_cell, g_kt_chunk.sight_x0, g_kt_chunk.sight_z0, g_kt_chunk.sight_pieces, g_kt_chunk.sight_in, g_kt_chunk.sight_out);
			}
		}
		if (g_kt_chunk.sight.empty()) Msg("! [kt stream] cannot read the table of sight %s", file);
		if (R) FS.r_close(R);
	}
	if (LPCSTR k = strstr(params, "-kt_fake "))
		sscanf(k + 9, "%u", &g_kt_chunk.fake_material);
	if (!g_kt_chunk.opens.empty())
		Msg("* [kt chunk] %u boxes where walls of material %u are taken away", u32(g_kt_chunk.opens.size()), g_kt_chunk.fake_material);
	if (LPCSTR k = strstr(params, "-kt_mask "))
	{
		string_path name = "", file;
		sscanf(k + 9, "%259[^ ]", name);
		FS.update_path(file, "$game_levels$", name);
		IReader* R = FS.exist(file) ? FS.r_open(file) : 0;
		if (R && R->length() >= 28 && R->r_u32() == 0x4b4d544b) // "KTMK"
		{
			g_kt_chunk.mask_pieces = R->r_u32();
			g_kt_chunk.mask_x0 = R->r_float();
			g_kt_chunk.mask_z0 = R->r_float();
			g_kt_chunk.mask_cell = R->r_float();
			g_kt_chunk.mask_nx = R->r_u32();
			g_kt_chunk.mask_nz = R->r_u32();
			u32 size = g_kt_chunk.mask_nx * g_kt_chunk.mask_nz;
			if (u32(R->elapsed()) >= size)
			{
				g_kt_chunk.mask.resize(size);
				R->r(&g_kt_chunk.mask[0], size);
				Msg("* [kt chunk] mask: %u x %u cells of %.1f m from %.1f, %.1f for %u pieces", g_kt_chunk.mask_nx, g_kt_chunk.mask_nz,
				    g_kt_chunk.mask_cell, g_kt_chunk.mask_x0, g_kt_chunk.mask_z0, g_kt_chunk.mask_pieces);
			}
		}
		if (g_kt_chunk.mask.empty()) Msg("! [kt chunk] cannot read the mask %s", file);
		if (R) FS.r_close(R);
	}
	// -kt_drop: every piece's own list of what goes, if it has one (#638)
	for (LPCSTR k = strstr(params, "-kt_drop"); k; k = strstr(k + 1, "-kt_drop"))
		if (k[8] == ' ' || k[8] == 0)
		{
			g_kt_chunk.drop_on = true;
			g_kt_chunk.drop_load();
			break;
		}
	if (LPCSTR k = strstr(params, "-kt_land "))
	{
		string_path name = "", file;
		sscanf(k + 9, "%259[^ ]", name);
		FS.update_path(file, "$game_levels$", name);
		IReader* R = FS.exist(file) ? FS.r_open(file) : 0;
		const u32 size = g_kt_chunk.mask_nx * g_kt_chunk.mask_nz;
		if (R && size && R->length() >= 12 && R->r_u32() == 0x594c544b && R->r_u32() == g_kt_chunk.mask_nx && R->r_u32() == g_kt_chunk.mask_nz &&
			u32(R->elapsed()) >= size * 2) // "KTLY"
		{
			g_kt_chunk.land_y.resize(size);
			R->r(&g_kt_chunk.land_y[0], size * 2);
			if (u32(R->elapsed()) >= size * 2)
			{
				g_kt_chunk.land_shift.resize(size);
				R->r(&g_kt_chunk.land_shift[0], size * 2);
			}
			Msg("* [kt chunk] land: the heights of the ground of our own are read, %s", name);
		}
		else
			Msg("! [kt chunk] cannot read the land's heights %s", file);
		if (R) FS.r_close(R);
	}
	for (LPCSTR k = strstr(params, "-kt_ai_piece "); k; k = strstr(k + 1, "-kt_ai_piece "))
	{
		string_path piece = "";
		if (1 != sscanf(k + 13, "%259[^ ]", piece)) continue;
		g_kt_chunk.ai_pieces.push_back(piece);
		Msg("* [kt chunk] AI piece: %s", piece);
	}
}
extern BOOL g_bLoaded;

IGame_Level::IGame_Level()
{
	PROF_EVENT("IGame_Level::IGame_Level");
	m_pCameras = xr_new<CCameraManager>(true);
	g_pGameLevel = this;
	pLevel = NULL;
	bReady = false;
	pCurrentEntity = NULL;
	pCurrentViewEntity = NULL;
	Device.DumpResourcesMemoryUsage();
}

//#include "resourcemanager.h"

static CDB::MODEL* kt_fresh;
static xr_atomic_u32 kt_stream_state;
static xr_task_group kt_stream_task;
// the buffers of the pieces on their way in, read beside the collision model (kt_piece_stage): 1 reading, 2 read
static xr_atomic_u32 kt_stage_state;
static xr_task_group kt_stage_task;
static xr_atomic_u32 kt_cform_ready_ms, kt_stage_ready_ms; // from the decision (metrics)
static u32 kt_ahead_ready_ms;

void IGame_Level::kt_stream_stop()
{
	// seamless world experiment (kt): a collision model being built aside, the pieces' buffers read
	// beside it, the old model being freed - all on kt_stream_task / kt_stage_task
	kt_stream_task.wait();
	kt_stage_task.wait();
	xr_delete(kt_fresh);
	kt_stream_state = 0;
	kt_stage_state = 0;
}

IGame_Level::~IGame_Level()
{
	Device.secondary_tasks.wait();
	kt_journal_flush(); // kt (#685): the level's last frames reach the disk before a load or the end
	// again, for a level that is not a CLevel; here it is too late for one that is: the build's callback
	// calls the pure Load_GameSpecific_CFORM of this destructor's vtable (#715)
	kt_stream_stop();

	if (Core.ParamsData.test(ECoreParams::nes_texture_storing))
		Device.m_pRender->ResourcesStoreNecessaryTextures();
	xr_delete(pLevel);

	// Render-level unload
	Render->level_Unload();
	xr_delete(m_pCameras);
	// Unregister
	Device.seqParallel.clear_not_free();
	Device.seqRender.Remove(this);
	Device.seqFrame.Remove(this);
	CCameraManager::ResetPP();
	///////////////////////////////////////////
	Sound->set_geometry_occ(NULL);
	Sound->set_handler(NULL);
	Device.DumpResourcesMemoryUsage();

	u32 m_base = 0, c_base = 0, m_lmaps = 0, c_lmaps = 0;
	if (Device.m_pRender)
		Device.m_pRender->ResourcesGetMemoryUsage(m_base, c_base, m_lmaps, c_lmaps);

	Msg("* [ D3D ]: textures[%d K]", (m_base + m_lmaps) / 1024);
}

void IGame_Level::net_Stop()
{
    for (int i = 0; i < 6; i++)
    {
        Objects.Update(false);
        Objects.ProcessDestroyQueueWhole(); // kt (#786)
    }
		
	// Destroy all objects
	Objects.Unload();
	IR_Release();

	bReady = false;
}

//-------------------------------------------------------------------------------------------
//extern CStatTimer tscreate;
void __stdcall _sound_event(ref_sound_data_ptr S, float range)
{
	if (g_pGameLevel && S && S->feedback) g_pGameLevel->SoundEvent_Register(S, range);
}

static void __stdcall build_callback(Fvector* V, int Vcnt, CDB::TRI* T, int Tcnt, void* params)
{
	g_pGameLevel->Load_GameSpecific_CFORM(T, Tcnt);
}

xrCriticalSection lloadcs;
// Seamless world experiment (kt): what the collision loader asks for every triangle and when done.
static void kt_cform_built(Fvector* V, int Vcnt, CDB::TRI* T, int Tcnt, void* params)
{
	if (g_kt_chunk.drop_on) g_kt_chunk.drop_report();
	g_pGameLevel->Load_GameSpecific_CFORM(T, Tcnt);
}

static bool kt_cform_cut(u32 piece, u32 material, const Fvector& a, const Fvector& b, const Fvector& c)
{
	if (g_kt_chunk.drop_on && g_kt_chunk.dropped(piece, KtDrop::cform, a, b, c)) return true;
	if (g_kt_chunk.opened(material, a, b, c)) return true;
	// a big triangle is far scenery or a screen: it must not hang over the neighbour
	const float big = 12.f * 12.f;
	const bool strict = a.distance_to_sqr(b) > big || b.distance_to_sqr(c) > big || c.distance_to_sqr(a) > big;
	// ground: by material, and only what lies flat enough to be walked on
	Fvector n;
	n.mknormal(a, b, c);
	const bool ground_material = g_kt_chunk.ground(material);
	const bool is_ground = _abs(n.y) > .5f && ground_material;
	// a cell whose ground is laid anew loses all of the level's ground in the picture (its terrain
	// shader, any slope); the collisions lose the same. The steep triangles left there stood
	// invisible and solid up to 2.8 m over the new ground at Garbage's fold of hills (#466)
	if (ground_material && !is_ground && g_kt_chunk.blended(piece, (a.x + b.x + c.x) / 3, (a.z + b.z + c.z) / 3)) return true;
	return g_kt_chunk.cut(piece, a, b, c, strict, is_ground);
}

// Pieces taken in and let go on the move. The static collision model is one for the level, so a
// new one is built aside for the wanted set of pieces (a worker thread: reading, the tree), and on
// the main thread between frames the models change places and the renderer drops or reads the
// pieces' geometry. The AI map, the world graph and the objects are not touched: they are the
// part of the world that is always there.
// kt_fresh, kt_stream_state (0 idle, 1 building, 2 built) and kt_stream_task stand above, by the destructor
static xr_vector<KtCform> kt_stream_job;
static bool kt_stream_job_base = true;

static float kt_box_distance(const Fbox& box, const Fvector& C)
{
	const float dx = _max(_max(box.min.x - C.x, C.x - box.max.x), 0.f);
	const float dz = _max(_max(box.min.z - C.z, C.z - box.max.z), 0.f);
	return _sqrt(dx * dx + dz * dz);
}
static CTimer kt_stream_timer;

// What the rule says about a walkable piece: +1 take it in, -1 let it go, 0 leave it as it is.
// piece: 0 the level, 1.. the attached ones. The distance to the box is the outer bound, as it was;
// within it, with -kt_reach, the piece is wanted only when the way there is short or it is seen.
static int kt_stream_rule(u32 piece, const Fbox& walk, bool loaded, const xr_vector<float>* reach)
{
	const Fvector& C = Device.vCameraPosition;
	const float distance = kt_box_distance(walk, C);
	if (distance > g_kt_chunk.stream_out) return loaded ? -1 : 0;
	const u16 seen = g_kt_chunk.sight.empty() ? u16(KtChunk::sight_none) : g_kt_chunk.sight_at(piece, C.x, C.z);
	if (g_kt_chunk.reach_in <= 0.f || !reach || piece >= reach->size() || seen == KtChunk::sight_unknown)
		return (!loaded && distance < g_kt_chunk.stream_in) ? 1 : 0;
	const float way = (*reach)[piece];
	const float sight = seen == KtChunk::sight_none ? flt_max : float(seen);
	if (loaded) return (way > g_kt_chunk.reach_out && sight > g_kt_chunk.sight_out) ? -1 : 0;
	return (way < g_kt_chunk.reach_in || sight < g_kt_chunk.sight_in) ? 1 : 0;
}

void IGame_Level::kt_stream_tick()
{
	if (!g_kt_chunk.active || !bReady) return;
	xr_vector<KtPiece>& pieces = g_kt_chunk.pieces;

	if (kt_stream_state == 0)
	{
		bool change = false;
		static xr_vector<float> reach;
		static float reach_lost = 0.f; // seconds the walking distances have not been known
		const bool reach_asked = g_kt_chunk.reach_in > 0.f && g_kt_chunk.stream_in > 0.f;
		const bool reach_known = reach_asked && kt_reach(reach);
		if (reach_known) reach_lost = 0.f;
		else if (reach_asked)
		{
			// The actor was just put elsewhere and its node is still the old one: for a moment nothing
			// is known, and the distance alone would take in every level around for nothing. Only when
			// it lasts (the free camera, the actor off the AI map) the distance decides.
			reach_lost += Device.fTimeDelta;
			if (reach_lost < 3.f) return;
		}
		for (u32 i = 0; i < pieces.size(); i++)
		{
			KtPiece& P = pieces[i];
			if (!P.manual && P.has_walk && g_kt_chunk.stream_in > 0.f)
			{
				const int rule = kt_stream_rule(i + 1, P.walk, P.loaded, reach_known ? &reach : 0);
				if (rule < 0) P.wanted = false;
				else if (rule > 0) P.wanted = true;
			}
			if (P.wanted != P.loaded) change = true;
		}
		if (!g_kt_chunk.base_manual && g_kt_chunk.base_has_walk && g_kt_chunk.stream_in > 0.f)
		{
			const int rule = kt_stream_rule(0, g_kt_chunk.base_walk, g_kt_chunk.base_loaded, reach_known ? &reach : 0);
			if (rule < 0) g_kt_chunk.base_wanted = false;
			else if (rule > 0) g_kt_chunk.base_wanted = true;
		}
		// something walkable must stay
		bool any = g_kt_chunk.base_wanted;
		for (u32 i = 0; i < pieces.size(); i++)
			if (pieces[i].wanted && pieces[i].has_walk) any = true;
		if (!any) g_kt_chunk.base_wanted = true;
		if (g_kt_chunk.base_wanted != g_kt_chunk.base_loaded) change = true;
		if (!change) return;

		kt_stream_job.clear();
		for (u32 i = 0; i < pieces.size(); i++)
		{
			if (!pieces[i].wanted) continue;
			KtCform form;
			FS.update_path(form.file, "$game_levels$", pieces[i].name);
			xr_strcat(form.file, "\\level.cform");
			form.offset = pieces[i].offset;
			form.piece = i;
			form.tri_base = form.tri_count = 0;
			kt_stream_job.push_back(form);
		}
		kt_stream_job_base = g_kt_chunk.base_wanted;
		kt_fresh = xr_new<CDB::MODEL>();
		kt_stream_state = 1;
		kt_stream_timer.Start();
		kt_stream_task.run([this]()
		{
			ObjectSpace.kt_BuildModel(*kt_fresh, kt_stream_job_base, kt_cform_built, kt_stream_job, kt_cform_cut);
			kt_cform_ready_ms = kt_stream_timer.GetElapsed_ms();
			kt_stream_state = 2;
		});
		// beside it: the geometry buffers of the pieces on their way in (and of the level itself) read and
		// made, and their level files read whole; the main thread only puts them in place
		kt_stage_state = 1;
		kt_stage_task.run([]()
		{
			for (u32 n = 0; n < kt_stream_job.size(); n++)
			{
				const KtPiece& P = g_kt_chunk.pieces[kt_stream_job[n].piece];
				if (P.loaded) continue;
				Render->kt_piece_stage(kt_stream_job[n].piece); // its level file too: read whole, handed over
			}
			if (kt_stream_job_base && !g_kt_chunk.base_loaded) Render->kt_piece_stage(u32(-1));
			kt_stage_ready_ms = kt_stream_timer.GetElapsed_ms();
			kt_stage_state = 2;
		});
		return;
	}
	g_kt_chunk.busy(); // the icon in the corner while a neighbour is prepared
	// the materials of the pieces on their way in are made a few per frame meanwhile
	bool prepared = true;
	for (u32 n = 0; n < kt_stream_job.size(); n++)
		if (!pieces[kt_stream_job[n].piece].loaded && !Render->kt_piece_prepare(kt_stream_job[n].piece))
		{
			prepared = false;
			break;
		}
	// and the level's own, when it is to come back (it had none made ahead: 0,65 s of it on the main thread)
	if (prepared && kt_stream_job_base && !g_kt_chunk.base_loaded && !Render->kt_piece_prepare(u32(-1))) prepared = false;
	if (!prepared || kt_stage_state != 2) return;
	// the buffers are made: the pieces go into the containers and their visuals are read, a few ms a frame,
	// one piece after another; nothing of them is drawn yet
	for (u32 n = 0; n < kt_stream_job.size(); n++)
		if (!pieces[kt_stream_job[n].piece].loaded && !Render->kt_piece_ahead(kt_stream_job[n].piece)) return;
	if (kt_stream_job_base && !g_kt_chunk.base_loaded && !Render->kt_piece_ahead(u32(-1))) return;
	if (kt_stream_state != 2) return;
	kt_ahead_ready_ms = kt_stream_timer.GetElapsed_ms();

	kt_stream_task.wait();
	kt_stage_task.wait();
	kt_stage_state = 0;
	Device.secondary_tasks.wait(); // nobody else is to be inside the model or the geometry now
	const u32 built_ms = kt_stream_timer.GetElapsed_ms();
	const u32 model_kb = kt_fresh->memory() / 1024, model_tris = u32(kt_fresh->get_tris_count());
	CTimer timer;
	timer.Start();
	ObjectSpace.kt_SwapStatic(*kt_fresh);
	const u32 swap_ms = timer.GetElapsed_ms();
	// the model that served until now is freed aside (up to 35 ms of the main thread)
	CDB::MODEL* kt_old = kt_fresh;
	kt_fresh = nullptr;
	kt_stream_task.run([kt_old]() { CDB::MODEL* model = kt_old; xr_delete(model); });
	const u32 freed_ms = timer.GetElapsed_ms();

	xr_vector<u8> stays(pieces.size(), 0);
	for (u32 i = 0; i < pieces.size(); i++) pieces[i].tri_base = pieces[i].tri_count = 0;
	for (u32 n = 0; n < kt_stream_job.size(); n++)
	{
		KtPiece& P = pieces[kt_stream_job[n].piece];
		P.tri_base = kt_stream_job[n].tri_base;
		P.tri_count = kt_stream_job[n].tri_count;
		stays[kt_stream_job[n].piece] = 1;
	}
	string256 gone = "", come = "";
	if (g_kt_chunk.base_loaded && !kt_stream_job_base)
	{
		Render->kt_base_render(false);
		g_kt_chunk.base_loaded = false;
		xr_strcat(gone, " the level itself");
	}
	for (u32 i = 0; i < pieces.size(); i++)
		if (pieces[i].loaded && !stays[i])
		{
			Render->kt_piece_render(i, false);
			pieces[i].loaded = false;
			xr_strcat(gone, " ");
			xr_strcat(gone, pieces[i].name);
		}
	const u32 gone_ms = timer.GetElapsed_ms();
	for (u32 i = 0; i < pieces.size(); i++)
	{
		if (!stays[i]) continue;
		if (pieces[i].loaded)
			Render->kt_piece_sectors(i);
		else
		{
			Render->kt_piece_render(i, true);
			pieces[i].loaded = true;
			xr_strcat(come, " ");
			xr_strcat(come, pieces[i].name);
		}
	}
	if (!g_kt_chunk.base_loaded && kt_stream_job_base)
	{
		Render->kt_base_render(true);
		g_kt_chunk.base_loaded = true;
		xr_strcat(come, " the level itself");
	}
	Render->kt_prepare_reset();
	Render->kt_stage_drop();
	Sound->set_geometry_occ(ObjectSpace.GetStaticModel());
	Msg("* [kt stream] let go:%s; taken in:%s. Collisions built aside in %u ms; on the main thread: swap %u, old model freed %u, geometry dropped %u, geometry read %u ms",
	    gone[0] ? gone : " -", come[0] ? come : " -", built_ms, swap_ms, freed_ms - swap_ms, gone_ms - freed_ms, timer.GetElapsed_ms() - gone_ms);
	Msg("* [kt stream] from the decision: collisions built in %u ms, buffers read in %u ms, visuals read ahead by %u ms, swapped at %u ms; the model %u KB, %u triangles",
	    u32(kt_cform_ready_ms), come[0] ? u32(kt_stage_ready_ms) : 0u, come[0] ? kt_ahead_ready_ms : 0u, built_ms, model_kb, model_tris);
	g_kt_frame.changed_frame = Device.dwFrame;
	g_kt_frame.mark(KtFrameCost::m_stream);
	kt_stream_state = 0;
}

bool IGame_Level::Load(u32 dwNum)
{
	PROF_EVENT("IGame_Level::Load");
	xrCriticalSectionGuard guard(&lloadcs);
	if (bReady) return TRUE;
	extern xr_task_group prefetch_task;
	prefetch_task.wait();
	//SECUROM_MARKER_PERFORMANCE_ON(10)

	// Initialize level data
	pApp->Level_Set(dwNum);
	string_path temp;
	if (!FS.exist(temp, "$level$", "level.ltx"))
		Debug.fatal(DEBUG_INFO, "Can't find level configuration file '%s'.", temp);
	pLevel = xr_new<CInifile>(temp);

	// Open
	// g_pGamePersistent->LoadTitle ("st_opening_stream");
	g_pGamePersistent->LoadTitle();
	IReader* LL_Stream = FS.r_open("$level$", "level");
	IReader& fs = *LL_Stream;

	// Header
	hdrLEVEL H;
	fs.r_chunk_safe(fsL_HEADER, &H, sizeof(H));
	R_ASSERT2(XRCL_PRODUCTION_VERSION == H.XRLC_version, "Incompatible level version.");

	// CForms
	// g_pGamePersistent->LoadTitle ("st_loading_cform");
	g_pGamePersistent->LoadTitle();
	g_kt_chunk.active = kt_chunk_wanted();
	if (g_kt_chunk.active)
	{
		CTimer kt_timer;
		kt_timer.Start();
		xr_vector<KtCform> cforms(g_kt_chunk.pieces.size());
		for (u32 i = 0; i < cforms.size(); i++)
		{
			FS.update_path(cforms[i].file, "$game_levels$", g_kt_chunk.pieces[i].name);
			xr_strcat(cforms[i].file, "\\level.cform");
			cforms[i].offset = g_kt_chunk.pieces[i].offset;
			cforms[i].piece = i;
			g_kt_chunk.pieces[i].loaded = g_kt_chunk.pieces[i].wanted = true;
			g_kt_chunk.pieces[i].manual = false;
		}
		ObjectSpace.LoadWithChunks(kt_cform_built, cforms, kt_cform_cut);
		g_kt_chunk.base_loaded = g_kt_chunk.base_wanted = true;
		g_kt_chunk.base_manual = g_kt_chunk.base_has_walk = false;
		if (IReader* R = FS.r_open("$level$", "level.ai"))
		{
			if (R->length() >= 40)
			{
				R->advance(16);
				R->r(&g_kt_chunk.base_walk, sizeof(Fbox));
				g_kt_chunk.base_has_walk = true;
			}
			FS.r_close(R);
		}
		for (u32 i = 0; i < cforms.size(); i++)
		{
			g_kt_chunk.pieces[i].tri_base = cforms[i].tri_base;
			g_kt_chunk.pieces[i].tri_count = cforms[i].tri_count;
			Msg("* [kt chunk] collision of %s: triangles %u..%u of the static model", g_kt_chunk.pieces[i].name, cforms[i].tri_base, cforms[i].tri_base + cforms[i].tri_count);
		}
		Msg("* [kt time] collisions of the level and %u pieces: %u ms", u32(cforms.size()), kt_timer.GetElapsed_ms());
	}
	else
	ObjectSpace.Load( [](Fvector* V, int Vcnt, CDB::TRI* T, int Tcnt, void* params){g_pGameLevel->Load_GameSpecific_CFORM(T, Tcnt);});
	//Sound->set_geometry_occ ( &Static );
	Sound->set_geometry_occ(ObjectSpace.GetStaticModel());
	Sound->set_handler(_sound_event);

	pApp->LoadSwitch();


	// HUD + Environment
	if (!g_hud)
		g_hud = (CCustomHUD*)NEW_INSTANCE(CLSID_HUDMANAGER);

	// Render-level Load
	Render->level_Load(LL_Stream);
	// tscreate.FrameEnd ();
	// Msg ("* S-CREATE: %f ms, %d times",tscreate.result,tscreate.count);

	// Objects
	g_pGamePersistent->Environment().mods_load();
	R_ASSERT(Load_GameSpecific_Before());
	Objects.Load();
	//. ANDY R_ASSERT (Load_GameSpecific_After ());

	// Done
	FS.r_close(LL_Stream);
	bReady = true;
	if (!g_dedicated_server) IR_Capture();
#ifndef DEDICATED_SERVER
	Device.seqRender.Add(this);
#endif

	Device.seqFrame.Add(this);

	//SECUROM_MARKER_PERFORMANCE_OFF(10)

	return true;
}

#ifndef _EDITOR
#include "../xrCPU_Pipe/ttapi.h"
#endif

int psNET_DedicatedSleep = 5;

void IGame_Level::OnRender()
{
#ifndef DEDICATED_SERVER
	// if (_abs(Device.fTimeDelta)<EPS_S) return;

#ifdef _GPA_ENABLED
    TAL_ID rtID = TAL_MakeID( 1 , Core.dwFrame , 0);
    TAL_CreateID( rtID );
    TAL_BeginNamedVirtualTaskWithID( "GameRenderFrame" , rtID );
    TAL_Parami( "Frame#" , Device.dwFrame );
    TAL_EndVirtualTask();
#endif // _GPA_ENABLED

	// Level render, only when no client output required
	if (!g_dedicated_server)
	{
		{
			PROF_EVENT("IGame_Level::OnRender: Calculate");
			Render->Calculate();
		}
		{
			PROF_EVENT("IGame_Level::OnRender: Render");
			Render->Render();
		}
	}
	else
	{
		Sleep(psNET_DedicatedSleep);
	}

#ifdef _GPA_ENABLED
    TAL_RetireID( rtID );
#endif // _GPA_ENABLED

	// Font
	// pApp->pFontSystem->SetSizeI(0.023f);
	// pApp->pFontSystem->OnRender ();
#endif
}

void IGame_Level::OnFrame()
{
	PROF_EVENT("IGame_Level::OnFrame");
	{
		KtFrameScope kt_cost(KtFrameCost::stream);
		kt_stream_tick();
	}
	// Log ("- level:on-frame: ",u32(Device.dwFrame));
	// if (_abs(Device.fTimeDelta)<EPS_S) return;

	// Update all objects
	VERIFY(bReady);
	{
		KtZoneScope kt_zone(KtFrameCost::z_l_objects); // kt (#942)
		Objects.Update(false);
	}
	{
		KtZoneScope kt_zone(KtFrameCost::z_l_hud);
		g_hud->OnFrame();
	}

	// Ambience
	if (Sounds_Random.size() && (Device.dwTimeGlobal > Sounds_Random_dwNextTime))
	{
		Sounds_Random_dwNextTime = Device.dwTimeGlobal + ::Random.randI(10000, 20000);
		Fvector pos;
		pos.random_dir().normalize().mul(::Random.randF(30, 100)).add(Device.vCameraPosition);
		int id = ::Random.randI(Sounds_Random.size());
		if (Sounds_Random_Enabled)
		{
			Sounds_Random[id].play_at_pos(0, pos, 0);
			Sounds_Random[id].set_volume(1.f);
			Sounds_Random[id].set_range(10, 200);
		}
	}
}

// ==================================================================================================

void CServerInfo::AddItem(LPCSTR name_, LPCSTR value_, u32 color_)
{
	shared_str s_name(name_);
	AddItem(s_name, value_, color_);
}

void CServerInfo::AddItem(shared_str& name_, LPCSTR value_, u32 color_)
{
	SItem_ServerInfo it;
	// shared_str s_name = CStringTable().translate( name_ );

	// xr_strcpy( it.name, s_name.c_str() );
	xr_strcpy(it.name, name_.c_str());
	xr_strcat(it.name, " = ");
	xr_strcat(it.name, value_);
	it.color = color_;

	if (data.size() < max_item)
	{
		data.push_back(it);
	}
}

void IGame_Level::SetEntity(CObject* O)
{
	if (pCurrentEntity)
		pCurrentEntity->On_LostEntity();

	if (O)
		O->On_SetEntity();

	pCurrentEntity = pCurrentViewEntity = O;
}

void IGame_Level::SetViewEntity(CObject* O)
{
	if (pCurrentViewEntity)
		pCurrentViewEntity->On_LostEntity();

	if (O)
		O->On_SetEntity();

	pCurrentViewEntity = O;
}

void IGame_Level::SoundEvent_Register(ref_sound_data_ptr S, float range)
{
	PROF_EVENT("IGame_Level::SoundEvent_Register");
	if (!g_bLoaded) return;
	if (!S) return;
	if (S->g_object && S->g_object->getDestroy())
	{
		S->g_object = 0;
		return;
	}
	if (0 == S->feedback) return;

	clamp(range, 0.1f, 500.f);

	const CSound_params* p = S->feedback->get_params();
	Fvector snd_position = p->position;
	if (S->feedback->is_2D())
	{
		snd_position.add(Sound->listener_position());
	}

	VERIFY(p && _valid(range));
	range = _min(range, p->max_ai_distance);
	VERIFY(_valid(snd_position));
	VERIFY(_valid(p->max_ai_distance));
	VERIFY(_valid(p->volume));

	// Query objects
	Fvector bb_size = {range, range, range};
	g_SpatialSpace->q_box(snd_ER, 0, STYPE_REACTTOSOUND, snd_position, bb_size);

	// Iterate
	auto it = snd_ER.begin();
	auto end = snd_ER.end();
	for (; it != end; it++)
	{
		Feel::Sound* L = (*it)->dcast_FeelSound();
		if (0 == L) continue;
		CObject* CO = (*it)->dcast_CObject();
		VERIFY(CO);
		if (CO->getDestroy()) continue;

		// Energy and signal
		VERIFY(_valid((*it)->spatial.sphere.P));
		float dist = snd_position.distance_to((*it)->spatial.sphere.P);
		if (dist > p->max_ai_distance) continue;
		VERIFY(_valid(dist));
		VERIFY2(!fis_zero(p->max_ai_distance), S->handle->file_name());
		float Power = (1.f - dist / p->max_ai_distance) * p->volume;
		VERIFY(_valid(Power));
		if (Power > EPS_S)
		{
			float occ = Sound->get_occlusion_to((*it)->spatial.sphere.P, snd_position);
			VERIFY(_valid(occ));
			Power *= occ;
			if (Power > EPS_S)
			{
				_esound_delegate D = {L, S, Power};
				snd_Events.push_back(D);
			}
		}
	}
	snd_ER.clear_not_free();
}

void IGame_Level::SoundEvent_Dispatch()
{
	PROF_EVENT("IGame_Level::SoundEvent_Dispatch");
	while (!snd_Events.empty())
	{
		_esound_delegate& D = snd_Events.back();
		VERIFY(D.dest && D.source);
		if (D.source->feedback)
		{
			D.dest->feel_sound_new(
				D.source->g_object,
				D.source->g_type,
				D.source->g_userdata,

				D.source->feedback->is_2D() ? Device.vCameraPosition : D.source->feedback->get_params()->position,
				D.power
			);
		}
		snd_Events.pop_back();
	}
}

// Lain: added
void IGame_Level::SoundEvent_OnDestDestroy(Feel::Sound* obj)
{
	PROF_EVENT("IGame_Level::SoundEvent_OnDestDestroy");
	struct rem_pred
	{
		rem_pred(Feel::Sound* obj) : m_obj(obj)
		{
		}

		bool operator ()(const _esound_delegate& d)
		{
			return d.dest == m_obj;
		}

	private:
		Feel::Sound* m_obj;
	};

	snd_Events.erase(std::remove_if(snd_Events.begin(), snd_Events.end(), rem_pred(obj)),
	                 snd_Events.end());
}
