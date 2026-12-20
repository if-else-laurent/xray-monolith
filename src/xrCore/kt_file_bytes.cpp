// kt (#1114, Anomaly/GAMMA/Monolith): see kt_file_bytes.h
#include "stdafx.h"
#pragma hdrstop

#include "FS_internal.h"
#include "kt_file_bytes.h"

XRCORE_API int psKtEffectorCache = 1;

namespace
{
constexpr size_t kt_max_cached = 256 * 1024; // bigger files go past the cache

xrCriticalSection& kt_lock()
{
	static xrCriticalSection lock;
	return lock;
}

xr_map<xr_string, xr_vector<u8>>& kt_bytes()
{
	static xr_map<xr_string, xr_vector<u8>> bytes;
	return bytes;
}

u32 kt_hits = 0;   // under kt_lock
u32 kt_misses = 0; // files cached, under kt_lock
}

IReader* kt_cached_r_open(LPCSTR full_path)
{
	if (!psKtEffectorCache)
		return FS.r_open(full_path);

	xr_string key(full_path);
	for (char& c : key)
		c = (char)tolower((unsigned char)c);

	u8* copy = nullptr;
	size_t size = 0;
	u32 hits = 0;
	bool first = false;
	{
		xrCriticalSection::raii guard(&kt_lock());
		auto& bytes = kt_bytes();
		auto it = bytes.find(key);
		if (it == bytes.end())
		{
			IReader* F = FS.r_open(full_path);
			if (!F)
				return nullptr;
			if ((size_t)F->length() > kt_max_cached)
				return F;
			it = bytes.emplace(key, xr_vector<u8>()).first;
			it->second.resize((size_t)F->length()); // xr_vector has no iterator-range constructor
			if (F->length())
				CopyMemory(it->second.data(), F->pointer(), (size_t)F->length());
			FS.r_close(F);
			first = bytes.size() == 1;
			++kt_misses;
		}
		else
			hits = ++kt_hits;
		size = it->second.size();
		copy = xr_alloc<u8>(size ? size : 1);
		if (size)
			CopyMemory(copy, it->second.data(), size);
	}
	if (first)
		Msg("* [kt fxcache] kt_effector_cache 1: file bytes cached by path, first %s", full_path);
	if (hits == 100 || hits == 1000 || hits == 10000 || hits == 100000)
		Msg("* [kt fxcache] hits %u, files %u", hits, kt_misses);
	return xr_new<CTempReader>(copy, (int)size, 0); // ~CTempReader frees the copy
}
