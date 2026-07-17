#include "GcSoundManager.h"
#include "../GcPvzServices.h"
#include "../GcTrace.h"

#include <asndlib.h>
#include <malloc.h>
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <tremor/ivorbisfile.h>

using namespace Sexy;

struct MemFile {
    const unsigned char* data;
    int size;
    int pos;
};

static size_t mem_read(void* ptr, size_t size, size_t nmemb, void* datasource) {
    MemFile* m = (MemFile*)datasource;
    size_t bytes = size * nmemb;
    if (m->pos + bytes > m->size)
        bytes = m->size - m->pos;
    if (bytes > 0) {
        memcpy(ptr, m->data + m->pos, bytes);
        m->pos += bytes;
    }
    return bytes / size;
}

static int mem_seek(void* datasource, ogg_int64_t offset, int whence) {
    MemFile* m = (MemFile*)datasource;
    if (whence == SEEK_SET) m->pos = offset;
    else if (whence == SEEK_CUR) m->pos += offset;
    else if (whence == SEEK_END) m->pos = m->size + offset;
    if (m->pos < 0) m->pos = 0;
    if (m->pos > m->size) m->pos = m->size;
    return 0;
}

static int mem_close(void* datasource) {
    return 0;
}

static long mem_tell(void* datasource) {
    MemFile* m = (MemFile*)datasource;
    return m->pos;
}

static ov_callbacks mem_callbacks = {
    mem_read,
    mem_seek,
    mem_close,
    mem_tell
};

#define GC_MIX_RATE        22050
#define GC_NUM_VOICES      16
#define GC_VOL_ONE         255

static volatile int s_masterVol = GC_VOL_ONE;
static volatile int s_musActive = 0;
static volatile int s_musStopReq = 0;
static volatile int s_musPaused = 0;
static volatile int s_musLoop = 1;
static volatile int s_musVol = GC_VOL_ONE;
static volatile int s_musMaster = GC_VOL_ONE;
static int s_musVoice = 0;
static OggVorbis_File* s_musVorbis = NULL;
static int s_musChannels = 2;
static int s_musRate = 44100;
static int s_musTotalSamples = 0;
static int s_musLoopStart = 0;
static lwp_t s_audioThread = LWP_THREAD_NULL;
static volatile int s_audioThreadRun = 0;
static MemFile s_musMemFile;
static unsigned char* s_musOggData = NULL;


static void GcAxCallback(s32 voice) { (void)voice; }

static void* GcAxAudioThread(void* arg) {
    (void)arg;
    short pcmBuf[2048];
    while (s_audioThreadRun) {
        if (s_musActive && !s_musPaused && !s_musStopReq && s_musVorbis) {
            int framesDecoded = 0;
            while (framesDecoded < 1024) {
                int bitstream = 0;
                long n = ov_read(s_musVorbis, (char*)(pcmBuf + framesDecoded * s_musChannels),
                                (1024 - framesDecoded) * s_musChannels * sizeof(short),
                                &bitstream);
                if (n <= 0) {
                    if (s_musLoop) {
                        ov_pcm_seek(s_musVorbis, 0);
                        continue;
                    }
                    s_musActive = 0;
                    break;
                }
                framesDecoded += n / (s_musChannels * sizeof(short));
            }
            if (framesDecoded > 0) {
                DCFlushRange(pcmBuf, framesDecoded * s_musChannels * sizeof(short));
                ASND_AddVoice(s_musVoice, pcmBuf, framesDecoded * s_musChannels * sizeof(short));
            }
        }
        usleep(16000);
    }
    return NULL;
}

GcSoundManager::GcSoundManager() {
    mInitialized = false;
    mMasterVolume = 1.0;
    for (int i = 0; i < MAX_SOURCE_SOUNDS; i++) {
        mBaseVolumes[i] = 1.0;
        mBasePans[i] = 0;
    }
    for (int i = 0; i < MAX_SOURCE_SOUNDS; i++) {
        mSamples[i].mPCM = NULL;
        mSamples[i].mNumSamples = 0;
        mSourceFileNames[i].clear();
    }

    if (!GcAudioAvailable()) {
        printf("[GC] sound: ASND unavailable, staying silent\n");
        return;
    }

    ASND_Init();
    ASND_Pause(0);

    s_audioThreadRun = 1;
    LWP_CreateThread(&s_audioThread, GcAxAudioThread, NULL, NULL, 8192, 60);

    mInitialized = true;
    printf("[GC] sound: ASND initialized (%d voices)\n", GC_NUM_VOICES);
}

GcSoundManager::~GcSoundManager() {
    StopAllSounds();
    s_audioThreadRun = 0;
    if (s_audioThread != LWP_THREAD_NULL) LWP_JoinThread(s_audioThread, NULL);
    GcMusicStop();
    ReleaseSounds();
    for (std::list<GcSoundInstance*>::iterator it = mInstances.begin(); it != mInstances.end(); ++it)
        delete *it;
    mInstances.clear();
    ASND_End();
}

void GcSoundManager::ReapDeadInstances() {
    for (std::list<GcSoundInstance*>::iterator it = mInstances.begin(); it != mInstances.end();) {
        GcSoundInstance* inst = *it;
        if ((inst->mReleased || inst->mAutoRelease) && !inst->VoiceAlive()) {
            delete inst;
            it = mInstances.erase(it);
        } else
            ++it;
    }
}

int GcSoundManager::StartVoice(const GcSample& theSample, unsigned int theStep, int theVolL, int theVolR, bool looping, int& theSerialOut) {
    if (!mInitialized || theSample.mPCM == NULL || theSample.mNumSamples <= 0)
        return -1;

    int voice = ASND_GetFirstUnusedVoice();
    if (voice < 0) return -1;

    int volL = (theVolL * s_masterVol) / GC_VOL_ONE;
    int volR = (theVolR * s_masterVol) / GC_VOL_ONE;
    if (volL > GC_VOL_ONE) volL = GC_VOL_ONE;
    if (volR > GC_VOL_ONE) volR = GC_VOL_ONE;

    int pitch = (int)((theStep / 65536.0f) * GC_MIX_RATE);
    if (pitch < 1) pitch = 1;
    if (pitch > 48000) pitch = 48000;

    s32 result = ASND_SetVoice(voice, VOICE_MONO_16BIT, pitch, 0,
                              theSample.mPCM, theSample.mNumSamples * sizeof(short),
                              volL, volR, looping ? GcAxCallback : NULL);
    if (result != SND_OK) return -1;

    theSerialOut = voice + 1;
    return voice;
}

bool GcSoundManager::Initialized() { return mInitialized; }

bool GcSoundManager::LoadSound(unsigned int theSfxID, const std::string& theFilename) {
    if (theSfxID >= MAX_SOURCE_SOUNDS) return false;
    mSourceFileNames[theSfxID] = theFilename;
    return true;
}

static short* GcResample(const short* src, int srcFrames, int srcRate, int srcChannels, int* outFrames) {
    int dstFrames = (int)((long long)srcFrames * GC_MIX_RATE / srcRate);
    if (dstFrames < 1) dstFrames = 1;
    short* dst = (short*)memalign(32, dstFrames * sizeof(short));
    if (!dst) return NULL;
    for (int i = 0; i < dstFrames; i++) {
        long long srcPosFix = (long long)i * srcRate * 65536 / GC_MIX_RATE;
        int idx = (int)(srcPosFix >> 16);
        int frac = (int)((srcPosFix >> 8) & 0xFF);
        if (idx >= srcFrames - 1) { idx = srcFrames - 1; frac = 0; }
        int a, b;
        if (srcChannels == 1) { a = src[idx]; b = (idx + 1 < srcFrames) ? src[idx + 1] : a; }
        else { a = ((int)src[idx * 2] + src[idx * 2 + 1]) >> 1; b = (idx + 1 < srcFrames) ? (((int)src[(idx + 1) * 2] + src[(idx + 1) * 2 + 1]) >> 1) : a; }
        dst[i] = (short)(a + (((b - a) * frac) >> 8));
    }
    *outFrames = dstFrames;
    return dst;
}

static short* GcDecodeOgg(const unsigned char* data, int len, int* outSamples, int* outRate, int* outChannels) {
    MemFile mf = { data, len, 0 };
    OggVorbis_File vf;
    if (ov_open_callbacks(&mf, &vf, NULL, 0, mem_callbacks) < 0) {
        return NULL;
    }
    vorbis_info* vi = ov_info(&vf, -1);
    *outRate = vi->rate;
    *outChannels = vi->channels;
    int total = (int)ov_pcm_total(&vf, -1);
    *outSamples = total * vi->channels;

    short* pcm = (short*)memalign(32, (*outSamples) * sizeof(short));
    if (!pcm) { ov_clear(&vf); return NULL; }

    int read = 0;
    while (read < total) {
        int bitstream = 0;
        long n = ov_read(&vf, (char*)(pcm + read * vi->channels),
                          (total - read) * vi->channels * sizeof(short), &bitstream);
        if (n <= 0) break;
        read += n / (vi->channels * sizeof(short));
    }
    ov_clear(&vf);
    if (read != total) { free(pcm); return NULL; }
    return pcm;
}

static short* GcDecodeWav(const unsigned char* buf, int len, int* outSamples, int* outRate, int* outChannels) {
    if (len < 44 || memcmp(buf, "RIFF", 4) != 0 || memcmp(buf + 8, "WAVE", 4) != 0) return NULL;
    int fmtTag = 0, channels = 0, rate = 0, bits = 0;
    const unsigned char* data = NULL;
    int dataLen = 0;
    int pos = 12;
    while (pos + 8 <= len) {
        const unsigned char* chunk = buf + pos;
        int chunkLen = chunk[4] | (chunk[5] << 8) | (chunk[6] << 16) | (chunk[7] << 24);
        const unsigned char* body = chunk + 8;
        if (memcmp(chunk, "fmt ", 4) == 0 && chunkLen >= 16) {
            fmtTag = body[0] | (body[1] << 8);
            channels = body[2] | (body[3] << 8);
            rate = body[4] | (body[5] << 8) | (body[6] << 16) | (body[7] << 24);
            bits = body[14] | (body[15] << 8);
        } else if (memcmp(chunk, "data", 4) == 0) {
            data = body; dataLen = chunkLen;
        }
        pos += 8 + chunkLen + (chunkLen & 1);
    }
    if (fmtTag != 1 || !data || dataLen <= 0 || (bits != 8 && bits != 16) || (channels != 1 && channels != 2) || rate <= 0)
        return NULL;
    int frames = dataLen / (channels * (bits / 8));
    short* pcm16;
    short* tmp = NULL;
    if (bits == 16) pcm16 = (short*)data;
    else {
        tmp = (short*)memalign(32, frames * channels * sizeof(short));
        if (!tmp) return NULL;
        for (int i = 0; i < frames * channels; i++)
            tmp[i] = (short)((data[i] - 128) << 8);
        pcm16 = tmp;
    }
    short* resampled = GcResample(pcm16, frames, rate, channels, outSamples);
    *outRate = GC_MIX_RATE;
    *outChannels = 1;
    free(tmp);
    return resampled;
}

bool GcSoundManager::EnsureSampleLoaded(unsigned int theSfxID) {
    if (theSfxID >= MAX_SOURCE_SOUNDS) return false;
    if (mSamples[theSfxID].mPCM != NULL) return true;
    if (!mInitialized || mSourceFileNames[theSfxID].empty()) return false;

    const std::string& theFilename = mSourceFileNames[theSfxID];
    static const char* kFormats[] = { ".ogg", ".wav" };
    for (int f = 0; f < 2; f++) {
        std::string aFilename = theFilename + kFormats[f];
        FILE* fp = fopen(aFilename.c_str(), "rb");
        if (!fp) continue;

        fseek(fp, 0, SEEK_END);
        int aSize = ftell(fp);
        fseek(fp, 0, SEEK_SET);
        unsigned char* aData = (unsigned char*)memalign(32, aSize);
        if (!aData) { fclose(fp); continue; }
        fread(aData, 1, aSize, fp);
        fclose(fp);

        short* pcm = NULL;
        int numSamples = 0, rate = 0, channels = 0;
        if (f == 0)
            pcm = GcDecodeOgg(aData, aSize, &numSamples, &rate, &channels);
        else
            pcm = GcDecodeWav(aData, aSize, &numSamples, &rate, &channels);

        free(aData);
        if (pcm) {
            mSamples[theSfxID].mPCM = pcm;
            mSamples[theSfxID].mNumSamples = numSamples;
            return true;
        }
        printf("[GC] sound: failed to decode %s\n", aFilename.c_str());
    }
    mSourceFileNames[theSfxID].clear();
    return false;
}

bool GcSoundManager::EnsureSampleLoadedLocked(unsigned int theSfxID) {
    return EnsureSampleLoaded(theSfxID);
}

int GcSoundManager::LoadSound(const std::string& theFilename) {
    int aFound = -1;
    for (int i = 0; i < MAX_SOURCE_SOUNDS; i++)
        if (!mSourceFileNames[i].empty() && mSourceFileNames[i] == theFilename) { aFound = i; break; }
    if (aFound < 0) {
        int id = GetFreeSoundId();
        if (id >= 0 && LoadSound((unsigned int)id, theFilename)) aFound = id;
    }
    return aFound;
}

void GcSoundManager::ReleaseSound(unsigned int theSfxID) {
    if (theSfxID >= MAX_SOURCE_SOUNDS) return;
    if (mSamples[theSfxID].mPCM != NULL) {
        free(mSamples[theSfxID].mPCM);
        mSamples[theSfxID].mPCM = NULL;
        mSamples[theSfxID].mNumSamples = 0;
    }
    mSourceFileNames[theSfxID].clear();
}

void GcSoundManager::SetVolume(double theVolume) {
    mMasterVolume = theVolume;
    int fix = (int)(theVolume * GC_VOL_ONE);
    if (fix < 0) fix = 0; 
    if (fix > GC_VOL_ONE) fix = GC_VOL_ONE;
    s_masterVol = fix;
}

bool GcSoundManager::SetBaseVolume(unsigned int theSfxID, double theBaseVolume) {
    if (theSfxID >= MAX_SOURCE_SOUNDS) return false;
    mBaseVolumes[theSfxID] = theBaseVolume;
    return true;
}

bool GcSoundManager::SetBasePan(unsigned int theSfxID, int theBasePan) {
    if (theSfxID >= MAX_SOURCE_SOUNDS) return false;
    mBasePans[theSfxID] = theBasePan;
    return true;
}

SoundInstance* GcSoundManager::GetSoundInstance(unsigned int theSfxID) {
    ReapDeadInstances();
    if (theSfxID >= MAX_SOURCE_SOUNDS || !EnsureSampleLoadedLocked(theSfxID))
        return NULL;
    GcSoundInstance* inst = new GcSoundInstance(this, (int)theSfxID);
    inst->mBaseVolume = mBaseVolumes[theSfxID];
    inst->mBasePan = mBasePans[theSfxID];
    mInstances.push_back(inst);
    return inst;
}

void GcSoundManager::PreloadSound(unsigned int theSfxID) {
    if (theSfxID < MAX_SOURCE_SOUNDS) EnsureSampleLoaded(theSfxID);
}

void GcSoundManager::ReleaseSounds() {
    for (int i = 0; i < MAX_SOURCE_SOUNDS; i++) ReleaseSound(i);
}

void GcSoundManager::PurgeSounds() {
    for (int v = 0; v < GC_NUM_VOICES; v++)
        ASND_StopVoice(v);
    for (int i = 0; i < MAX_SOURCE_SOUNDS; i++) {
        if (mSamples[i].mPCM == NULL) continue;
        free(mSamples[i].mPCM);
        mSamples[i].mPCM = NULL;
        mSamples[i].mNumSamples = 0;
    }
    printf("[GC] purged sounds\n");
}

void GcSoundManager::ReleaseChannels() { StopAllSounds(); }
double GcSoundManager::GetMasterVolume() { return mMasterVolume; }
void GcSoundManager::SetMasterVolume(double theVolume) { SetVolume(theVolume); }
void GcSoundManager::Flush() {}
void GcSoundManager::SetCooperativeWindow(HWND) {}

void GcSoundManager::StopAllSounds() {
    for (int v = 0; v < GC_NUM_VOICES; v++)
        ASND_StopVoice(v);
    ReapDeadInstances();
}

int GcSoundManager::GetFreeSoundId() {
    for (int i = 0; i < MAX_SOURCE_SOUNDS; i++)
        if (mSamples[i].mPCM == NULL && mSourceFileNames[i].empty()) return i;
    return -1;
}

int GcSoundManager::GetNumSounds() {
    int count = 0;
    for (int i = 0; i < MAX_SOURCE_SOUNDS; i++)
        if (mSamples[i].mPCM != NULL) count++;
    return count;
}

// ---------------------------------------------------------------------------
// GcSoundInstance
// ---------------------------------------------------------------------------

GcSoundInstance::GcSoundInstance(GcSoundManager* theManager, int theSfxID) {
    mManager = theManager; mSfxID = theSfxID; mVoice = -1; mVoiceSerial = 0;
    mBaseVolume = 1.0; mVolume = 1.0; mBasePan = 0; mPan = 0;
    mPitchRatio = 1.0; mReleased = false; mAutoRelease = false;
}

bool GcSoundInstance::VoiceAlive() {
    return mVoice >= 0 && mVoice < GC_NUM_VOICES &&
        ASND_StatusVoice(mVoice) != SND_UNUSED;
}

void GcSoundInstance::ApplyVolume() {
    double vol = mBaseVolume * mVolume;
    if (vol < 0.0) vol = 0.0; 
    if (vol > 1.0) vol = 1.0;
    double volL = vol, volR = vol;
    int pan = mBasePan + mPan;
    if (pan < 0) volR *= pow(10.0, pan / 2000.0);
    else if (pan > 0) volL *= pow(10.0, -pan / 2000.0);
    if (VoiceAlive()) {
        int vL = (int)(volL * GC_VOL_ONE * s_masterVol / GC_VOL_ONE);
        int vR = (int)(volR * GC_VOL_ONE * s_masterVol / GC_VOL_ONE);
        ASND_ChangeVolumeVoice(mVoice, vL, vR);
    }
}

void GcSoundInstance::Release() { Stop(); mReleased = true; }
void GcSoundInstance::SetBaseVolume(double v) { mBaseVolume = v; ApplyVolume(); }
void GcSoundInstance::SetBasePan(int p) { mBasePan = p; ApplyVolume(); }
void GcSoundInstance::AdjustPitch(double s) { mPitchRatio = pow(2.0, s / 12.0); if (VoiceAlive()) ASND_ChangePitchVoice(mVoice, (int)(GC_MIX_RATE * mPitchRatio)); }
void GcSoundInstance::SetVolume(double v) { mVolume = v; ApplyVolume(); }
void GcSoundInstance::SetPan(int p) { mPan = p; ApplyVolume(); }

bool GcSoundInstance::Play(bool looping, bool autoRelease) {
    Stop();
    mAutoRelease = autoRelease;
    if (!mManager->EnsureSampleLoaded(mSfxID)) return false;
    double vol = mBaseVolume * mVolume;
    if (vol < 0.0) vol = 0.0; 
    if (vol > 1.0) vol = 1.0;
    double volL = vol, volR = vol;
    int pan = mBasePan + mPan;
    if (pan < 0) volR *= pow(10.0, pan / 2000.0);
    else if (pan > 0) volL *= pow(10.0, -pan / 2000.0);
    unsigned int step = (unsigned int)(65536.0 * mPitchRatio);
    mVoice = mManager->StartVoice(mManager->mSamples[mSfxID], step, (int)(volL * GC_VOL_ONE), (int)(volR * GC_VOL_ONE), looping, mVoiceSerial);
    return mVoice >= 0;
}

void GcSoundInstance::Stop() {
    if (VoiceAlive()) {
        ASND_StopVoice(mVoice);
    }
    mVoice = -1;
}

bool GcSoundInstance::IsPlaying() { return VoiceAlive(); }
bool GcSoundInstance::IsReleased() { return mReleased; }
double GcSoundInstance::GetVolume() { return mBaseVolume * mVolume; }

// ---------------------------------------------------------------------------
// Music streaming (OGG via libvorbisidec/tremor, ASND streaming voice)
// ---------------------------------------------------------------------------

bool GcMusicPlay(unsigned char* theOggData, int theSize, bool theLoop) {
    s_musOggData = theOggData;
    s_musMemFile.data = theOggData;
    s_musMemFile.size = theSize;
    s_musMemFile.pos = 0;

    s_musVorbis = (OggVorbis_File*)memalign(32, sizeof(OggVorbis_File));
    if (ov_open_callbacks(&s_musMemFile, s_musVorbis, NULL, 0, mem_callbacks) < 0) {
        free(s_musVorbis);
        s_musVorbis = NULL;
        free(theOggData);
        s_musOggData = NULL;
        return false;
    }
    vorbis_info* vi = ov_info(s_musVorbis, -1);
    s_musChannels = vi->channels;
    s_musRate = vi->rate;
    s_musTotalSamples = (int)ov_pcm_total(s_musVorbis, -1);
    s_musLoop = theLoop ? 1 : 0;
    s_musLoopStart = 0;
    s_musStopReq = 0;
    s_musPaused = 0;

    s_musVoice = ASND_GetFirstUnusedVoice();
    if (s_musVoice < 0) { ov_clear(s_musVorbis); free(s_musVorbis); s_musVorbis = NULL; return false; }

    short initBuf[2048];
    int bitstream = 0;
    long n = ov_read(s_musVorbis, (char*)initBuf, 1024 * s_musChannels * sizeof(short), &bitstream);
    if (n <= 0) { ov_clear(s_musVorbis); free(s_musVorbis); s_musVorbis = NULL; return false; }

    DCFlushRange(initBuf, n);

    s32 result = ASND_SetVoice(s_musVoice, s_musChannels == 2 ? VOICE_STEREO_16BIT : VOICE_MONO_16BIT, s_musRate, 0,
                              initBuf, n,
                              s_musVol * s_musMaster / GC_VOL_ONE, s_musVol * s_musMaster / GC_VOL_ONE,
                              GcAxCallback);
    if (result != SND_OK) { ov_clear(s_musVorbis); free(s_musVorbis); s_musVorbis = NULL; return false; }

    s_musActive = 1;
    return true;
}

void GcMusicStop() {
    if (s_musActive) {
        s_musActive = 0;
        s_musStopReq = 1;
    }
    if (s_musVoice >= 0) {
        ASND_StopVoice(s_musVoice);
        s_musVoice = -1;
    }
    if (s_musVorbis) {
        ov_clear(s_musVorbis);
        free(s_musVorbis);
        s_musVorbis = NULL;
    }
    if (s_musOggData) {
        free(s_musOggData);
        s_musOggData = NULL;
    }
    s_musStopReq = 0;
}

void GcMusicSetPaused(bool p) { s_musPaused = p ? 1 : 0; if (s_musVoice >= 0) ASND_PauseVoice(s_musVoice, p); }
bool GcMusicIsPlaying() { return s_musActive && !s_musPaused; }
void GcMusicSetVolume(double v) { int fix = (int)(v * GC_VOL_ONE); if (fix < 0) fix = 0; if (fix > GC_VOL_ONE) fix = GC_VOL_ONE; s_musVol = fix; if (s_musVoice >= 0) ASND_ChangeVolumeVoice(s_musVoice, fix * s_musMaster / GC_VOL_ONE, fix * s_musMaster / GC_VOL_ONE); }
void GcMusicSetMasterVolume(double v) { int fix = (int)(v * GC_VOL_ONE); if (fix < 0) fix = 0; if (fix > GC_VOL_ONE) fix = GC_VOL_ONE; s_musMaster = fix; if (s_musVoice >= 0) ASND_ChangeVolumeVoice(s_musVoice, s_musVol * fix / GC_VOL_ONE, s_musVol * fix / GC_VOL_ONE); }

void GcMixerSetLoadPause(bool) {}
void GcMixerIoPauseBegin() {}
void GcMixerIoPauseEnd() {}
void GcMixerHealthTick() {}