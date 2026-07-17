#pragma once
#if defined(GC_PLATFORM)
static inline bool Ps2AssetExists(const char* theFileName) { return true; }
static inline void Ps2AssetNoteCreated(const char* theFileName) {}
#endif
