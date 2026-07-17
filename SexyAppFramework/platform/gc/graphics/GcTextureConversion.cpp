#include "GcTextureConversion.h"
#include "graphics/MemoryImage.h"
#include <gccore.h>
#include <ogc/gx.h>
#include <malloc.h>
#include <string.h>
#include <stdlib.h>

static void GcQuantizeMedianCut(uint32_t* pixels, int count, uint16_t* outPalette, int paletteSize) {
    typedef struct { uint32_t* data; int count; int r0, r1, g0, g1, b0, b1; } Box;
    Box boxes[256];
    int boxCount = 1;
    boxes[0].data = (uint32_t*)memalign(32, count * sizeof(uint32_t));
    memcpy(boxes[0].data, pixels, count * sizeof(uint32_t));
    boxes[0].count = count;
    boxes[0].r0 = boxes[0].g0 = boxes[0].b0 = 255;
    boxes[0].r1 = boxes[0].g1 = boxes[0].b1 = 0;
    for (int i = 0; i < count; i++) {
        int r = (pixels[i] >> 16) & 0xFF;
        int g = (pixels[i] >> 8) & 0xFF;
        int b = pixels[i] & 0xFF;
        if (r < boxes[0].r0) boxes[0].r0 = r;
        if (r > boxes[0].r1) boxes[0].r1 = r;
        if (g < boxes[0].g0) boxes[0].g0 = g;
        if (g > boxes[0].g1) boxes[0].g1 = g;
        if (b < boxes[0].b0) boxes[0].b0 = b;
        if (b > boxes[0].b1) boxes[0].b1 = b;
    }

    while (boxCount < paletteSize) {
        int bestBox = -1, bestRange = -1;
        for (int i = 0; i < boxCount; i++) {
            int rRange = boxes[i].r1 - boxes[i].r0;
            int gRange = boxes[i].g1 - boxes[i].g0;
            int bRange = boxes[i].b1 - boxes[i].b0;
            int range = rRange > gRange ? (rRange > bRange ? rRange : bRange) : (gRange > bRange ? gRange : bRange);
            if (range > bestRange) { bestRange = range; bestBox = i; }
        }
        if (bestBox < 0 || boxes[bestBox].count <= 1) break;
        Box* b = &boxes[bestBox];
        int splitChannel = (b->r1 - b->r0 >= b->g1 - b->g0 && b->r1 - b->r0 >= b->b1 - b->b0) ? 0 :
                           (b->g1 - b->g0 >= b->b1 - b->b0) ? 1 : 2;
        int mid = (splitChannel == 0 ? (b->r0 + b->r1) / 2 :
                   splitChannel == 1 ? (b->g0 + b->g1) / 2 : (b->b0 + b->b1) / 2);
        uint32_t* left = (uint32_t*)memalign(32, b->count * sizeof(uint32_t));
        uint32_t* right = (uint32_t*)memalign(32, b->count * sizeof(uint32_t));
        int lc = 0, rc = 0;
        for (int i = 0; i < b->count; i++) {
            int val = (splitChannel == 0 ? (b->data[i] >> 16) & 0xFF :
                       splitChannel == 1 ? (b->data[i] >> 8) & 0xFF : b->data[i] & 0xFF);
            if (val <= mid) left[lc++] = b->data[i];
            else right[rc++] = b->data[i];
        }
        free(b->data);
        b->data = left; b->count = lc;
        b->r0 = b->g0 = b->b0 = 255; b->r1 = b->g1 = b->b1 = 0;
        for (int i = 0; i < lc; i++) {
            int r = (left[i] >> 16) & 0xFF, g = (left[i] >> 8) & 0xFF, bl = left[i] & 0xFF;
            if (r < b->r0) b->r0 = r; if (r > b->r1) b->r1 = r;
            if (g < b->g0) b->g0 = g; if (g > b->g1) b->g1 = g;
            if (bl < b->b0) b->b0 = bl; if (bl > b->b1) b->b1 = bl;
        }
        boxes[boxCount].data = right; boxes[boxCount].count = rc;
        boxes[boxCount].r0 = boxes[boxCount].g0 = boxes[boxCount].b0 = 255;
        boxes[boxCount].r1 = boxes[boxCount].g1 = boxes[boxCount].b1 = 0;
        for (int i = 0; i < rc; i++) {
            int r = (right[i] >> 16) & 0xFF, g = (right[i] >> 8) & 0xFF, bl = right[i] & 0xFF;
            if (r < boxes[boxCount].r0) boxes[boxCount].r0 = r; if (r > boxes[boxCount].r1) boxes[boxCount].r1 = r;
            if (g < boxes[boxCount].g0) boxes[boxCount].g0 = g; if (g > boxes[boxCount].g1) boxes[boxCount].g1 = g;
            if (bl < boxes[boxCount].b0) boxes[boxCount].b0 = bl; if (bl > boxes[boxCount].b1) boxes[boxCount].b1 = bl;
        }
        boxCount++;
    }

    for (int i = 0; i < boxCount; i++) {
        int r = 0, g = 0, b = 0;
        for (int j = 0; j < boxes[i].count; j++) {
            r += (boxes[i].data[j] >> 16) & 0xFF;
            g += (boxes[i].data[j] >> 8) & 0xFF;
            b += boxes[i].data[j] & 0xFF;
        }
        r = boxes[i].count ? r / boxes[i].count : 0;
        g = boxes[i].count ? g / boxes[i].count : 0;
        b = boxes[i].count ? b / boxes[i].count : 0;
        outPalette[i] = (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
        free(boxes[i].data);
    }
    for (int i = boxCount; i < paletteSize; i++) outPalette[i] = 0;
}

static void SwizzleRGBA8(const uint32_t* src, u8* dst, int width, int height, int tw, int th) {
    int dstOff = 0;
    for (int y = 0; y < th; y += 4) {
        for (int x = 0; x < tw; x += 4) {
            for (int ty = 0; ty < 4; ty++) {
                for (int tx = 0; tx < 4; tx++) {
                    int sx = x + tx;
                    int sy = y + ty;
                    uint32_t color = (sx < width && sy < height) ? src[sy * width + sx] : 0;
                    dst[dstOff + (ty * 4 + tx) * 2] = (color >> 24) & 0xFF;
                    dst[dstOff + (ty * 4 + tx) * 2 + 1] = (color >> 16) & 0xFF;
                    dst[dstOff + 32 + (ty * 4 + tx) * 2] = (color >> 8) & 0xFF;
                    dst[dstOff + 32 + (ty * 4 + tx) * 2 + 1] = color & 0xFF;
                }
            }
            dstOff += 64;
        }
    }
}

static void SwizzleRGB5A3(const uint16_t* src, u8* dst, int width, int height, int tw, int th) {
    int dstOff = 0;
    for (int y = 0; y < th; y += 4) {
        for (int x = 0; x < tw; x += 4) {
            for (int ty = 0; ty < 4; ty++) {
                for (int tx = 0; tx < 4; tx++) {
                    int sx = x + tx;
                    int sy = y + ty;
                    uint16_t color = (sx < width && sy < height) ? src[sy * width + sx] : 0;
                    dst[dstOff + (ty * 4 + tx) * 2] = (color >> 8) & 0xFF;
                    dst[dstOff + (ty * 4 + tx) * 2 + 1] = color & 0xFF;
                }
            }
            dstOff += 32;
        }
    }
}

static void SwizzleCI8(const uint8_t* src, u8* dst, int width, int height, int tw, int th) {
    int dstOff = 0;
    for (int y = 0; y < th; y += 4) {
        for (int x = 0; x < tw; x += 8) {
            for (int ty = 0; ty < 4; ty++) {
                for (int tx = 0; tx < 8; tx++) {
                    int sx = x + tx;
                    int sy = y + ty;
                    uint8_t color = (sx < width && sy < height) ? src[sy * width + sx] : 0;
                    dst[dstOff + ty * 8 + tx] = color;
                }
            }
            dstOff += 32;
        }
    }
}

static void SwizzleCI4(const uint8_t* src, u8* dst, int width, int height, int tw, int th) {
    int dstOff = 0;
    for (int y = 0; y < th; y += 8) {
        for (int x = 0; x < tw; x += 8) {
            for (int ty = 0; ty < 8; ty++) {
                for (int tx = 0; tx < 8; tx += 2) {
                    int sx1 = x + tx;
                    int sy = y + ty;
                    int sx2 = sx1 + 1;
                    uint8_t color1 = (sx1 < width && sy < height) ? src[sy * width + sx1] : 0;
                    uint8_t color2 = (sx2 < width && sy < height) ? src[sy * width + sx2] : 0;
                    dst[dstOff + (ty * 8 + tx) / 2] = (color1 << 4) | (color2 & 0x0F);
                }
            }
            dstOff += 32;
        }
    }
}

void GcConvertImageToGXFormat(Sexy::MemoryImage* theImage, GcTextureInfo* outInfo) {
    if (!theImage || !outInfo) return;
    int width = theImage->GetWidth();
    int height = theImage->GetHeight();
    int numPixels = width * height;

    uint32_t* rgba32 = (uint32_t*)memalign(32, numPixels * sizeof(uint32_t));
    if (!rgba32) return;

    if (theImage->mRGBBits) {
        uchar* src = theImage->mRGBBits;
        for (int i = 0; i < numPixels; i++) {
            uint32_t r = *src++; uint32_t g = *src++; uint32_t b = *src++;
            rgba32[i] = 0xFF000000 | (r << 16) | (g << 8) | b;
        }
    } else if (theImage->mColorTable && theImage->mColorIndices) {
        uint32_t* pal = (uint32_t*)theImage->mColorTable;
        uchar* idx = (uchar*)theImage->mColorIndices;
        for (int i = 0; i < numPixels; i++) rgba32[i] = pal[idx[i]];
    } else {
        uint32_t* src = (uint32_t*)theImage->GetBits();
        if (src) memcpy(rgba32, src, numPixels * sizeof(uint32_t));
        else { free(rgba32); return; }
    }

    bool hasAlpha = false;
    for (int i = 0; i < numPixels; i++) if ((rgba32[i] >> 24) != 0xFF) { hasAlpha = true; break; }

    u32 fmt = hasAlpha ? GX_TF_RGBA8 : GX_TF_RGB5A3;
    u32 palFmt = GX_TL_RGB565;
    int tlutSize = 0;
    uint8_t* indices = NULL;
    uint16_t* palette = NULL;

    if (theImage->mD3DFlags & 0x0002) {
        fmt = GX_TF_CI8; tlutSize = 256;
        indices = (uint8_t*)memalign(32, numPixels);
        palette = (uint16_t*)memalign(32, tlutSize * sizeof(uint16_t));
        if (indices && palette) GcQuantizeMedianCut(rgba32, numPixels, palette, 256);
        else fmt = GX_TF_RGBA8;
    } else if (theImage->mD3DFlags & 0x0004) {
        fmt = GX_TF_CI4; tlutSize = 16;
        indices = (uint8_t*)memalign(32, numPixels / 2);
        palette = (uint16_t*)memalign(32, tlutSize * sizeof(uint16_t));
        if (indices && palette) GcQuantizeMedianCut(rgba32, numPixels, palette, 16);
        else fmt = GX_TF_RGBA8;
    }

    int tw = width, th = height;
    if (fmt == GX_TF_RGBA8 || fmt == GX_TF_RGB5A3) {
        tw = (tw + 3) & ~3; th = (th + 3) & ~3;
    } else if (fmt == GX_TF_CI8) {
        tw = (tw + 7) & ~7; th = (th + 3) & ~3;
    } else if (fmt == GX_TF_CI4) {
        tw = (tw + 7) & ~7; th = (th + 7) & ~7;
    }

    int texSize = 0;
    u8* texData = NULL;

    if (fmt == GX_TF_RGBA8) texSize = tw * th * 4;
    else if (fmt == GX_TF_RGB5A3) texSize = tw * th * 2;
    else if (fmt == GX_TF_CI8) texSize = tw * th;
    else if (fmt == GX_TF_CI4) texSize = (tw * th) / 2;

    texData = (u8*)memalign(32, texSize);
    if (texData) {
        memset(texData, 0, texSize);
        if (fmt == GX_TF_CI8) {
            SwizzleCI8(indices, texData, width, height, tw, th);
        } else if (fmt == GX_TF_CI4) {
            SwizzleCI4(indices, texData, width, height, tw, th);
        } else if (fmt == GX_TF_RGBA8) {
            SwizzleRGBA8(rgba32, texData, width, height, tw, th);
        } else {
            uint16_t* tmp16 = (uint16_t*)memalign(32, width * height * 2);
            for (int i = 0; i < width * height; i++) {
                uint32_t p = rgba32[i];
                uint32_t a = (p >> 24) & 0xFF, r = (p >> 16) & 0xFF, g = (p >> 8) & 0xFF, b = p & 0xFF;
                if (a >= 224) tmp16[i] = 0x8000 | ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3);
                else tmp16[i] = ((a >> 5) << 12) | ((r >> 4) << 8) | ((g >> 4) << 4) | (b >> 4);
            }
            SwizzleRGB5A3(tmp16, texData, width, height, tw, th);
            free(tmp16);
        }
    }

    free(rgba32);
    if (indices) free(indices);
    if (palette) free(palette);

    outInfo->width = width;
    outInfo->height = height;
    outInfo->format = fmt;
    outInfo->data = texData;
    outInfo->dataSize = texSize;
    outInfo->tlutFormat = palFmt;
    outInfo->tlutData = (fmt == GX_TF_CI8 || fmt == GX_TF_CI4) ? palette : NULL;
    outInfo->tlutSize = tlutSize;
    outInfo->minLod = 0;
    outInfo->maxLod = 0;
    outInfo->lodBias = 0;
    outInfo->wrapS = GX_CLAMP;
    outInfo->wrapT = GX_CLAMP;
    outInfo->magFilter = GX_NEAR;
    outInfo->minFilter = GX_NEAR;
}

void GcGenerateMipmaps(GcTextureInfo* texInfo) {
    // Disabled destructive mipmap generation that freed the base texture.
    // GameCube homebrew usually doesn't require manual CPU mipmap generation 
    // unless strictly necessary for 3D textures, which 2D PvZ doesn't use.
}

void GcInitTextureObj(GXTexObj* obj, const GcTextureInfo* info) {
    if (!obj || !info) return;
    GX_InitTexObj(obj, info->data, info->width, info->height, info->format, info->wrapS, info->wrapT, info->maxLod > 0);
    GX_InitTexObjLOD(obj, info->minFilter, info->magFilter, info->minLod, info->maxLod, info->lodBias, GX_FALSE, GX_FALSE, GX_ANISO_1);
    if (info->tlutData && info->tlutSize > 0) {
        GXTlutObj tlut;
        GX_InitTlutObj(&tlut, info->tlutData, info->tlutFormat, info->tlutSize);
        GX_LoadTlut(&tlut, GX_TLUT0);
        GX_InitTexObjCI(obj, info->data, info->width, info->height, info->format, info->wrapS, info->wrapT, info->maxLod > 0, GX_TLUT0);
    }
}