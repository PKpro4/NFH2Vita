/*
 * Neighbours from Hell: Season 2 — PS Vita so-loader port.
 * Minimal NDK / Android runtime surface for libunity.so.
 */
#include "reimpl/android_ndk.h"
#include "reimpl/missing.h"
#include "config.h"
#include "utils/logger.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <unistd.h>
#include <errno.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include <vitaGL.h>

struct ALooper { int dummy; };
struct ANativeWindow { int dummy; };
struct ASensorManager { int dummy; };
struct ASensor { int dummy; };
struct ASensorEventQueue { int dummy; };

/* ------------------------------------------------------------------------- */
/* Input events                                                              */
/* ------------------------------------------------------------------------- */

#define NFH2_AINPUT_QUEUE_SIZE 64

struct AInputQueue {
    AInputEvent events[NFH2_AINPUT_QUEUE_SIZE];
    unsigned head;
    unsigned tail;
    ALooper *looper;
    int ident;
    ALooper_callbackFunc callback;
    void *callback_data;
};

static AInputQueue g_input_queue;

AInputQueue *nfh2_android_input_queue(void) {
    return &g_input_queue;
}

static int input_queue_empty(const AInputQueue *q) {
    return q->head == q->tail;
}

static AInputEvent *input_queue_push(AInputQueue *q) {
    unsigned next = (q->tail + 1) % NFH2_AINPUT_QUEUE_SIZE;
    if (next == q->head)
        return NULL;
    AInputEvent *e = &q->events[q->tail];
    memset(e, 0, sizeof(*e));
    q->tail = next;
    return e;
}

void nfh2_android_push_motion(float x, float y, int action, int pointerId) {
    AInputEvent *e = input_queue_push(&g_input_queue);
    if (!e) return;
    e->type = 2; /* AINPUT_EVENT_TYPE_MOTION */
    e->source = 0x00001002; /* AINPUT_SOURCE_TOUCHSCREEN */
    e->action = action;
    e->pointerCount = 1;
    e->pointerId[0] = pointerId;
    e->x[0] = x;
    e->y[0] = y;
    e->eventTime = sceKernelGetProcessTimeWide();
    e->downTime = e->eventTime;
    if (g_input_queue.callback)
        g_input_queue.callback(0, 1, g_input_queue.callback_data);
}

void nfh2_android_push_key(int keyCode, int action, int metaState) {
    AInputEvent *e = input_queue_push(&g_input_queue);
    if (!e) return;
    e->type = 1; /* AINPUT_EVENT_TYPE_KEY */
    e->source = 0x00000101; /* AINPUT_SOURCE_KEYBOARD */
    e->keyCode = keyCode;
    e->action = action;
    e->metaState = metaState;
    e->eventTime = sceKernelGetProcessTimeWide();
    e->downTime = e->eventTime;
    if (g_input_queue.callback)
        g_input_queue.callback(0, 1, g_input_queue.callback_data);
}

int32_t AInputEvent_getType(const AInputEvent *event) { return event ? event->type : 0; }
int32_t AInputEvent_getSource(const AInputEvent *event) { return event ? event->source : 0; }
int32_t AInputEvent_getDeviceId(const AInputEvent *event) { return event ? event->deviceId : 0; }

void AInputQueue_attachLooper(AInputQueue *queue, ALooper *looper, int ident,
                              ALooper_callbackFunc callback, void *data) {
    if (!queue) return;
    queue->looper = looper;
    queue->ident = ident;
    queue->callback = callback;
    queue->callback_data = data;
    l_info("[P4] AInputQueue_attachLooper(ident=%d)", ident);
}

void AInputQueue_detachLooper(AInputQueue *queue) {
    if (!queue) return;
    queue->looper = NULL;
    queue->callback = NULL;
    queue->callback_data = NULL;
}

int32_t AInputQueue_getEvent(AInputQueue *queue, AInputEvent **outEvent) {
    if (!queue || !outEvent || input_queue_empty(queue))
        return -1;
    *outEvent = &queue->events[queue->head];
    queue->head = (queue->head + 1) % NFH2_AINPUT_QUEUE_SIZE;
    return 0;
}

int32_t AInputQueue_preDispatchEvent(AInputQueue *queue, AInputEvent *event) {
    (void) queue; (void) event;
    return 0;
}

void AInputQueue_finishEvent(AInputQueue *queue, AInputEvent *event, int handled) {
    (void) queue; (void) event; (void) handled;
}

int32_t AKeyEvent_getAction(const AInputEvent *event) { return event ? event->action : 0; }
int32_t AKeyEvent_getKeyCode(const AInputEvent *event) { return event ? event->keyCode : 0; }
int32_t AKeyEvent_getMetaState(const AInputEvent *event) { return event ? event->metaState : 0; }

int32_t AMotionEvent_getAction(const AInputEvent *event) { return event ? event->action : 0; }
size_t AMotionEvent_getPointerCount(const AInputEvent *event) { return event ? event->pointerCount : 0; }
int32_t AMotionEvent_getPointerId(const AInputEvent *event, size_t i) {
    return (event && i < event->pointerCount) ? event->pointerId[i] : 0;
}
float AMotionEvent_getX(const AInputEvent *event, size_t i) {
    return (event && i < event->pointerCount) ? event->x[i] : 0.0f;
}
float AMotionEvent_getY(const AInputEvent *event, size_t i) {
    return (event && i < event->pointerCount) ? event->y[i] : 0.0f;
}
int64_t AMotionEvent_getEventTime(const AInputEvent *event) { return event ? event->eventTime : 0; }
size_t AMotionEvent_getHistorySize(const AInputEvent *event) { return event ? event->historySize : 0; }
int64_t AMotionEvent_getHistoricalEventTime(const AInputEvent *event, size_t h) {
    return (event && h < event->historySize) ? event->historicalTime[h] : 0;
}
float AMotionEvent_getHistoricalX(const AInputEvent *event, size_t h, size_t i) {
    return (event && h < event->historySize && i < event->pointerCount) ? event->historicalX[h][i] : 0.0f;
}
float AMotionEvent_getHistoricalY(const AInputEvent *event, size_t h, size_t i) {
    return (event && h < event->historySize && i < event->pointerCount) ? event->historicalY[h][i] : 0.0f;
}

/* ------------------------------------------------------------------------- */
/* ALooper                                                                   */
/* ------------------------------------------------------------------------- */

static ALooper g_looper;

ALooper *ALooper_forThread(void) { return &g_looper; }
ALooper *ALooper_prepare(int opts) { (void) opts; return &g_looper; }
int ALooper_pollAll(int timeoutMillis, int *outFd, int *outEvents, void **outData) {
    (void) outFd; (void) outEvents; (void) outData;
    if (timeoutMillis > 0)
        sceKernelDelayThread((SceUInt) (timeoutMillis * 1000));
    return -1;
}
int ALooper_addFd(ALooper *looper, int fd, int ident, int events,
                  ALooper_callbackFunc callback, void *data) {
    (void) looper; (void) fd; (void) ident; (void) events; (void) callback; (void) data;
    return 0;
}

/* ------------------------------------------------------------------------- */
/* ANativeWindow                                                             */
/* ------------------------------------------------------------------------- */

static ANativeWindow g_window;

ANativeWindow *ANativeWindow_fromSurface(void *env, void *surface) {
    (void) env; (void) surface;
    return &g_window;
}
void ANativeWindow_acquire(ANativeWindow *window) { (void) window; }
void ANativeWindow_release(ANativeWindow *window) { (void) window; }
int32_t ANativeWindow_getWidth(ANativeWindow *window) { (void) window; return SCREEN_W; }
int32_t ANativeWindow_getHeight(ANativeWindow *window) { (void) window; return SCREEN_H; }
int32_t ANativeWindow_setBuffersGeometry(ANativeWindow *window, int32_t width,
                                          int32_t height, int32_t format) {
    (void) window; (void) width; (void) height; (void) format;
    return 0;
}
int32_t ANativeWindow_lock(ANativeWindow *window, ANativeWindow_Buffer *outBuffer, void *inOutDirtyBounds) {
    (void) window; (void) inOutDirtyBounds;
    if (outBuffer) {
        memset(outBuffer, 0, sizeof(*outBuffer));
    }
    return -1; /* no CPU access to the window; callers must not draw */
}
int32_t ANativeWindow_unlockAndPost(ANativeWindow *window) { (void) window; return 0; }

/* ------------------------------------------------------------------------- */
/* Sensors                                                                   */
/* ------------------------------------------------------------------------- */

static ASensorManager g_sensor_manager;
static ASensor g_accelerometer;
static ASensorEventQueue g_sensor_queue;

ASensorManager *ASensorManager_getInstance(void) { return &g_sensor_manager; }
ASensor *ASensorManager_getDefaultSensor(ASensorManager *m, int type) {
    (void) m; (void) type;
    return &g_accelerometer;
}
int ASensorManager_getSensorList(ASensorManager *m, void *list) {
    (void) m; (void) list;
    return 0;
}
ASensorEventQueue *ASensorManager_createEventQueue(ASensorManager *m, ALooper *looper,
                                                    int ident, ALooper_callbackFunc cb, void *data) {
    (void) m; (void) looper; (void) ident; (void) cb; (void) data;
    return &g_sensor_queue;
}
int ASensorManager_destroyEventQueue(ASensorManager *m, ASensorEventQueue *q) {
    (void) m; (void) q;
    return 0;
}
int ASensorEventQueue_enableSensor(ASensorEventQueue *q, ASensor const *s) { (void) q; (void) s; return 0; }
int ASensorEventQueue_disableSensor(ASensorEventQueue *q, ASensor const *s) { (void) q; (void) s; return 0; }
int ASensorEventQueue_setEventRate(ASensorEventQueue *q, ASensor const *s, int32_t rate) {
    (void) q; (void) s; (void) rate;
    return 0;
}
int ASensorEventQueue_hasEvents(ASensorEventQueue *q) { (void) q; return 0; }
int ASensorEventQueue_getEvents(ASensorEventQueue *q, ASensorEvent *events, size_t count) {
    (void) q; (void) events; (void) count;
    return 0;
}
int ASensor_getMinDelay(ASensor const *s) { (void) s; return 10000; }
const char *ASensor_getName(ASensor const *s) { (void) s; return "Vita accelerometer"; }
const char *ASensor_getVendor(ASensor const *s) { (void) s; return "Sony"; }
int ASensor_getType(ASensor const *s) { (void) s; return 1; }
float ASensor_getResolution(ASensor const *s) { (void) s; return 1.0f; }

/* ------------------------------------------------------------------------- */
/* SHA-1 (Unity imports the Android uppercase names)                         */
/* ------------------------------------------------------------------------- */

/* Lives in Unity's stack frames: must be exactly bionic's 92-byte SHA1_CTX. */
typedef struct {
    uint32_t h[5];
    uint32_t bits_lo, bits_hi;
    unsigned char buf[64];
} NFH2_SHA1_CTX;
_Static_assert(sizeof(NFH2_SHA1_CTX) == 92, "SHA1_CTX size");

static uint32_t rol32(uint32_t v, int n) { return (v << n) | (v >> (32 - n)); }

static void sha1_block(NFH2_SHA1_CTX *c, const unsigned char *p) {
    uint32_t w[80];
    for (int i = 0; i < 16; i++)
        w[i] = ((uint32_t) p[i * 4] << 24) | ((uint32_t) p[i * 4 + 1] << 16) |
               ((uint32_t) p[i * 4 + 2] << 8) | p[i * 4 + 3];
    for (int i = 16; i < 80; i++)
        w[i] = rol32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    uint32_t a = c->h[0], b = c->h[1], d = c->h[2], e = c->h[3], f = c->h[4];
    for (int i = 0; i < 80; i++) {
        uint32_t k, t;
        if (i < 20) { t = (b & d) | ((~b) & e); k = 0x5a827999; }
        else if (i < 40) { t = b ^ d ^ e; k = 0x6ed9eba1; }
        else if (i < 60) { t = (b & d) | (b & e) | (d & e); k = 0x8f1bbcdc; }
        else { t = b ^ d ^ e; k = 0xca62c1d6; }
        uint32_t tmp = rol32(a, 5) + t + f + k + w[i];
        f = e; e = d; d = rol32(b, 30); b = a; a = tmp;
    }
    c->h[0] += a; c->h[1] += b; c->h[2] += d; c->h[3] += e; c->h[4] += f;
}

void SHA1Init(void *ctx) {
    NFH2_SHA1_CTX *c = (NFH2_SHA1_CTX *) ctx;
    c->h[0] = 0x67452301; c->h[1] = 0xefcdab89; c->h[2] = 0x98badcfe;
    c->h[3] = 0x10325476; c->h[4] = 0xc3d2e1f0;
    c->bits_lo = c->bits_hi = 0;
}

void SHA1Update(void *ctx, const unsigned char *data, size_t len) {
    NFH2_SHA1_CTX *c = (NFH2_SHA1_CTX *) ctx;
    size_t used = (c->bits_lo >> 3) & 63;
    uint64_t bits = (((uint64_t) c->bits_hi << 32) | c->bits_lo) + (uint64_t) len * 8;
    c->bits_lo = (uint32_t) bits;
    c->bits_hi = (uint32_t) (bits >> 32);
    while (len) {
        size_t n = 64 - used;
        if (n > len) n = len;
        memcpy(c->buf + used, data, n);
        used += n;
        data += n;
        len -= n;
        if (used == 64) {
            sha1_block(c, c->buf);
            used = 0;
        }
    }
}

void SHA1Final(unsigned char digest[20], void *ctx) {
    NFH2_SHA1_CTX *c = (NFH2_SHA1_CTX *) ctx;
    unsigned char pad[72];
    memset(pad, 0, sizeof(pad));
    pad[0] = 0x80;
    size_t used = (c->bits_lo >> 3) & 63;
    size_t padlen = (used < 56) ? 56 - used : 120 - used;
    uint64_t bits = ((uint64_t) c->bits_hi << 32) | c->bits_lo;
    unsigned char lenbuf[8];
    for (int i = 0; i < 8; i++) lenbuf[i] = (unsigned char) (bits >> (56 - i * 8));
    SHA1Update(c, pad, padlen);
    SHA1Update(c, lenbuf, 8);
    for (int i = 0; i < 5; i++) {
        digest[i * 4] = (unsigned char) (c->h[i] >> 24);
        digest[i * 4 + 1] = (unsigned char) (c->h[i] >> 16);
        digest[i * 4 + 2] = (unsigned char) (c->h[i] >> 8);
        digest[i * 4 + 3] = (unsigned char) c->h[i];
    }
}

/* ------------------------------------------------------------------------- */
/* libmain-provided helpers (libmain.so is not loaded)                       */
/* ------------------------------------------------------------------------- */

float _MotionEvent_getAxisValue(const AInputEvent *e, int axis, size_t i) {
    (void) e; (void) axis; (void) i;
    return 0.0f;
}
int32_t _MotionEvent_getButtonState(const AInputEvent *e) { (void) e; return 0; }
int32_t _MotionEvent_getToolType(const AInputEvent *e, size_t i) { (void) e; (void) i; return 0; }
float _MotionEvent_getHistoricalOrientation(const AInputEvent *e, size_t h, size_t i) {
    (void) e; (void) h; (void) i; return 0.0f;
}
float _MotionEvent_getHistoricalRawX(const AInputEvent *e, size_t h, size_t i) {
    return AMotionEvent_getHistoricalX(e, h, i);
}
float _MotionEvent_getHistoricalRawY(const AInputEvent *e, size_t h, size_t i) {
    return AMotionEvent_getHistoricalY(e, h, i);
}
float _MotionEvent_getHistoricalToolMajor(const AInputEvent *e, size_t h, size_t i) {
    (void) e; (void) h; (void) i; return 0.0f;
}
float _MotionEvent_getHistoricalToolMinor(const AInputEvent *e, size_t h, size_t i) {
    (void) e; (void) h; (void) i; return 0.0f;
}
float _MotionEvent_getHistoricalTouchMajor(const AInputEvent *e, size_t h, size_t i) {
    (void) e; (void) h; (void) i; return 0.0f;
}
float _MotionEvent_getHistoricalTouchMinor(const AInputEvent *e, size_t h, size_t i) {
    (void) e; (void) h; (void) i; return 0.0f;
}

/* libgcc provides the real unwinder; libunity's imports resolve to it. */
extern char _Unwind_Backtrace[];
extern char _Unwind_Complete[];
extern char _Unwind_DeleteException[];
extern char _Unwind_GetDataRelBase[];
extern char _Unwind_GetLanguageSpecificData[];
extern char _Unwind_GetRegionStart[];
extern char _Unwind_GetTextRelBase[];
extern char _Unwind_RaiseException[];
extern char _Unwind_Resume[];
extern char _Unwind_Resume_or_Rethrow[];
extern char _Unwind_VRS_Get[];
extern char _Unwind_VRS_Set[];

void _Z28ANativeActivity_feedWatchdogv(void) {}
void *_Z29ANativeActivity_getInputQueuev(void) { return &g_input_queue; }
void _Z30ANativeActivity_enableWatchdogb(int enable) { (void) enable; }
void _Z42ANativeActivity_forwardMotionEventToDalvikP11AInputEventP7_JNIEnv(void *e, void *env) {
    (void) e; (void) env;
}
void _Z42ANativeActivity_setFirstLevelHasBeenLoadedb(int loaded) { (void) loaded; }

int __aeabi_idiv0(void) { return 0; }
int __aeabi_ldiv0(void) { return 0; }
long long __aeabi_llsl(long long v, int n) { return v << n; }
unsigned long long __aeabi_llsr(unsigned long long v, int n) { return v >> n; }
/* 64-bit arguments: n in r0:r1, d in r2:r3, remainder pointer on the stack. */
unsigned long long __gnu_uldivmod_helper(unsigned long long n, unsigned long long d,
                                         unsigned long long *rem) {
    unsigned long long q = d ? n / d : 0;
    if (rem) *rem = n - q * d;
    return q;
}

/* ------------------------------------------------------------------------- */
/* Dynlib table entries                                                      */
/* ------------------------------------------------------------------------- */

const so_default_dynlib nfh2_android_dynlib[] = {
    { "AInputEvent_getType", (uintptr_t) &AInputEvent_getType },
    { "AInputEvent_getSource", (uintptr_t) &AInputEvent_getSource },
    { "AInputEvent_getDeviceId", (uintptr_t) &AInputEvent_getDeviceId },
    { "AInputQueue_attachLooper", (uintptr_t) &AInputQueue_attachLooper },
    { "AInputQueue_detachLooper", (uintptr_t) &AInputQueue_detachLooper },
    { "AInputQueue_getEvent", (uintptr_t) &AInputQueue_getEvent },
    { "AInputQueue_preDispatchEvent", (uintptr_t) &AInputQueue_preDispatchEvent },
    { "AInputQueue_finishEvent", (uintptr_t) &AInputQueue_finishEvent },
    { "AKeyEvent_getAction", (uintptr_t) &AKeyEvent_getAction },
    { "AKeyEvent_getKeyCode", (uintptr_t) &AKeyEvent_getKeyCode },
    { "AKeyEvent_getMetaState", (uintptr_t) &AKeyEvent_getMetaState },
    { "ALooper_forThread", (uintptr_t) &ALooper_forThread },
    { "ALooper_prepare", (uintptr_t) &ALooper_prepare },
    { "ALooper_pollAll", (uintptr_t) &ALooper_pollAll },
    { "ALooper_addFd", (uintptr_t) &ALooper_addFd },
    { "AMotionEvent_getAction", (uintptr_t) &AMotionEvent_getAction },
    { "AMotionEvent_getPointerCount", (uintptr_t) &AMotionEvent_getPointerCount },
    { "AMotionEvent_getPointerId", (uintptr_t) &AMotionEvent_getPointerId },
    { "AMotionEvent_getX", (uintptr_t) &AMotionEvent_getX },
    { "AMotionEvent_getY", (uintptr_t) &AMotionEvent_getY },
    { "AMotionEvent_getEventTime", (uintptr_t) &AMotionEvent_getEventTime },
    { "AMotionEvent_getHistorySize", (uintptr_t) &AMotionEvent_getHistorySize },
    { "AMotionEvent_getHistoricalEventTime", (uintptr_t) &AMotionEvent_getHistoricalEventTime },
    { "AMotionEvent_getHistoricalX", (uintptr_t) &AMotionEvent_getHistoricalX },
    { "AMotionEvent_getHistoricalY", (uintptr_t) &AMotionEvent_getHistoricalY },
    { "ANativeWindow_fromSurface", (uintptr_t) &ANativeWindow_fromSurface },
    { "ANativeWindow_acquire", (uintptr_t) &ANativeWindow_acquire },
    { "ANativeWindow_release", (uintptr_t) &ANativeWindow_release },
    { "ANativeWindow_getWidth", (uintptr_t) &ANativeWindow_getWidth },
    { "ANativeWindow_getHeight", (uintptr_t) &ANativeWindow_getHeight },
    { "ANativeWindow_setBuffersGeometry", (uintptr_t) &ANativeWindow_setBuffersGeometry },
    { "ANativeWindow_lock", (uintptr_t) &ANativeWindow_lock },
    { "ANativeWindow_unlockAndPost", (uintptr_t) &ANativeWindow_unlockAndPost },
    { "ASensorManager_getInstance", (uintptr_t) &ASensorManager_getInstance },
    { "ASensorManager_getDefaultSensor", (uintptr_t) &ASensorManager_getDefaultSensor },
    { "ASensorManager_getSensorList", (uintptr_t) &ASensorManager_getSensorList },
    { "ASensorManager_createEventQueue", (uintptr_t) &ASensorManager_createEventQueue },
    { "ASensorManager_destroyEventQueue", (uintptr_t) &ASensorManager_destroyEventQueue },
    { "ASensorEventQueue_enableSensor", (uintptr_t) &ASensorEventQueue_enableSensor },
    { "ASensorEventQueue_disableSensor", (uintptr_t) &ASensorEventQueue_disableSensor },
    { "ASensorEventQueue_setEventRate", (uintptr_t) &ASensorEventQueue_setEventRate },
    { "ASensorEventQueue_hasEvents", (uintptr_t) &ASensorEventQueue_hasEvents },
    { "ASensorEventQueue_getEvents", (uintptr_t) &ASensorEventQueue_getEvents },
    { "ASensor_getMinDelay", (uintptr_t) &ASensor_getMinDelay },
    { "ASensor_getName", (uintptr_t) &ASensor_getName },
    { "ASensor_getVendor", (uintptr_t) &ASensor_getVendor },
    { "ASensor_getType", (uintptr_t) &ASensor_getType },
    { "ASensor_getResolution", (uintptr_t) &ASensor_getResolution },
    { "SHA1Init", (uintptr_t) &SHA1Init },
    { "SHA1Update", (uintptr_t) &SHA1Update },
    { "SHA1Final", (uintptr_t) &SHA1Final },
    { "__isfinitef", (uintptr_t) &nfh2_isfinitef },
    { "fabsf", (uintptr_t) &nfh2_fabsf },
    { "isnan", (uintptr_t) &nfh2_isnan },
    { "modff", (uintptr_t) &nfh2_modff },
    { "clearerr", (uintptr_t) &clearerr_soloader },
    { "flock", (uintptr_t) &flock },
    { "gettid", (uintptr_t) &gettid },
    { "readlink", (uintptr_t) &readlink },
    { "ptrace", (uintptr_t) &ptrace },
    { "writev", (uintptr_t) &writev_soloader },
    { "eglGetCurrentSurface", (uintptr_t) &eglGetCurrentSurface },
    { "eglSwapInterval", (uintptr_t) &eglSwapInterval },
    { "_MotionEvent_getAxisValue", (uintptr_t) &_MotionEvent_getAxisValue },
    { "_MotionEvent_getButtonState", (uintptr_t) &_MotionEvent_getButtonState },
    { "_MotionEvent_getToolType", (uintptr_t) &_MotionEvent_getToolType },
    { "_MotionEvent_getHistoricalOrientation", (uintptr_t) &_MotionEvent_getHistoricalOrientation },
    { "_MotionEvent_getHistoricalRawX", (uintptr_t) &_MotionEvent_getHistoricalRawX },
    { "_MotionEvent_getHistoricalRawY", (uintptr_t) &_MotionEvent_getHistoricalRawY },
    { "_MotionEvent_getHistoricalToolMajor", (uintptr_t) &_MotionEvent_getHistoricalToolMajor },
    { "_MotionEvent_getHistoricalToolMinor", (uintptr_t) &_MotionEvent_getHistoricalToolMinor },
    { "_MotionEvent_getHistoricalTouchMajor", (uintptr_t) &_MotionEvent_getHistoricalTouchMajor },
    { "_MotionEvent_getHistoricalTouchMinor", (uintptr_t) &_MotionEvent_getHistoricalTouchMinor },
    { "_Unwind_Backtrace", (uintptr_t) &_Unwind_Backtrace },
    { "_Unwind_Complete", (uintptr_t) &_Unwind_Complete },
    { "_Unwind_DeleteException", (uintptr_t) &_Unwind_DeleteException },
    { "_Unwind_GetDataRelBase", (uintptr_t) &_Unwind_GetDataRelBase },
    { "_Unwind_GetLanguageSpecificData", (uintptr_t) &_Unwind_GetLanguageSpecificData },
    { "_Unwind_GetRegionStart", (uintptr_t) &_Unwind_GetRegionStart },
    { "_Unwind_GetTextRelBase", (uintptr_t) &_Unwind_GetTextRelBase },
    { "_Unwind_RaiseException", (uintptr_t) &_Unwind_RaiseException },
    { "_Unwind_Resume", (uintptr_t) &_Unwind_Resume },
    { "_Unwind_Resume_or_Rethrow", (uintptr_t) &_Unwind_Resume_or_Rethrow },
    { "_Unwind_VRS_Get", (uintptr_t) &_Unwind_VRS_Get },
    { "_Unwind_VRS_Set", (uintptr_t) &_Unwind_VRS_Set },
    { "_Z28ANativeActivity_feedWatchdogv", (uintptr_t) &_Z28ANativeActivity_feedWatchdogv },
    { "_Z29ANativeActivity_getInputQueuev", (uintptr_t) &_Z29ANativeActivity_getInputQueuev },
    { "_Z30ANativeActivity_enableWatchdogb", (uintptr_t) &_Z30ANativeActivity_enableWatchdogb },
    { "_Z42ANativeActivity_forwardMotionEventToDalvikP11AInputEventP7_JNIEnv",
      (uintptr_t) &_Z42ANativeActivity_forwardMotionEventToDalvikP11AInputEventP7_JNIEnv },
    { "_Z42ANativeActivity_setFirstLevelHasBeenLoadedb",
      (uintptr_t) &_Z42ANativeActivity_setFirstLevelHasBeenLoadedb },
    { "__aeabi_idiv0", (uintptr_t) &__aeabi_idiv0 },
    { "__aeabi_ldiv0", (uintptr_t) &__aeabi_ldiv0 },
    { "__aeabi_llsl", (uintptr_t) &__aeabi_llsl },
    { "__aeabi_llsr", (uintptr_t) &__aeabi_llsr },
    { "__gnu_uldivmod_helper", (uintptr_t) &__gnu_uldivmod_helper },
};

const int nfh2_android_dynlib_count =
    (int) (sizeof(nfh2_android_dynlib) / sizeof(nfh2_android_dynlib[0]));
