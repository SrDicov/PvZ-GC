#include <ogc/pad.h>

#include <ogc/system.h>
#include <gccore.h>
#include <math.h>
#include <string.h>

#include "SexyAppBase.h"
#include "graphics/GLInterface.h"
#include "misc/KeyCodes.h"
#include "widget/WidgetManager.h"

using namespace Sexy;

static float sCursorX = 320.0f;
static float sCursorY = 240.0f;
static bool  sPadReady = false;
static unsigned short sPrevHeld = 0;

static bool sUseWpad = false;

// Read by GLInterface::Redraw to overlay the software cursor each frame.
extern "C" void GcGetCursorPos(float& x, float& y) { x = sCursorX; y = sCursorY; }

// Draw a small filled quad as the pointer (GX immediate mode).
extern "C" void GcDrawCursor(float x, float y)
{
    GX_SetTevOp(GX_TEVSTAGE0, GX_PASSCLR);
    GX_ClearVtxDesc();
    GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
    float s = 8.0f;
    GXColor c = {255, 255, 255, 255};
    // Use GX_Color4u8 directly in vertex submission instead of per-vertex; here
    // we push white vertices for the arrow.
    (void)c;
    GLVertex v[4] = {
        { {x},           {y},           {0}, {0xFFFFFFFF}, {0},{0} },
        { {x + s*0.7f},  {y + s},       {0}, {0xFFFFFFFF}, {0},{0} },
        { {x + s*0.3f},  {y + s*0.7f},  {0}, {0xFFFFFFFF}, {0},{0} },
        { {x},           {y},           {0}, {0xFFFFFFFF}, {0},{0} },
    };
    GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
    for (int i = 0; i < 4; i++)
    {
        GX_Position3f32(v[i].sx, v[i].sy, v[i].sz);
        GX_Color4u8(255, 255, 255, 255);
    }
    GX_End();
    GX_SetTevOp(GX_TEVSTAGE0, GX_MODULATE);
    GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
}



static void SendMouseMove(SexyAppBase* app, int x, int y)
{
    if (!app->mMouseIn) app->mMouseIn = true;
    int rx = x, ry = y;
    app->mWidgetManager->RemapMouse(rx, ry);
    app->mLastUserInputTick = app->mLastTimerTime;
    app->mWidgetManager->MouseMove(rx, ry);
}

static void SendMouseButton(SexyAppBase* app, int x, int y, int button, bool down)
{
    int rx = x, ry = y;
    app->mWidgetManager->RemapMouse(rx, ry);
    app->mLastUserInputTick = app->mLastTimerTime;
    app->mWidgetManager->MouseMove(rx, ry);
    if (down) app->mWidgetManager->MouseDown(rx, ry, button);
    else app->mWidgetManager->MouseUp(rx, ry, button);
}

static void SendKey(SexyAppBase* app, KeyCode key, bool down)
{
    app->mLastUserInputTick = app->mLastTimerTime;
    if (down) app->mWidgetManager->KeyDown(key);
    else app->mWidgetManager->KeyUp(key);
}

void SexyAppBase::InitInput()
{
    PAD_Init();
    sUseWpad = false;
    sPadReady = true;
}

bool SexyAppBase::StartTextInput(std::string&) { return false; }
void SexyAppBase::StopTextInput() {}

bool SexyAppBase::ProcessDeferredMessages(bool)
{
    if (!mWidgetManager) return false;
    if (!sPadReady) return false;

    const float screenW = 640.0f;
    const float screenH = 480.0f;
    float dx = 0.0f, dy = 0.0f;
    unsigned short held = 0, pressed = 0, released = 0;

    // --- GameCube controller ---
    PAD_ScanPads();
    u16 gcHeld = PAD_ButtonsHeld(0);
    u16 gcDown = PAD_ButtonsDown(0);

    if (gcHeld != 0 || gcDown != 0 || PAD_StickX(0) != 0 || PAD_StickY(0) != 0)
    {
        sUseWpad = false;
        
        float lx = PAD_StickX(0) / 128.0f;
        float ly = -PAD_StickY(0) / 128.0f;
        
        if (fabsf(lx) < 0.18f) lx = 0.0f;
        if (fabsf(ly) < 0.18f) ly = 0.0f;
        
        float step = 3.0f;
        float stepY = step * (screenH / screenW);
        dx += lx * fabsf(lx) * step;
        dy += ly * fabsf(ly) * stepY;
        if (gcHeld & PAD_BUTTON_LEFT)  dx -= 3.0f;
        if (gcHeld & PAD_BUTTON_RIGHT) dx += 3.0f;
        if (gcHeld & PAD_BUTTON_UP)    dy -= 3.0f * (screenH/screenW);
        if (gcHeld & PAD_BUTTON_DOWN)  dy += 3.0f * (screenH/screenW);

        // Map GC buttons to our button bitmask layout
        if (gcHeld & PAD_BUTTON_A)     held |= 0x4000; // CROSS
        if (gcHeld & PAD_BUTTON_B)     held |= 0x8000; // SQUARE
        if (gcHeld & PAD_BUTTON_X)     held |= 0x1000; // TRIANGLE
        if (gcHeld & PAD_BUTTON_Y)     held |= 0x2000; // CIRCLE
        if (gcHeld & PAD_BUTTON_START) held |= 0x0008; // START
        if (gcHeld & PAD_TRIGGER_Z)    held |= 0x0001; // SELECT
        if (gcHeld & PAD_BUTTON_UP)    held |= 0x0010;
        if (gcHeld & PAD_BUTTON_DOWN)  held |= 0x0040;
        if (gcHeld & PAD_BUTTON_LEFT)  held |= 0x0080;
        if (gcHeld & PAD_BUTTON_RIGHT) held |= 0x0020;

        pressed = held & ~sPrevHeld;
        released = sPrevHeld & ~held;
    }



    sPrevHeld = held;

    if (dx != 0.0f || dy != 0.0f)
    {
        sCursorX += dx; sCursorY += dy;
        if (sCursorX < 0) sCursorX = 0; if (sCursorX > screenW-1) sCursorX = screenW-1;
        if (sCursorY < 0) sCursorY = 0; if (sCursorY > screenH-1) sCursorY = screenH-1;
        SendMouseMove(this, (int)sCursorX, (int)sCursorY);
    }

    if (pressed & 0x4000) SendMouseButton(this, (int)sCursorX, (int)sCursorY, 1, true);
    if (released & 0x4000) SendMouseButton(this, (int)sCursorX, (int)sCursorY, 1, false);
    if (pressed & 0x8000) SendMouseButton(this, (int)sCursorX, (int)sCursorY, -1, true);
    if (released & 0x8000) SendMouseButton(this, (int)sCursorX, (int)sCursorY, -1, false);

    struct KeyMap { unsigned short b; KeyCode k; };
    static const KeyMap kMaps[] = {
        {0x0010, KEYCODE_UP}, {0x0040, KEYCODE_DOWN}, {0x0080, KEYCODE_LEFT}, {0x0020, KEYCODE_RIGHT},
        {0x2000, KEYCODE_ESCAPE}, {0x1000, KEYCODE_ESCAPE}, {0x0008, KEYCODE_RETURN}, {0x0001, KEYCODE_TAB}
    };
    for (unsigned i = 0; i < sizeof(kMaps)/sizeof(kMaps[0]); i++)
    {
        if (pressed & kMaps[i].b) SendKey(this, kMaps[i].k, true);
        if (released & kMaps[i].b) SendKey(this, kMaps[i].k, false);
    }

    if (pressed || released || dx != 0.0f || dy != 0.0f)
        mLastUserInputTick = mLastTimerTime;

    return false;
}
