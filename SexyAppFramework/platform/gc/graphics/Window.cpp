#include <gccore.h>
#include <ogc/system.h>
#include <ogc/video.h>
#include <ogc/console.h>
#include <ogc/usbstorage.h>
#include <ogc/isfs.h>
#include <ogc/dvd.h>
#include <ogc/mutex.h>
#include <ogc/lwp.h>
#include <fat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>

#include "SexyAppBase.h"
#include "graphics/Graphics.h"
#include "graphics/NativeDisplay.h"
#include "graphics/GLInterface.h"

#include "../GcPvzServices.h"

using namespace Sexy;

static GXRModeObj *rmode = NULL;

extern "C" void GcVideoInit()
{
    VIDEO_Init();
    rmode = VIDEO_GetPreferredMode(NULL);

    // Try 480p on component; fall back to 480i/576i otherwise
    if (VIDEO_HaveComponentCable())
        rmode = &TVNtsc480Prog;

    void *fb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(rmode));
    
    VIDEO_Configure(rmode);
    VIDEO_SetNextFramebuffer(fb);
    VIDEO_SetBlack(FALSE);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    if (rmode->viTVMode & VI_NON_INTERLACE)
        VIDEO_WaitVSync();

    // Initialize GX
    #define DEFAULT_FIFO_SIZE (256*1024)
    void *gp_fifo = memalign(32, DEFAULT_FIFO_SIZE);
    memset(gp_fifo, 0, DEFAULT_FIFO_SIZE);
    GX_Init(gp_fifo, DEFAULT_FIFO_SIZE);
    GX_SetDispCopyDst(rmode->fbWidth, rmode->efbHeight);
    GX_SetDispCopySrc(0, 0, rmode->fbWidth, rmode->efbHeight);
    GX_SetCopyFilter(rmode->aa, rmode->sample_pattern, GX_TRUE, rmode->vfilter);
    GX_SetFieldMode(rmode->field_rendering, ((rmode->viHeight == 2 * rmode->xfbHeight) ? GX_ENABLE : GX_DISABLE));
    if (rmode->aa)
        GX_SetPixelFmt(GX_PF_RGB565_Z16, GX_ZC_LINEAR);
    else
        GX_SetPixelFmt(GX_PF_RGB8_Z24, GX_ZC_LINEAR);

    GX_CopyDisp(fb, GX_TRUE);
    GX_Flush();
}

extern "C" void GcVideoFlip(void *fb)
{
    GX_DrawDone();
    VIDEO_SetNextFramebuffer(fb);
    VIDEO_Flush();
    VIDEO_WaitVSync();
}

namespace Sexy
{
    // Creates the GLInterface backend for GameCube/Wii and initializes video.
    GLInterface* CreateGameDisplay(SexyAppBase* theApp)
    {
        GcVideoInit();
        return new GLInterface(theApp);
    }
}

void SexyAppBase::MakeWindow()
{
    mGLInterface = CreateGameDisplay(this);
}
