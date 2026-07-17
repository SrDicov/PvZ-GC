#pragma once
#ifdef GC_PLATFORM

#include "PakInterface.h"

class GcPakInterface : public PakInterface {
public:
    GcPakInterface();
    ~GcPakInterface();

    static bool GcDVDReadAligned(void* dst, int offset, int size);
    bool FReadDVDAligned(void* thePtr, int theElemSize, int theCount, PFILE* theFile);
    int FSeekDVDAligned(PFILE* theFile, long theOffset, int theOrigin);
    long FTellDVDAligned(PFILE* theFile);
};

#endif