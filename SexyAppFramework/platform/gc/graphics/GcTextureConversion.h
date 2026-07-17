#pragma once
#ifdef GC_PLATFORM

#include <gctypes.h>
#include <ogc/gx.h>

namespace Sexy {
    class MemoryImage;
}

struct GcTextureInfo {
    int width, height;
    u32 format;
    u8* data;
    int dataSize;
    u32 tlutFormat;
    u16* tlutData;
    int tlutSize;
    u8 minLod, maxLod;
    u8 lodBias;
    u8 wrapS, wrapT;
    u8 magFilter, minFilter;
};

void GcConvertImageToGXFormat(Sexy::MemoryImage* theImage, GcTextureInfo* outInfo);
void GcGenerateMipmaps(GcTextureInfo* texInfo);
void GcInitTextureObj(GXTexObj* obj, const GcTextureInfo* info);

#endif