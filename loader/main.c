/*
 * Neighbours from Hell: Season 2 — PS Vita loader — entry point.
 *
 * Phase 3: JIT code pool, FalsoJNI, libunity JNI_OnLoad, native init calls,
 * Mono starts through nativeRender(), and a heartbeat with Mono heap/JIT/free
 * memory counters.
 */
#include "config.h"
#include "so_loader.h"
#include "java.h"
#include "input.h"
#include "utils/glutil.h"
#include "utils/init.h"
#include "utils/memlog.h"
#include "utils/logger.h"
#include "utils/dialog.h"
#include "utils/utils.h"
#include "reimpl/jit.h"

#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <vitaGL.h>

int _newlib_heap_size_user = NEWLIB_HEAP_SIZE_USER;
unsigned int sceUserMainThreadStackSize = MAIN_THREAD_STACK_SIZE;

static void show_file_error(const char *msg) {
    l_error("%s", msg);
    vglInit(0x800000);
    init_msg_dialog(msg);
    while (!get_msg_dialog_result())
        vglSwapBuffers(GL_TRUE);
}

static void log_heartbeat(unsigned frames) {
    memlog("frame");
    typedef size_t (*fn_hs)(void);
    static fn_hs heap_fn, used_fn;
    if (!heap_fn)
        heap_fn = (fn_hs) so_symbol(&so_mod_mono, "mono_gc_get_heap_size");
    if (!used_fn)
        used_fn = (fn_hs) so_symbol(&so_mod_mono, "mono_gc_get_used_size");
    size_t heap_kb = heap_fn ? heap_fn() / 1024 : 0;
    size_t used_kb = used_fn ? used_fn() / 1024 : 0;
    SceKernelFreeMemorySizeInfo mem = { .size = sizeof(mem) };
    memset(&mem, 0, sizeof(mem));
    mem.size = sizeof(mem);
    sceKernelGetFreeMemorySize(&mem);
    l_info("[P3] heartbeat frames=%u mono heap=%uKB used=%uKB jit=%u/%uKB free=%uKB cdram=%uKB",
           frames, (unsigned) heap_kb, (unsigned) used_kb,
           (unsigned) (jit_pool_used() / 1024),
           (unsigned) (jit_pool_size() / 1024),
           (unsigned) (mem.size_user / 1024), (unsigned) (mem.size_cdram / 1024));
}

typedef void (*fn_native_v)(JNIEnv *, jobject);
typedef void (*fn_native_vi_s)(JNIEnv *, jobject, jint, jobject);
typedef jboolean (*fn_native_z)(JNIEnv *, jobject);
typedef void (*fn_native_vj)(JNIEnv *, jobject, jobject);
typedef void (*fn_native_vz)(JNIEnv *, jobject, jboolean);

static volatile int g_exit;
void java_request_exit(void) { g_exit = 1; }
typedef void (*fn_native_vs)(JNIEnv *, jobject, jstring);

int main(int argc, char **argv) {
    (void) argc; (void) argv;

    soloader_init_all();
    memlog("main entry");

    char err[1024];
    if (so_loader_check_files(err, sizeof(err)) < 0) {
        l_error("[P2] missing game files");
        show_file_error(err);
        sceKernelExitProcess(1);
        return 0;
    }

    l_info("[P2] loading libraries");
    if (so_loader_load_and_init(err, sizeof(err)) < 0) {
        l_error("[P2] library load failed: %s", err);
        show_file_error(err);
        sceKernelExitProcess(1);
        return 0;
    }
    memlog("after library load");

    if (jit_pool_init(NFH2_JIT_POOL_SIZE) < 0) {
        l_error("[P3] JIT pool allocation failed; cannot start Mono");
        show_file_error("JIT memory allocation failed (kubridge / memory)");
        sceKernelExitProcess(1);
        return 0;
    }

    java_platform_init();
    if (java_load_unity() < 0) {
        l_error("[P3] libunity JNI_OnLoad failed");
        sceKernelExitProcess(1);
        return 0;
    }
    l_success("[P3] libunity JNI_OnLoad done");

    fn_native_vj init_jni = (fn_native_vj) java_native_unity("initJni");
    fn_native_vs native_file = (fn_native_vs) java_native_unity("nativeFile");
    fn_native_vj init_www = (fn_native_vj) java_native_unity("nativeInitWWW");
    fn_native_vj init_web = (fn_native_vj) java_native_unity("nativeInitWebRequest");
    fn_native_vi_s recreate_gfx = (fn_native_vi_s) java_native_unity("nativeRecreateGfxState");
    fn_native_z native_render = (fn_native_z) java_native_unity("nativeRender");
    fn_native_v native_resume = (fn_native_v) java_native_unity("nativeResume");

    if (!init_jni || !native_file || !recreate_gfx || !native_render || !native_resume) {
        l_error("[P3] required Unity native not registered (initJni=%p nativeFile=%p "
                "nativeRecreateGfxState=%p nativeRender=%p nativeResume=%p)",
                (void *) init_jni, (void *) native_file, (void *) recreate_gfx,
                (void *) native_render, (void *) native_resume);
        sceKernelExitProcess(1);
        return 0;
    }

    fn_native_vz focus = (fn_native_vz) java_native_unity("nativeFocusChanged");
    fn_native_v native_done = (fn_native_v) java_native_unity("nativeDone");
    JNIEnv *env = JENV;
    jobj *player = jnew("com/unity3d/player/UnityPlayer");
    jobj *activity = jnew("com/hg/android/cocos2dx/Application");

    /* Same order as the UnityPlayer constructor and resume(). */
    l_info("UnityPlayer.initJni");
    init_jni(env, player, activity);

    const char *archives[2] = { ANDROID_APK_PATH, ANDROID_OBB_PATH };
    for (int i = 0; i < 2; i++) {
        l_info("UnityPlayer.nativeFile(%s)", archives[i]);
        jobj *path = jnew_str(archives[i]);
        native_file(env, player, path);
        junref(path);
    }
    if (init_www)
        init_www(env, player, jclass_get("com/unity3d/player/WWW"));
    if (init_web)
        init_web(env, player, jclass_get("com/unity3d/player/UnityWebRequest"));

    gl_preload();
    gl_init();
    memlog("after vitaGL init");

    jobj *surface = jnew("android/view/Surface");
    l_info("UnityPlayer.nativeRecreateGfxState");
    recreate_gfx(env, player, 0, surface);
    l_info("UnityPlayer.nativeResume");
    native_resume(env, player);
    if (focus)
        focus(env, player, JNI_TRUE);
    input_init(player);

    unsigned frames = 0;
    l_info("entering nativeRender loop");
    while (!g_exit) {
        (*env)->PushLocalFrame(env, 32);
        java_pump_events();
        input_poll();
        jboolean ok = native_render(env, player);
        (*env)->PopLocalFrame(env, NULL);
        frames++;
        if (frames == 1)
            l_success("first nativeRender -> %d", (int) ok);
        if (frames <= 3 || (frames % 300) == 0)
            log_heartbeat(frames);
        if (!ok) {
            l_info("nativeRender returned false at frame %u: quit", frames);
            break;
        }
    }

    if (native_done)
        native_done(env, player);
    memlog("exit");
    sceKernelExitProcess(0);
    return 0;
}
