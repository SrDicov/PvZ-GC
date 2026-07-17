#include <stdio.h>
#include <sys/stat.h>
#include <string.h>
#include <ogc/system.h>

#include "LawnApp.h"
#include "Resources.h"
#include "Sexy.TodLib/TodStringFile.h"
#include "GcPvzServices.h"
#include "GcTrace.h"

using namespace Sexy;

// Function-pointer globals declared extern in LawnApp.h.
bool (*gAppCloseRequest)()        = nullptr;
bool (*gAppHasUsedCheatKeys)()    = nullptr;
SexyString (*gGetCurrentLevelName)() = nullptr;

static void EnsureBlankTga()
{
    // [GC] libogc mkdir can hang if no default device is present or fat initialization is missing.
    // We'll skip creating a blank.tga here and assume it's in the pak or not strictly needed to boot.
}

int main(int argc, char** argv)
{
    SYS_STDIO_Report(true);
    printf("[PvZ GC] --- BOOT START ---\n");
    const char* aArgv0 = (argc > 0 && argv != NULL && argv[0] != NULL) ? argv[0] : "";

    GcTrace(GC_TRACE_BOOT_MAIN);

    GcPvzInitServices(aArgv0);
    Sexy::SetAppDataFolder(GcGetSavePrefix());
    GcTrace(GC_TRACE_BOOT_SERVICES);

    EnsureBlankTga();
    GcTrace(GC_TRACE_BOOT_BLANKTGA);

    TodStringListSetColors(gLawnStringFormats, gLawnStringFormatCount);
    gGetCurrentLevelName    = LawnGetCurrentLevelName;
    gAppCloseRequest        = LawnGetCloseRequest;
    gAppHasUsedCheatKeys    = LawnHasUsedCheatKeys;
    gExtractResourcesByName = Sexy::ExtractResourcesByName;

    gLawnApp = new LawnApp();
    GcTrace(GC_TRACE_BOOT_LAWNAPP);
    gLawnApp->Init();
    GcTrace(GC_TRACE_INIT_DONE);
    gLawnApp->Start();
    gLawnApp->Shutdown();
    delete gLawnApp;

    return 0;
}
