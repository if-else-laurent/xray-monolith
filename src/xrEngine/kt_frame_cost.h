#pragma once
// kt (#905, part of #899 layer B): the frame journal on its own, with nothing of the seamless world. It lived in the
// world's block of IGame_Level.h, so a build without the world (layer A on upstream Monolith) could not have it, and
// -kt_frame_log was read only inside kt_chunk_setup, which leaves early without the world's keys. Its keys are read
// here now (kt_frame_keys), for every game.

// kt: what a frame of the main thread went on. Every frame longer than
// `log_ms` (-kt_frame_log <ms>; 0, off, without the key - the world's setup makes it 50 with its keys) is told to the log by stages, so a
// stall at a seam is seen by its parts. Counted on the main thread only; a stage inside another
// (models inside spawn) is counted in both.
struct ENGINE_API KtFrameCost
{
	enum Stage { logic, stream, server, spawn, destroy, models, textures, lua_gc, render, wait, stage_count };
	float ms[stage_count];
	u32 n[stage_count];
	// What the game thread (XRay::Engine::GameThread) went on: the main thread waits for it in `wait` (#521, #292).
	// Written by that thread (KtGameScope) between its start and the main thread's wait, read on the main thread
	// after the wait. alife and script_gc are parts of parallel and are counted in both; mt is seqFrameMT
	// (net_Update: the server's update with A-Life, the client's events); gc - the parallel Lua GC steps.
	enum GameStage { gt_hud, gt_sound, gt_sheduler, gt_parallel, gt_alife, gt_script_gc, gt_mt, gt_gc, gt_count };
	float gt_ms[gt_count];
	u32 gt_gc_steps;
	float gc_step_max_ms; // kt (#762): the longest single Lua GC step of the frame (the parallel steps or script_gc)
	u32 lua_kb; // the scripts' heap, set by the level on the main thread once a frame
	// kt (#685): what the frame journal adds - the time inside Present (m_pRender->End), the frame limiter's spin,
	// the moment the last Present returned, lights drawn with and without shadows, and what happened in the frame
	float present_ms, limit_ms;
	double present_at_ms; // since the journal's start, not reset by reset()
	u32 lights_shadowed, lights_plain;
	// kt (#794): what the renderer drew this frame - draw calls and triangles of the whole frame (CBackend's stat,
	// taken in dxRenderDeviceRender::End before Present), the grass's draw calls (details, every pass: the main view and
	// shadows), and the draw calls of the shadow maps (sun cascades and spot lights). Main thread, the renderer.
	u32 draws, tris, details_draws, shadow_draws;
	u32 destroy_objects; // kt (#771): objects the destroy queues let go this frame (n[destroy] counts the calls)
	enum Mark { m_shot_actor = 1, m_shot_other = 2, m_flash = 4, m_save = 8, m_stream = 16, m_gc_cycle = 32, m_note = 64, m_hit = 128, m_gc_atomic = 256 };
	volatile LONG marks; // set from any thread
	string64 note; // kt_mark <text> from the console or a script, main thread
	void mark(u32 m) { InterlockedOr(&marks, LONG(m)); }
	DWORD main_thread;
	float log_ms;
	float worst_spawn_ms; // the dearest single object that went online this frame
	u32 changed_frame; // the frame of the last swap of neighbours: what came online after it is summed for ten seconds
	string128 worst_spawn; // section:visual (#747)
	// kt (#745): the GPU's time of a frame (D3D11 timestamp queries, read some frames later - gpu_lag frames back); 0 -
	// no answer this frame (none ready, a disjoint interval, or a renderer without the queries)
	float gpu_ms;
	u32 gpu_lag;
	// kt (#744): shaders created this frame (CRender::shader_compile - the cache read or the compile, then
	// CreateXShader, where DXMT translates to Metal), from any thread; the dearest one's name - main thread only
	volatile LONG shader_n, shader_us;
	float shader_worst_ms;
	string128 shader_worst;
	// kt (#747): the dearest texture and model read on the main thread this frame
	float texture_worst_ms, model_worst_ms;
	string128 texture_worst, model_worst;
	// kt (#802): textures read from any thread (CTexture::Load: the file, its decode and the D3D texture) - count, us
	// and KB this frame, taken by the journal (InterlockedExchange) like shader_n; the Monolith loads most of them on
	// its PPL tasks (textures_load_tasks), off the main thread, so the main thread's `textures` stage sees few. And the
	// textures held now (bytes and count of loaded ones, by CTexture::flags.MemoryUsage: format and mips), never reset:
	// added when one is loaded, taken off when it is unloaded (the level goes, eviction of stalled textures).
	volatile LONG texture_n, texture_us, texture_kb;
	volatile LONG64 texture_live;
	volatile LONG texture_live_n;
	// kt (#791): what the scheduler's update (CSheduler::ProcessStep, gt_sheduler) went on - only for the frame journal
	// (`journal`; the [kt frame] lines of -kt_frame_log do not print it) - objects updated, ms in the
	// scripts' binders (CScriptBinder::shedule_Update, inside the objects' ms), ms of the registration queue, the
	// dearest object (class:section) and the classes by ms. Written by the thread that runs the scheduler (the game
	// thread with mt_Scheduler) before the main thread's wait, like gt_ms; read and reset on the main thread after it.
	enum { sched_slots = 24 };
	// the thread inside ProcessStep's loop of objects, and inside UpdateRT (the realtime objects: the actor), 0 outside
	// - the binders' scripts and the stalkers' parts are counted only there (a binder's update runs from both)
	volatile DWORD sched_step_thread, sched_rt_thread;
	float rt_ms, rt_lua_ms; // UpdateRT (main thread) and the binders' scripts inside it (the actor's: actor_on_update)
	// the parts of CAI_Stalker::shedule_Update inside ProcessStep, summed over the frame's stalkers
	enum StalkerPart { sp_handler, sp_look_at, sp_vision, sp_memory, sp_inherited, sp_scripts, sp_brain, sp_movement,
	                   sp_touch, sp_inventory, sp_physics, sp_count };
	float stalker_ms[sp_count];
	u32 sched_n;
	float sched_ms, sched_lua_ms, sched_reg_ms, sched_worst_ms;
	string128 sched_worst;
	const char* sched_class[sched_slots]; // typeid names: static strings
	float sched_class_ms[sched_slots];
	u32 sched_class_n[sched_slots];
	void sched_add(const char* cls, float t)
	{
		sched_n++;
		sched_ms += t;
		for (int i = 0; i < sched_slots; i++)
		{
			if (sched_class[i] == cls || !sched_class[i])
			{
				sched_class[i] = cls;
				sched_class_ms[i] += t;
				sched_class_n[i]++;
				return;
			}
		}
		// more classes than slots in a frame: the last slot takes the rest, named so
		sched_class[sched_slots - 1] = "other";
		sched_class_ms[sched_slots - 1] += t;
		sched_class_n[sched_slots - 1]++;
	}
	// kt (#1123): the frame's dearest scheduled objects ("class section/name", their ms and their binder's Lua ms inside),
	// dearest first, for the long frames' [kt sched] line and the journal's "# sched" line; and the binder's Lua ms of
	// the object being updated now (CScriptBinder::shedule_Update adds to it inside ProcessStep's loop). Same thread
	// and the same hand-over as the sched_* above.
	enum { sched_top_n = 5 };
	struct SchedTop
	{
		float ms, lua_ms;
		char what[96];
	};
	SchedTop sched_top[sched_top_n];
	u32 sched_top_used;
	float sched_cur_lua_ms;
	// the scheduler's columns, the long frames' and the minute's lines count when the journal or the long-frame lines
	// are on (-kt_frame_journal 1, -kt_debug, or -kt_frame_log <ms> - the world's keys make it 50)
	bool sched_on() const { return main_thread && (journal || log_ms > 0.f); }
	bool sched_minute_on() const { return main_thread && log_ms > 0.f && perf_s > 0.f; }
	// a scheduled object's update into the frame's top (cheap when it is not among them: one compare)
	bool sched_top_wants(float t) const { return sched_top_used < sched_top_n || t > sched_top[sched_top_n - 1].ms; }
	void sched_top_add(float t, float lua_t, LPCSTR what)
	{
		u32 at = sched_top_used < sched_top_n ? sched_top_used++ : sched_top_n - 1;
		while (at > 0 && sched_top[at - 1].ms < t)
		{
			sched_top[at] = sched_top[at - 1];
			at--;
		}
		sched_top[at].ms = t;
		sched_top[at].lua_ms = lua_t;
		strncpy_s(sched_top[at].what, sizeof(sched_top[at].what), what ? what : "?", _TRUNCATE);
	}
	// "what ms (lua ms); ..." of the frame's top, into out
	void sched_top_print(char* out, size_t size) const
	{
		out[0] = 0;
		size_t used = 0;
		for (u32 i = 0; i < sched_top_used && used + 1 < size; i++)
		{
			const SchedTop& x = sched_top[i];
			int w = x.lua_ms >= 0.05f ? _snprintf_s(out + used, size - used, _TRUNCATE, "%s%s %.1f (lua %.1f)", i ? "; " : "", x.what, x.ms, x.lua_ms)
			                          : _snprintf_s(out + used, size - used, _TRUNCATE, "%s%s %.1f", i ? "; " : "", x.what, x.ms);
			if (w < 0) break;
			used += size_t(w);
		}
	}
	// kt (#770): what `logic` went on - the dearest pureFrame of seqFrame (its class) and the dearest window of the UI
	// that updated this frame (class and window name: the inventory, a script's dialog), main thread only
	float frame_worst_ms, ui_worst_ms;
	string128 frame_worst, ui_worst;
	// kt (#880): the tasks of Device.secondary_tasks besides the game thread - the main thread's `wait` waits for all
	// of them (14.12, Yanov: 600 ms of `wait` a frame with the game thread's parts at 3-8). pre: PreRenderThread
	// (rain, particles), post: seqParallelRender (details, HOM), bones: CalculateBonesThread, vision: the monsters'
	// and stalkers' feel_vision_update (one task each). From any thread, so atomics, in microseconds.
	enum Task { tk_pre, tk_post, tk_bones, tk_vision, task_count };
	volatile LONG task_us[task_count], task_n[task_count], task_max_us[task_count];
	void task_add(Task t, LONG us)
	{
		InterlockedExchangeAdd(&task_us[t], us);
		InterlockedIncrement(&task_n[t]);
		for (LONG m = task_max_us[t]; us > m; m = task_max_us[t])
			if (InterlockedCompareExchange(&task_max_us[t], us, m) == m) break;
	}
	// kt (#793): physics of the frame (xrPhysics' CPHWorld, inside `logic` or, with mtPhysics, the game thread's mt) -
	// ms of its steps, Step() calls, awake objects, their bodies, recently disabled objects. The engine does not link
	// xrPhysics: the game sets physics_take when the level makes its physics world, the journal calls it once a frame
	float ph_ms;
	u32 ph_steps, ph_awake, ph_bodies, ph_dozing;
	void (*physics_take)(KtFrameCost&);
	// kt (#1179): calls from Lua into C++ through luabind since the last take (console lua_call_stats 1, else 0) - the
	// engine does not link luabind's census: the script engine sets this, the journal calls it once a frame
	unsigned long (*luabind_take)();
	void worst(float ms, float& worst_ms, char* name, size_t size, LPCSTR what)
	{
		if (ms <= worst_ms) return;
		worst_ms = ms;
		strncpy_s(name, size, what ? what : "?", _TRUNCATE);
	}
	bool on_main() const { return main_thread && GetCurrentThreadId() == main_thread; }
	void add(Stage s, float t)
	{
		ms[s] += t;
		n[s]++;
	}
	void reset()
	{
		ZeroMemory(ms, sizeof(ms));
		ZeroMemory(n, sizeof(n));
		ZeroMemory(gt_ms, sizeof(gt_ms));
		gt_gc_steps = 0;
		gc_step_max_ms = 0.f;
		present_ms = limit_ms = 0.f;
		lights_shadowed = lights_plain = 0;
		draws = tris = details_draws = shadow_draws = 0;
		destroy_objects = 0;
		// marks and note are taken by the journal itself (kt_journal_frame), atomically and under its lock
		worst_spawn_ms = 0.f;
		worst_spawn[0] = 0;
		gpu_ms = 0.f;
		gpu_lag = 0;
		// shader_n and shader_us are taken by the journal (InterlockedExchange): they are added to from any thread
		ZeroMemory(stalker_ms, sizeof(stalker_ms));
		rt_ms = rt_lua_ms = 0.f;
		sched_n = 0;
		sched_ms = sched_lua_ms = sched_reg_ms = sched_worst_ms = 0.f;
		sched_worst[0] = 0;
		ZeroMemory(sched_class, sizeof(sched_class));
		ZeroMemory(sched_class_ms, sizeof(sched_class_ms));
		ZeroMemory(sched_class_n, sizeof(sched_class_n));
		sched_top_used = 0;
		sched_cur_lua_ms = 0.f;
		shader_worst_ms = texture_worst_ms = model_worst_ms = frame_worst_ms = ui_worst_ms = 0.f;
		ph_ms = 0.f;
		ph_steps = ph_awake = ph_bodies = ph_dozing = 0; // physics_take stays: it is set once by the game
		shader_worst[0] = texture_worst[0] = model_worst[0] = frame_worst[0] = ui_worst[0] = 0;
		zones_reset();
		for (int t = 0; t < task_count; t++)
		{
			task_us[t] = 0;
			task_n[t] = 0;
			task_max_us[t] = 0;
		}
	}
	KtFrameCost() : main_thread(0), log_ms(0.f), changed_frame(0), lua_kb(0), present_at_ms(0), marks(0), shader_n(0), shader_us(0), texture_n(0), texture_us(0), texture_kb(0), texture_live(0), texture_live_n(0), perf_s(60.f), journal(false), zones(true), zones_frame(false), physics_take(nullptr), luabind_take(nullptr) { note[0] = 0; sched_step_thread = sched_rt_thread = 0; reset(); }
	float perf_s; // -kt_perf_log <s>: the [kt perf] line of all frames every so many seconds, 0 off
	bool journal; // the journal of every frame (#685); kt [perf] #925: off unless -kt_debug or -kt_frame_journal 1
	// the stages are counted for the long-frame lines and for the journal: either keeps them on
	bool counting() const { return log_ms > 0.f || journal; }

	// kt (#942): all of `logic` (FrameMove on the main thread) by its parts, so that what is left without a name -
	// `other` = logic - the sum of the leaves - is under a millisecond. Leaves: the pureFrame consumers of seqFrame by
	// group (physics is CPHWorld, particles CParticleManager, sound the sound processor, ui the UI game, render the
	// renderer's OnFrame), CLevel::OnFrame by its parts (z_l_*, with the stage stream) and
	// CGamePersistent::OnFrame by its parts (z_p_*; the stage stream is one of CLevel's). z_level / z_persistent are those two consumers whole: their rest is
	// a part of `other`. Counted on the main thread in CPU::QPC ticks; -kt_logic_zones 0 turns it all off (then the
	// seqFrame loop is the old one).
	enum Zone
	{
		z_physics, z_particles, z_sound, z_ui, z_render, z_input, z_app, z_seq_misc, // seqFrame consumers by group
		z_level, z_persistent, // the two consumers broken down below, whole
		z_l_wallmarks, z_l_bullets, z_l_net, z_l_events, z_l_spawn, z_l_map, z_l_scripts, z_l_sounds, z_l_attach,
		z_l_objects, z_l_hud, z_l_world, z_l_lua_gc,
		z_p_env, z_p_sched, z_p_weather, z_p_dof,
		z_count
	};
	bool zones; // -kt_logic_zones 0: off
	// set by the main thread at the start of each frame: zones, -kt_frame_log on (the world keys) and a level, not a
	// loading frame - the frames the [kt logic] lines tell; the plain game without the world keys pays nothing
	bool zones_frame;
	u64 zone_t[z_count]; // this frame, main thread
	u64 seq_t; // all seqFrame consumers, this frame
	u32 objects_updated; // UpdateCL calls this frame
	u64 lua_t; // C++ -> Lua calls from the main thread (outermost only; a cross-cut, inside the leaves)
	u32 lua_calls;
	u32 probes; // the counter's own timed spots this frame (its price is about 2 QPC a probe)
	bool zones_on() const { return zones_frame && on_main(); }
	void zones_reset()
	{
		ZeroMemory(zone_t, sizeof(zone_t));
		seq_t = lua_t = 0;
		objects_updated = lua_calls = probes = 0;
	}
};
extern ENGINE_API KtFrameCost g_kt_frame;

// kt (#942): names with their time and calls, summed over the minute of the [kt perf] line, for its top 10: the
// seqFrame consumers by class, UpdateCL by class (calls / frames = objects a frame), the main thread's calls into Lua
// by function (file:line it is defined at). Keyed by a static pointer (a typeid name, a Lua chunk's source) and a line;
// open addressing, a full table puts the rest into `rest`. Main thread only.
struct ENGINE_API KtTally
{
	enum { slots = 128 };
	struct Slot
	{
		const void* key;
		int line;
		u64 t;
		u32 n;
		char name[80];
	};
	Slot s[slots];
	u32 used;
	u64 rest_t;
	u32 rest_n;
	KtTally() { clear(); }
	void clear()
	{
		ZeroMemory(s, sizeof(s));
		used = 0;
		rest_t = 0;
		rest_n = 0;
	}
	// the slot of the key, made with an empty name when new (the caller names it), null when full
	Slot* find(const void* key, int line)
	{
		u32 h = u32((size_t(key) >> 3) * 2654435761u) ^ u32(line * 40503);
		for (u32 i = 0; i < 16; i++)
		{
			Slot& x = s[(h + i) % slots];
			if (x.key == key && x.line == line) return &x;
			if (!x.key)
			{
				if (used >= slots * 3 / 4) return nullptr;
				used++;
				x.key = key;
				x.line = line;
				x.name[0] = 0;
				return &x;
			}
		}
		return nullptr;
	}
	void add(const void* key, int line, LPCSTR name, u64 t)
	{
		Slot* x = find(key, line);
		if (!x)
		{
			rest_t += t;
			rest_n++;
			return;
		}
		if (!x->name[0] && name)
		{
			if (!strncmp(name, "class ", 6)) name += 6;
			strncpy_s(x->name, sizeof(x->name), name, _TRUNCATE);
		}
		x->t += t;
		x->n++;
	}
	// "name ms/frame xN/frame; ..." of the dearest `top`, into out
	void top(char* out, size_t size, u32 top_n, u32 frames) const;
};
extern ENGINE_API KtTally g_kt_tally_frame, g_kt_tally_objects, g_kt_tally_lua;

// kt (#1123): the scheduled objects (CSheduler::ProcessStep) summed over the minute of the [kt perf] line, for its
// [kt sched] top 10 - each object on its own (keyed by its pointer and ID, so another object born at a freed address
// is a new one): total ms, updates, the longest one, its binder's Lua ms inside. Written by the scheduler's thread
// (the game thread with mt_Scheduler) between its start and the main thread's wait, read and cleared on the main
// thread after the wait, like the journal's sched_* columns. Open addressing; a full table sums the rest apart.
struct ENGINE_API KtSchedTally
{
	enum { slots = 2048, probes = 32 };
	struct Slot
	{
		const void* key;
		u32 id;
		u32 n;
		u64 t, lua_t, max_t;
		char name[96];
	};
	Slot s[slots];
	u32 used, objects_n;
	u64 all_t, rest_t;
	KtSchedTally() { clear(); }
	void clear()
	{
		ZeroMemory(s, sizeof(s));
		used = objects_n = 0;
		all_t = rest_t = 0;
	}
	// the slot of the object, made with an empty name when new (the caller names it), null when full
	Slot* find(const void* key, u32 id)
	{
		const u32 h = u32((size_t(key) >> 4) * 2654435761u) ^ (id * 40503u);
		for (u32 i = 0; i < probes; i++)
		{
			Slot& x = s[(h + i) % slots];
			if (x.key == key && x.id == id) return &x;
			if (!x.key)
			{
				if (used >= slots * 3 / 4) return nullptr;
				used++;
				x.key = key;
				x.id = id;
				x.name[0] = 0;
				return &x;
			}
		}
		return nullptr;
	}
	// "name ms xN max ms lua ms; ..." of the dearest `top` (ms summed over the window), into out
	void top(char* out, size_t size, u32 top_n) const;
};
extern ENGINE_API KtSchedTally g_kt_sched_tally;

// kt (#942): a part of `logic` (KtFrameCost::Zone), main thread only
struct KtZoneScope
{
	u64* slot;
	u64 start;
	KtZoneScope(KtFrameCost::Zone z) : slot(g_kt_frame.zones_on() ? &g_kt_frame.zone_t[z] : nullptr)
	{
		if (slot)
		{
			g_kt_frame.probes++;
			start = CPU::QPC();
		}
	}
	~KtZoneScope()
	{
		if (slot) *slot += CPU::QPC() - start;
	}
};


// kt (#685): the frame journal - a line for every frame of a level into logs\kt_frames_<date>_<time>.csv, written by
// its own thread. Called on the main thread once a frame with the frame's start-to-start time, before g_kt_frame.reset().
ENGINE_API void kt_journal_frame(float frame_ms, bool paused, bool menu, bool loading);
// the journal's clock, ms since its start
ENGINE_API double kt_journal_now();
// hand what is buffered to the disk now (the level goes away, the game ends)
ENGINE_API void kt_journal_flush();
// kt_mark <text>: a note at this frame, from any thread (under the journal's lock)
ENGINE_API void kt_journal_note(LPCSTR text);
// kt (#772 steps 3-4, 7): a comment line of its own between the frames ("# " + text), from any thread; the stand reads
// "# appear: ..." from it. g_kt_appear_every: the things' appear lines, one in so many (-kt_appear_every, 10; the living
// all), told in "# settings:"
ENGINE_API void kt_journal_line(LPCSTR text);
extern ENGINE_API int g_kt_appear_every;

// kt (#791): a part of a stalker's scheduled update, counted only inside the scheduler's loop of objects
struct KtStalkerScope
{
	float* slot;
	CTimer timer;
	KtStalkerScope(KtFrameCost::StalkerPart p)
		: slot(g_kt_frame.journal && g_kt_frame.sched_step_thread == GetCurrentThreadId() ? &g_kt_frame.stalker_ms[p] : nullptr)
	{
		if (slot) timer.Start();
	}
	~KtStalkerScope()
	{
		if (slot) *slot += timer.GetElapsed_sec() * 1000.f;
	}
};

// kt (#880): a task of Device.secondary_tasks (KtFrameCost::Task), timed on whatever thread runs it
struct KtTaskScope
{
	KtFrameCost::Task task;
	bool on;
	CTimer timer;
	KtTaskScope(KtFrameCost::Task t) : task(t), on(g_kt_frame.counting())
	{
		if (on) timer.Start();
	}
	~KtTaskScope()
	{
		if (on) g_kt_frame.task_add(task, LONG(timer.GetElapsed_sec() * 1000000.f));
	}
};

// A part of the game thread's frame (KtFrameCost::GameStage); counts only off the main thread.
struct KtGameScope
{
	KtFrameCost::GameStage stage;
	bool on;
	CTimer timer;
	KtGameScope(KtFrameCost::GameStage s) : stage(s), on(g_kt_frame.counting() && g_kt_frame.main_thread && !g_kt_frame.on_main())
	{
		if (on) timer.Start();
	}
	~KtGameScope()
	{
		if (on) g_kt_frame.gt_ms[stage] += timer.GetElapsed_sec() * 1000.f;
	}
};

struct KtFrameScope
{
	KtFrameCost::Stage stage;
	bool on;
	CTimer timer;
	KtFrameScope(KtFrameCost::Stage s) : stage(s), on(g_kt_frame.counting() && g_kt_frame.on_main())
	{
		if (on) timer.Start();
	}
	float elapsed_ms() const { return on ? timer.GetElapsed_sec() * 1000.f : 0.f; }
	~KtFrameScope()
	{
		if (on) g_kt_frame.add(stage, timer.GetElapsed_sec() * 1000.f);
	}
};
// kt (#744): a shader made (read from the cache or compiled, then created): counted from any thread, named on the main
struct KtShaderScope
{
	LPCSTR name;
	bool on;
	CTimer timer;
	KtShaderScope(LPCSTR n) : name(n), on(g_kt_frame.counting())
	{
		if (on) timer.Start();
	}
	~KtShaderScope()
	{
		if (!on) return;
		const float ms = timer.GetElapsed_sec() * 1000.f;
		InterlockedIncrement(&g_kt_frame.shader_n);
		InterlockedExchangeAdd(&g_kt_frame.shader_us, LONG(ms * 1000.f));
		if (g_kt_frame.on_main()) g_kt_frame.worst(ms, g_kt_frame.shader_worst_ms, g_kt_frame.shader_worst, sizeof(g_kt_frame.shader_worst), name);
	}
};
// kt (#802): a texture read (CTexture::Load), from any thread, while the stages are counted: the long ones (-kt_texture_line, 10 ms;
// 0 off) told by name as a journal line "# texture: <name> <ms> ms <KB> KB <thread>" - off the main thread the
// texture_what column cannot name them
extern ENGINE_API float g_kt_texture_line_ms;
ENGINE_API void journal_texture_loaded(LPCSTR name, float ms, u32 bytes);
// a texture's bytes taken (+) or let go (-), from any thread, always (the sum must stay whole)
ENGINE_API void textures_held_add(s64 bytes);
// kt (#747): a stage of the main thread that also names its dearest item of the frame (a texture, a model)
struct KtNamedScope
{
	KtFrameScope scope;
	LPCSTR name;
	float& worst_ms;
	char* worst;
	size_t size;
	KtNamedScope(KtFrameCost::Stage s, LPCSTR n, float& w_ms, char* w, size_t sz) : scope(s), name(n), worst_ms(w_ms), worst(w), size(sz) {}
	~KtNamedScope()
	{
		if (scope.on) g_kt_frame.worst(scope.elapsed_ms(), worst_ms, worst, size, name);
	}
};
// -kt_frame_log <ms>, -kt_frame_journal 0|1, -kt_perf_log <s>, -kt_appear_every <n>: read once, on the main thread's
// first frame (the device), with the world or without
ENGINE_API void kt_frame_keys();
