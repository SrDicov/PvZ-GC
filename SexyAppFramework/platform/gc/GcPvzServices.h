#pragma once
#ifdef GC_PLATFORM

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Boot-time services for the PvZ GameCube/Wii build: detects boot device
// (DVD / SD / USB / host), mounts filesystems, and decides where persistent
// data lives and where assets are read from. No IOP reboot, no IRX loading.
//
// theArgv0 is the boot path (argv[0]). On HBC it's typically "sd:/apps/..." or
// "usb:/...". On a disc it is "dvd:/...". On wiiload dev it is "host:/...".

void GcPvzInitServices(const char* theArgv0);

// Prefix ending in '/' (or empty for cwd) where all persistent WRITES go.
const char* GcGetSavePrefix(void);

// Prefix prepended to relative asset READ paths. "" on SD/USB/host (assets
// live in the current directory). On a disc boot it is "game:/".
const char* GcGetResourcePrefix(void);

// True if audio (AX) is available — always true on GameCube/Wii.
bool GcAudioAvailable(void);

#ifdef __cplusplus
}
#endif

#endif // GC_PLATFORM
