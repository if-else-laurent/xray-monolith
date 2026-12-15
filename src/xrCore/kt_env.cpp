#include "stdafx.h"
#pragma hdrstop

// kt [kt] #925: see kt_env.h.

#include "kt_env.h"

namespace
{
// The command line in lower case, read once. A fixed buffer: this may run before the memory
// manager of the engine is up. Keys past its end are not seen.
char s_command_line[8192];
bool s_command_line_read = false;

const char* command_line()
{
	if (!s_command_line_read)
	{
		const char* const raw = GetCommandLineA();
		size_t i = 0;
		for (; raw && raw[i] && i + 1 < sizeof(s_command_line); ++i)
		{
			const char c = raw[i];
			s_command_line[i] = (c >= 'A' && c <= 'Z') ? char(c - 'A' + 'a') : c;
		}
		s_command_line[i] = 0;
		s_command_line_read = true;
	}
	return s_command_line;
}

bool is_space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '"'; }

// Where the key starts as a whole word, or nullptr. The key is in lower case.
const char* find_key(const char* key)
{
	const char* const line = command_line();
	const size_t length = strlen(key);
	if (!length)
		return nullptr;
	for (const char* at = strstr(line, key); at; at = strstr(at + 1, key))
	{
		const bool starts = at == line || is_space(at[-1]);
		const char after = at[length];
		// "-kt_wine_no:" ends in ':', what follows is its value
		const bool ends = key[length - 1] == ':' || after == 0 || is_space(after);
		if (starts && ends)
			return at;
	}
	return nullptr;
}

int s_under_wine = -1;
} // namespace

namespace kt
{
bool under_wine()
{
	if (s_under_wine < 0)
	{
		HMODULE const ntdll = GetModuleHandleA("ntdll.dll");
		s_under_wine = (ntdll && GetProcAddress(ntdll, "wine_get_version")) ? 1 : 0;
	}
	return s_under_wine == 1;
}

bool param(const char* key)
{
	char lower[128];
	size_t i = 0;
	for (; key && key[i] && i + 1 < sizeof(lower); ++i)
		lower[i] = (key[i] >= 'A' && key[i] <= 'Z') ? char(key[i] - 'A' + 'a') : key[i];
	lower[i] = 0;
	return find_key(lower) != nullptr;
}

bool wine()
{
	return under_wine() && !param("-kt_nowine");
}

bool wine(const char* fix)
{
	if (!wine())
		return false;
	const char* at = find_key("-kt_wine_no:");
	if (!at || !fix || !fix[0])
		return true;
	at += strlen("-kt_wine_no:");
	const size_t length = strlen(fix);
	// a list of names separated by commas, up to the next space
	while (*at && !is_space(*at))
	{
		const char* end = at;
		while (*end && *end != ',' && !is_space(*end))
			++end;
		if (size_t(end - at) == length && 0 == strncmp(at, fix, length))
			return false;
		at = *end == ',' ? end + 1 : end;
	}
	return true;
}

void log_env()
{
	if (!under_wine())
	{
		Msg("* kt: not under wine, module wine is off");
		return;
	}

	typedef const char*(__cdecl* version_type)();
	typedef void(__cdecl* host_type)(const char** sysname, const char** release);
	HMODULE const ntdll = GetModuleHandleA("ntdll.dll");
	version_type const version = (version_type)GetProcAddress(ntdll, "wine_get_version");
	host_type const host = (host_type)GetProcAddress(ntdll, "wine_get_host_version");
	const char* sysname = "?";
	const char* release = "?";
	if (host)
		host(&sysname, &release);

	string512 on = "";
	string512 off = "";
	for (const char* fix : wine_fixes)
	{
		char* const list = wine(fix) ? on : off;
		if (list[0])
			xr_strcat(list, sizeof(on), " ");
		xr_strcat(list, sizeof(on), fix);
	}
	Msg("* kt: wine %s (%s %s), module wine %s: on [%s], off [%s]", version ? version() : "?",
	    sysname ? sysname : "?", release ? release : "?", wine() ? "on" : "off (-kt_nowine)", on, off);
}
} // namespace kt
