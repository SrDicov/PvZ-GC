#ifndef __GC_TEXTURE_CONVERSION_H__
#define __GC_TEXTURE_CONVERSION_H__

#include <ogc/gx.h>

// Maps a PS2-style pixel format enum (see graphics/GLInterface.h) to a GX
// texture format. The GLInterface uses these to choose GX_InitTexObj format.

namespace Sexy
{
    enum PixelFormat; // forward decl from GLInterface.h

    // Returns the GX texture format for the given logical pixel format.
    u8 GcPixelFormatToGX(PixelFormat fmt);
}

#endif // __GC_TEXTURE_CONVERSION_H__
