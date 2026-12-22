/*
 * Neighbours from Hell: Season 2 — PS Vita so-loader port.
 * Compile-time paths, sizes and tunables.
 */
#ifndef NFH2_CONFIG_H
#define NFH2_CONFIG_H

#ifndef DATA_PATH
#define DATA_PATH "ux0:data/nfh2/"
#endif

#define APP_NAME "Neighbours from Hell 2"
#define TITLE_ID "NFHS00002"

/* --- Paths on the Vita (all inside the user-provided data folder) --- */
#define DATA_DIR         "ux0:data/nfh2"
#define LOG_PATH         DATA_PATH "log.txt"
#define SAVE_DIR         DATA_PATH "save/"
#define SAVE_FILE        DATA_PATH "save/prefs.dat"
#define CACHE_DIR        DATA_PATH "cache/"
#define USER_CONFIG_PATH DATA_PATH "config.txt"

/* --- Game files the user copies from their own XAPK/APK, unmodified --- */
#define MONO_SO_PATH     DATA_PATH "libmono.so"
#define UNITY_SO_PATH    DATA_PATH "libunity.so"
#define BASE_APK_PATH    DATA_PATH "base.apk"
#define OBB_PATH         DATA_PATH "main.14.com.nordigames.nfh2.obb"
/* What Unity sees. Mono splits search paths at ':', so no "ux0:" there;
 * paths_rewrite() maps these back. */
#define ANDROID_APK_PATH "/data/app/base.apk"
#define ANDROID_OBB_PATH "/data/app/main.14.com.nordigames.nfh2.obb"
/* libmain.so is never loaded: its 9 exports are implemented by the loader. */

/* Android package the game's Java/C# side expects. */
#define ANDROID_PACKAGE  "com.nordigames.nfh2"
#define GAME_VERSION     "3.2.5"

/* --- vitaGL shader cache (outside the game data folder, per title) --- */
#define SHADER_CACHE_ROOT "ux0:data/shader_cache"
#define SHADER_CACHE_DIR  SHADER_CACHE_ROOT "/" TITLE_ID
#define SHADERS_FAILED_DIR DATA_PATH "shaders_failed"
/* Host-test / extracted-assets fallback used by AAssetManager only. */
#define ASSET_DIR         DATA_PATH "assets/"

/* --- Fixed load addresses (must not overlap eboot/newlib/stack) --- */
#define LOAD_ADDR_MONO   0x98000000u
#define LOAD_ADDR_UNITY  0x9c000000u

/* --- Memory: Gate 1 starting values, to be measured, not treated as limits --- */
/* Newlib heap: Unity, Mono's GC heap and metadata. The game peaked above the
 * 128 MB default; the rest of the 365 MB budget is libs, JIT, stacks, vitaGL. */
#define NEWLIB_HEAP_SIZE_USER    (192 * 1024 * 1024)
/* Main thread stack 8 MB (Mono's main thread wants 4-8 MB).                 */
#define MAIN_THREAD_STACK_SIZE   (8 * 1024 * 1024)
/* Mono JIT code pool (RWX via kubridge on hardware).                        */
#define NFH2_JIT_POOL_SIZE       (16 * 1024 * 1024)
/* Main memory vitaGL leaves alone: stacks of ~30 threads, audio, system. */
#define VGL_RAM_THRESHOLD        (40 * 1024 * 1024)
/* Boehm GC heap limits (GC_INITIAL_HEAP_SIZE / GC_MAXIMUM_HEAP_SIZE).       */
#define NFH2_GC_INITIAL_HEAP_SIZE 16777216
#define NFH2_GC_MAXIMUM_HEAP_SIZE 134217728

/* --- Screen (Vita panel; Unity renders at Android-side scale) --- */
#define SCREEN_W 960
#define SCREEN_H 544
#define VIRTUAL_W 960
#define VIRTUAL_H 544

/* --- Audio --- */
#define AUDIO_SAMPLE_RATE  48000
#define AUDIO_CHANNELS     2
#define AUDIO_BITS         16
#define AUDIO_BUFFER_FRAMES 1024
#define AUDIO_RING_SLOTS   4

/* --- Texture diagnostics --- */
#define MAX_TEXTURE_SIZE_LOG 4096

#endif /* NFH2_CONFIG_H */
