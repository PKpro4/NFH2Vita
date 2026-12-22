# Neighbours from Hell: Season 2 — Phase 0 analysis

Scope: Phase 0 only (study and static analysis). No loader code was written. Every number below
was produced from the user's own XAPK/APK/OBB, extracted **outside** the repository under
`~/nfh2/extracted/`, or from the public sources named in section 15. Nothing from the game
is committed; only derived findings and the two analysis scripts live here.

Reproduction (WSL Ubuntu-24.04, isolated interpreter):

```bash
~/nfh2/venv/bin/python -I tools/analyze_apk.py \
    --apk <extracted>/com.nordigames.nfh2.apk \
    --obb <extracted>/Android/obb/com.nordigames.nfh2/main.14.com.nordigames.nfh2.obb --out docs
~/nfh2/venv/bin/python -I tools/inventory_assets.py \
    --apk <extracted>/com.nordigames.nfh2.apk \
    --obb <extracted>/Android/obb/com.nordigames.nfh2/main.14.com.nordigames.nfh2.obb \
    --out docs/asset_inventory.txt
```

Raw generated findings committed with this document:

- `docs/analysis_raw.txt` — zip facts, ELF headers/segments/sections/relocations, `svc` scan,
  kuser scan, dlopen strings, libmono environment strings, dex native methods, libunity JNI
  signature strings, Java class descriptors in libunity.
- `docs/imports_lib{main,mono,unity}.so.txt`, `docs/exports_lib{main,mono,unity}.so.txt` — UND and
  defined dynamic symbols, one per line.
- `docs/unity_gl_names.txt` — exact GL/EGL function-name strings libunity looks up (254).
- `docs/asset_inventory.txt` — UnityPy aggregate inventory of the APK + OBB assets.

## 1. Package and container facts (verified)

| Item | Value |
|---|---|
| XAPK outer `manifest.json` | package `com.nordigames.nfh2`, but name `pubgm`, version 0.9.0, code 9630 — **metadata mismatch in the XAPK wrapper only**; the APK manifest is authoritative |
| APK manifest | package `com.nordigames.nfh2`, `versionName 3.2.5`, `versionCode 14`, minSdk 10, targetSdk 28, compileSdk 28, installLocation 2 |
| Permissions | BILLING, SET_DEBUG_APP, CHECK_LICENSE, INTERNET, WAKE_LOCK, ACCESS_NETWORK_STATE, ACCESS_WIFI_STATE, WRITE_EXTERNAL_STORAGE |
| Activities | `com.hg.android.cocos2dx.Application` (main), `com.unity3d.player.UnityPlayerNativeActivity`, `UnityPlayerActivity`, Unity Ads activities, `com.hg.framework.MoreGamesActivity`, `NewsPageActivity`, `VideoPlayer` |
| Services | `com.unity3d.plugin.downloader.UnityDownloaderService`, `com.hg.framework.ApkDownloaderService` |
| APK entries | 94. `classes.dex` 1,964,216 B (2,119 classes); `lib/armeabi-v7a/lib{main,mono,unity}.so` deflated; `resources.arsc` stored |
| APK `assets/bin/Data` | 32 entries, 19,097,650 B: `globalgamemanagers`, `globalgamemanagers.assets`, `level0`, `sharedassets0.assets.split0..10` (reassembled 11,121,212 B), `Managed/*.dll` + `UnityEngine.dll.mdb`, `splash.png`, `settings.xml`, `Resources/unity_builtin_extra`; `sharedassets0.resource` is in the OBB only |
| OBB | 4,185 entries (266 stored, 3,919 deflated), 1,933,020,148 B uncompressed, 401,387,394 B compressed; no non-asset entries; no duplicate names with APK assets |
| Unity version | 5.3.4f1 (header of `globalgamemanagers`), Mono backend (Managed DLLs, no IL2CPP) |
| `settings.xml` | `splash_mode=1`, `useObb=True`, one opaque bool hash `True` |
| PlayerSettings | company `DefaultCompany`, product `Neighbours From Hell 2` |
| Quality levels | 6: `Fastest`(0) `Fast`(1) `Simple`(2) `Good`(3) `Beautiful`(4) `Fantastic`(5); **default/current = Fastest** (no shadows, no AA, texQuality 1, vSync 0, lodBias 0.3). `Simple` has 1 pixel light + hard shadows; `Good+` enable vsync, shadows and (Beautiful+) AA 2x/3 pixel lights |
| AudioManager | virtual voices 512, real voices 32 |

## 2. ELF facts (all verified against the table in PLAN section 4.1)

| | libmain.so | libmono.so | libunity.so |
|---|---|---|---|
| Size | 33,260 | 3,758,452 | 15,444,976 |
| Type | ET_DYN EM_ARM, `e_flags=0x5000000` | same | same |
| PT_LOAD RX (off/va/filesz) | 0x0 / 0x0 / 0x790c | 0x0 / 0x0 / 0x38e480 | 0x0 / 0x0 / 0xe87860 |
| PT_LOAD RW | 0x790c, va 0x890c / 0x350 (memsz 0x3bc) | 0x38f224, va 0x390224 / 0x61e4 (memsz 0x23bd4) | 0xe88000 / 0x201960 |
| DT_NEEDED | libc libm libandroid liblog libstdc++ libdl | liblog libstdc++ libm libc libdl | libmain libmono libc libm libandroid libdl liblog libGLESv2 libstdc++ libz libEGL |
| Imports / exports (dynsym) | 89 / 73 | 259 / 951 | 520 / 117 |
| `.text` (addr, size) | 0x2780, 0x4908 | 0x15e38, 0x2a94a0 | 0x47a00, 0xcaf098 |
| `.init_array` | 0x8a40, 1 entry | 0x3916c0, 1 entry | 0xeb866c, 251 entries (0x3ec) |
| `.data` / `.bss` | 0x89fc/0x1c, 0x8c60/0x68 | 0x392000/0x4408, 0x396408/0x1d9f0 | 0xe88140/0x10178, 0xeba480/0x1cf4e0 |
| Relocations | `.rel.dyn` 29, `.rel.plt` 113 | 3,284 / 246 | 30,831 / 575 |
| Reloc format | classic REL only on all three (no APS2/packed relocs) | | |
| `libmono` notes | | DT_FLAGS BIND_NOW\|SYMBOLIC; **one real `svc #0`** at `.text` VA 0x10dcf4 | gnustl static |

Cross-checks:

- **`svc` scan:** 0 in libmain, 1 in libmono, 0 in libunity. The only libmono hit is at VA/file
  offset `0x10dcf4`: `00 00 00 ef` (`svc #0`) inside a 21-instruction function at `0x10dcb0`
  (push {r4,r7,fp}; r7=0xf0002; r0=code; r1=code+size; r2=0; svc; pop; bx lr). Other objdump
  "svc" strings are conditional traps / IMB encodings inside data or EHABI tables and were rejected
  by the script (only `.text` instructions matching `svc` are reported; 1 reported).
- **kuser helper scan:** 0 literal references (`0xffff0f..`) in all three libraries.
- **libunity exports:** only 3 public functions (`JNI_OnLoad` 0x4d900c, `JNI_OnUnload` 0x4d9198,
  `UnitySendMessage` 0x4c39bc) plus 114 C++ mangled gnustl template symbols; everything else is
  registered natively.
- **libunity GL/EGL access:** direct imports only 18 EGL entry points (`eglChooseConfig
  eglCreateContext eglCreateWindowSurface eglDestroyContext eglDestroySurface eglGetConfigAttrib
  eglGetCurrentContext eglGetCurrentSurface eglGetDisplay eglGetError eglGetProcAddress
  eglInitialize eglMakeCurrent eglQueryString eglQuerySurface eglSwapBuffers eglSwapInterval
  eglTerminate`). All `gl*` functions are looked up by name (`eglGetProcAddress`/`dlsym`) — 254
  exact-name strings in `docs/unity_gl_names.txt` (247 `gl*` + 7 `egl*`).
- **dlopen names:** libunity strings include `libOpenSLES.so`, `libGLESv2.so`, `libc.so`,
  `libmono.so`, `libunity.so`, `liblog.so`, `libEGL.so`; libmain strings `libc.so`, `libmono.so`,
  `libunity.so`; libmono strings `libMonoSupportW.so`, `libfam.so`, `libgamin-1.so`, etc. (most are
  Mono's optional config/PInvoke probe names, not required).

## 3. Imports and provider coverage (computed from the symbol lists)

| Consumer | Unique imports | From libmono | From libmain | External | External not in ETD2 `imports.c` |
|---|---|---|---|---|---|
| libunity.so | 520 | 140 (`mono_*`, `g_free`, …) | 29 | 351 | 52 |
| libmono.so | 259 | 0 | 0 | 259 | 38 |

The 52 libunity externals missing from ETD2's dynlib table:

- FalsoNDK surface (already supplied by Granny Smith's `falso_ndk` copy or trivial to add):
  `AKeyEvent_getMetaState`, `ALooper_forThread`, `AMotionEvent_getEventTime`,
  `AMotionEvent_getHistoricalEventTime`, `AMotionEvent_getHistoricalX`,
  `AMotionEvent_getHistoricalY`, `AMotionEvent_getHistorySize`, `AMotionEvent_getPointerId`,
  `ANativeWindow_acquire`, `ANativeWindow_fromSurface`, `ANativeWindow_lock`,
  `ANativeWindow_release`, `ANativeWindow_unlockAndPost`, all 12 `ASensor*`/`ASensorEventQueue_*`
  symbols (`ASensorManager_getInstance`, `…getDefaultSensor`, `…getSensorList`,
  `…createEventQueue`, `…destroyEventQueue`, `ASensorEventQueue_{enable,disable}Sensor`,
  `…setEventRate`, `…getEvents`, `…hasEvents`, `ASensor_{getMinDelay,getName,getResolution,getType,getVendor}`).
- libc/libm gaps: `SHA1Init`, `SHA1Update`, `SHA1Final`, `__isfinitef`, `clearerr`, `div`, `fabsf`,
  `flock`, `gettid`, `inet_addr`, `isnan`, `modff`, `pthread_attr_setschedpolicy`, `ptrace`,
  `readlink`, `strcasestr`, `strsep`, `swscanf`, `wcscat`, `wcsncat`, `wprintf`, `writev`.
- EGL gaps: `eglGetCurrentSurface`, `eglSwapInterval` (vitaGL's EGL exported only 136 of the 254
  names; these two are called directly by libunity and must exist in the linked `libvitaGL`/shim).

The 38 libmono externals missing from ETD2's table: `__data_start`, `data_start` (weak data
symbols), `__get_h_errno`, `__pthread_cleanup_pop`, `__pthread_cleanup_push`, `_exit`, `div`,
`environ`, `epoll_create`, `epoll_ctl`, `epoll_wait`, `execve`, `getdtablesize`, `getgrgid`,
`getgrnam`, `getpriority`, `getpwnam`, `getresuid`, `getrusage`, `gettid`, `isatty`, `madvise`,
`mremap`, `pclose`, `popen`, `pthread_attr_getdetachstate`, `pthread_attr_getstack`,
`pthread_getattr_np`, `readlink`, `sendfile`, `setitimer`, `setpriority`, `setresuid`,
`sigprocmask`, `sigsuspend`, `tkill`, `uname`, `unsetenv`.

Of the 29 libunity imports provided by libmain, 20 names (`_Unwind_*`, `__aeabi_*`,
`__gnu_unwind_frame`) exist in the softfp VitaSDK's libgcc/newlib archives. Nine do not and must be
implemented in the loader: `_Z28ANativeActivity_feedWatchdogv`,
`_Z29ANativeActivity_getInputQueuev`, `_Z30ANativeActivity_enableWatchdogb`,
`_Z42ANativeActivity_forwardMotionEventToDalvikP11AInputEventP7_JNIEnv`,
`_Z42ANativeActivity_setFirstLevelHasBeenLoadedb`, `_MotionEvent_getAxisValue`,
`_MotionEvent_getButtonState`, `_MotionEvent_getToolType`, `__gnu_uldivmod_helper`.

GL: 254 name strings; 136 of them exist in ETD2's vendored `libvitaGL.a`. The 118 missing are
mostly not part of Unity 5.3's GLES2 runtime path used by this game: query/EXT/OES/desktop-only
entry points (`glBeginQueryEXT`, `glBufferStorage*`, `glDebugMessage*`, `glFenceSync`,
`glFramebufferTexture*`, `glMapBufferRange` extensions, `glDrawBuffers*`, `glVertexAttribDivisor*`
etc. — full list reproducible by diffing `docs/unity_gl_names.txt` against `nm libvitaGL.a`). This
must be re-checked in Gate 6 against the shaders the game actually loads; the game is GLES2
(`gles` subprograms only; `gles3` only on Unity built-ins) with no custom shaders beyond
`Unlit-Normal` and `Unlit-Alpha`.

**Architecture decision (libmain):** do **not** load `libmain.so`. It only bootstraps on Android
(`ANativeActivity_onCreate` → `JNI_OnLoad` → `NativeLoader.load`). Implement its 9 missing exports
above in the loader (5 watchdog/input no-ops or forwarders, `getInputQueue` → our fake
`AInputQueue`, `_MotionEvent_*` → FalsoNDK values). Everything else libunity needs from libmain
(`_Unwind_*`, `__aeabi_*`) comes from the softfp toolchain archives linked into the eboot. This
saves 33 KB of load image and one relocation set.

## 4. Unity Mono 5.3 runtime — source-verified behaviour

Source: `https://github.com/Unity-Technologies/mono.git`, branch `unity-5.3`, HEAD
`12ac9d2d802867d06c066b5b330e50df94bf1f13` (2016-11-18). Checked against the strings and
disassembly of the game's `libmono.so` where noted.

### 4.1 JIT code cache flush (the one `svc`)

`mono_arch_flush_icache(guint8 *code, guint size)` in `mono/mini/mini-arm.c:703`:

```c
#if __APPLE__
    sys_icache_invalidate (code, size);
#elif __GNUC_PREREQ(4, 1)
    __clear_cache (code, code + size);
#elif defined(PLATFORM_ANDROID)
    asm volatile ("mov r0, %0\n"
                  "add r1, %0, %1\n"
                  "mov r7, #0xf0002\n"
                  "mov r2, #0\n"
                  "svc 0\n" :: "r" (code), "r" (size) : "r0", "r1", "r2", "r7");
#elif __QNXNTO__
    msync (code, size, MS_SYNC);
#else
    swi 0x9f0002;
#endif
```

The game's libmono contains exactly one `svc #0` at `.text` VA `0x10dcf4` (see 2.) and has **no**
`__clear_cache` import → compiled without `__GNUC_PREREQ(4,1)`, i.e. the `PLATFORM_ANDROID`
branch. That single instruction is the **only** kernel-ABI instruction in all three libraries.
It is reached whenever Mono flushes JIT code (every compiled method / trampoline). On the Vita
`svc #0` with `r7=0xf0002` is not a valid syscall and would crash or invoke garbage, so it must be
neutralised (see `docs/PATCHES.md` P1).

### 4.2 Memory

`mono/utils/mono-mmap.c`: `mono_valloc`, `mono_valloc_aligned`, `mono_mprotect`, `mono_free`
(UNIX branch) call `mmap`, `mprotect`, `munmap` — all three are imported by libmono
(`docs/imports_libmono.so.txt`: `mmap`, `mprotect`, `munmap`, `madvise`, `sysconf`). Mono's JIT
allocates its code manager in 64 KB+ chunks through `mono_valloc(..., MONO_MMAP_RWX)` →
`mmap(PROT_READ|PROT_WRITE|PROT_EXEC)`. On the Vita this memory must come from a JIT pool that is
actually executable (kubridge `kuKernelAllocMemBlock`/`sceKernelOpenVMDomain`/ForVM, or
`kuKernelAllocMemBlock` with RWX) — that is the **JIT pool** in the architecture. libmono itself
does not call `mprotect` to flip W^X; it asks for RWX directly (so an RW pool + `mprotect` shim is
also possible, but Vita W^X rules mean the pool must be mapped executable via kubridge either way).

### 4.3 Boehm GC

5.3's `libgc/` is Boehm GC (strings: `GC: Included Boehm (with typed GC)`, `boehm-gc.c`).

- `mono/metadata/gc.c` `mono_gc_init()` reads `GC_DONT_GC`… (env handling, lines ~1068+; strings in
  libmono: `GC_DONT_GC` ×2, `GC_INITIAL_HEAP_SIZE`, `GC_MAXIMUM_HEAP_SIZE`, `GC_NPROCS`).
- `libgc/misc.c:631` `GC_DONT_GC=1` sets `GC_dont_gc = 1`. Every collect path checks it:
  `GC_try_to_collect_inner` (`alloc.c:391`) returns `FALSE` immediately; `GC_mark_some`
  (`alloc.c:495`) returns; `GC_collect_or_expand` (`alloc.c:1105`); `GC_enable_incremental`
  (`misc.c:850`); plus `mallocx.c:378`, `malloc.c:51`, `allchblk.c:595`, `gc_dlopen.c`.
  `GC_gcollect` (`alloc.c:884`) → `GC_try_to_collect(GC_never_stop_func)`.
- With `GC_DONT_GC=1`, `mono_gc_collect(generation)` (`boehm-gc.c:132` → `GC_gcollect`) is a no-op;
  allocation still works and the heap grows until `GC_get_heap_size` hits the limit or memory
  runs out. This is the **G1 bring-up mode**: app-level explicit collects (`System.GC.Collect`,
  `Resources.UnloadUnusedAssets` → `mono_unity_liveness_*`) become no-ops and the Boehm heap can
  overrun. It is a bring-up crutch, not a shipping configuration.
- `mono/metadata/boehm-gc.c` `mono_gc_base_init()` (lines 40–135): on Linux/Android it calls
  `pthread_getattr_np(pthread_self(), &attr)` + `pthread_attr_getstack(&attr, &sstart, &size)` and
  sets `GC_stackbottom = (char*)sstart + size`. Both are imported. On failure
  (`pthread_getattr_np` non-zero) the code logs and may leave `GC_stackbottom` unset → Boehm then
  falls back to `GC_find_limit` / `/proc/self/stat` stack probing (see 4.5).
- `GC_no_dls = TRUE` only `#if !defined(PLATFORM_ANDROID)`; on Android `GC_no_dls` stays 0 and
  `GC_init()` runs dynamic-library registration.
- `GC_DONT_REGISTER_MAIN_STATIC_DATA` is defined for ARM32/Linux in `libgc/include/private/gcconfig.h`
  (~lines 260, 323, comment "Unity: Don't scan data segments").

### 4.4 Stop-the-world and thread suspension (the hard Vita problem)

- `libgc/pthread_stop_world.c`: `GC_suspend_all()` walks the GC thread table and for each other
  thread not FINISHED / blocked / last-stopped calls `pthread_kill(p->id, SIG_SUSPEND)`; on
  `PLATFORM_ANDROID` it uses `android_thread_kill(p->kernel_id, SIG_SUSPEND)` (line ~322, bionic
  `tkill`/`syscall`). The handler `GC_suspend_handler` saves SP/registers and blocks in
  `sigsuspend` until `SIG_THR_RESTART` arrives from `GC_restart_handler`.
- libmono imports all the pieces: `pthread_kill`, `tkill`, `sigaction`, `sigprocmask`, `sigsuspend`,
  `bsd_signal`, `kill`, `raise`, `sigsetjmp`, `siglongjmp`, `pthread_sigmask`.
- `libgc/misc.c` exports `GC_stop_world_external()` / `GC_start_world_external()`; libmono's
  dynsym exports `GC_delete_thread`, `GC_end_blocking`, `GC_lookup_thread`, `GC_notify_event`,
  `GC_push_all_stack`, `GC_start_blocking` (not the external stop/start).
- `unity/unity_liveness.c` exports `mono_unity_liveness_*` (12 symbols; `docs/exports_libmono.so.txt`)
  and its `calculation_begin` (disassembly at 0x12b588) calls `mono_unity_liveness_stop_gc_world`,
  `calculation_end` calls `start_gc_world` (0x12b5d0 → finalize, start, free). So any Unity API
  that runs a liveness pass (e.g. `Resources.UnloadUnusedAssets`, scene unload in some paths) will
  park/restart other Mono threads through `pthread_kill(SIG_SUSPEND)`/`sigsuspend` — **even with
  `GC_DONT_GC=1`**. The Vita has no POSIX signals; `pthread_kill`/`tkill`/`sigsuspend` in the
  loader reimpl can only work if (a) nothing ever needs a real cross-thread stop during G1, or
  (b) a kernel plugin emulates it (G2), or (c) the Mono fork is rebuilt with a Vita-native
  suspension primitive (G3, e.g. a semaphore-based rendezvous because the loader controls the
  thread trampoline). This is the single largest technical risk, recorded again in section 12.

### 4.5 Data segments, `/proc`, environment strings

- Strings in libmono: `/proc/self/maps` twice (file offsets `0x2ca400`: `'explicit-null-checks'\0
  /proc/self/maps\0Mono requires /proc to be mounted.\0`; and `0x3800b0`: `/proc/self/maps\0
  /proc/self/stat\0Couldn't read /proc/self/stat\0Absurd stack bottom value\0`), `MONO_XDEBUG`,
  `GC_DONT_GC`, `GC_INITIAL_HEAP_SIZE`, `GC_MAXIMUM_HEAP_SIZE`, `GC_NPROCS`.
- `/proc/self/stat` + `Absurd stack bottom value` come from Boehm `os_dep.c`
  `GC_get_stack_base`/`GC_find_limit` Linux path (reads `/proc/self/stat` for the stack start, or
  uses `pthread_getattr_np` before that). libmono imports `pthread_getattr_np`,
  `pthread_attr_getstack`, `pthread_attr_getdetachstate` → if those work in the loader, the
  `pthread_getattr_np` path in `mono_gc_base_init` sets `GC_stackbottom` and the `/proc/self/stat`
  path is not reached for the main thread. Still, the loader should provide `/proc/self/stat`,
  `/proc/self/maps`, `/proc/self/auxv` (if read) as fakes because `uname`, `getpwnam`, etc. are
  imported too and Mono's config probes may read `/proc`.
- `dl_iterate_phdr` is **not** imported by libmono (not in `docs/imports_libmono.so.txt`); `dladdr`
  is not imported. Boehm's `dyn_load.c` Linux glibc≥2.2.4 branch uses `dl_iterate_phdr` when
  available, else `/proc/self/maps`. With no import, either it was inlined/weak and dropped or the
  build does not register shared libs. `SEARCH_FOR_DATA_START` is defined for `PLATFORM_ANDROID`;
  `__data_start`/`data_start` are weak UND in libmono (imports list) and `_etext`, `_end`,
  `_edata`, `__bss_start` are exported (ABS). `GC_init_linux_data_start` returns early if
  `GC_no_dls`; on Android `GC_no_dls = 0`, so Boehm will try `__data_start`/`data_start`
  (resolved to libmono's RW segment by the loader, or 0 → fallback `GC_find_limit`)
  and, if compiled in, the `/proc/self/maps` walk (fake it).
- `MONO_DEBUG` option string in libmono at file offset `0x2ca2d8`:
  `Available options: 'handle-sigint', 'keep-delegates', 'collect-pagefault-stats',
  'break-on-unverified', 'no-gdb-backtrace', 'dont-free-domains', 'suspend-on-sigsegv',
  'dyn-runtime-invoke', 'gdb', 'explicit-null-checks'`. Parsed in `mono/mini/mini.c` ~5147–5171;
  `explicit-null-checks` sets `debug_options.explicit_null_checks = TRUE` →
  `cfg->explicit_null_checks` (`mini.c:3394`), consumed in `mono/mini/ir-emit.h:740`: emit an
  explicit null/bounds check instead of relying on a SIGSEGV page fault. **Decision:** G1 runs
  with `MONO_DEBUG=explicit-null-checks` so JIT code never needs the null-page signal. SIGSEGV is
  still used by Mono for stack overflow / `suspend-on-sigsegv` only when enabled; without the
  handler, a fault in JIT code is fatal (VitaOS shows a crash). Note: null checks via page fault
  need a SIGSEGV handler in Mono (`mono_handle_native_sigsegv`), and the Vita SDK does not give
  POSIX signals to user apps without kubridge's exception handler; the loader registers one
  record-only handler for diagnosis (ETD2 pattern) in G1.

### 4.6 `VitaMonoLoader` reference (read-only study)

`GrapheneCt/VitaMonoLoader` (commit `3f3decbf8e5a0050ee6656f0feace3f55bf93671`, 2023-07-09, WIP,
Windows host only) is a standalone PS Vita Mono loader. Facts from `VitaMonoLoader/main.c` and
`headers/mono/vita.h`:

- `mono_aot_only = true` + `mono_jit_set_aot_only(true)`; `VMLCoreAssembliesRegister()`
  (precompiled AOT core assemblies); `mono_config_parse(NULL)`; `mono_jit_init(...)`.
- Vita-specific Mono patch API in its headers: `pthread_set_default_dostartstopcallbacks_ext(2)`
  and `MonoCreateMainThread(MonoMainThreadParam*)` with
  `MonoMainThreadParam { char *name; void *entry; unsigned int stackSize; unsigned int cpuAffinity;
  unsigned int priority; }`, and a Vita thread/start-stop callback model (no POSIX signals).
- Uses vitasdk + VDS (the official Unity-Vita-style debug server headers); headers in
  `VitaMonoLoader/headers/mono/*` come from a newer Mono fork with Vita extensions.

Takeaway: a Vita Mono port exists, but the published one is **AOT-only** and built on a patched
newer Mono. It confirms that running Mono on the Vita requires replacing the thread/signal
suspension model, which is exactly the G2/G3 work. It is not a drop-in for Unity 5.3's
`libmono.so` (JIT, Boehm GC, Unity liveness hooks). No published so-loader port of a Unity Mono
game to the Vita was found (searches for `unity vita port`, `libmono vita`; `xob0t/vita-port-kit`
is a Unity 2018.2 official Vita export, not a so-loader).

### 4.7 Other runtime hooks

- Liveness: see 4.4. `mono_unity_liveness_calculation_begin` also calls `allocate_struct`; all 12
  entries are exported so the loader can interpose/log them if needed in G1 (e.g. count calls).
- Threading: libmono imports `pthread_create`, `pthread_detach`, `pthread_join`, `pthread_exit`,
  `pthread_self`, `pthread_equal`, `pthread_getspecific`, `pthread_setspecific`,
  `pthread_key_create`, `pthread_key_delete`, `pthread_cond_{init,destroy,wait,signal,broadcast,
  timedwait}`, `sem_init`, `sem_timedwait`, `sem_getvalue`, `sem_post`, `sem_wait`, `sem_trywait`,
  `sem_destroy`, `clock_gettime`, `clock_getres`, `nanosleep`, `usleep`, `sched_yield`, `prctl`,
  `epoll_*`, `gettid`, `syscall`. The loader must bridge these to the Vita kernel (SceKernelLwMutex/
  SceKernelCond/SceKernelSema + threads, like ETD2's `reimpl/pthr.c`), with a real
  `pthread_getattr_np`/`pthread_attr_getstack` (see 4.3/4.5).
- `fork`, `execve`, `execv`, `system`, `popen`, `waitpid` are imported by libmono but only used by
  Mono's debug/profiler/process APIs — reimpl returns failure (`-1`/`ENOSYS`), which is safe since
  nothing in the game spawns processes.
- `prctl`, `ptrace`, `kill`, `raise`, `abort`: reimpl minimal/no-op except `abort` → terminate log.

## 5. Java layer (jadx 1.5.7 of `classes.dex`, 1,138 files, outside repo)

Entry point and bootstrap (from `AndroidManifest.xml`, `com/unity3d/player/*.java`,
`com/hg/android/cocos2dx/Application.java`):

- Main activity is **`com.hg.android.cocos2dx.Application extends UnityPlayerNativeActivity`**
  (not plain `UnityPlayerNativeActivity`). `UnityPlayerNativeActivity` is a `NativeActivity`
  subclass that in `onCreate` does `requestWindowFeature(1)`, `super.onCreate`, 
  `getWindow().takeSurface(null)`, `getWindow().setFormat(2)` and creates `mUnityPlayer = new
  UnityPlayer(this)` (protected field); `dispatchKeyEvent` special-cases action 2 (multi-pointer
  events fed to native); `onConfigurationChanged` → `mUnityPlayer.configurationChanged`.
- `Application.onCreate`: `super.onCreate`, stores singleton `instance`, reads
  `mApplicationIntent`, checks `Class.forName("android.os.AsyncTask")`, verifies the string
  resource `contentprovider_authority` equals `getPackageName() + ".fileprovider"` (throws
  `RuntimeException` on mismatch), reads `DisplayMetrics` from the window manager
  (`screenDensity = 1.0f`), sets up `FrameworkWrapper`/`PluginRegistry` hooks. Static helpers:
  `getInstance`, `getLanguage`, `getOSVersion`, `getVersion`, `hasVibration`, `onForwardKeyEvent`.
- `UnityPlayer.java` native methods (all `final native`): `initJni(Context)`, `nativeFile(String)`,
  `nativeRecreateGfxState(int, Surface)`, `nativeFocusChanged(boolean)`, `nativeRender()`,
  `nativePause()`, `nativeResume()`, `nativeDone()`, `nativeActivityIndicatorStyle()`,
  `nativeInitWWW(Class)`, `nativeInitWebRequest(Class)`, `nativeInjectEvent(InputEvent)`,
  `nativeSetExtras(Bundle)`, `nativeSetInputCanceled(boolean)`, `nativeSetInputString(String)`,
  `nativeSetTouchDeltaY(float)`, `nativeSoftInputClosed()`, `nativeVideoFrameCallback(int,
  byte[], int, int)`, `nativeAddVSyncTime(long)`, `nativeForwardEventsToDalvik(boolean)`,
  `nativeSetLocation(...)`, `nativeSetLocationStatus(int)`, static `UnitySendMessage(String,
  String, String)`. `nativeFile(this.m.getPackageCodePath())` is called from the player's
  constructor (singleton `m`); the render loop calls `nativeRender()` from the surface
  thread/callback (line ~155) and starts a thread at line ~318; `nativeRecreateGfxState` (line 460)
  on surface change; `nativeResume()` (line 524).
- `NativeLoader`: `static final native boolean load(String)`, `unload()`.
- `ReflectionHelper`: `public static native void nativeProxyFinalize(int)`,
  `public static native Object nativeProxyInvoke(int, String, Object[])` (JNI-bridge proxy
  machinery used by `AndroidJavaProxy`).
- `WWW` / `UnityWebRequest`: native callbacks (`doneCallback`, `errorCallback`, `headerCallback`,
  `progressCallback`, `readCallback`; WebRequest: `contentLengthCallback`, `downloadCallback`,
  `errorCallback`, `headerCallback`, `responseCodeCallback`, `uploadCallback`). The Java side uses
  `java.net.HttpURLConnection`/`URL`; the game has no network features that matter for the port
  (all online code is HG framework/news/ads/analytics guarded by network checks), and our reimpl
  makes network calls fail (returns error to C#) — see section 7.
- libunity itself looks up 43 Java class descriptors directly (JNI `FindClass`/`GetMethodID`):
  `android/app/Activity`, `android/content/{ComponentName,ContentResolver,Context,Intent,SharedPreferences,SharedPreferences$Editor}`,
  `android/content/pm/{ActivityInfo,ApplicationInfo,PackageInfo,PackageManager,ResolveInfo}`,
  `android/media/MediaRouter$RouteInfo`, `android/net/{NetworkInfo,Uri}`, `android/os/{Bundle,IBinder,Parcel}`,
  `android/util/DisplayMetrics`, `android/view/{Display,InputDevice,InputDevice$MotionRange,InputEvent,KeyCharacterMap,MotionEvent,Surface,Window}`,
  `android/webkit/MimeTypeMap`, `java/io/File`, `java/lang/{Class,ClassLoader,Object,Runnable,StackTraceElement,String}`,
  `java/lang/reflect/Method`, `java/nio/ByteBuffer`, `java/util/Iterator`. Plus the 110 JNI
  signature strings in `docs/analysis_raw.txt` (e.g. `getApplicationContext`, `getFilesDir`,
  `getPackageCodePath`, `getPackageName`, `getSharedPreferences`, `openFd`/`openNonAssetFd`, etc. —
  re-read that block before implementing `java.c`).
- `com.hg.framework.*` (all decompiled in `jadx-out/sources/com/hg/framework/`):
  - `FrameworkWrapper` — static facade called from C#. Public static methods (verified list):
    `checkNewsItems(int callbackObject, int callbackMethod, String platform, String url)`,
    `checkPermission(String)`, `displaySystemDialog(int,int,String,String,String,String)`,
    `displayToast(String,int)`, `formatTimestampToLocalizedDate(long)`,
    `formatTimestampToLocalizedDateLong(long)`, `getCurrentLocale()`, `getDeviceName()`,
    `getDisplayDensity()`, `getExternalStorageDirectory()`, `getMemorySize()`,
    `getNotificationData()`, `getPackageName()`, `getRandomUUID()`, `getSDKVersion()`,
    `getUniqueInstallationID()`, `getVendorName()`, `getVersionNumber()`, `hasPendingNotification()`,
    `httpGetRequest(int,int,String)`, `isVibraSupported()`, `openRateMe(String)`, `openURL(String)`,
    `requestPermission(int,int,String,String)`, `onRequestPermissionsResult(int,String[],int[])`,
    `removeAllNotifications()`, `setKeepScreenOn(boolean)`, `share(int,int,String,String,String)`,
    `showNewsPage(int,int,String,String)`, `startup()`, `scheduleNotification(...)`,
    `updateDeviceGallery(String)`, `vibrate(float)`, `getActivity()`, `getDisplayMetrics()`,
    `getAssetManager()`, `openAssetFileDescriptor(String)`, `addView(View)`, `removeView(View)`,
    `getThreadInfo()`, `getNewsPageUrl(String,String)`, `isRunningOnMainThread()`,
    `getStringProperty/getIntegerProperty/getLongProperty/getFloatProperty/getBooleanProperty(...)`,
    `hgAssert(boolean,String)`, `openWebViewForUrl(String,String,String)`, `logVerbose/Debug/Info/
    Warning/Error(String)`.
  - `NativeMessageHandler` + `INativeMessageReceiver` — C# ↔ Java callback channel:
    C# `PluginRegistry.AndroidMessageProxy` implements `com.hg.framework.INativeMessageReceiver`
    (`onNativeMessageReceived(int callbackObject, int callbackMethod, String moduleIdentifier,
    AndroidJavaObject messageArguments, AndroidJavaObject messageData)`); Java side calls
    `NativeMessageHandler.registerMessageReceiver(...)` and `fireNativeCallback(...)`.
  - `BillingManager`, `BillingAPI`, `BillingBackend`, `BillingBackendGooglePlay`, `BillingError`,
    `BillingManager.CallbackMethods` (enum ordinal passed as `callbackMethod`):
    `CALLBACK_ON_REQUEST_PURCHASE_SUCCESS`, `CALLBACK_ON_REQUEST_PURCHASE_FAILURE`,
    `CALLBACK_ON_TRANSACTION_RESTORED`, `CALLBACK_CREATE_NATIVE_ITEM_INFORMATION`, … (see
    `BillingManager.java`). Purchases flow C# `Purchaser` → `BillingManager.requestPurchase(...)`
    → Google Play `IInAppBillingService`; callbacks come back through `fireNativeCallback`.
    **Port requirement: billing reports unsupported — `requestInAppPurchaseSupported` false /
    failure callback, never success, never restore, never write unlock flags.**
  - `ExpansionFileManager`, `ExpansionFileBackend`, `ExpansionFileBackendGooglePlay` — APK
    expansion (OBB) download/verification, used only when the OBB is missing. Our loader always
    presents the OBB files as present (asset manager), so this path is never taken; if C# asks
    `checkForExpansionFiles` we report success without downloading.
  - `MoreGamesManager`, `MoreGamesActivity`, `NewsPageActivity`, `ApkDownloaderService`,
    `ApkAlarmReceiver` — cross-promo/ads/rate-me/downloader; stubbed to no-op / "not available".
  - `HttpRequestCallback`, `PluginRegistry`, `FrameworkWrapperPlatform`,
    `IActivityLifecycleListener`, `IActivityResultListener`.
- Unity Ads (`com.unity3d.ads.*`) and `com.unity3d.plugin.downloader.*` exist in the dex; C#
  `AdManager` drives Unity Ads. **Port requirement: ads never ready, never grant rewards; all
  `AdManager` callbacks report "not ready/failed"; no Play Store downloader.**

## 6. C# / managed layer (ILSpy 9.1.0, outside repo)

Assemblies under `assets/bin/Data/Managed/` (all decompiled; sizes are lines of C#):
`Assembly-CSharp` 234 files / 31,738 lines; `Assembly-CSharp-firstpass` 2 / 124; `CoreFramework`
5 / 145; `UnityEngine` 375 / 31,161; `UnityEngine.UI` 105 / 15,619; `UnityEngine.Networking` 74 /
14,259; `UnityEngine.Advertisements` 10 / 606; `UnityEngine.Analytics` 28 / 2,268;
`UnityEngine.dll.mdb` present (debug symbols from Mono compilation). All assemblies are
Mono/IL (`Assembly-CSharp.dll` etc.) — loaded by `libunity.so` through `mono_*` exports.

Java interop called from C# (`AndroidJavaClass`/`AndroidJavaObject` literal names, verified):

- `com.hg.framework.FrameworkWrapper`: `startup`, `getDeviceName`, `getDisplayDensity`,
  `getExternalStorageDirectory`, `getMemorySize`, `getUniqueInstallationID`, `getPackageName`,
  `getVersionNumber`, `getVendorName`, `getRandomUUID`, `getSDKVersion`, `getCurrentLocale`,
  `isVibraSupported`, `checkPermission`, `requestPermission`, `vibrate`, `setKeepScreenOn`,
  `openURL`, `openRateMe`, `showNewsPage`, `checkNewsItems`, `httpGetRequest`, `share`,
  `displaySystemDialog`, `displayToast`, `formatTimestampToLocalizedDate*`,
  `scheduleNotification`, `removeAllNotifications`, `updateDeviceGallery`, `getCallStatus`,
  `getExternalStorageState`, `getStringProperty`-family (via property getters), log methods.
- `com.hg.framework.NativeMessageHandler`: `registerMessageReceiver(INativeMessageReceiver)`.
- `com.hg.framework.BillingManager`: `init`, `dispose`, `configure`, `create` (static bool),
  `requestInAppPurchaseSupported`, `requestItemInformation`, `requestPurchase`,
  `requestRestorePurchases`, `consumePurchase`.
- `com.hg.framework.ExpansionFileManager`: `init`, `dispose`, `configure`, `create`,
  `checkForExpansionFiles`, plus `T_INFO_OK`/`T_INFO_VENDOR`/`T_INFO_SUPPORT_EMAIL`/
  `T_INFO_COPYRIGHT` constants (`Get("T_INFO_…")`).
- `com.hg.framework.MoreGamesManager`: `init`, `dispose`, `configure`, `create`, `displayMoreGames`.
- `com.hg.android.cocos2dx.Application`: static `getInstance`, `getLanguage`, `getOSVersion`,
  `getVersion`, `hasVibration`, `onForwardKeyEvent`.
- `com.unity3d.player.UnityPlayer`: `currentActivity` (GetStatic<AndroidJavaObject>), and
  `android.os.Environment` (`getExternalStorageDirectory`), `android.os.Build` (`versionCode` etc.),
  `android.content.Intent` (firstpass `GooglePlayDownloader` builds an Intent for
  `com.unity3d.plugin.downloader.UnityDownloaderActivity`, `setPackage`, `putExtra`, `addFlags`,
  `startActivity`); `com.unity3d.plugin.downloader.UnityDownloaderService` (BASE64_PUBLIC_KEY,
  SALT), `android.os.Environment`, `android.os.Build`, `com.unity3d.player.UnityPlayer`.
- `java.lang.reflect.Array`, `java.util.HashMap`, boxed `java.lang.*` — used by
  `AndroidJavaProxy`/`AndroidJNIHelper` marshalling; the C# side also uses `JNIEnv` **only** through
  `AndroidJavaObject/AndroidJavaClass` and `AndroidJNI` helpers (Unity's `UnityEngine.AndroidJNI`
  class is implemented natively in libunity).

Behaviour that matters for the port:

- `hgutil/CoreFrameworkController.Awake()`: `PluginRegistry.Startup()`, adds itself as delegate to
  `ExpansionFileManager`, calls `Init()`, then if `GetModuleType("ApkExpansion")` non-empty and not
  debug build → `CheckForExpansionFiles("ApkExpansion")` else `ShowMoregames()`.
- `NFH.IAP.Purchaser`: static events `OnPurchaseSuccessEv`, `OnPurchaseInit`; static
  `TestMode`, `CleanLevelLocker`, `PurchasePackKeys`; `GetPurchasePackName(PurchasePacks)` returns
  `nfh.01pack_levels` / `nfh.02pack_levels`; `LevelPackUnlocker` / `LevelUnlocker` exist and act
  via `LevelPackDetails`. Generated config (`hginternal/GeneratedPluginConfigurations.cs`) sets
  backend data `nfh.02pack_levels`; billing backend `googleplay` with an embedded RSA public key.
- `PlayerPrefs` keys seen in C#: `LevelsInitialized`, `MusicEnabledKey`, `AudioEnabledKey`,
  `MusicLevelKey`, `AudioLevelKey`, `TimedGameKey`, `TrickCamera…` (grep before implementing
  storage; `PlayerPrefs` is persisted by libunity in `shared_prefs/<package>_preferences.xml` via
  JNI → our fake `SharedPreferences` must persist a simple file under `ux0:data/nfh2/save/`).
- `NFH.AppLauncher.AppLauncher`: `LauchApplication(AppName)` opens `market://details?id=…` or the
  other NFH app (`com.nordigames.nfh`, `com.nordigames.nfh2` on Android; iOS ids otherwise) via
  `FrameworkWrapper.openURL`/`AndroidAppLaunch` — stub: log and do nothing.
- `BuildSettings`: reads `Resources.Load("BuildSettings/BuildSettings")` (a TextAsset in the OBB)
  and parses lines like `BUILD_NUM>…`; `AndroidSplit = true`. `AppName`/`CurrentAppName` selected
  from it. Nothing platform-specific beyond that.
- `Application.Quit()` used in MainMenu/ControlButton/ExitConfirmation; `File.Exists`/`StreamWriter`/
  `File.CreateText` + `XDocument` used in `UpdateLangWithKeys`/`XMLDiff` (language XML trace files)
  → `persistentDataPath` must be writable (`ux0:data/nfh2/save/` or cache).
- `GooglePlayDownloader` (firstpass) uses `UnityDownloaderActivity`/`UnityDownloaderService` — only
  when expansion files are missing; not needed when our asset layer says OBB present.
- No `SystemInfo.getMemorySize`, `QualitySettings.*`, `targetFrameRate`, or `Screen.SetResolution`
  calls in game C# (verified by grep of `Assembly-CSharp`/`CoreFramework`). `Framework.getMemorySize`
  is unused by gameplay code paths we found (only wrapper). Current quality is Unity default
  (`Fastest`, index 0) from `globalgamemanagers`; game never changes it.

## 7. Start-up sequence the loader must mimic (Android → Vita)

From `UnityPlayer.java` + libunity strings, the Android sequence is:

1. Activity `onCreate` → `new UnityPlayer(activity)` → `initJni(context)` (libunity's `JNI_OnLoad`
   was already called by `NativeLoader.load`; registers native methods, stores `JavaVM`/`JNIEnv`).
2. `mUnityPlayer` constructor calls `nativeFile(m.getPackageCodePath())` so Unity learns the APK
   path, then sets up `SurfaceHolder` callbacks / `UnityPlayer.a` thread.
3. Surface created → `nativeRecreateGfxState(0, surface)` → EGL/GL init using the ANativeWindow
   obtained from `Surface` (`ANativeWindow_fromSurface` is the only `Surface` bridge libunity uses
   besides `eglCreateWindowSurface`); first frame arrives via `nativeRender()` on the player thread.
4. `onResume` → `nativeResume()`; `onPause` → `nativePause()`; input via `nativeInjectEvent` or
   `AInputQueue` attached to `ALooper` (libunity imports `AInputQueue_*`, `ALooper_*`, `AInputEvent_*`,
   `AMotionEvent_*`, `AKeyEvent_*`; libmain's `getInputQueue` was the Android NativeActivity path).
5. `onDestroy` → `nativeDone()`.

For the port (`main.c` in Phase 1+): initialise vitaGL EGL (`vglInitExtended`/`vglUseContext` or
vitaGL's `eglInitialize`/`eglMakeCurrent` with `eglGetDisplay(EGL_DEFAULT_DISPLAY)`), create a
960×544 (or 960×544 RGBA8888) window surface, call libunity `JNI_OnLoad(vm, reserved)` with our
FalsoJNI `JavaVM`, then invoke the Unity main entry (the symbol libunity exports/registers for the
Java `nativeRender`/`nativeResume`/`nativeRecreateGfxState`/`nativeFile` methods; libunity has no
dynsym export for them — they are registered through `RegisterNatives` in `JNI_OnLoad` or resolved
via the JNI method table inside libunity; Phase 2/4 will disassemble `JNI_OnLoad` at `0x4d900c` to
list the exact native method table and then call the `UnityPlayer` natives through our Java class
stub). `UnityMain` string at libunity string offset `0xd62065` is worth checking in Phase 2 as a
possible internal thread entry name.

Java environment the fake JNI must provide (Phase 4): all `FrameworkWrapper` statics, the
`NativeMessageHandler`/`INativeMessageReceiver` proxy pair, `BillingManager` (unsupported),
`ExpansionFileManager` (present), `MoreGamesManager` (no-op), `UnityPlayer.currentActivity`
(returns our activity object exposing `getApplicationContext`, `getFilesDir`,
`getExternalFilesDir`, `getPackageCodePath`, `getCacheDir`, `getSharedPreferences`, etc.),
`FMODAudioDevice` (Unity 5.3 libunity registers `org/fmod/FMODAudioDevice` methods
`fmodProcess`, `fmodGetInfo`, `fmodReset`, `fmodSetBuffersize`, start/stop; check
`jadx-out/sources/org/fmod/FMODAudioDevice.java` in Phase 4), `SharedPreferences`, `Environment`,
`Build`, `Intent`, `MediaRouter`, `DisplayMetrics`, `InputDevice`, `KeyCharacterMap`, `MimeTypeMap`.
Audio path decision: make `dlopen("libOpenSLES.so")` fail so libunity takes the Java
`FMODAudioDevice` (AudioTrack) route; then implement the `org.fmod.FMODAudioDevice` Java class as a
native bridge to our `audio.c` (sceAudioOut, 48 kHz stereo, pull from FMOD's `fmodProcess` buffer).
That avoids reimplementing OpenSLES.

## 8. Asset inventory (UnityPy 1.25.4, aggregates only — `docs/asset_inventory.txt`)

- 4,112 asset groups (APK + OBB, `.splitN` chunks reassembled) + 638 `.resource` blobs totalling
  65,415,904 B (649 chunks). 3,474 SerializedFiles parsed, **0 errors**. No streamed
  `m_StreamData` paths (all texture data inside SerializedFiles).
- Object counts: `Texture2D` 2,477; `MonoBehaviour` 1,759; `GameObject` 1,235; `Transform` 1,233;
  `AudioClip` 651; `TextAsset` 528; `BoxCollider` 503; `MonoScript` 274; `AudioSource` 113;
  `MeshFilter` 84; `Material` 62; `CapsuleCollider` 48; `Font` 37; `Shader` 32; `MeshRenderer` 22;
  `PreloadData` 18; `RenderSettings`/`LightmapSettings` 17 each; `Camera`/`AudioListener`/`GUILayer`/
  `FlareLayer` 16 each; `Mesh` 13; `CanvasRenderer`/`RectTransform` 2; singletons (`PlayerSettings`,
  `InputManager`, `TagManager`, `AudioManager`, `ScriptMapper`, `MonoManager`, `GraphicsSettings`,
  `TimeManager`, `DelayedCallManager`, `PhysicsManager`, `BuildSettings`, `QualitySettings`,
  `ResourceManager`, `NetworkManager`, `MasterServerInterface`, `NavMeshProjectSettings`,
  `Physics2DSettings`, `UnityAdsManager`, `RuntimeInitializeOnLoadManager`,
  `CloudWebServicesManager`, `UnityAnalyticsManager`, `UnityConnectSettings`, `LightProbes`).
- **Textures (format → count, payload bytes):** `ARGB32` 1,297 / 1,210,674,980 B (uncompressed
  32-bit!), `ATC_RGB4` 776 / 160,360,480 B (PowerVR/Qualcomm ATC — **not** supported by Vita's
  SGX; must be decoded or swizzled on load), `RGBA32` 285 / 390,926,404 B, `RGBA4444` 44 /
  2,057,484 B, `RGB24` 42 / 87,826,065 B, `DXT1Crunched` 31 / 4,366,296 B (DXT1 crunched — needs
  LZ4/LZMA-ish Unity crunched decode), `Alpha8` 1 / 21,845 B, `RGB565` 1 / 42 B. Total payload
  1,856,233,596 B reported by `m_CompleteImageSize` (the OBB's 1.93 GB uncompressed size is mostly
  these textures; serialized files dominate the rest). **Memory consequence:** the game streams
  large raw ARGB32/RGBA32 textures from disk; with a 960×544 target and the Vita's ~256–330 MB
  usable RAM for the loader we cannot hold many of these at once — the biggest textures (see
  `docs/asset_inventory.txt` top-25 list) must be inspected in Gate 7; Unity's own texture
  streaming is not enabled (no `m_StreamData`), so all loaded-level textures live in RAM when
  loaded. Texture load path is a primary Gate 7 risk.
- **Audio:** 651 clips, 0.76 hours total; `PCM` 624 clips / 51,870,400 B (uncompressed, in
  `.resource`, `CompressedInMemory`), `Vorbis` 27 / 13,545,504 B; 645 mono 44.1 kHz, 6 at 22.05 kHz,
  25 stereo; load type `CompressedInMemory` 649, `DecompressOnLoad` 2. FMOD on Android decodes
  Vorbis/PCM from the `.resource` via asset file descriptor callbacks; on Vita our fake FD layer
  must serve `.resource` reads from the OBB (loader `io`/asset bridge) and `audio.c` consumes the
  decoded buffer via `fmodProcess`.
- **Shaders:** 32 assets, all `m_ShaderIsBaked=1`, 62 `GpuProgramID` entries and 63 subprogram
  declarations: `gles` 355 tags, `gles3` 102 tags (the `gles3` ones are on Unity built-ins only).
  Only two are game shaders: `Unlit-Normal` (`Shader "Unlit/Texture"`, 1 vp + 1 fp, in
  `sharedassets0.assets`) and `Unlit-Alpha` (`Unlit/Transparent Cutout`-style, in
  `sharedassets3.assets`); everything else is Unity 5.3 built-in (`Internal-PrePassCollectShadows`,
  `Internal-DeferredShading`, `Camera-DepthNormalTexture`, `Normal-Diffuse`, `Sprites-Default`,
  `Font`, `UI-Default`, `CubeBlend/Blur/Copy`, `Internal-*`). Each asset stores an LZ4-compressed
  `m_SubProgramBlob` (decompressedSize up to 230 KB for `Internal-PrePassLighting`; 97,604 B
  compressed total). The `gles` subprograms are GLSL ES 1.00 text/bytecode compiled by Unity's
  shader compiler; vitaGL's `SOFTFP_ABI=1 HAVE_SHADER_CACHE=1` path compiles GLSL→GXM via
  `libshacccg.suprx`. Gate 6 must run with shader cache enabled and log every `glCompileShader`/
  `glLinkProgram` result (vitaGL `NO_DEBUG=1` off for the debug run).

## 9. Architecture decisions for Phase 1+ (recorded now, not implemented)

- **Load order:** libmono.so at a fixed base, then libunity.so at a second non-overlapping base
  (ETD2 pattern, `LOAD_ADDR_*` constants; exact bases picked in Phase 1 once sizes are known and
  kubridge/ForVM pool is placed). Use softfp VitaSDK only, `-mfloat-abi=softfp`, vendored so_util.
- **libmain.so not loaded** — 9 missing exports implemented in loader (section 3).
- **Title / metadata:** title ID `NFHS00002`, app name `Neighbours from Hell 2`,
  `CONTENT_ID=HB0001-NFHS00002_00-0000000000000000`, `ATTRIBUTE2=12` (ETD2 template; confirm in
  Phase 1).
- **Data layout on Vita:** `ux0:data/nfh2/` with `libmono.so`, `libunity.so`, `base.apk`,
  `main.14.com.nordigames.nfh2.obb`, `save/`, `cache/`, `config.txt`, `log.txt`. Shader cache:
  `ux0:data/shader_cache/NFHS00002/`.
- **JIT pool:** 32 MB default (configurable via `config.txt`), allocated RWX via kubridge (ForVM
  path under `-DNFH2_VITA3K=ON`). P1 patches the one `svc #0` in libmono (see `docs/PATCHES.md`);
  `mmap` shim returns pool slices for `PROT_EXEC` requests.
- **Mono env for G1:** `MONO_DEBUG=explicit-null-checks`; `GC_DONT_GC=1` as bring-up switch;
  heartbeat prints `mono_gc_get_heap_size()`/`mono_gc_get_used_size()` (if exported; otherwise
  `GC_get_heap_size`/`GC_get_total_bytes` via dlsym inside libmono) every N seconds; liveness
  counter hook to see whether `stop_gc_world` is reached.
- **Graphics:** vendored ETD2 vitaGL with its patches (`SOFTFP_ABI=1`, `HAVE_SHADER_CACHE=1`,
  `NO_SPLASHSCREEN=1`, `NO_DEBUG=1` for release), vitaGL's own EGL (do **not** compile ETD2
  `reimpl/egl.c`); 960×544 window; call `vglInitExtended` before Unity's EGL init; 2 missing EGL
  entries (`eglGetCurrentSurface`, `eglSwapInterval`) checked in Gate 2.
- **Audio:** `dlopen("libOpenSLES.so")` fails → Java `FMODAudioDevice` path → `audio.c` on
  sceAudioOut 48 kHz stereo.
- **Billing/ads/network:** billing unsupported (failure callbacks only), ads never ready, no
  reward/unlock writes, network calls fail, DRM/licence checks untouched.
- **Storage:** `SharedPreferences` fake persists under `ux0:data/nfh2/save/`; `PlayerPrefs`
  therefore saved; OBB served through the fake asset/FD layer (stored repack on Vita per PLAN
  section 5).

## 10. Risks and honest feasibility note

Ranked by likelihood of killing the port (matches PLAN section 10 order, now with evidence):

1. **Gate 3 — Mono JIT + GC on Vita without POSIX signals.** JIT itself is plausible (RWX pool +
   P1 cacheflush patch). GC stop-the-world is not: Boehm's suspend/restart uses
   `pthread_kill(SIG_SUSPEND)` + `sigsuspend`, and the Vita user-mode SDK has no signal delivery;
   `GC_DONT_GC=1` avoids collections but **Unity liveness (`mono_unity_liveness_*`) still calls
   stop/start world**. Options: G1 try `GC_DONT_GC=1` and observe whether the first scene hits
   liveness; G2 kernel plugin emulating the suspend/restart handshake across our pthread shim
   (hard: needs to interrupt a running Vita thread's JIT code at a safe point; could use a
   ticket/semaphore check at method prologues only via G3); G3 rebuild Unity's Mono fork (5.3
   branch) for ARM softfp Vita with a Vita-native thread-suspend primitive and no-signal null
   checks, which is a major undertaking but the known path (`VitaMonoLoader` shows AOT-only is
   done; JIT + GC needs the fork). Null-deref via `MONO_DEBUG=explicit-null-checks` removes one
   signal dependency; page-fault-based null checks would need a SIGSEGV handler that the Vita
   cannot provide cleanly for JIT code.
2. **Gate 7 — memory.** 1.86 GB of texture payload, 1.21 GB of it uncompressed ARGB32 and 160 MB
   ATC_RGB4 (unsupported on SGX); no texture streaming metadata; the game will try to allocate
   whole levels' textures. Even if loading succeeds, peak resident set may exceed the Vita's
   usable memory. Mitigations (Phase 7): per-texture downscale/transcode hook in `mmap`/texture
   upload is not possible without a Mono fork; at minimum the loader can fail allocations
   gracefully and report heap stats. Honest verdict: playable memory budget is **unproven** until
   Gate 7 numbers exist.
3. **Gate 6 — Unity GLSL through vitaGL.** 254 GL names, 136 present in ETD2's libvitaGL; missing
   118 are mostly unused extensions, but the game's built-in shaders plus 2 simple unlit shaders
   must compile via vitaGL's GLSL→GXM path (`libshacccg.suprx`), with `glBindAttribLocation`,
   `glCompileShader` diagnostics and the shader cache. GLES2-only is likely enough. Risk is
   moderate (vitaGL has run Unity 5-era GLES2 titles on Vita via so-loader? — not verified; no
   precedent found in Phase 0).
4. **Gate 2 — coverage.** 52 + 38 missing libc/libm/NDK/EGL symbols over ETD2's table; many are
   stubs, 12 `ASensor*` are FalsoNDK, 22 FalsoNDK input/window, 3 SHA1, the rest trivial wrappers.
   Low risk.
5. **Gate 4/5 — asset/FD layer.** `AAssetManager` + `openFd`/`openNonAssetFd` over the stored
   OBB (4,185 entries; split files must be presented reassembled, as APK's
   `sharedassets0.assets.split0..10` and OBB's `sharedassetsN.assets.splitM` groups imply Android
   ExpansionFile splitting; Granny Smith's `AAssetManager USE_SCELIBC_IO` patch is the base).
   Moderate.
6. **Speed.** 1.75 GB OBB stored on Vita memory card; texture decode (ARGB32 raw upload) and FMOD
   decode are CPU-bound; expect slow loads. Not gated until after Gate 7.

Nothing in Phase 0 proves the port will reach the final gate; Phase 0 does show every
platform-specific dependency with a concrete plan, and the two candidate showstoppers (GC
stop-the-world, memory) are named with fallbacks rather than hidden.

## 11. Open questions for Gate 0 / decisions requested

1. **GC stop-the-world strategy:** proceed G1 (`GC_DONT_GC=1`) + instrument to see if liveness is
   hit, then decide G2 (kernel plugin) vs G3 (rebuild Unity Mono fork)? PLAN section 10 says
   decide at Gate 3; confirm we should not pre-emptively start G3 in Phase 1–2.
2. **Android split files:** confirm the loader should present every `.splitN` group as one
   contiguous asset to libunity (Android ExpansionFile semantics), and whether the stored OBB
   repack will pre-concatenate splits or present them through a virtual FD merge (affects Phase 5
   design; not needed before Gate 2).
3. **Memory cap:** what is the target ceiling (e.g. 256 MB heap + 32 MB JIT) so Gate 1 can size
   `_newlib_heap_size_user`/`sceLibcHeapSize` and the Boehm heap limit
   (`GC_INITIAL_HEAP_SIZE`/`GC_MAXIMUM_HEAP_SIZE`)?
4. **title ID / metadata:** confirm `NFHS00002` and `CONTENT_ID=HB0001-NFHS00002_00-0000000000000000`
   (or supply the real ID if a game ID exists).
5. **Texture format policy:** confirm that ATC_RGB4/DXT1 and oversized ARGB32 textures are only
   measured in Gate 7, with no pre-emptive transcoding hook planned in Phase 1–2.
6. **`libmain.so` decision:** confirm not loading it and providing the 9 missing exports in the
   loader (section 3).

### Gate 0 decisions (recorded 2026-12-18)

1. **G1 only** (`GC_DONT_GC=1`). Log every stop-the-world, liveness and `pthread_kill` call
   with a thread id so the logs show whether/when Unity triggers them. G2 vs G3 is decided
   at Gate 3.
2. **No split-merge layer now.** Unity 5 reads the APK/OBB as zips and reassembles `.splitN`
   itself. Log every path libunity opens; add merging only if the logs prove it is needed.
3. **Gate 1 starting memory values (measure, not limits):** JIT pool 32 MB, GC heap
   `GC_INITIAL_HEAP_SIZE` 32 MB / `GC_MAXIMUM_HEAP_SIZE` 128 MB, `ATTRIBUTE2=12`, newlib heap
   256 MB (`_newlib_heap_size_user`), main thread stack 8 MB (planned range 4–8 MB). Log free
   memory at every stage.
4. **Title ID `NFHS00002`**, `CONTENT_ID=HB0001-NFHS00002_00-0000000000000000` confirmed.
5. **Textures:** measure only at Gate 7; in Phase 2 log which compressed formats vitaGL reports.
6. **`libmain.so`:** not loaded; its 9 exports are implemented in the loader.

Reviewer correction applied before Phase 1: P1 in `docs/PATCHES.md` now hooks the
`mono_arch_flush_icache` function entry (`libmono+0x10dcb0`) to
`nfh2_flush_icache()` → `kuKernelFlushCaches(code, size)` (commit `c2842dc`).

## 12. Phase 0 done criteria check (PLAN section 5, Gate 0)

- `docs/ANALYSIS.md` complete: sections 1–11 cover every PLAN section 4 fact with verified
  numbers and file references; open questions listed above; honest feasibility note in section 10.
- `PROGRESS.md` written in the section 8 format with open questions and feasibility note.
- `docs/PATCHES.md` lists every planned binary/engine change (P1 svc, env vars, GC/liveness plan)
  with offset/bytes/reason/evidence/rejected alternative; G2/G3 items marked planned.
- No loader code written; no game files in `git ls-files`.

## 13. References

- Unity Mono `unity-5.3` source (`mono/mini/mini-arm.c`, `mono/mini/mini.c`, `mono/mini/ir-emit.h`,
  `mono/metadata/{gc.c,boehm-gc.c}`, `mono/utils/mono-mmap.c`, `unity/unity_liveness.c`,
  `libgc/{misc.c,alloc.c,pthread_stop_world.c,os_dep.c,dyn_load.c,pthread_support.c,include/private/gcconfig.h}`).
- `GrapheneCt/VitaMonoLoader` (commit `3f3decbf8e5a0050ee6656f0feace3f55bf93671`).
- Reference port: `EarnToDie2Vita` (read-only; `loader/imports.c`,
  `loader/config.h`, `loader/so_loader.c`, `loader/main.c`, `docs/PATCHES.md`, `docs/ANALYSIS.md`).
- `Granny Smith Vita\granny-smith-vita` (read-only; `patches/falso_ndk.patch`,
  `lib/falso_ndk`, `docs/PORTING_NOTES.md`).
- `EarnToDie2Vita/lib/vitagl/libvitaGL.a` symbol table (136 of 254 GL/EGL names present).
- Decompiled outputs (outside repo): `~/nfh2/decomp/jadx-out`,
  `~/nfh2/decomp/ilspy/<assembly>/`.

