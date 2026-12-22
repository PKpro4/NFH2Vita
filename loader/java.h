/*
 * Neighbours from Hell: Season 2 — PS Vita loader.
 * Java side of the game: class behaviour, callbacks, input events.
 */
#ifndef NFH2_JAVA_H
#define NFH2_JAVA_H

#include "jni/jcore.h"

/* Initialises the JNI environment and the persistent preferences. */
void java_platform_init(void);
/* Calls libunity.so's JNI_OnLoad and logs the result. */
int java_load_unity(void);
/* Native method registered for com/unity3d/player/UnityPlayer. */
void *java_native_unity(const char *name);
/* Delivers queued com.hg.framework callbacks to C#; render thread only. */
void java_pump_events(void);

jobj *java_motion_event(int action, int n, const int *ids, const float *x, const float *y);
jobj *java_key_event(int action, int code);

/* UnityPlayer.kill() / Application.Quit(). */
void java_request_exit(void);

#endif /* NFH2_JAVA_H */
