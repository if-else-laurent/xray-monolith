#include "stdafx.h"
#include "kt_priority.h"
#include "IGame_Level.h"
#include "xr_object_list.h"
#include "xr_ioconsole.h"
#include "xr_ioc_cmd.h"

// kt (Anomaly/GAMMA/Monolith, #772 step 3): the priority core, see kt_priority.h

namespace kt_prio
{
// the shares are the scheme's, "approximate until the stand" (the user, 08.12): living 35, hazards 10, items 20,
// physics 10, lights 5, sound 5, world 15
ENGINE_API Settings g_settings = {TRUE, 8.f, {35.f, 10.f, 20.f, 10.f, 5.f, 5.f, 15.f}, 0.5f, 30.f, 100.f, 50.f, 64.f, 10.f};
ENGINE_API const char* names[count] = {"living", "hazards", "items", "physics", "lights", "sound", "world"};
ENGINE_API KeyOf g_key_of = nullptr;

static Account s_now = {}, s_last = {};

static void roll()
{
	if (s_now.frame == Device.dwFrame)
		return;
	s_last = s_now;
	ZeroMemory(&s_now, sizeof(s_now));
	s_now.frame = Device.dwFrame;
}

void read_keys(LPCSTR params)
{
	int on = 1;
	if (LPCSTR k = strstr(params, "-kt_priority ")) sscanf(k + 13, "%d", &on);
	g_settings.on = on != 0;
	// the old key is an override of the frame budget, the new one wins over it
	g_settings.frame_ms = g_kt_chunk.spawn_budget;
	if (LPCSTR k = strstr(params, "-kt_frame_budget "))
		sscanf(k + 17, "%f", &g_settings.frame_ms);
	if (LPCSTR k = strstr(params, "-kt_unload_min ")) sscanf(k + 15, "%f", &g_settings.unload_min_ms);
	if (LPCSTR k = strstr(params, "-kt_mandatory ")) sscanf(k + 14, "%f", &g_settings.mandatory_m);
	if (LPCSTR k = strstr(params, "-kt_ahead_ring ")) sscanf(k + 15, "%f", &g_settings.ahead_m);
	if (LPCSTR k = strstr(params, "-kt_gap ")) sscanf(k + 8, "%f", &g_settings.gap_m);
	if (LPCSTR k = strstr(params, "-kt_offline_per_frame ")) sscanf(k + 22, "%f", &g_settings.offline_per_frame);
	if (LPCSTR k = strstr(params, "-kt_online_hold ")) sscanf(k + 16, "%f", &g_settings.hold_s);
	for (int c = 0; c < count; ++c)
	{
		string64 key;
		xr_sprintf(key, "-kt_share_%s ", names[c]);
		if (LPCSTR k = strstr(params, key)) sscanf(k + xr_strlen(key), "%f", &g_settings.share[c]);
	}
	if (!g_settings.on)
	{
		Msg("* [kt priority] off (-kt_priority 0): the budgets work as before the core");
		return;
	}
	Msg("* [kt priority] one frame budget %.1f ms for what enters, by shares living %.0f, hazards %.0f, items %.0f, physics "
	    "%.0f, lights %.0f, sound %.0f, world %.0f %%; leaving from what is left, %.1f ms at least; past the budget - an enemy "
	    "within %.0f m; models read ahead %.0f m past the radius; radii of the living %.0f m apart at least",
	    g_settings.frame_ms, g_settings.share[living], g_settings.share[hazards], g_settings.share[items],
	    g_settings.share[physics], g_settings.share[lights], g_settings.share[sound], g_settings.share[world],
	    g_settings.unload_min_ms, g_settings.mandatory_m, g_settings.ahead_m, g_settings.gap_m);
	Msg("* [kt priority] going offline: %.0f an update at most, the least important first; online for %.0f s at least",
	    g_settings.offline_per_frame, g_settings.hold_s);
}

bool active() { return g_kt_chunk.active && g_settings.on && g_settings.frame_ms > 0.f; }

float allowance(Collection c, int pass)
{
	roll();
	const float total = s_now.ms[0] + s_now.ms[1] + s_now.ms[2] + s_now.ms[3] + s_now.ms[4] + s_now.ms[5] + s_now.ms[6];
	if (pass == 2)
		return g_settings.frame_ms - total;
	return _min(g_settings.frame_ms * g_settings.share[c] * .01f - s_now.ms[c], g_settings.frame_ms - total);
}

void spend(Collection c, float ms, u32 objects)
{
	roll();
	s_now.ms[c] += ms;
	s_now.n[c] += objects;
}

float spent()
{
	roll();
	return s_now.ms[0] + s_now.ms[1] + s_now.ms[2] + s_now.ms[3] + s_now.ms[4] + s_now.ms[5] + s_now.ms[6];
}

float unload_allowance()
{
	if (g_kt_destroy_budget_ms > 0.f)
		return g_kt_destroy_budget_ms; // -kt_destroy_budget / console kt_destroy_budget: fixed, as before the core
	roll();
	float in_last = 0.f;
	for (int c = 0; c < count; ++c)
		in_last += s_last.ms[c];
	const float in = _max(spent(), in_last);
	return _max(g_settings.unload_min_ms, g_settings.frame_ms - in - s_now.unload_ms);
}

void unload_spent(float ms, u32 objects)
{
	roll();
	s_now.unload_ms += ms;
	s_now.unload_n += objects;
}

const Account& account()
{
	roll();
	return s_now;
}
void deferred(Collection c)
{
	roll();
	s_now.deferred[c]++;
}
void mandatory_one()
{
	roll();
	s_now.mandatory++;
}

// A-Life's count is its own: its update may run on the game thread (seqParallel), the spawns' account is the main
// thread's
static u32 s_online_frame = u32(-1), s_online_n[count];
static void online_roll()
{
	if (s_online_frame == Device.dwFrame)
		return;
	s_online_frame = Device.dwFrame;
	ZeroMemory(s_online_n, sizeof(s_online_n));
}
void online_counted(Collection c)
{
	online_roll();
	s_online_n[c]++;
}
u32 count_allowance(Collection c, int pass)
{
	const u32 per_frame = g_kt_chunk.online_per_frame;
	if (!per_frame)
		return u32(-1);
	online_roll();
	u32 total = 0;
	for (int i = 0; i < count; ++i)
		total += s_online_n[i];
	if (total >= per_frame)
		return 0;
	if (pass == 2)
		return per_frame - total;
	// at least one a frame for a collection that has a share at all, so a small share does not stand
	const u32 own = g_settings.share[c] > 0.f ? _max(1u, u32(per_frame * g_settings.share[c] * .01f + .5f)) : 0u;
	return own > s_online_n[c] ? _min(own - s_online_n[c], per_frame - total) : 0u;
}

// a section's cost: a moving average of what its spawns took (1/4 of the new one); a section first seen counts at once
static xr_map<const void*, std::pair<shared_str, float>> s_cost;
float cost(const shared_str& section)
{
	auto it = s_cost.find(section._get());
	return it == s_cost.end() ? 0.f : it->second.second;
}
void cost_seen(const shared_str& section, float ms)
{
	if (!section.size())
		return;
	auto it = s_cost.find(section._get());
	if (it == s_cost.end())
		s_cost.emplace(section._get(), std::make_pair(section, ms));
	else
		it->second.second += (ms - it->second.second) * .25f;
}
}

// console: the frame budget and the shares change on the way (docs/world-priority.md 3.1)
void kt_priority_commands()
{
	CMD4(CCC_Integer, "kt_priority", &kt_prio::g_settings.on, 0, 1);
	CMD4(CCC_Float, "kt_frame_budget", &kt_prio::g_settings.frame_ms, 0.f, 1000.f);
	CMD4(CCC_Float, "kt_unload_min", &kt_prio::g_settings.unload_min_ms, 0.f, 100.f);
	CMD4(CCC_Float, "kt_mandatory", &kt_prio::g_settings.mandatory_m, 0.f, 1000.f);
	CMD4(CCC_Float, "kt_ahead_ring", &kt_prio::g_settings.ahead_m, 0.f, 1000.f);
	CMD4(CCC_Float, "kt_offline_per_frame", &kt_prio::g_settings.offline_per_frame, 0.f, 100000.f);
	CMD4(CCC_Float, "kt_online_hold", &kt_prio::g_settings.hold_s, 0.f, 600.f);
	// one command object each (CMD4 keeps one static object per place in the code)
	static string64 names[kt_prio::count];
	for (int c = 0; c < kt_prio::count; ++c)
	{
		xr_sprintf(names[c], "kt_share_%s", kt_prio::names[c]);
		Console->AddCommand(xr_new<CCC_Float>(names[c], &kt_prio::g_settings.share[c], 0.f, 100.f));
	}
}
