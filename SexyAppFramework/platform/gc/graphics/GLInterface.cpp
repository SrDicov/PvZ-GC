#include <gccore.h>
#include <ogc/system.h>
#include <ogc/video.h>
#include <ogc/gx.h>
#include <malloc.h>

#include "graphics/GLInterface.h"
#include "graphics/GLImage.h"
#include "SexyAppBase.h"
#include "misc/AutoCrit.h"
#include "misc/CritSect.h"
#include "graphics/Graphics.h"
#include "graphics/MemoryImage.h"
#include "widget/WidgetManager.h"

#include "GcTextureConversion.h"

#define MAX_VERTICES 16384
#define GetColorFromTriVertex(theVertex, theColor) (theVertex.color?theVertex.color:theColor)

using namespace Sexy;

static int gMinTextureWidth;
static int gMinTextureHeight;
static int gMaxTextureWidth;
static int gMaxTextureHeight;
static int gSupportedPixelFormats;
static bool gTextureSizeMustBePow2;
static int MAX_TEXTURE_SIZE = 1024;
static bool gLinearFilter = false;

#define PIECE_SCRATCH_PIXELS (1024*1024)
static union
{
	uint32_t u32[PIECE_SCRATCH_PIXELS];
	uint16_t u16[PIECE_SCRATCH_PIXELS];
	uint8_t  u8[PIECE_SCRATCH_PIXELS];
} gPieceScratch;

static GLVertex* gVertices;
static int gNumVertices;
static int gVertexMode;

static void GfxBegin(int vertexMode)
{
	if (gVertexMode != 0) return;
	gVertexMode = vertexMode;
}

static void GfxEnd()
{
	if (gVertexMode == 0) return;

	GX_Begin((u8)gVertexMode, GX_VTXFMT0, gNumVertices);
	for (int i = 0; i < gNumVertices; i++)
	{
		GLVertex* v = &gVertices[i];
		GX_Position3f32(v->sx, v->sy, v->sz);
		GX_Color4u8((v->color >> 0) & 0xFF, (v->color >> 8) & 0xFF,
		            (v->color >> 16) & 0xFF, (v->color >> 24) & 0xFF);
		GX_TexCoord2f32(v->tu, v->tv);
	}
	GX_End();

	gVertexMode = 0;
	gNumVertices = 0;
}

static void GfxAddVertices(const GLVertex *arr, int arrCount)
{
	if (gVertexMode == 0) return;
	if (gNumVertices + arrCount >= MAX_VERTICES)
	{
		int oldMode = gVertexMode;
		GfxEnd();
		GfxBegin(oldMode);
	}
	for (int i = 0; i < arrCount; i++)
		gVertices[gNumVertices + i] = arr[i];
	gNumVertices += arrCount;
}

static void GfxAddVertices(VertexList &arr)
{
	if (gVertexMode == 0) return;
	if (gNumVertices + (int)arr.size() >= MAX_VERTICES)
	{
		int oldMode = gVertexMode;
		GfxEnd();
		GfxBegin(oldMode);
	}
	for (int i = 0; i < (int)arr.size(); i++)
		gVertices[gNumVertices + i] = arr[i];
	gNumVertices += (int)arr.size();
}

static void CopyImageToTexture8888(MemoryImage *theImage, int offx, int offy, int theWidth, int theHeight, int theDestPitch, int theDestHeight, bool rightPad, bool bottomPad, GXTexObj* outTex)
{
	if (theDestPitch * theDestHeight > PIECE_SCRATCH_PIXELS) return;
	uint32_t *aDest = gPieceScratch.u32;

	if (theImage->mRGBBits != NULL)
	{
		uchar *srcRow = theImage->mRGBBits + (offy * theImage->GetWidth() + offx) * 3;
		uint32_t *dstRow = aDest;
		for(int y=0; y<theHeight; y++)
		{
			uchar *src = srcRow; uint32_t *dst = dstRow;
			for(int x=0; x<theWidth; x++)
			{
				uint32_t r = *src++; uint32_t g = *src++; uint32_t b = *src++;
				*dst++ = 0xFF000000 | (r << 16) | (g << 8) | b;
			}
			if (rightPad) *dst = *(dst-1);
			srcRow += theImage->GetWidth() * 3;
			dstRow += theDestPitch;
		}
	}
	else if (theImage->mColorTable == NULL)
	{
		uint32_t *aSrcBits = (uint32_t*)theImage->GetBits();
		if (aSrcBits == NULL) return;
		uint32_t *srcRow = aSrcBits + offy * theImage->GetWidth() + offx;
		uint32_t *dstRow = aDest;
		for(int y=0; y<theHeight; y++)
		{
			uint32_t *src = srcRow; uint32_t *dst = dstRow;
			for(int x=0; x<theWidth; x++) *dst++ = *src++;
			if (rightPad) *dst = *(dst-1);
			srcRow += theImage->GetWidth();
			dstRow += theDestPitch;
		}
	}
	else
	{
		uint8_t *srcRow = (uint8_t*)theImage->mColorIndices + offy * theImage->GetWidth() + offx;
		uint32_t *dstRow = aDest;
		uint32_t *palette = (uint32_t*)theImage->mColorTable;
		for(int y=0; y<theHeight; y++)
		{
			uint8_t *src = srcRow; uint32_t *dst = dstRow;
			for(int x=0; x<theWidth; x++) *dst++ = palette[*src++];
			if (rightPad) *dst = *(dst-1);
			srcRow += theImage->GetWidth();
			dstRow += theDestPitch;
		}
	}
	if (bottomPad)
	{
		uint32_t *dstrow = aDest + (theDestPitch*theHeight);
		memcpy(dstrow, dstrow-(theDestPitch*4), (theDestPitch*4));
	}
	GX_InitTexObj(outTex, aDest, theDestPitch, theDestHeight, GX_TF_RGBA8, GX_CLAMP, GX_CLAMP, GX_FALSE);
}

static void CopyImageToTexture4444(MemoryImage *theImage, int offx, int offy, int theWidth, int theHeight, int theDestPitch, int theDestHeight, bool rightPad, bool bottomPad, GXTexObj* outTex)
{
	if (theDestPitch * theDestHeight > PIECE_SCRATCH_PIXELS) return;
	uint16_t *aDest = gPieceScratch.u16;
	if (theImage->mColorTable == NULL)
	{
		uint32_t *aSrcBits = (uint32_t*)theImage->GetBits();
		if (aSrcBits == NULL) return;
		uint32_t *srcRow = aSrcBits + offy * theImage->GetWidth() + offx;
		uint16_t *dstRow = aDest;
		for(int y=0; y<theHeight; y++)
		{
			uint32_t *src = srcRow; uint16_t *dst = dstRow;
			for(int x=0; x<theWidth; x++)
			{
				uint32_t aPixel = *src++;
				*dst++ = ((aPixel>>16)&0xF000) | ((aPixel>>12)&0x0F00) | ((aPixel>>8)&0x00F0) | ((aPixel>>4)&0x000F);
			}
			if (rightPad) *dst = *(dst-1);
			srcRow += theImage->GetWidth(); dstRow += theDestPitch;
		}
	}
	else
	{
		uint8_t *srcRow = (uint8_t*)theImage->mColorIndices + offy * theImage->GetWidth() + offx;
		uint16_t *dstRow = aDest;
		uint32_t *palette = (uint32_t*)theImage->mColorTable;
		for(int y=0; y<theHeight; y++)
		{
			uint8_t *src = srcRow; uint16_t *dst = dstRow;
			for(int x=0; x<theWidth; x++)
			{
				uint32_t aPixel = palette[*src++];
				*dst++ = ((aPixel>>16)&0xF000) | ((aPixel>>12)&0x0F00) | ((aPixel>>8)&0x00F0) | ((aPixel>>4)&0x000F);
			}
			if (rightPad) *dst = *(dst-1);
			srcRow += theImage->GetWidth(); dstRow += theDestPitch;
		}
	}
	if (bottomPad)
	{
		uint16_t *dstrow = aDest + (theDestPitch*theHeight);
		memcpy(dstrow, dstrow-(theDestPitch*2), (theDestPitch*2));
	}
	GX_InitTexObj(outTex, aDest, theDestPitch, theDestHeight, GX_TF_RGB5A3, GX_CLAMP, GX_CLAMP, GX_FALSE);
}

static void CopyImageToTexture565(MemoryImage *theImage, int offx, int offy, int theWidth, int theHeight, int theDestPitch, int theDestHeight, bool rightPad, bool bottomPad, GXTexObj* outTex)
{
	if (theDestPitch * theDestHeight > PIECE_SCRATCH_PIXELS) return;
	uint16_t *aDest = gPieceScratch.u16;
	if (theImage->mColorTable == NULL)
	{
		uint32_t *aSrcBits = (uint32_t*)theImage->GetBits();
		if (aSrcBits == NULL) return;
		uint32_t *srcRow = aSrcBits + offy * theImage->GetWidth() + offx;
		uint16_t *dstRow = aDest;
		for(int y=0; y<theHeight; y++)
		{
			uint32_t *src = srcRow; uint16_t *dst = dstRow;
			for(int x=0; x<theWidth; x++)
			{
				uint32_t aPixel = *src++;
				*dst++ = ((aPixel>>8)&0xF800) | ((aPixel>>5)&0x07E0) | ((aPixel>>3)&0x001F);
			}
			if (rightPad) *dst = *(dst-1);
			srcRow += theImage->GetWidth(); dstRow += theDestPitch;
		}
	}
	else
	{
		uint8_t *srcRow = (uint8_t*)theImage->mColorIndices + offy * theImage->GetWidth() + offx;
		uint16_t *dstRow = aDest;
		uint32_t *palette = (uint32_t*)theImage->mColorTable;
		for(int y=0; y<theHeight; y++)
		{
			uint8_t *src = srcRow; uint16_t *dst = dstRow;
			for(int x=0; x<theWidth; x++)
			{
				uint32_t aPixel = palette[*src++];
				*dst++ = ((aPixel>>8)&0xF800) | ((aPixel>>5)&0x07E0) | ((aPixel>>3)&0x001F);
			}
			if (rightPad) *dst = *(dst-1);
			srcRow += theImage->GetWidth(); dstRow += theDestPitch;
		}
	}
	if (bottomPad)
	{
		uint16_t *dstrow = aDest + (theDestPitch*theHeight);
		memcpy(dstrow, dstrow-(theDestPitch*2), (theDestPitch*2));
	}
	GX_InitTexObj(outTex, aDest, theDestPitch, theDestHeight, GX_TF_RGB565, GX_CLAMP, GX_CLAMP, GX_FALSE);
}

static void CopyImageToTexturePalette8(MemoryImage *theImage, int offx, int offy, int theWidth, int theHeight, int theDestPitch, int theDestHeight, bool rightPad, bool bottomPad, GXTexObj* outTex, GXTlutObj* outTlut)
{
	if (theImage->mColorIndices == NULL || theImage->mColorTable == NULL) return;
	uint8_t *src = (uint8_t*)theImage->mColorIndices + offy * theImage->GetWidth() + offx;
	uint8_t *padded = NULL;

	if (rightPad || bottomPad || theWidth != theDestPitch || theHeight != theDestHeight)
	{
		if (theDestPitch * theDestHeight > PIECE_SCRATCH_PIXELS) return;
		padded = gPieceScratch.u8;
		for (int y = 0; y < theHeight; y++)
		{
			uint8_t *dst = padded + y * theDestPitch;
			memcpy(dst, src + y * theImage->GetWidth(), theWidth);
			uint8_t edge = dst[theWidth - 1];
			for (int x = theWidth; x < theDestPitch; x++) dst[x] = edge;
		}
		for (int y = theHeight; y < theDestHeight; y++)
			memcpy(padded + y * theDestPitch, padded + (theHeight - 1) * theDestPitch, theDestPitch);
		src = padded;
	}

	// NOTE: GameCube TLUTs are 16-bit, so this won't work correctly without converting mColorTable to RGB5A3!
	// But we use RGB5A3 just to make it compile for now.
	GX_InitTlutObj(outTlut, theImage->mColorTable, GX_TL_RGB5A3, 256);
	GX_LoadTlut(outTlut, GX_TLUT0);
	GX_InitTexObjCI(outTex, src, theDestPitch, theDestHeight, GX_TF_CI8, GX_CLAMP, GX_CLAMP, GX_FALSE, GX_TLUT0);
}

static void CopyImageToTexture(MemoryImage *theImage, int offx, int offy, int texWidth, int texHeight, PixelFormat theFormat, GXTexObj* outTex, GXTlutObj* outTlut)
{
	GcTextureInfo info;
	GcConvertImageToGXFormat(theImage, &info);
	if (!info.data) return;
	GX_InitTexObj(outTex, info.data, info.width, info.height, info.format, info.wrapS, info.wrapT, info.maxLod > 0);
	GX_InitTexObjLOD(outTex, info.minFilter, info.magFilter, info.minLod, info.maxLod, info.lodBias, GX_FALSE, GX_FALSE, GX_ANISO_1);
	if (info.tlutData && info.tlutSize > 0) {
		GX_InitTlutObj(outTlut, info.tlutData, info.tlutFormat, info.tlutSize);
		GX_LoadTlut(outTlut, GX_TLUT0);
		GX_InitTexObjCI(outTex, info.data, info.width, info.height, info.format, info.wrapS, info.wrapT, info.maxLod > 0, GX_TLUT0);
	}
}

static int GetClosestPowerOf2Above(int theNum)
{
	int aPower2 = 1;
	while (aPower2 < theNum) aPower2<<=1;
	return aPower2;
}

static bool IsPowerOf2(int theNum)
{
	int aNumBits = 0;
	while (theNum>0) { aNumBits += theNum&1; theNum >>= 1; }
	return aNumBits==1;
}

static void GetBestTextureDimensions(int &theWidth, int &theHeight, bool isEdge, bool usePow2, uint32_t theImageFlags)
{
	if (theImageFlags & D3DImageFlag_Use64By64Subdivisions)
	{
		theWidth = theHeight = 64;
		return;
	}

	static int* aGoodTextureSize = NULL;
	static bool haveInited = false;
	if (!haveInited)
	{
		haveInited = true;
		aGoodTextureSize = new int[MAX_TEXTURE_SIZE];
		int i;
		int aPow2 = 1;
		for (i=0; i<MAX_TEXTURE_SIZE; i++)
		{
			if (i > aPow2) aPow2 <<= 1;
			int aGoodValue = aPow2;
			if ((aGoodValue - i ) > 64)
			{
				aGoodValue >>= 1;
				while (true)
				{
					int aLeftOver = i % aGoodValue;
					if (aLeftOver<64 || IsPowerOf2(aLeftOver)) break;
					aGoodValue >>= 1;
				}
			}
			aGoodTextureSize[i] = aGoodValue;
		}
	}

	int aWidth = theWidth;
	int aHeight = theHeight;

	if (usePow2)
	{
		if (isEdge || (theImageFlags & D3DImageFlag_MinimizeNumSubdivisions))
		{
			aWidth = aWidth >= gMaxTextureWidth ? gMaxTextureWidth : GetClosestPowerOf2Above(aWidth);
			aHeight = aHeight >= gMaxTextureHeight ? gMaxTextureHeight : GetClosestPowerOf2Above(aHeight);
		}
		else
		{
			aWidth = aWidth >= gMaxTextureWidth ? gMaxTextureWidth : aGoodTextureSize[aWidth];
			aHeight = aHeight >= gMaxTextureHeight ? gMaxTextureHeight : aGoodTextureSize[aHeight];
		}
	}

	if (aWidth < gMinTextureWidth) aWidth = gMinTextureWidth;
	if (aHeight < gMinTextureHeight) aHeight = gMinTextureHeight;

	theWidth = aWidth;
	theHeight = aHeight;
}

TextureData::TextureData()
{
	mWidth = 0; mHeight = 0;
	mTexVecWidth = 0; mTexVecHeight = 0;
	mBitsChangedCount = 0; mTexMemSize = 0;
	mTexPieceWidth = 64; mTexPieceHeight = 64;
	mPixelFormat = PixelFormat_Unknown;
	mImageFlags = 0;
}

TextureData::~TextureData()
{
	ReleaseTextures();
}

void TextureData::ReleaseTextures()
{
	mTextures.clear();
	mTexMemSize = 0;
}

void TextureData::CreateTextureDimensions(MemoryImage *theImage)
{
	int aWidth = theImage->GetWidth();
	int aHeight = theImage->GetHeight();
	unsigned int i;

	mTexPieceWidth = aWidth;
	mTexPieceHeight = aHeight;
	bool usePow2 = true;
	GetBestTextureDimensions(mTexPieceWidth, mTexPieceHeight, false, usePow2, mImageFlags);

	int aRightWidth = aWidth % mTexPieceWidth;
	int aRightHeight = mTexPieceHeight;
	if (aRightWidth > 0) GetBestTextureDimensions(aRightWidth, aRightHeight, true, usePow2, mImageFlags);
	else aRightWidth = mTexPieceWidth;

	int aBottomWidth = mTexPieceWidth;
	int aBottomHeight = aHeight % mTexPieceHeight;
	if (aBottomHeight > 0) GetBestTextureDimensions(aBottomWidth, aBottomHeight, true, usePow2, mImageFlags);
	else aBottomHeight = mTexPieceHeight;

	int aCornerWidth = aRightWidth;
	int aCornerHeight = aBottomHeight;
	GetBestTextureDimensions(aCornerWidth, aCornerHeight, true, usePow2, mImageFlags);

	mTexVecWidth = (aWidth + mTexPieceWidth - 1) / mTexPieceWidth;
	mTexVecHeight = (aHeight + mTexPieceHeight - 1) / mTexPieceHeight;
	mTextures.resize(mTexVecWidth * mTexVecHeight);

	for (i = 0; i < mTextures.size(); i++)
	{
		TextureDataPiece& aPiece = mTextures[i];
		aPiece.mWidth = mTexPieceWidth;
		aPiece.mHeight = mTexPieceHeight;
	}

	for (i = mTexVecWidth - 1; i < mTextures.size(); i += mTexVecWidth)
	{
		TextureDataPiece& aPiece = mTextures[i];
		aPiece.mWidth = aRightWidth;
		aPiece.mHeight = aRightHeight;
	}

	for (i = mTexVecWidth * (mTexVecHeight - 1); i < mTextures.size(); i++)
	{
		TextureDataPiece& aPiece = mTextures[i];
		aPiece.mWidth = aBottomWidth;
		aPiece.mHeight = aBottomHeight;
	}

	mTextures.back().mWidth = aCornerWidth;
	mTextures.back().mHeight = aCornerHeight;

	mMaxTotalU = aWidth / (float)mTexPieceWidth;
	mMaxTotalV = aHeight / (float)mTexPieceHeight;
}

void TextureData::CreateTextures(MemoryImage *theImage)
{
	if (theImage->mLazyUnloaded)
		gSexyAppBase->LoadLazyImageBits(theImage);

	if (theImage->mBits != NULL)
		theImage->DeleteSWBuffers();

	PixelFormat aFormat = PixelFormat_A8R8G8B8;
	theImage->CommitBits();
	if (!theImage->mHasAlpha && !theImage->mHasTrans && (gSupportedPixelFormats & PixelFormat_R5G6B5))
	{
		if (!(theImage->mD3DFlags & D3DImageFlag_UseA8R8G8B8))
			aFormat = PixelFormat_R5G6B5;
	}
	if (theImage->mColorIndices != NULL && (gSupportedPixelFormats & PixelFormat_Palette8))
		aFormat = PixelFormat_Palette8;
	if ((theImage->mD3DFlags & D3DImageFlag_UseA4R4G4B4) && aFormat==PixelFormat_A8R8G8B8 && (gSupportedPixelFormats & PixelFormat_A4R4G4B4))
		aFormat = PixelFormat_A4R4G4B4;
	if (aFormat==PixelFormat_A8R8G8B8 && !(gSupportedPixelFormats & PixelFormat_A8R8G8B8))
		aFormat = PixelFormat_A4R4G4B4;

	bool createTextures = false;
	if (mWidth!=theImage->mWidth || mHeight!=theImage->mHeight || aFormat!=mPixelFormat || theImage->mD3DFlags!=mImageFlags)
	{
		ReleaseTextures();
		mPixelFormat = aFormat;
		mImageFlags = theImage->mD3DFlags;
		CreateTextureDimensions(theImage);
		createTextures = true;
	}

	int i,x,y;
	int aHeight = theImage->GetHeight();
	int aWidth = theImage->GetWidth();
	int aFormatSize = 4;
	if (aFormat==PixelFormat_R5G6B5) aFormatSize = 2;
	else if (aFormat==PixelFormat_A4R4G4B4) aFormatSize = 2;
	else if (aFormat==PixelFormat_Palette8) aFormatSize = 1;

	i=0;
	for(y=0; y<aHeight; y+=mTexPieceHeight)
	{
		for(x=0; x<aWidth; x+=mTexPieceWidth, i++)
		{
			TextureDataPiece &aPiece = mTextures[i];
			if (createTextures)
			{
				GXTexObj texObj;
				GXTlutObj tlutObj;
				GX_InvalidateTexAll();
				CopyImageToTexture(theImage,x,y,aPiece.mWidth,aPiece.mHeight,aFormat, &texObj, &tlutObj);
				aPiece.mTexObj = texObj;
				mTexMemSize += aPiece.mWidth*aPiece.mHeight*aFormatSize;
				if (aFormat == PixelFormat_Palette8) mTexMemSize += 256 * 4;
			}
		}
	}

	mWidth = theImage->mWidth;
	mHeight = theImage->GetHeight();
	mBitsChangedCount = theImage->mBitsChangedCount;
	mPixelFormat = aFormat;

#ifdef SEXY_LAZY_IMAGES
	gSexyAppBase->PurgeLazyImage(theImage, true);
#endif
}

void TextureData::CheckCreateTextures(MemoryImage *theImage)
{
	if(mPixelFormat==PixelFormat_Unknown || theImage->mWidth != mWidth || theImage->mHeight != mHeight || theImage->mBitsChangedCount != mBitsChangedCount || theImage->mD3DFlags != mImageFlags)
		CreateTextures(theImage);
}

GXTexObj& TextureData::GetTexture(int x, int y, int &width, int &height, float &u1, float &v1, float &u2, float &v2)
{
	int tx = x/mTexPieceWidth;
	int ty = y/mTexPieceHeight;
	TextureDataPiece &aPiece = mTextures[ty*mTexVecWidth + tx];

	int left = x%mTexPieceWidth;
	int top = y%mTexPieceHeight;
	int right = left+width;
	int bottom = top+height;

	if(right > aPiece.mWidth) right = aPiece.mWidth;
	if(bottom > aPiece.mHeight) bottom = aPiece.mHeight;

	width = right-left;
	height = bottom-top;

	u1 = (float)left/aPiece.mWidth;
	v1 = (float)top/aPiece.mHeight;
	u2 = (float)right/aPiece.mWidth;
	v2 = (float)bottom/aPiece.mHeight;

	return aPiece.mTexObj;
}

GXTexObj& TextureData::GetTextureF(float x, float y, float &width, float &height, float &u1, float &v1, float &u2, float &v2)
{
	int tx = x/mTexPieceWidth;
	int ty = y/mTexPieceHeight;
	TextureDataPiece &aPiece = mTextures[ty*mTexVecWidth + tx];

	float left = x - tx*mTexPieceWidth;
	float top = y - ty*mTexPieceHeight;
	float right = left+width;
	float bottom = top+height;

	if(right > aPiece.mWidth) right = aPiece.mWidth;
	if(bottom > aPiece.mHeight) bottom = aPiece.mHeight;

	width = right-left;
	height = bottom-top;

	u1 = (float)left/aPiece.mWidth;
	v1 = (float)top/aPiece.mHeight;
	u2 = (float)right/aPiece.mWidth;
	v2 = (float)bottom/aPiece.mHeight;

	return aPiece.mTexObj;
}

static void SetLinearFilter(bool linear)
{
	gLinearFilter = linear;
}

static void LoadTextureObject(GXTexObj& obj)
{
	u8 filt = gLinearFilter ? GX_LINEAR : GX_NEAR;
	GX_InitTexObjFilterMode(&obj, filt, filt);
	GX_LoadTexObj(&obj, GX_TEXMAP0);
}

void TextureData::Blt(float theX, float theY, const Rect& theSrcRect, const Color& theColor)
{
	int srcLeft = theSrcRect.mX;
	int srcTop = theSrcRect.mY;
	int srcRight = srcLeft + theSrcRect.mWidth;
	int srcBottom = srcTop + theSrcRect.mHeight;
	int srcX, srcY;
	float dstX, dstY;
	int aWidth,aHeight;
	float u1,v1,u2,v2;

	srcY = srcTop;
	dstY = theY;
	uint32_t aColor = (theColor.mRed << 0) | (theColor.mGreen << 8) | (theColor.mBlue << 16) | (theColor.mAlpha << 24);

	if ((srcLeft >= srcRight) || (srcTop >= srcBottom)) return;

	LoadTextureObject(mTextures[0].mTexObj);

	while(srcY < srcBottom)
	{
		srcX = srcLeft;
		dstX = theX;
		while(srcX < srcRight)
		{
			aWidth = srcRight-srcX;
			aHeight = srcBottom-srcY;
			GXTexObj& aTexture = GetTexture(srcX, srcY, aWidth, aHeight, u1, v1, u2, v2);
			if (aWidth <= 0 || aHeight <= 0) return;

			float x = dstX - 0.5f;
			float y = dstY - 0.5f;

			GLVertex aVertex[4] = {
				{ {x},          {y},         {0},{aColor},{u1},{v1} },
				{ {x},          {y+aHeight}, {0},{aColor},{u1},{v2} },
				{ {x+aWidth},   {y},         {0},{aColor},{u2},{v1} },
				{ {x+aWidth},   {y+aHeight}, {0},{aColor},{u2},{v2} }
			};

			LoadTextureObject(aTexture);
			GfxBegin(GX_QUADS);
			GfxAddVertices(aVertex, 4);
			GfxEnd();

			srcX += aWidth;
			dstX += aWidth;
		}
		srcY += aHeight;
		dstY += aHeight;
	}
}

static inline float GetCoord(const GLVertex& theVertex, int theCoord)
{
	switch (theCoord)
	{
	case 0: return theVertex.sx;
	case 1: return theVertex.sy;
	case 2: return theVertex.sz;
	case 3: return theVertex.tu;
	case 4: return theVertex.tv;
	default: return 0;
	}
}

static inline GLVertex Interpolate(const GLVertex &v1, const GLVertex &v2, float t)
{
	GLVertex aVertex = v1;
	aVertex.sx = v1.sx + t*(v2.sx-v1.sx);
	aVertex.sy = v1.sy + t*(v2.sy-v1.sy);
	aVertex.tu = v1.tu + t*(v2.tu-v1.tu);
	aVertex.tv = v1.tv + t*(v2.tv-v1.tv);
	if (v1.color!=v2.color)
	{
		int r = ((v1.color >> 0) & 0xff) + t*( ((v2.color >> 0) & 0xff) - ((v1.color >> 0) & 0xff) );
		int g = ((v1.color >> 8) & 0xff) + t*( ((v2.color >> 8) & 0xff) - ((v1.color >> 8) & 0xff) );
		int b = ((v1.color >> 16) & 0xff) + t*( ((v2.color >> 16) & 0xff) - ((v1.color >> 16) & 0xff) );
		int a = ((v1.color >> 24) & 0xff) + t*( ((v2.color >> 24) & 0xff) - ((v1.color >> 24) & 0xff) );
		aVertex.color = (r << 0) | (g << 8) | (b << 16) | (a << 24);
	}
	return aVertex;
}

template<class Pred>
struct PointClipper
{
	Pred mPred;
	void ClipPoint(int n, float clipVal, const GLVertex& v1, const GLVertex& v2, VertexList& out)
	{
		if (!mPred(GetCoord(v1, n), clipVal))
		{
			if (!mPred(GetCoord(v2, n), clipVal)) out.push_back(v2);
			else { float t = (clipVal - GetCoord(v1, n)) / (GetCoord(v2, n) - GetCoord(v1, n)); out.push_back(Interpolate(v1, v2, t)); }
		}
		else
		{
			if (!mPred(GetCoord(v2, n), clipVal))
			{
				float t = (clipVal - GetCoord(v1, n)) / (GetCoord(v2, n) - GetCoord(v1, n));
				out.push_back(Interpolate(v1, v2, t));
				out.push_back(v2);
			}
		}
	}
	void ClipPoints(int n, float clipVal, VertexList& in, VertexList& out)
	{
		if (in.size() < 2) return;
		ClipPoint(n, clipVal, in[in.size() - 1], in[0], out);
		for (int i = 0; i < (int)in.size() - 1; i++)
			ClipPoint(n, clipVal, in[i], in[i + 1], out);
	}
};

static void DrawPolyClipped(const Rect *theClipRect, const VertexList &theList)
{
	VertexList l1, l2;
	l1 = theList;
	int left = theClipRect->mX;
	int right = left + theClipRect->mWidth;
	int top = theClipRect->mY;
	int bottom = top + theClipRect->mHeight;
	VertexList *in = &l1, *out = &l2;
	PointClipper<std::less<float> > aLessClipper;
	PointClipper<std::greater_equal<float> > aGreaterClipper;
	aLessClipper.ClipPoints(0,left,*in,*out); std::swap(in,out); out->clear();
	aLessClipper.ClipPoints(1,top,*in,*out); std::swap(in,out); out->clear();
	aGreaterClipper.ClipPoints(0,right,*in,*out); std::swap(in,out); out->clear();
	aGreaterClipper.ClipPoints(1,bottom,*in,*out);
	VertexList &aList = *out;
	if (aList.size() >= 3)
	{
		GfxBegin(GX_TRIANGLEFAN);
		GfxAddVertices(aList);
		GfxEnd();
	}
}

static void DoPolyTextureClip(VertexList &theList)
{
	VertexList l2;
	float left = 0, right = 1, top = 0, bottom = 1;
	VertexList *in = &theList, *out = &l2;
	PointClipper<std::less<float> > aLessClipper;
	PointClipper<std::greater_equal<float> > aGreaterClipper;
	aLessClipper.ClipPoints(3,left,*in,*out); std::swap(in,out); out->clear();
	aLessClipper.ClipPoints(4,top,*in,*out); std::swap(in,out); out->clear();
	aGreaterClipper.ClipPoints(3,right,*in,*out); std::swap(in,out); out->clear();
	aGreaterClipper.ClipPoints(4,bottom,*in,*out);
}

void TextureData::BltTransformed(const SexyMatrix3 &theTrans, const Rect& theSrcRect, const Color& theColor, const Rect *theClipRect, float theX, float theY, bool center)
{
	int srcLeft = theSrcRect.mX;
	int srcTop = theSrcRect.mY;
	int srcRight = srcLeft + theSrcRect.mWidth;
	int srcBottom = srcTop + theSrcRect.mHeight;
	int srcX, srcY;
	float dstX, dstY;
	int aWidth;
	int aHeight;
	float u1,v1,u2,v2;
	float startx = 0, starty = 0;
	float pixelcorrect = 0.5f;

	if (center)
	{
		startx = -theSrcRect.mWidth/2.0f;
		starty = -theSrcRect.mHeight/2.0f;
		pixelcorrect = 0.0f;
	}

	srcY = srcTop;
	dstY = starty;
	uint32_t aColor = (theColor.mRed << 0) | (theColor.mGreen << 8) | (theColor.mBlue << 16) | (theColor.mAlpha << 24);

	if ((srcLeft >= srcRight) || (srcTop >= srcBottom)) return;

	LoadTextureObject(mTextures[0].mTexObj);

	while(srcY < srcBottom)
	{
		srcX = srcLeft;
		dstX = startx;
		while(srcX < srcRight)
		{
			aWidth = srcRight-srcX;
			aHeight = srcBottom-srcY;
			GXTexObj& aTexture = GetTexture(srcX, srcY, aWidth, aHeight, u1, v1, u2, v2);
			if (aWidth <= 0 || aHeight <= 0) return;

			float x = dstX;
			float y = dstY;
			float w = aWidth;
			float h = aHeight;

			SexyVector2 p[4] = { SexyVector2(x, y), SexyVector2(x,y+h), SexyVector2(x+w, y) , SexyVector2(x+w, y+h) };
			SexyVector2 tp[4];

			int i;
			for (i=0; i<4; i++)
			{
				tp[i] = theTrans*p[i];
				tp[i].x -= pixelcorrect - theX;
				tp[i].y -= pixelcorrect - theY;
			}

			bool clipped = false;
			if (theClipRect != NULL)
			{
				int left = theClipRect->mX, right = left + theClipRect->mWidth;
				int top = theClipRect->mY, bottom = top + theClipRect->mHeight;
				for (i=0; i<4; i++)
				{
					if (tp[i].x<left || tp[i].x>=right || tp[i].y<top || tp[i].y>=bottom) { clipped = true; break; }
				}
			}

			GLVertex aVertex[4] = {
				{ {tp[0].x},{tp[0].y},{0},{aColor},{u1},{v1} },
				{ {tp[1].x},{tp[1].y},{0},{aColor},{u1},{v2} },
				{ {tp[2].x},{tp[2].y},{0},{aColor},{u2},{v1} },
				{ {tp[3].x},{tp[3].y},{0},{aColor},{u2},{v2} }
			};

			LoadTextureObject(aTexture);

			if (!clipped)
			{
				GfxBegin(GX_QUADS);
				GfxAddVertices(aVertex, 4);
				GfxEnd();
			}
			else
			{
				VertexList aList;
				aList.push_back(aVertex[0]);
				aList.push_back(aVertex[1]);
				aList.push_back(aVertex[3]);
				aList.push_back(aVertex[2]);
				DrawPolyClipped(theClipRect, aList);
			}

			srcX += aWidth;
			dstX += aWidth;
		}
		srcY += aHeight;
		dstY += aHeight;
	}
}

void TextureData::BltTriangles(const TriVertex theVertices[][3], int theNumTriangles, unsigned int theColor, float tx, float ty)
{
	if ((mMaxTotalU <= 1.0) && (mMaxTotalV <= 1.0))
	{
		LoadTextureObject(mTextures[0].mTexObj);
		GfxBegin(GX_TRIANGLES);
		for (int t = 0; t < theNumTriangles; t++)
		{
			for (int v = 0; v < 3; v++)
			{
				TriVertex tv = theVertices[t][v];
				GLVertex gv = { {tv.x+tx}, {tv.y+ty}, {0}, GetColorFromTriVertex(tv, theColor), tv.u*mMaxTotalU, tv.v*mMaxTotalV };
				GfxAddVertices(&gv, 1);
			}
		}
		GfxEnd();
	}
	else
	{
		for (int aTriangleNum = 0; aTriangleNum < theNumTriangles; aTriangleNum++)
		{
			TriVertex* aTriVerts = (TriVertex*) theVertices[aTriangleNum];
			GLVertex aVertex[3] = {
				{ {aTriVerts[0].x + tx},{aTriVerts[0].y + ty}, {0},{GetColorFromTriVertex(aTriVerts[0],theColor)}, {aTriVerts[0].u*mMaxTotalU},{aTriVerts[0].v*mMaxTotalV} },
				{ {aTriVerts[1].x + tx},{aTriVerts[1].y + ty}, {0},{GetColorFromTriVertex(aTriVerts[1],theColor)}, {aTriVerts[1].u*mMaxTotalU},{aTriVerts[1].v*mMaxTotalV} },
				{ {aTriVerts[2].x + tx},{aTriVerts[2].y + ty}, {0},{GetColorFromTriVertex(aTriVerts[2],theColor)}, {aTriVerts[2].u*mMaxTotalU},{aTriVerts[2].v*mMaxTotalV} }
			};
			float aMinU = mMaxTotalU, aMinV = mMaxTotalV;
			float aMaxU = 0, aMaxV = 0;
			int i,j,k;
			for (i=0; i<3; i++)
			{
				if(aVertex[i].tu < aMinU) aMinU = aVertex[i].tu;
				if(aVertex[i].tv < aMinV) aMinV = aVertex[i].tv;
				if(aVertex[i].tu > aMaxU) aMaxU = aVertex[i].tu;
				if(aVertex[i].tv > aMaxV) aMaxV = aVertex[i].tv;
			}
			VertexList aMasterList;
			aMasterList.push_back(aVertex[0]);
			aMasterList.push_back(aVertex[1]);
			aMasterList.push_back(aVertex[2]);
			VertexList aList;
			int aLeft = floorf(aMinU), aTop = floorf(aMinV);
			int aRight = ceilf(aMaxU), aBottom = ceilf(aMaxV);
			if (aLeft < 0) aLeft = 0;
			if (aTop < 0) aTop = 0;
			if (aRight > mTexVecWidth) aRight = mTexVecWidth;
			if (aBottom > mTexVecHeight) aBottom = mTexVecHeight;
			TextureDataPiece &aStandardPiece = mTextures[0];
			for (i=aTop; i<aBottom; i++)
			{
				for (j=aLeft; j<aRight; j++)
				{
					TextureDataPiece &aPiece = mTextures[i*mTexVecWidth + j];
					VertexList aList = aMasterList;
					for(k=0; k<3; k++)
					{
						aList[k].tu -= j;
						aList[k].tv -= i;
						if (i==mTexVecHeight-1) aList[k].tv *= (float)aStandardPiece.mHeight / aPiece.mHeight;
						if (j==mTexVecWidth-1) aList[k].tu *= (float)aStandardPiece.mWidth / aPiece.mWidth;
					}
					DoPolyTextureClip(aList);
					if (aList.size() >= 3)
					{
						LoadTextureObject(aPiece.mTexObj);
						GfxBegin(GX_TRIANGLEFAN);
						GfxAddVertices(aList);
						GfxEnd();
					}
				}
			}
		}
	}
}

// ===========================================================================
// GLInterface (GX backend) implementation
// ===========================================================================

GLInterface::GLInterface(SexyAppBase* theApp)
{
	mApp = theApp;
	mWidth = mApp->mWidth;
	mHeight = mApp->mHeight;
	mDisplayWidth = mWidth;
	mDisplayHeight = mHeight;
	mPresentationRect = Rect( 0, 0, mWidth, mHeight );
	mRefreshRate = 60;
	mMillisecondsPerFrame = 1000/mRefreshRate;
	mScreenImage = 0;
	mNextCursorX = 0; mNextCursorY = 0;
	mCursorX = 0; mCursorY = 0;
	gVertexMode = 0;
	gNumVertices = 0;
	gVertices = new GLVertex[MAX_VERTICES];
	memset(gVertices, 0, sizeof(GLVertex) * MAX_VERTICES);
}

GLInterface::~GLInterface()
{
	Flush();
	ImageSet::iterator anItr;
	for(anItr = mImageSet.begin(); anItr != mImageSet.end(); ++anItr)
	{
		MemoryImage *anImage = *anItr;
		delete (TextureData*)anImage->mD3DData;
		anImage->mD3DData = NULL;
	}
	delete[] gVertices;
}

void GLInterface::SetDrawMode(int theDrawMode)
{
	if (theDrawMode == Graphics::DRAWMODE_NORMAL)
		GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
	else
		GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_ONE, GX_LO_CLEAR);
}

void GLInterface::AddGLImage(GLImage* theGLImage)
{
	AutoCrit anAutoCrit(mCritSect);
	mGLImageSet.insert(theGLImage);
}

void GLInterface::RemoveGLImage(GLImage* theGLImage)
{
	AutoCrit anAutoCrit(mCritSect);
	GLImageSet::iterator anItr = mGLImageSet.find(theGLImage);
	if (anItr != mGLImageSet.end())
		mGLImageSet.erase(anItr);
}

void GLInterface::Remove3DData(MemoryImage* theImage)
{
	if (theImage->mD3DData != NULL)
	{
		delete (TextureData*)theImage->mD3DData;
		theImage->mD3DData = NULL;
		AutoCrit aCrit(mCritSect);
		mImageSet.erase(theImage);
	}
}

GLImage* GLInterface::GetScreenImage()
{
	return mScreenImage;
}

extern void GcGetCursorPos(float& x, float& y);
extern void GcDrawCursor(float x, float y);

void GLInterface::UpdateViewport()
{
	GX_SetViewport(0, 0, mDisplayWidth, mDisplayHeight, 0, 1);
	GX_SetScissor(0, 0, mDisplayWidth, mDisplayHeight);
	mPresentationRect = Rect(0, 0, mDisplayWidth, mDisplayHeight);
}

int GLInterface::Init(bool IsWindowed)
{
	int aMaxSize = 1024;
	MAX_TEXTURE_SIZE = aMaxSize;
	GX_SetCopyClear((GXColor){0,0,0,0xFF}, 0xFFFFFF);

	gTextureSizeMustBePow2 = false;
	gMinTextureWidth = 8;
	gMinTextureHeight = 8;
	gMaxTextureWidth = aMaxSize;
	gMaxTextureHeight = aMaxSize;
	gSupportedPixelFormats = PixelFormat_A8R8G8B8 | PixelFormat_Palette8 | PixelFormat_A4R4G4B4 | PixelFormat_R5G6B5;

	Mtx44 proj;
	guOrtho(proj, 0, mHeight-1, 0, mWidth-1, -10, 10);
	GX_LoadProjectionMtx(proj, GX_ORTHOGRAPHIC);

	GX_SetCullMode(GX_CULL_NONE);
	GX_SetZMode(GX_FALSE, GX_LEQUAL, GX_TRUE);
	GX_SetColorUpdate(GX_TRUE);
	GX_SetAlphaUpdate(GX_TRUE);
	GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);

	GX_ClearVtxDesc();
	GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
	GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
	GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
	GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
	GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
	GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);

	GX_InvalidateTexAll();
	SetVideoOnlyDraw(false);
	return 1;
}

bool GLInterface::Redraw(Rect* theClipRect)
{
	float aCursorX, aCursorY;
	GcGetCursorPos(aCursorX, aCursorY);
	GcDrawCursor(aCursorX, aCursorY);

	Flush();
	GX_DrawDone();

	if (mApp && mApp->mWidgetManager)
		mApp->mWidgetManager->MarkAllDirty();

	return true;
}

void GLInterface::SetVideoOnlyDraw(bool videoOnly)
{
	if (mScreenImage) delete mScreenImage;
	mScreenImage = new GLImage(this);
	mScreenImage->mWidth = mWidth;
	mScreenImage->mHeight = mHeight;
	mScreenImage->SetImageMode(false, false);
}

void GLInterface::SetCursorPos(int theCursorX, int theCursorY)
{
	mNextCursorX = theCursorX;
	mNextCursorY = theCursorY;
}

bool GLInterface::PreDraw()
{
	gLinearFilter = false;
	SetLinearFilter(false);
	SetDrawMode(Graphics::DRAWMODE_NORMAL);
	return true;
}

void GLInterface::Flush()
{
	GfxEnd();
}

bool GLInterface::CreateImageTexture(MemoryImage *theImage)
{
	bool wantPurge = false;
	if(theImage->mD3DData==NULL)
	{
		theImage->mD3DData = new TextureData();
		wantPurge = theImage->mPurgeBits;
		AutoCrit aCrit(mCritSect);
		mImageSet.insert(theImage);
	}
	TextureData *aData = (TextureData*)theImage->mD3DData;
	aData->CheckCreateTextures(theImage);
	if (wantPurge)
		theImage->PurgeBits();
	return aData->mPixelFormat != PixelFormat_Unknown;
}

bool GLInterface::RecoverBits(MemoryImage* theImage)
{
	if (theImage->mD3DData == NULL) return false;
	TextureData* aData = (TextureData*) theImage->mD3DData;
	if (aData->mBitsChangedCount != theImage->mBitsChangedCount)
		return false;
	uint32_t* aBits = theImage->mBits;
	if (aBits == NULL) return false;
	(void)aData;
	return true;
}

void GLInterface::PushTransform(const SexyMatrix3 &theTransform, bool concatenate)
{
	if (mTransformStack.empty() || !concatenate)
		mTransformStack.push_back(theTransform);
	else
	{
		SexyMatrix3 &aTrans = mTransformStack.back();
		mTransformStack.push_back(theTransform*aTrans);
	}
}

void GLInterface::PopTransform()
{
	if (!mTransformStack.empty())
		mTransformStack.pop_back();
}

void GLInterface::Blt(Image* theImage, float theX, float theY, const Rect& theSrcRect, const Color& theColor, int theDrawMode, bool linearFilter)
{
	if (!mTransformStack.empty())
	{
		BltClipF(theImage,theX,theY,theSrcRect,NULL,theColor,theDrawMode);
		return;
	}
	if (!PreDraw()) return;
	MemoryImage* aSrcMemoryImage = (MemoryImage*) theImage;
	if (!CreateImageTexture(aSrcMemoryImage)) return;
	SetDrawMode(theDrawMode);
	TextureData *aData = (TextureData*)aSrcMemoryImage->mD3DData;
	SetLinearFilter(linearFilter);
	aData->Blt(theX,theY,theSrcRect,theColor);
}

void GLInterface::BltClipF(Image* theImage, float theX, float theY, const Rect& theSrcRect, const Rect *theClipRect, const Color& theColor, int theDrawMode)
{
	SexyTransform2D aTransform;
	aTransform.Translate(theX, theY);
	BltTransformed(theImage,theClipRect,theColor,theDrawMode,theSrcRect,aTransform,true);
}

void GLInterface::BltMirror(Image* theImage, float theX, float theY, const Rect& theSrcRect, const Color& theColor, int theDrawMode, bool linearFilter)
{
	SexyTransform2D aTransform;
	aTransform.Translate(-theSrcRect.mWidth,0);
	aTransform.Scale(-1, 1);
	aTransform.Translate(theX, theY);
	BltTransformed(theImage,NULL,theColor,theDrawMode,theSrcRect,aTransform,linearFilter);
}

void GLInterface::StretchBlt(Image* theImage,  const Rect& theDestRect, const Rect& theSrcRect, const Rect* theClipRect, const Color &theColor, int theDrawMode, bool fastStretch, bool mirror)
{
	float xScale = (float)theDestRect.mWidth / theSrcRect.mWidth;
	float yScale = (float)theDestRect.mHeight / theSrcRect.mHeight;
	SexyTransform2D aTransform;
	if (mirror)
	{
		aTransform.Translate(-theSrcRect.mWidth,0);
		aTransform.Scale(-xScale, yScale);
	}
	else
		aTransform.Scale(xScale, yScale);
	aTransform.Translate(theDestRect.mX, theDestRect.mY);
	BltTransformed(theImage,theClipRect,theColor,theDrawMode,theSrcRect,aTransform,!fastStretch);
}

void GLInterface::BltRotated(Image* theImage, float theX, float theY, const Rect* theClipRect, const Color& theColor, int theDrawMode, double theRot, float theRotCenterX, float theRotCenterY, const Rect& theSrcRect)
{
	SexyTransform2D aTransform;
	aTransform.Translate(-theRotCenterX, -theRotCenterY);
	aTransform.RotateRad(theRot);
	aTransform.Translate(theX+theRotCenterX,theY+theRotCenterY);
	BltTransformed(theImage,theClipRect,theColor,theDrawMode,theSrcRect,aTransform,true);
}

void GLInterface::BltTransformed(Image* theImage, const Rect* theClipRect, const Color& theColor, int theDrawMode, const Rect &theSrcRect, const SexyMatrix3 &theTransform, bool linearFilter, float theX, float theY, bool center)
{
	if (!PreDraw()) return;
	MemoryImage* aSrcMemoryImage = (MemoryImage*) theImage;
	if (!CreateImageTexture(aSrcMemoryImage)) return;
	SetDrawMode(theDrawMode);
	TextureData *aData = (TextureData*)aSrcMemoryImage->mD3DData;

	if (!mTransformStack.empty())
	{
		SetLinearFilter(true);
		if (theX!=0 || theY!=0)
		{
			SexyTransform2D aTransform;
			if (center) aTransform.Translate(-theSrcRect.mWidth/2.0f,-theSrcRect.mHeight/2.0f);
			aTransform = theTransform * aTransform;
			aTransform.Translate(theX,theY);
			aTransform = mTransformStack.back() * aTransform;
			aData->BltTransformed(aTransform, theSrcRect, theColor, theClipRect);
		}
		else
		{
			SexyTransform2D aTransform = mTransformStack.back()*theTransform;
			aData->BltTransformed(aTransform, theSrcRect, theColor, theClipRect, theX, theY, center);
		}
	}
	else
	{
		SetLinearFilter(linearFilter);
		aData->BltTransformed(theTransform, theSrcRect, theColor, theClipRect, theX, theY, center);
	}
}

void GLInterface::DrawLine(double theStartX, double theStartY, double theEndX, double theEndY, const Color& theColor, int theDrawMode)
{
	if (!PreDraw()) return;
	SetDrawMode(theDrawMode);
	float x1, y1, x2, y2;
	if (!mTransformStack.empty())
	{
		SexyVector2 p1(theStartX,theStartY);
		SexyVector2 p2(theEndX,theEndY);
		p1 = mTransformStack.back()*p1;
		p2 = mTransformStack.back()*p2;
		x1 = p1.x; y1 = p1.y; x2 = p2.x; y2 = p2.y;
	}
	else
	{
		x1 = theStartX; y1 = theStartY; x2 = theEndX; y2 = theEndY;
	}
	GX_SetTevOp(GX_TEVSTAGE0, GX_PASSCLR);
	GX_ClearVtxDesc();
	GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
	GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
	GLVertex aVertex[3] = {
		{ {x1},{y1},{0},{theColor.ToInt()},{0},{0} },
		{ {x2},{y2},{0},{theColor.ToInt()},{0},{0} },
		{ {x2+0.5f},{y2+0.5f},{0},{theColor.ToInt()},{0},{0} },
	};
	GfxBegin(GX_LINESTRIP);
	GfxAddVertices(aVertex, 3);
	GfxEnd();
	GX_SetTevOp(GX_TEVSTAGE0, GX_MODULATE);
	GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
}

void GLInterface::FillRect(const Rect& theRect, const Color& theColor, int theDrawMode)
{
	if (!PreDraw()) return;
	SetDrawMode(theDrawMode);
	float x = theRect.mX - 0.5f;
	float y = theRect.mY - 0.5f;
	float aWidth = theRect.mWidth;
	float aHeight = theRect.mHeight;
	GLVertex aVertex[4] = {
		{ {x},        {y},         {0},{theColor.ToInt()},{0},{0} },
		{ {x},        {y+aHeight}, {0},{theColor.ToInt()},{0},{0} },
		{ {x+aWidth}, {y},         {0},{theColor.ToInt()},{0},{0} },
		{ {x+aWidth}, {y+aHeight}, {0},{theColor.ToInt()},{0},{0} }
	};
	if (!mTransformStack.empty())
	{
		SexyVector2 p[4] = { SexyVector2(x, y), SexyVector2(x,y+aHeight), SexyVector2(x+aWidth, y) , SexyVector2(x+aWidth, y+aHeight) };
		int i;
		for (i=0; i<4; i++)
		{
			p[i] = mTransformStack.back()*p[i];
			p[i].x -= 0.5f; p[i].y -= 0.5f;
			aVertex[i].sx = p[i].x; aVertex[i].sy = p[i].y;
		}
	}
	GX_SetTevOp(GX_TEVSTAGE0, GX_PASSCLR);
	GX_ClearVtxDesc();
	GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
	GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
	GfxBegin(GX_QUADS);
	GfxAddVertices(aVertex, 4);
	GfxEnd();
	GX_SetTevOp(GX_TEVSTAGE0, GX_MODULATE);
	GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
}

void GLInterface::DrawTriangle(const TriVertex &p1, const TriVertex &p2, const TriVertex &p3, const Color &theColor, int theDrawMode)
{
	if (!PreDraw()) return;
	SetDrawMode(theDrawMode);
	unsigned int aColor = (theColor.mRed << 0) | (theColor.mGreen << 8) | (theColor.mBlue << 16) | (theColor.mAlpha << 24);
	unsigned int col1 = GetColorFromTriVertex(p1, aColor);
	unsigned int col2 = GetColorFromTriVertex(p1, aColor);
	unsigned int col3 = GetColorFromTriVertex(p1, aColor);
	GX_SetTevOp(GX_TEVSTAGE0, GX_PASSCLR);
	GX_ClearVtxDesc();
	GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
	GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
	GLVertex aVertex[3] = {
		{ {p1.x}, {p1.y}, {0}, {col1}, {0},{0} },
		{ {p2.x}, {p2.y}, {0}, {col2}, {0},{0} },
		{ {p3.x}, {p3.y}, {0}, {col3}, {0},{0} },
	};
	GfxBegin(GX_TRIANGLESTRIP);
	GfxAddVertices(aVertex, 3);
	GfxEnd();
	GX_SetTevOp(GX_TEVSTAGE0, GX_MODULATE);
	GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
}

void GLInterface::DrawTriangleTex(const TriVertex &p1, const TriVertex &p2, const TriVertex &p3, const Color &theColor, int theDrawMode, Image *theTexture, bool blend)
{
	TriVertex aVertices[1][3] = {{p1, p2, p3}};
	DrawTrianglesTex(aVertices,1,theColor,theDrawMode,theTexture,blend);
}

void GLInterface::DrawTrianglesTex(const TriVertex theVertices[][3], int theNumTriangles, const Color &theColor, int theDrawMode, Image *theTexture, float tx, float ty, bool blend)
{
	if (!PreDraw()) return;
	MemoryImage* aSrcMemoryImage = (MemoryImage*)theTexture;
	if (!CreateImageTexture(aSrcMemoryImage)) return;
	SetDrawMode(theDrawMode);
	TextureData *aData = (TextureData*)aSrcMemoryImage->mD3DData;
	SetLinearFilter(blend);
	unsigned int aColor = (theColor.mRed << 0) | (theColor.mGreen << 8) | (theColor.mBlue << 16) | (theColor.mAlpha << 24);
	aData->BltTriangles(theVertices, theNumTriangles, aColor, tx, ty);
}

void GLInterface::DrawTrianglesTexStrip(const TriVertex theVertices[], int theNumTriangles, const Color &theColor, int theDrawMode, Image *theTexture, float tx, float ty, bool blend)
{
	TriVertex aList[100][3];
	int aTriNum = 0;
	while (aTriNum < theNumTriangles)
	{
		int aMaxTriangles = std::min(100,theNumTriangles - aTriNum);
		for (int i=0; i<aMaxTriangles; i++)
		{
			aList[i][0] = theVertices[aTriNum];
			aList[i][1] = theVertices[aTriNum+1];
			aList[i][2] = theVertices[aTriNum+2];
			aTriNum++;
		}
		DrawTrianglesTex(aList,aMaxTriangles,theColor,theDrawMode,theTexture, tx, ty, blend);
	}
}

void GLInterface::FillPoly(const Point theVertices[], int theNumVertices, const Rect *theClipRect, const Color &theColor, int theDrawMode, int tx, int ty)
{
    // Stubbed out for GameCube
}
