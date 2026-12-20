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
ENGINE_API Settings g_settings = {TRUE, 8.f, {35.f, 10.f, 20.f, 10.f, 5.f, 5.f, 15.f}, 0.5f, 30.f, 100.f, 50.f, 64.f, 10.f, 4.f};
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

// kt (#772 step 6): the sets - sections of gamedata\configs\kt_priority.ltx (default, weak_cpu, weak_gpu, strong,
// measure; a section may take another as its parent, [strong]:default). A line missing keeps what was. Without the file
// the built-in numbers are the set "default".
ENGINE_API string64 g_preset = "default";
bool apply_preset(LPCSTR name)
{
	string_path path;
	FS.update_path(path, "$game_config$", "kt_priority.ltx");
	// without the file the set "default" is the built-in numbers: nothing to say (bench 10.12: a mod without the file)
	if (name && !xr_strcmp(name, "default") && !FS.exist(path))
		return false;
	if (!name || !name[0] || !FS.exist(path))
	{
		Msg("! [kt priority] no set %s: %s", name ? name : "", FS.exist(path) ? "an empty name" : "no configs\\kt_priority.ltx");
		return false;
	}
	CInifile ini(path, TRUE, TRUE, FALSE);
	if (!ini.section_exist(name))
	{
		Msg("! [kt priority] no set [%s] in kt_priority.ltx", name);
		return false;
	}
	auto take = [&](LPCSTR line, float& to) {
		if (ini.line_exist(name, line)) to = ini.r_float(name, line);
	};
	take("frame_ms", g_settings.frame_ms);
	take("unload_min_ms", g_settings.unload_min_ms);
	take("mandatory_m", g_settings.mandatory_m);
	take("ahead_m", g_settings.ahead_m);
	take("gap_m", g_settings.gap_m);
	take("offline_per_frame", g_settings.offline_per_frame);
	take("hold_s", g_settings.hold_s);
	take("physics_per_frame", g_settings.physics_per_frame);
	for (int c = 0; c < count; ++c)
	{
		string64 line;
		xr_sprintf(line, "share_%s", names[c]);
		take(line, g_settings.share[c]);
	}
	if (ini.line_exist(name, "online_per_frame")) g_kt_chunk.online_per_frame = ini.r_u32(name, "online_per_frame");
	take("ahead_budget", g_kt_chunk.ahead_budget); // the world's ceiling (step 5)
	xr_strcpy(g_preset, name);
	Msg("* [kt priority] set [%s]: frame %.1f ms, shares %.0f/%.0f/%.0f/%.0f/%.0f/%.0f/%.0f, %u online and %.0f offline a frame, "
	    "the world %.1f ms at most, %.0f physic objects a frame",
	    name, g_settings.frame_ms, g_settings.share[0], g_settings.share[1], g_settings.share[2], g_settings.share[3],
	    g_settings.share[4], g_settings.share[5], g_settings.share[6], g_kt_chunk.online_per_frame,
	    g_settings.offline_per_frame, g_kt_chunk.ahead_budget, g_settings.physics_per_frame);
	return true;
}

void read_keys(LPCSTR params)
{
	int on = 1;
	if (LPCSTR k = strstr(params, "-kt_priority ")) sscanf(k + 13, "%d", &on);
	g_settings.on = on != 0;
	// the built-in numbers, then the set (-kt_preset <name>, default "default"), then the keys over it
	g_settings.frame_ms = g_kt_chunk.spawn_budget;
	string64 preset = "default";
	if (LPCSTR k = strstr(params, "-kt_preset ")) sscanf(k + 11, "%63s", preset);
	apply_preset(preset);
	if (strstr(params, "-kt_spawn_budget ")) g_settings.frame_ms = g_kt_chunk.spawn_budget; // the old key, then the new
	if (LPCSTR k = strstr(params, "-kt_frame_budget "))
		sscanf(k + 17, "%f", &g_settings.frame_ms);
	if (LPCSTR k = strstr(params, "-kt_ahead_budget ")) sscanf(k + 17, "%f", &g_kt_chunk.ahead_budget);
	if (LPCSTR k = strstr(params, "-kt_online_per_frame ")) sscanf(k + 21, "%u", &g_kt_chunk.online_per_frame);
	if (LPCSTR k = strstr(params, "-kt_unload_min ")) sscanf(k + 15, "%f", &g_settings.unload_min_ms);
	if (LPCSTR k = strstr(params, "-kt_mandatory ")) sscanf(k + 14, "%f", &g_settings.mandatory_m);
	if (LPCSTR k = strstr(params, "-kt_ahead_ring ")) sscanf(k + 15, "%f", &g_settings.ahead_m);
	if (LPCSTR k = strstr(params, "-kt_gap ")) sscanf(k + 8, "%f", &g_settings.gap_m);
	if (LPCSTR k = strstr(params, "-kt_offline_per_frame ")) sscanf(k + 22, "%f", &g_settings.offline_per_frame);
	if (LPCSTR k = strstr(params, "-kt_online_hold ")) sscanf(k + 16, "%f", &g_settings.hold_s);
	if (LPCSTR k = strstr(params, "-kt_physics_per_frame ")) sscanf(k + 22, "%f", &g_settings.physics_per_frame);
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
	Msg("* [kt priority] physic objects: %.0f a frame at most into the client (0 - by the time budget only)",
	    g_settings.physics_per_frame);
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

// kt_budget_preset <name>: a set of kt_priority.ltx at once, on the way; the player's own commands may follow it
class CCC_KtPreset : public IConsole_Command
{
public:
	CCC_KtPreset(LPCSTR N) : IConsole_Command(N) {}
	virtual void Execute(LPCSTR args) { kt_prio::apply_preset(args); }
	virtual void Status(TStatus& S) { xr_strcpy(S, kt_prio::g_preset); }
	virtual void Info(TInfo& I) { xr_strcpy(I, "a set of configs\\kt_priority.ltx: default, weak_cpu, weak_gpu, strong, measure"); }
	virtual void Save(IWriter*) {} // a set is chosen by the key or by hand, not kept in user.ltx
};

// console: the frame budget and the shares change on the way (docs/world-priority.md 3.1)
void kt_priority_commands()
{
	CMD1(CCC_KtPreset, "kt_budget_preset");
	CMD4(CCC_Integer, "kt_priority", &kt_prio::g_settings.on, 0, 1);
	CMD4(CCC_Float, "kt_frame_budget", &kt_prio::g_settings.frame_ms, 0.f, 1000.f);
	CMD4(CCC_Float, "kt_unload_min", &kt_prio::g_settings.unload_min_ms, 0.f, 100.f);
	CMD4(CCC_Float, "kt_mandatory", &kt_prio::g_settings.mandatory_m, 0.f, 1000.f);
	CMD4(CCC_Float, "kt_ahead_ring", &kt_prio::g_settings.ahead_m, 0.f, 1000.f);
	CMD4(CCC_Float, "kt_offline_per_frame", &kt_prio::g_settings.offline_per_frame, 0.f, 100000.f);
	CMD4(CCC_Float, "kt_online_hold", &kt_prio::g_settings.hold_s, 0.f, 600.f);
	CMD4(CCC_Float, "kt_physics_per_frame", &kt_prio::g_settings.physics_per_frame, 0.f, 10000.f);
	// one command object each (CMD4 keeps one static object per place in the code)
	static string64 names[kt_prio::count];
	for (int c = 0; c < kt_prio::count; ++c)
	{
		xr_sprintf(names[c], "kt_share_%s", kt_prio::names[c]);
		Console->AddCommand(xr_new<CCC_Float>(names[c], &kt_prio::g_settings.share[c], 0.f, 100.f));
	}
}
