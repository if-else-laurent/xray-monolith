// kt (#1114, Anomaly/GAMMA/Monolith): small game files read once per session. GAMMA's shoot effectors open
// ~8 .anm/.ppe from the archives on every shot (MapViewOfFile/UnmapViewOfFile each, wineserver calls under Wine);
// the bytes are kept by full path and handed out as a fresh reader, the callers parse them as before.
#pragma once

extern XRCORE_API int psKtEffectorCache; // console kt_effector_cache 0|1, 1 by default

// A reader over a private copy of the file's bytes (r_close / xr_delete frees it), or what FS.r_open gives when
// the cache is off, the file is over 256 KB or absent (nullptr).
XRCORE_API IReader* kt_cached_r_open(LPCSTR full_path);
