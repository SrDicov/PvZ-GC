#include "GcPakInterface.h"
#include "PakInterface.h"
#include "GcPvzServices.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>

// For GameCube/Wii, standard file I/O works via newlib's disc_io layer
// DVD reads are handled by libfat/libogc's device drivers
// The key requirement is 32-byte alignment for DMA, which memalign handles

GcPakInterface::GcPakInterface() : PakInterface() {}

GcPakInterface::~GcPakInterface() {}

bool GcPakInterface::FReadDVDAligned(void* thePtr, int theElemSize, int theCount, PFILE* theFile) {
    size_t totalSize = theElemSize * theCount;
    if (totalSize == 0) return true;

    // Check if the destination pointer is 32-byte aligned for direct DMA
    if (((uintptr_t)thePtr & 0x1F) == 0) {
        return fread(thePtr, 1, totalSize, theFile->mFP) == totalSize;
    }

    // If not aligned, read through an aligned bounce buffer to prevent DSI exceptions
    void* bounceBuf = memalign(32, totalSize);
    if (!bounceBuf) return false;

    size_t bytesRead = fread(bounceBuf, 1, totalSize, theFile->mFP);
    if (bytesRead > 0) {
        memcpy(thePtr, bounceBuf, bytesRead);
    }
    free(bounceBuf);

    return bytesRead == totalSize;
}

int GcPakInterface::FSeekDVDAligned(PFILE* theFile, long theOffset, int theOrigin) {
    return fseek(theFile->mFP, theOffset, theOrigin);
}

long GcPakInterface::FTellDVDAligned(PFILE* theFile) {
    return ftell(theFile->mFP);
}