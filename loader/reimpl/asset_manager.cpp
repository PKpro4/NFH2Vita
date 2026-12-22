#include <psp2/io/stat.h>
#include "reimpl/asset_manager.h"
#include "config.h"
#include "utils/logger.h"
#include "utils/paths.h"

#include <pthread.h>
#include <malloc.h>
#include <cstring>
#include <cstdio>
#include <string>
#include <dirent.h>
#include <fcntl.h>
#include <libc_bridge/libc_bridge.h>

typedef struct assetManager {
    int dummy;
    pthread_mutex_t mLock;
} assetManager;

typedef struct aAsset {
    char *filename;
    FILE *f;
    size_t fileSize;
    bool opened;
} asset;

struct aAssetDir {
    DIR *dir;
};

static AAssetManager *g_AAssetManager = nullptr;

AAssetManager *AAssetManager_create() {
    if (g_AAssetManager)
        return g_AAssetManager;

    g_AAssetManager = (AAssetManager *) malloc(sizeof(assetManager));
    memset(g_AAssetManager, 0, sizeof(assetManager));
    pthread_mutex_init(&((assetManager *) g_AAssetManager)->mLock, nullptr);
    return g_AAssetManager;
}

AAsset *AAssetManager_open(AAssetManager *mgr, const char *filename, int mode) {
    (void) mgr;
    if (!filename)
        return nullptr;

    char raw[1024];
    char realp[1024];
    const char *name = filename;
    while (*name == '/')
        name++;
    snprintf(raw, sizeof(raw), "%s%s", ASSET_DIR, name);
    paths_rewrite(raw, realp, sizeof(realp));

    auto *a = new aAsset;
    a->filename = strdup(realp);
    a->f = nullptr;
    a->fileSize = 0;
    a->opened = false;

    if (!a->filename) {
        delete a;
        return nullptr;
    }

#ifdef USE_SCELIBC_IO
    a->f = sceLibcBridge_fopen(a->filename, "rb");
#else
    a->f = fopen(a->filename, "rb");
#endif

    if (!a->f) {
        l_warn("AAssetManager_open<%p>(%s, %i): not found",
               __builtin_return_address(0), realp, mode);
        free(a->filename);
        delete a;
        return nullptr;
    }

#ifdef USE_SCELIBC_IO
    sceLibcBridge_fseek(a->f, 0, SEEK_END);
    long sz = sceLibcBridge_ftell(a->f);
    sceLibcBridge_fseek(a->f, 0, SEEK_SET);
#else
    fseek(a->f, 0, SEEK_END);
    long sz = ftell(a->f);
    fseek(a->f, 0, SEEK_SET);
#endif
    /* Vita3K's SceLibc HLE returns 0 from ftell(); sceIoGetstat works on both. */
    SceIoStat st;
    if (sz <= 0 && sceIoGetstat(a->filename, &st) >= 0)
        sz = (long) st.st_size;
    a->fileSize = sz > 0 ? (size_t) sz : 0;
    a->opened = true;

    l_debug("AAssetManager_open<%p>(%s, %i): %p (%u bytes)",
            __builtin_return_address(0), realp, mode, a, (unsigned) a->fileSize);
    return (AAsset *) a;
}

void AAsset_close(AAsset *asset) {
    l_debug("AAsset_close<%p>(%p)", __builtin_return_address(0), asset);
    if (!asset)
        return;
    auto *a = (aAsset *) asset;
    if (a->opened && a->f) {
#ifdef USE_SCELIBC_IO
        sceLibcBridge_fclose(a->f);
#else
        fclose(a->f);
#endif
        a->opened = false;
    }
    free(a->filename);
    delete a;
}

int AAsset_read(AAsset *asset, void *buf, size_t count) {
    if (!asset || !buf)
        return -1;

    auto *a = (aAsset *) asset;
    if (!a->opened || !a->f)
        return -1;
    if (count == 0)
        return 0;

#ifdef USE_SCELIBC_IO
    size_t ret = sceLibcBridge_fread(buf, 1, count, a->f);
#else
    size_t ret = fread(buf, 1, count, a->f);
#endif
    if (ret > 0)
        return (int) ret;

#ifdef USE_SCELIBC_IO
    if (sceLibcBridge_feof(a->f))
        return 0;
#else
    if (feof(a->f))
        return 0;
#endif
    return -1;
}

off_t AAsset_seek(AAsset *asset, off_t offset, int whence) {
    if (!asset)
        return (off_t) -1;

    auto *a = (aAsset *) asset;
    if (!a->opened || !a->f)
        return (off_t) -1;

#ifdef USE_SCELIBC_IO
    if (sceLibcBridge_fseek(a->f, (long) offset, whence) != 0)
        return (off_t) -1;
    long pos = sceLibcBridge_ftell(a->f);
#else
    if (fseek(a->f, (long) offset, whence) != 0)
        return (off_t) -1;
    long pos = ftell(a->f);
#endif
    return pos < 0 ? (off_t) -1 : (off_t) pos;
}

off_t AAsset_getRemainingLength(AAsset *asset) {
    if (!asset)
        return (off_t) -1;

    auto *a = (aAsset *) asset;
    if (!a->opened || !a->f)
        return (off_t) -1;

#ifdef USE_SCELIBC_IO
    long pos = sceLibcBridge_ftell(a->f);
#else
    long pos = ftell(a->f);
#endif
    if (pos < 0 || (size_t) pos >= a->fileSize)
        return 0;
    return (off_t) (a->fileSize - (size_t) pos);
}

off_t AAsset_getLength(AAsset *asset) {
    if (!asset)
        return (off_t) -1;
    auto *a = (aAsset *) asset;
    return (off_t) a->fileSize;
}

AAssetDir *AAssetManager_openDir(AAssetManager *mgr, const char *dirName) {
    (void) mgr;
    if (!dirName)
        dirName = "";

    char raw[1024];
    char realp[1024];
    const char *name = dirName;
    while (*name == '/')
        name++;
    snprintf(raw, sizeof(raw), "%s%s", ASSET_DIR, name);
    paths_rewrite(raw, realp, sizeof(realp));

    DIR *d = opendir(realp);
    if (!d) {
        l_debug("AAssetManager_openDir(%s): not found", realp);
        return nullptr;
    }

    auto *ad = new aAssetDir;
    ad->dir = d;
    l_debug("AAssetManager_openDir(%s): %p", realp, ad);
    return (AAssetDir *) ad;
}

const char *AAssetDir_getNextFileName(AAssetDir *assetDir) {
    if (!assetDir)
        return nullptr;
    auto *ad = (aAssetDir *) assetDir;
    if (!ad->dir)
        return nullptr;

    struct dirent *ent;
    while ((ent = readdir(ad->dir)) != nullptr) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0)
            continue;
        return ent->d_name;
    }
    return nullptr;
}

void AAssetDir_close(AAssetDir *assetDir) {
    if (!assetDir)
        return;
    auto *ad = (aAssetDir *) assetDir;
    if (ad->dir)
        closedir(ad->dir);
    delete ad;
}

int AAsset_openFileDescriptor(AAsset *asset, off_t *outStart, off_t *outLength) {
    if (!asset) {
        l_warn("AAsset_openFileDescriptor(%p, %p, %p): asset is null",
               asset, outStart, outLength);
        return -1;
    }
    auto *a = (aAsset *) asset;
    if (outStart)
        *outStart = 0;
    if (outLength)
        *outLength = (off_t) a->fileSize;

    if (a->opened && a->f) {
#ifdef USE_SCELIBC_IO
        sceLibcBridge_fclose(a->f);
#else
        fclose(a->f);
#endif
        a->opened = false;
        a->f = nullptr;
    }

    int ret = open(a->filename, O_RDONLY);
    l_debug("AAsset_openFileDescriptor(%p/\"%s\", %p, %p): ret %i",
            asset, a->filename, outStart, outLength, ret);
    return ret;
}
