#pragma once

// kt (#1143, Anomaly/GAMMA/Monolith): a diagnostic of the action planners (a stalker's brain and the scripts' planners).
// With the key -kt_brain_log <ms> every step of a planner longer than <ms> is told to the log by name:
//   * [kt brain] <frame> d<depth> <kind> <name> <ms> ms
// kind: solve (the planner's search, the evaluators inside it; name = the planner's current action), init/exec/final (an
// action, a nested planner inside an action's exec), eval (one property evaluator). The inner steps come first and the
// deepest named step is where the time went; an outer step's time holds its inner steps' Msg. The planner's object is
// not named (object_name() is LOG_ACTION only): the [kt sched] line of the same frame names the stalker. Without the
// key a step costs a test of a static and no name is looked up (KT_BRAIN_PROBE).
struct KtBrainProbe
{
	static float threshold_ms()
	{
		static float ms = -1.f;
		if (ms < 0.f)
		{
			ms = 0.f;
			if (LPCSTR k = strstr(Core.Params, "-kt_brain_log "))
			{
				float v = 0.f;
				if (sscanf(k + xr_strlen("-kt_brain_log "), "%f", &v) == 1 && v > 0.f) ms = v;
			}
		}
		return ms;
	}
	static int& depth()
	{
		static thread_local int d = 0;
		return d;
	}

	LPCSTR kind;
	LPCSTR name;
	u64 start;
	bool on;

	explicit KtBrainProbe(LPCSTR k) : kind(k), name(nullptr), start(0), on(threshold_ms() > 0.f)
	{
		if (!on) return;
		++depth();
		start = CPU::QPC();
	}
	~KtBrainProbe()
	{
		if (!on) return;
		const int d = --depth();
		const float ms = float(double(CPU::QPC() - start) * 1000.0 / double(CPU::qpc_freq));
		if (ms >= threshold_ms())
			Msg("* [kt brain] %u: d%d %s %s %.1f ms", Device.dwFrame, d, kind, name ? name : "?", ms);
	}
};

// the name expression is evaluated only with the key on
#define KT_BRAIN_PROBE(kind, name_expr) \
	KtBrainProbe kt_probe(kind); \
	if (kt_probe.on) kt_probe.name = (name_expr)
