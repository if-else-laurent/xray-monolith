#pragma once

// kt (#1143, Anomaly/GAMMA/Monolith): a diagnostic of the action planners (a stalker's brain and the scripts' planners).
// With the key -kt_brain_log <ms> every step of a planner longer than <ms> is told to the log by name:
//   * [kt brain] <frame> d<depth> <kind> <name> <ms> ms
// kind: solve (the planner's search, the evaluators inside it; name = the planner's object), init/exec/final (an action,
// a nested planner inside an action's exec), eval (one property evaluator). The inner steps come first; the deepest
// named step is where the time went. Without the key nothing is timed (one compare per step).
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

	KtBrainProbe(LPCSTR k, LPCSTR n) : kind(k), name(n), start(0), on(threshold_ms() > 0.f)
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
