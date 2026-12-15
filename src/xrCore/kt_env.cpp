#include "stdafx.h"
#pragma hdrstop

// kt [kt] #925: see kt_env.h.

#include "kt_env.h"

namespace
{
// The command line in lower case, read once: GetCommandLineA() and then the lines of
// commandline.txt, the same file and the same two places Core reads it from into Core.Params
// (xrCore.cpp: <bin>\..\commandline.txt, else <working dir>\commandline.txt) - our tools put
// the keys there. Quotes are dropped, so -kt_wine_no:"flush,dinput" reads as without them.
// A fixed buffer and no CRT streams: this may run before the memory manager of the engine is up.
// Keys past its end are not seen; log_env() says so.
char s_command_line[16384];
bool s_command_line_read = false;
bool s_command_line_cut = false;
bool s_command_file = false;

void append(size_t& at, const char* text, size_t length)
{
	for (size_t i = 0; i < length && text[i]; ++i)
	{
		if (at + 1 >= sizeof(s_command_line))
		{
			s_command_line_cut = true;
			break;
		}
		char c = text[i];
		if (c == '"')
			continue;
		if (c == '\r' || c == '\n')
			c = ' ';
		s_command_line[at++] = (c >= 'A' && c <= 'Z') ? char(c - 'A' + 'a') : c;
	}
	s_command_line[at] = 0;
}

// Appends commandline.txt of this folder if it is there.
bool append_file(size_t& at, const char* folder, const char* tail)
{
	char path[MAX_PATH * 2];
	if (!folder[0] || strlen(folder) + strlen(tail) + 1 >= sizeof(path))
		return false;
	strcpy_s(path, folder);
	strcat_s(path, tail);
	HANDLE const file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
	                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (file == INVALID_HANDLE_VALUE)
		return false;
	append(at, " ", 1);
	char chunk[4096];
	DWORD read = 0;
	while (ReadFile(file, chunk, sizeof(chunk), &read, nullptr) && read)
		append(at, chunk, read);
	CloseHandle(file);
	return true;
}

const char* command_line()
{
	if (!s_command_line_read)
	{
		s_command_line_read = true;
		size_t at = 0;
		const char* const raw = GetCommandLineA();
		if (raw)
			append(at, raw, strlen(raw));

		// the folder of the module holding this code: bin, as Core.ApplicationPath
		char bin[MAX_PATH] = "";
		HMODULE self = nullptr;
		if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
		                       reinterpret_cast<LPCSTR>(&command_line), &self) &&
		    GetModuleFileNameA(self, bin, sizeof(bin)))
		{
			if (char* const slash = strrchr(bin, '\\'))
				slash[1] = 0;
		}
		else
			bin[0] = 0;
		char working[MAX_PATH] = "";
		if (!GetCurrentDirectoryA(sizeof(working), working))
			working[0] = 0;
		s_command_file = append_file(at, bin, "..\\commandline.txt") || append_file(at, working, "\\commandline.txt");
	}
	return s_command_line;
}

bool is_space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

// Where the key starts as a whole word at or after from, or nullptr. The key is in lower case.
const char* find_key(const char* key, const char* from = nullptr)
{
	const char* const line = command_line();
	const size_t length = strlen(key);
	if (!length)
		return nullptr;
	for (const char* at = strstr(from ? from : line, key); at; at = strstr(at + 1, key))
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
	if (!fix || !fix[0])
		return true;
	const char* const key = "-kt_wine_no:";
	const size_t length = strlen(fix);
	// every -kt_wine_no: counts; each holds names separated by commas, up to the next space
	for (const char* at = find_key(key); at; at = find_key(key, at + 1))
	{
		const char* name = at + strlen(key);
		while (*name && !is_space(*name))
		{
			const char* end = name;
			while (*end && *end != ',' && !is_space(*end))
				++end;
			if (size_t(end - name) == length && 0 == strncmp(name, fix, length))
				return false;
			name = *end == ',' ? end + 1 : end;
		}
	}
	return true;
}

void log_env()
{
	if (!under_wine())
	{
		Msg("* kt: not under wine, module wine is off");
		if (s_command_line_cut)
			Msg("! kt: the command line and commandline.txt are longer than %u bytes, keys past that are not seen",
			    unsigned(sizeof(s_command_line) - 1));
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
	Msg("* kt: keys read from the command line%s", s_command_file ? " and commandline.txt" : "");
	if (s_command_line_cut)
		Msg("! kt: the command line and commandline.txt are longer than %u bytes, keys past that are not seen",
		    unsigned(sizeof(s_command_line) - 1));
}
} // namespace kt
