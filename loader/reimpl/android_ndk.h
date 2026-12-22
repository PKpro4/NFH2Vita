/*
 * Neighbours from Hell: Season 2 — PS Vita so-loader port.
 * Minimal Android NDK surface used by libunity.so: input queues/events,
 * ALooper, ANativeWindow, sensors and SHA-1. Unity 5.3 only needs these to
 * start and to receive the synthetic pad/touch events the loader injects.
 */
#ifndef NFH2_ANDROID_NDK_H
#define NFH2_ANDROID_NDK_H

#include <stddef.h>
#include <stdint.h>
#include <so_util/so_util.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NFH2_AINPUT_MAX_POINTERS 10
#define NFH2_AINPUT_HISTORY 8

typedef struct AInputEvent {
    int32_t type;
    int32_t source;
    int32_t deviceId;
    int32_t action;
    int32_t keyCode;
    int32_t metaState;
    int64_t downTime;
    int64_t eventTime;
    size_t pointerCount;
    int32_t pointerId[NFH2_AINPUT_MAX_POINTERS];
    float x[NFH2_AINPUT_MAX_POINTERS];
    float y[NFH2_AINPUT_MAX_POINTERS];
    size_t historySize;
    int64_t historicalTime[NFH2_AINPUT_HISTORY];
    float historicalX[NFH2_AINPUT_HISTORY][NFH2_AINPUT_MAX_POINTERS];
    float historicalY[NFH2_AINPUT_HISTORY][NFH2_AINPUT_MAX_POINTERS];
} AInputEvent;

typedef struct AInputQueue AInputQueue;
typedef struct ALooper ALooper;
typedef struct ANativeWindow ANativeWindow;
typedef struct ASensorManager ASensorManager;
typedef struct ASensor ASensor;
typedef struct ASensorEventQueue ASensorEventQueue;

/* eglGetCurrentSurface is implemented in vitaGL's egl.c but not prototyped
 * in vitaGL.h. Return type is EGLSurface (void* on ARM32). */
extern void *eglGetCurrentSurface(int readdraw);

typedef int (*ALooper_callbackFunc)(int fd, int events, void *data);

typedef struct ANativeWindow_Buffer {
    int32_t width;
    int32_t height;
    int32_t stride;
    int32_t format;
    void *bits;
} ANativeWindow_Buffer;

typedef struct ASensorEvent {
    int32_t version;
    int32_t sensor;
    int32_t type;
    int32_t reserved0;
    int64_t timestamp;
    union {
        float data[16];
        struct { float x, y, z; } acceleration;
        struct { float x, y, z; } magnetic;
        struct { float x, y, z; } gyro;
    };
    int32_t reserved1[4];
} ASensorEvent;

/* Event producers used by loader/input.c (Phase 4/8). */
AInputQueue *nfh2_android_input_queue(void);
void nfh2_android_push_motion(float x, float y, int action, int pointerId);
void nfh2_android_push_key(int keyCode, int action, int metaState);

/* Table of Android symbols added to the so_util dynlib table. */
extern const so_default_dynlib nfh2_android_dynlib[];
extern const int nfh2_android_dynlib_count;

#ifdef __cplusplus
}
#endif

#endif /* NFH2_ANDROID_NDK_H */
