/*
 * Earn to Die 2 — PS Vita so-loader port.
 * OpenSL ES 1.0.1 backend (software mixer on sceAudioOut).
 *
 * Phase 1 placeholder: enough symbols to link the loader. The full mixer and
 * decoder implementation lands in Phase 6 (see PROGRESS.md).
 */
#include <SLES/OpenSLES.h>
#include <SLES/OpenSLES_Android.h>
#include <stddef.h>

static const SLuint32 sl_iid_iid[2] = {0};

const SLInterfaceID SL_IID_ENGINE = (const SLInterfaceID) sl_iid_iid;
const SLInterfaceID SL_IID_PLAY = (const SLInterfaceID) sl_iid_iid;
const SLInterfaceID SL_IID_VOLUME = (const SLInterfaceID) sl_iid_iid;
const SLInterfaceID SL_IID_SEEK = (const SLInterfaceID) sl_iid_iid;
const SLInterfaceID SL_IID_PREFETCHSTATUS = (const SLInterfaceID) sl_iid_iid;
const SLInterfaceID SL_IID_METADATAEXTRACTION = (const SLInterfaceID) sl_iid_iid;
const SLInterfaceID SL_IID_ANDROIDSIMPLEBUFFERQUEUE = (const SLInterfaceID) sl_iid_iid;
const SLInterfaceID SL_IID_BUFFERQUEUE = (const SLInterfaceID) sl_iid_iid;
const SLInterfaceID SL_IID_PITCH = (const SLInterfaceID) sl_iid_iid;

SLresult SLAPIENTRY slCreateEngine(SLObjectItf *pEngine, SLuint32 numOptions,
                                   const SLEngineOption *pEngineOptions,
                                   SLuint32 numInterfaces,
                                   const SLInterfaceID *pInterfaceIds,
                                   const SLboolean *pInterfaceRequired) {
    (void) numOptions;
    (void) pEngineOptions;
    (void) numInterfaces;
    (void) pInterfaceIds;
    (void) pInterfaceRequired;
    if (pEngine)
        *pEngine = NULL;
    return SL_RESULT_FEATURE_UNSUPPORTED;
}
