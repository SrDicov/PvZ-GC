#pragma once
#if defined(GC_PLATFORM)
static inline void GcIoLockAcquire(void) {}
static inline void GcIoLockRelease(void) {}
static inline int GcIoLockTryAcquire(void) { return 1; }
#endif
