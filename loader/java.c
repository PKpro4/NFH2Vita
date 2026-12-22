/*
 * Neighbours from Hell: Season 2 — PS Vita loader.
 * Bring-up of the Java side and Mono start-up logging.
 */
#include "java.h"
#include "config.h"
#include "so_loader.h"
#include "utils/kvstore.h"
#include "utils/logger.h"

#include <stdint.h>
#include <string.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/sysmem.h>
#include <kubridge/kubridge.h>
#include <so_util/so_util.h>

void java_platform_init(void) {
    jcore_init();
    kv_set_path(SAVE_FILE);
    kv_load(SAVE_FILE);
}

int java_load_unity(void) {
    typedef jint (*fn_jni_onload)(JavaVM *, void *);
    fn_jni_onload on_load = (fn_jni_onload) so_symbol(&so_mod_unity, "JNI_OnLoad");
    if (!on_load) {
        l_error("libunity has no JNI_OnLoad export");
        return -1;
    }
    jint ver = on_load(&g_jvm, NULL);
    l_success("JNI_OnLoad returned 0x%x", (unsigned) ver);
    return (ver <= 0) ? -1 : 0;
}

void *java_native_unity(const char *name) {
    return jnative("com/unity3d/player/UnityPlayer", name);
}
