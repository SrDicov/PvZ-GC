#pragma once
#ifdef GC_PLATFORM

#ifdef __cplusplus
extern "C" {
#endif

typedef enum
{
    GC_TRACE_BOOT_MAIN = 0,
    GC_TRACE_BOOT_SIF,
    GC_TRACE_BOOT_IOP,
    GC_TRACE_BOOT_BLANKTGA,
    GC_TRACE_BOOT_LAWNAPP,
    GC_TRACE_BOOT_SERVICES,
    GC_TRACE_INIT_SEXY,
    GC_TRACE_INIT_LOG,
    GC_TRACE_INIT_RESXML,
    GC_TRACE_INIT_GROUP,
    GC_TRACE_INIT_DONE,
    GC_TRACE_FRAME_DRAW,
    GC_TRACE_FRAME_DRAWDONE,
    GC_TRACE_FRAME_REDRAW,
    GC_TRACE_FRAME_GS,
    GC_TRACE_MAINLOOP,
    GC_TRACE_FIRST_UPDATE,
    GC_TRACE_FIRST_UPDATE_DONE,
    GC_TRACE_LOAD_LOADERBAR,
    GC_TRACE_LOAD_STRINGS,
    GC_TRACE_LOAD_COUNTTASKS,
    GC_TRACE_LOAD_IMAGES,
    GC_TRACE_LOAD_FONTS,
    GC_TRACE_LOAD_MUSICINIT,
    GC_TRACE_LOAD_SYSTEMS,
    GC_TRACE_LOAD_REANIMCACHE,
    GC_TRACE_LOAD_TRAILS,
    GC_TRACE_LOAD_PARTICLES,
    GC_TRACE_LOAD_PURGE,
    GC_TRACE_LOAD_PRELOAD,
    GC_TRACE_LOAD_SOUNDS,
    GC_TRACE_LOAD_DONE,
    GC_TRACE_COUNT
} GcTracePoint;
// We use macros to avoid undefined symbols in LawnApp.cpp
#include <stdio.h>
#define GcTrace(x) printf("[GC TRACE] %d\n", (int)(x))
#define GcTraceBeat() printf("[GC BEAT]\n")
#define GcTracePoint(x) printf("[GC POINT] %s\n", x)

#ifdef __cplusplus
}
#endif

#endif // GC_PLATFORM
#define GcTraceMainBeat() printf("[GC MAIN BEAT]\n")
