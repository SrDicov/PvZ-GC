#include "GcPvzServices.h"

#include <ogc/system.h>
#include <ogc/dvd.h>
#include <sdcard/gcsd.h>
#include <iso9660.h>

#include <fat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <string>

static std::string s_savePrefix;
static std::string s_resourcePrefix;
static bool s_audioAvailable = true;

static bool s_fatMounted = false;

static void GcTryMountFat()
{
    if (s_fatMounted) return;
    bool res = fatInitDefault();
    printf("[GC] fatInitDefault returned %d\n", res);
    if (res)
        s_fatMounted = true;
}

#include <sys/iosupport.h>
#include <malloc.h>
#include <ogc/dvd.h>
#include <string.h>
#include <ctype.h>

static void* s_fst = NULL;
static const char* s_fst_strings = NULL;
static uint32_t s_fst_num_entries = 0;

typedef struct {
    uint8_t is_dir;
    uint8_t name_offset[3];
    uint32_t file_offset;
    uint32_t file_length;
} FSTEntry;

static void GcInitFST() {
    if (s_fst) return;
    DVD_Init();
    int mount_res = DVD_Mount();
    if (mount_res < 0) {
        printf("[GC FST ERROR] DVD_Mount failed with %d\n", mount_res);
    } else {
        printf("[GC FST] DVD mounted successfully\n");
    }
    
    // Read DVD header (sector 0)
    void* sector0 = memalign(32, 2048);
    dvdcmdblk cb;
    if (DVD_ReadPrio(&cb, sector0, 2048, 0, 2) <= 0) {
        printf("[GC FST ERROR] Failed to read sector 0\n");
        free(sector0);
        return;
    }
    // FST offset and size are at 0x424 and 0x428
    uint32_t fst_offset = ((uint32_t*)sector0)[0x424/4];
    uint32_t fst_size   = ((uint32_t*)sector0)[0x428/4];
    free(sector0);
    
    if (fst_size == 0) return;
    
    uint32_t aligned_size = (fst_size + 31) & ~31;
    s_fst = memalign(32, aligned_size);
    if (DVD_ReadPrio(&cb, s_fst, aligned_size, fst_offset, 2) <= 0) {
        printf("[GC FST ERROR] Failed to read FST at 0x%08X (size %u)\n", fst_offset, aligned_size);
        free(s_fst);
        s_fst = NULL;
        return;
    }
    
    FSTEntry* root = (FSTEntry*)s_fst;
    s_fst_num_entries = root->file_length;
    s_fst_strings = (const char*)s_fst + s_fst_num_entries * 12;
    printf("[GC FST] Loaded %u entries from offset 0x%08X (size %u)\n", s_fst_num_entries, fst_offset, fst_size);
}

static int GcFindFST(const char* path) {
    if (!s_fst) return -1;
    if (path[0] == '/') path++;
    if (path[0] == 0) return 0;
    
    // Quick and dirty flat search (path must match exact relative path)
    // Actually, FST entries only have base names! We need to walk the tree.
    // Or we can just flat-search for the base name for main.pak
    FSTEntry* entries = (FSTEntry*)s_fst;
    
    // Get basename of path
    const char* basename_start = strrchr(path, '/');
    if (basename_start) basename_start++;
    else basename_start = path;
    
    // Trim trailing whitespace/\r/\n
    char basename[256];
    strncpy(basename, basename_start, 255);
    basename[255] = '\0';
    for (int i = strlen(basename) - 1; i >= 0; i--) {
        if (basename[i] == '\r' || basename[i] == '\n' || basename[i] == ' ')
            basename[i] = '\0';
        else
            break;
    }
    
    for (uint32_t i = 1; i < s_fst_num_entries; i++) {
        if (!entries[i].is_dir) {
            uint32_t name_off = (entries[i].name_offset[0] << 16) | (entries[i].name_offset[1] << 8) | entries[i].name_offset[2];
            const char* name = s_fst_strings + name_off;
            if (strcasecmp(name, basename) == 0) {
                return i;
            }
        }
    }
    return -1;
}

typedef struct {
    uint32_t offset;
    uint32_t size;
    uint32_t pos;
} my_dvd_t;

static int my_dvd_open(struct _reent *r, void *fileStruct, const char *path, int flags, int mode) {
    GcInitFST();
    int entry_idx = GcFindFST(path);
    if (entry_idx < 0) {
        // Comment out failure print to avoid spam
        // printf("[GC DVD] my_dvd_open failed to find path: '%s'\n", path);
        return -1;
    }
    
    FSTEntry* entries = (FSTEntry*)s_fst;
    my_dvd_t *fd = (my_dvd_t*)fileStruct;
    fd->offset = entries[entry_idx].file_offset;
    fd->size = entries[entry_idx].file_length;
    fd->pos = 0;
    
    // printf("[GC DVD] Opened %s at 0x%08X size %u\n", path, fd->offset, fd->size);
    return (int)fd;
}

static int my_dvd_close(struct _reent *r, void *fd) {
    return 0;
}

static ssize_t my_dvd_read(struct _reent *r, void *fd, char *ptr, size_t len) {
    my_dvd_t *myfd = (my_dvd_t*)fd;
    if (myfd->pos >= myfd->size) return 0;
    if (myfd->pos + len > myfd->size) len = myfd->size - myfd->pos;

    // DVD_ReadPrio requires 4-byte aligned offsets and 32-byte aligned lengths.
    // Calculate the actual offset and length to read from DVD
    uint32_t abs_pos = myfd->offset + myfd->pos;
    uint32_t aligned_offset = abs_pos & ~31;
    uint32_t offset_diff = abs_pos - aligned_offset;
    
    uint32_t aligned_len = (len + offset_diff + 31) & ~31;
    
    void *buf = memalign(32, aligned_len);
    if (!buf) return -1;

    dvdcmdblk cb;
    int res = DVD_ReadPrio(&cb, buf, aligned_len, aligned_offset, 2);
    if (res > 0) {
        memcpy(ptr, (char*)buf + offset_diff, len);
        myfd->pos += len;
        free(buf);
        // if (len > 0) {
        //     printf("[GC DVD] Read %u bytes, first char: %02X\n", (unsigned)len, (unsigned char)ptr[0]);
        // }
        return len;
    }
    printf("[GC DVD] DVD_ReadPrio failed with %d (aligned_len %u, aligned_offset %08X)\n", res, aligned_len, aligned_offset);
    free(buf);
    return -1;
}

static off_t my_dvd_seek(struct _reent *r, void *fd, off_t pos, int dir) {
    my_dvd_t *myfd = (my_dvd_t*)fd;
    if (dir == SEEK_SET) myfd->pos = pos;
    else if (dir == SEEK_CUR) myfd->pos += pos;
    else if (dir == SEEK_END) myfd->pos = myfd->size + pos;
    return myfd->pos;
}

static const devoptab_t dotab_dvd = {
    "pakdvd", sizeof(my_dvd_t),
    my_dvd_open, my_dvd_close, NULL,
    my_dvd_read, my_dvd_seek, NULL
};

void GcPvzInitServices(const char* theArgv0)
{
    static bool sDone = false;
    if (sDone) return;
    sDone = true;

    DVD_Init();
    int res = AddDevice(&dotab_dvd);
    printf("[GC] AddDevice pakdvd returned %d\n", res);
    
    // Also mount FAT for save files
    bool fatMounted = fatInitDefault();
    if (fatMounted) s_fatMounted = true;

    s_resourcePrefix = "pakdvd:/";
    s_savePrefix = "fat:/PVZ/";

    printf("[GC] save prefix: '%s'  resource prefix: '%s'\n",
           s_savePrefix.c_str(), s_resourcePrefix.c_str());
}

const char* GcGetSavePrefix(void)
{
    return s_savePrefix.c_str();
}

const char* GcGetResourcePrefix(void)
{
    return "pakdvd:/";
}

bool GcAudioAvailable(void)
{
    return s_audioAvailable;
}

namespace Sexy {
    void GcMixerIoPauseBegin() {}
    void GcMixerIoPauseEnd() {}
    bool GcMusicPlay(unsigned char*, int, bool) { return false; }
    void GcMusicStop() {}
    void GcMusicSetVolume(double) {}
    void GcMusicSetPaused(bool) {}
    void GcMixerSetLoadPause(bool) {}
    void GcMixerHealthTick() {}
    void GcMusicSetMasterVolume(double) {}
}
void GcGetCursorPos(float& x, float& y) { x = 0; y = 0; }
void GcDrawCursor(float x, float y) {}
