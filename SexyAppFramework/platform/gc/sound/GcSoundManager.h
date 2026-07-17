#ifndef __GCSOUNDMANAGER_H__
#define __GCSOUNDMANAGER_H__
#ifdef GC_PLATFORM

// Real sound for the GameCube/Wii build. Sound effects (.ogg via libvorbisidec,
// .wav PCM) are decoded at load time into PCM in main RAM; the DSP (AX) mixes up
// to 64 hardware voices (volume/pan/pitch, looping) and streams music.
//
// Unlike PS2 there is NO custom mixer thread and NO SIF serialization: AX runs
// on the DSP and is driven purely by CPU/DMA. Ps2MixerIoPauseBegin/End become
// no-ops.

#include "sound/SoundManager.h"
#include "sound/SoundInstance.h"
#include <list>

namespace Sexy
{

class GcSoundManager;

struct GcSample
{
    short*  mPCM;       // 22050Hz mono
    int     mNumSamples;
    GcSample() : mPCM(0), mNumSamples(0) {}
};

struct GcVoice
{
    int     mActive;
    int     mStopRequest;
    const short* mData;
    int     mNumSamples;
    unsigned long long mPos;
    unsigned int mStep;
    int     mVolL;
    int     mVolR;
    int     mLooping;
    int     mSerial;
};

class GcSoundInstance : public SoundInstance
{
public:
    GcSoundManager* mManager;
    int             mSfxID;
    int             mVoice;
    int             mVoiceSerial;
    double          mBaseVolume;
    double          mVolume;
    int             mBasePan;
    int             mPan;
    double          mPitchRatio;
    bool            mReleased;
    bool            mAutoRelease;

    GcSoundInstance(GcSoundManager* theManager, int theSfxID);

    bool                VoiceAlive();
    void                ApplyVolume();

    virtual void        Release();
    virtual void        SetBaseVolume(double theBaseVolume);
    virtual void        SetBasePan(int theBasePan);
    virtual void        AdjustPitch(double theNumSteps);
    virtual void        SetVolume(double theVolume);
    virtual void        SetPan(int thePosition);
    virtual bool        Play(bool looping, bool autoRelease);
    virtual void        Stop();
    virtual bool        IsPlaying();
    virtual bool        IsReleased();
    virtual double      GetVolume();
};

class GcSoundManager : public SoundManager
{
public:
    bool        mInitialized;
    GcSample    mSamples[MAX_SOURCE_SOUNDS];
    std::string mSourceFileNames[MAX_SOURCE_SOUNDS];
    double      mBaseVolumes[MAX_SOURCE_SOUNDS];
    int         mBasePans[MAX_SOURCE_SOUNDS];
    double      mMasterVolume;

    std::list<GcSoundInstance*> mInstances;

    GcSoundManager();
    virtual ~GcSoundManager();

    void                ReapDeadInstances();
    bool                EnsureSampleLoaded(unsigned int theSfxID);
    bool                EnsureSampleLoadedLocked(unsigned int theSfxID);
    int                 StartVoice(const GcSample& theSample, unsigned int theStep, int theVolL, int theVolR, bool looping, int& theSerialOut);

    virtual bool        Initialized();
    virtual bool        LoadSound(unsigned int theSfxID, const std::string& theFilename);
    virtual int         LoadSound(const std::string& theFilename);
    virtual void        ReleaseSound(unsigned int theSfxID);
    virtual void        SetVolume(double theVolume);
    virtual bool        SetBaseVolume(unsigned int theSfxID, double theBaseVolume);
    virtual bool        SetBasePan(unsigned int theSfxID, int theBasePan);
    virtual SoundInstance* GetSoundInstance(unsigned int theSfxID);
    virtual void        ReleaseSounds();
    virtual void        ReleaseChannels();
    virtual double      GetMasterVolume();
    virtual void        SetMasterVolume(double theVolume);
    virtual void        Flush();
    virtual void        SetCooperativeWindow(HWND theHWnd);
    virtual void        StopAllSounds();
    virtual int         GetFreeSoundId();
    virtual int         GetNumSounds();
    virtual void        PurgeSounds();
    virtual void        PreloadSound(unsigned int theSfxID);
};

// Streamed music (OGG). The whole compressed file lives in RAM and is decoded
// incrementally by the AX streaming voice. No disc/SIF traffic outside decode.
bool GcMusicPlay(unsigned char* theOggData, int theSize, bool theLoop);
void GcMusicStop();
void GcMusicSetPaused(bool thePaused);
bool GcMusicIsPlaying();
void GcMusicSetVolume(double theVolume);
void GcMusicSetMasterVolume(double theVolume);

// No-op pause scopes (no SIF contention on GC/Wii).
void GcMixerSetLoadPause(bool thePaused);
void GcMixerIoPauseBegin();
void GcMixerIoPauseEnd();

struct GcMixerIoPauseScope
{
    GcMixerIoPauseScope()  { GcMixerIoPauseBegin(); }
    ~GcMixerIoPauseScope() { GcMixerIoPauseEnd(); }
};

void GcMixerHealthTick();

}

#endif // GC_PLATFORM
#endif // __GCSOUNDMANAGER_H__
