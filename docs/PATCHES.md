# Patch register — NFH2 Vita port

Every in-memory patch, vendored-library change and engine-behaviour override goes here with
offset/bytes, reason, evidence and the rejected alternative. Phases 0-2: entries below are applied in code (loader) or recorded for the
upcoming phases. Status is in each heading. Verification is the hardware log
line named in the row; nothing is claimed tested on hardware yet.

## P1 — libmono.so: hook `mono_arch_flush_icache` entry to flush the real caches (APPLIED in loader code, Phase 2; untested on hardware)

| Field | Value |
|---|---|
| File | `libmono.so` (game binary, loaded from `ux0:data/nfh2/libmono.so`) |
| Address | Function entry `.text` VA `0x10dcb0` (`mono_arch_flush_icache`). The `svc #0` inside it sits at `0x10dcf4` and must **not** be the hook point. |
| Original bytes | entry `0x10dcb0`: prologue `push {r4, r7, fp}` (lr is **not** saved); body sets `r7 = 0xf0002`, `r2 = 0`, `svc #0` at `0x10dcf4`; epilogue `sub sp, fp, #8` / `pop {r4, r7, fp}` / `bx lr` (restores sp/fp from fp, returns on the original lr) |
| Patch form | **Hook the function entry by address** with `so_util`'s hook mechanism (pointer written at `libmono` base + `0x10dcb0`); the loader-owned replacement is `void nfh2_flush_icache(void *code, unsigned int size) { kuKernelFlushCaches(code, size); }`. The replacement receives `r0 = code`, `r1 = size` directly under the ARM EABI, matching the original two arguments; it must return normally (it does not touch the original prologue/epilogue). |
| Why a thunk at `0x10dcb0` works | `mono_arch_flush_icache(guint8 *code, guint size)` (`unity-5.3 mono/mini/mini-arm.c:703`, `PLATFORM_ANDROID` branch) has exactly two arguments in `r0`/`r1` and returns void; the epilogue runs only to undo the prologue (`r4`/`r7`/`fp` saved on the stack, `sp`/`fp` restored from `fp`) and return — a normal ABI call into the replacement subsumes all of it. |
| Reason | `svc #0` with `r7 = 0xf0002` is the Linux/Android `cacheflush` syscall. On the Vita `svc #0` is not a valid user syscall and traps. Mono writes freshly JIT-compiled ARM code into the RWX JIT pool and then calls this function to make it coherent for the instruction fetch; skipping the flush risks stale instruction fetches. |
| Evidence | (1) objdump of libmono: exactly one `svc` in `.text` at `0x10dcf4`; the function at `0x10dcb0` is the `mini-arm.c` inline asm (r7=0xf0002, r2=0, r0=code, r1=code+size) wrapped in `push {r4,r7,fp}` / `sub sp,fp,#8; pop {r4,r7,fp}; bx lr`. (2) `unity-5.3` `mono/mini/mini-arm.c:703` shows that exact asm under `#elif defined(PLATFORM_ANDROID)`; libmono has no `__clear_cache` import and no other cacheflush call. (3) `docs/analysis_raw.txt` svc scan = 1 hit total across libmain/libmono/libunity. |
| Rejected alternative | Patching the `svc #0` at `0x10dcf4` to `bx lr`: wrong — the function does not save `lr` (`push {r4, r7, fp}`), so returning there skips the epilogue and corrupts `sp`/`r4`/`r7`/`fp`. |
| Rejected alternative | Patching the `svc #0` at `0x10dcf4` to `bl <thunk>`: also wrong — `bl` overwrites the unsaved `lr`; the function's own `bx lr` would loop back into the loader or crash. |
| Rejected alternative | `sceKernelIcacheInvalidateRange` + `sceKernelDcacheWritebackRange`: not usable — the instruction-cache invalidate helper is not callable from user mode; only the kubridge kernel helper `kuKernelFlushCaches(start, size)` is (see ETD2 `lib/kubridge`). |
| Rejected alternative | Leaving it and providing a fake `svc` handler: the Vita kernel owns `svc #0`; user code cannot hook arbitrary SVCs, and the value in `r7` is not a Vita syscall number. |

## P2 — engine-behaviour override: `MONO_DEBUG=explicit-null-checks` (APPLIED via loader getenv table, Phase 2; untested on hardware)

| Field | Value |
|---|---|
| Where | Loader sets environment before `libmono.so` init (`mono_jit_init`/`mono_config_parse`) |
| Value | `MONO_DEBUG=explicit-null-checks` |
| Reason | Mono's JIT normally relies on a SIGSEGV from a null page access for null checks; the Vita user-mode SDK gives the loader no POSIX signal handoff to resume after a fault. With `explicit-null-checks`, `mono/mini/ir-emit.h:740` emits explicit check-and-branch code so JIT code never faults on null. |
| Evidence | libmono string block at `0x2ca2d8` lists `explicit-null-checks` as an accepted option; `mono/mini/mini.c:5147-5171` parses it into `debug_options.explicit_null_checks`; `mini.c:3394` copies to `cfg->explicit_null_checks`; `ir-emit.h:740` consumes it. No binary patch needed. |
| Rejected alternative | Patching the default in `.data`: no static initialiser string match for a simple patch; the env var is the supported interface and needs no binary edit. |
| Rejected alternative | SIGSEGV handler via kubridge exception handler and resuming: possible for diagnostics only; resuming ARM code after a fault from a user handler is not a supported path in vitasdk. |

Note (from review): kubridge abort handlers **can** modify the saved thread context and resume execution —
so a fault-driven null-check fallback (translate the abort into Mono's registered SIGSEGV handler) is
technically possible. It is recorded only as a fallback; it is **not planned** in G1, where
`MONO_DEBUG=explicit-null-checks` makes the JIT emit explicit checks and the handler stays record-only.

## P3 — engine-behaviour override: `GC_DONT_GC=1` (REMOVED: superseded by P9, collections run)

| Field | Value |
|---|---|
| Where | Loader environment before Mono GC init |
| Value | `GC_DONT_GC=1` (plus `GC_INITIAL_HEAP_SIZE` / `GC_MAXIMUM_HEAP_SIZE` to be tuned at Gate 1) |
| Reason | Boehm's collectors suspend threads via `pthread_kill(SIG_SUSPEND)` + `sigsuspend`, which the Vita cannot deliver. `GC_DONT_GC=1` makes every collection path a no-op, letting Mono and Unity run far enough to validate JIT, assemblies and the first frame. |
| Evidence | `libgc/misc.c:631` sets `GC_dont_gc`; `GC_try_to_collect_inner` (`alloc.c:391`), `GC_mark_some` (`alloc.c:495`), `GC_collect_or_expand` (`alloc.c:1105`) all return early when set; libmono strings contain `GC_DONT_GC` twice. |
| Known limitation | `mono_unity_liveness_calculation_begin/end` (`unity/unity_liveness.c`, libmono exports at 0x12b588/0x12b5d0) still call `mono_unity_liveness_stop_gc_world`/`start_gc_world` → `pthread_kill`-based stop-the-world. Not solved by P3; tracked as G1/G2/G3 in ANALYSIS section 10. |
| Rejected alternative | Implementing `pthread_kill(SIG_SUSPEND)` as a pure user-space fake in the loader: cannot interrupt a running thread inside JIT code; only a scheduler-level stop (kernel plugin) or cooperation (rebuilt Mono) works. |

## P5 - vendor change: `lib/so_util/so_util.c` (APPLIED Phase 2)

| Field | Value |
|---|---|
| File | `lib/so_util/so_util.c` (vendored, MIT, originally from Andy Nguyen's so_util) |
| Change | `NFH2_VITA3K` replaces `ETD2_VITA3K` in `so_util.h`; the `SO_UTIL_LOG_VERBOSE` no-op macro is now `((void) 0)` with variadic args; the P1 cacheflush hook lives in `loader/so_loader.c` (`hook_arm` at `libmono+0x10dcb0`). |
| Reason | NFH2 build naming; a bare empty macro produced 23 `-Wunused-value` warnings in the release build. |
| Evidence | Release + debug builds clean for our sources; `tools/check_imports.py` 0 unresolved. |
| Rejected alternative | Suppressing warnings with compiler flags instead of fixing the macro. |

## P4 — planned vendored/reimpl changes (not yet in repo; each will get its own row when landed)

- **vitaGL (vendored from ETD2 `lib/vitagl`)**: build `SOFTFP_ABI=1 HAVE_SHADER_CACHE=1
  NO_SPLASHSCREEN=1`, `NO_DEBUG=1` release; add the two missing direct EGL entries
  `eglGetCurrentSurface`, `eglSwapInterval` if not exported by the vendored build; plus any
  `glBindAttribLocation`/link-check fixes already in ETD2's copy. Will be recorded with diffs at
  Gate 2/6.
- **FalsoNDK (vendored from Granny Smith with `patches/falso_ndk.patch`)**: level-triggered pipe
  status and initialised `mEpollFd`; add the 22 input/window + 12 sensor exports missing from
  ETD2's table (ANALYSIS section 3).
- **libm/libc shims**: `SHA1Init/Update/Final`, `__isfinitef`, `div`, `fabsf`, `isnan`, `modff`,
  `strcasestr`, `strsep`, `swscanf`, `wcscat`, `wcsncat`, `wprintf`, `writev`, `clearerr`,
  `flock`, `gettid`, `inet_addr`, `readlink`, `ptrace`, `pthread_attr_setschedpolicy`
  (libunity); `__data_start`/`data_start` (weak data symbols pointing at libmono's RW segment),
  `__get_h_errno`, `__pthread_cleanup_push/pop`, `_exit`, `environ`, `epoll_*`, `execve`,
  `getdtablesize`, `getgrgid/grgid/getpriority/getpwnam/getresuid/getrusage`, `isatty`, `madvise`,
  `mremap`, `pclose/popen`, `pthread_attr_getdetachstate`, `pthread_attr_getstack`,
  `pthread_getattr_np` (real stack bounds for `GC_stackbottom`), `sendfile`, `setitimer`,
  `setpriority`, `setresuid`, `sigprocmask`, `sigsuspend`, `tkill`, `uname`, `unsetenv` (libmono).
- **libmain.so**: not loaded; its 9 exports implemented in the loader (5 `_Z*ANativeActivity_*` +
  3 `_MotionEvent_*` + `__gnu_uldivmod_helper`).
- **`libOpenSLES.so`**: no shim — `dlopen` fails on purpose so Unity takes the Java
  `FMODAudioDevice` path.
- **G2/G3 (conditional, after Gate 3 decision)**: kernel plugin emulating suspend/restart or
  rebuilt Unity Mono 5.3 fork for Vita (no signals, cooperative stop-the-world, proper icache
  flush). Any binary/libs change gets rows here at that time.

## P6 - loader-owned Android NDK / bionic boundary (Phase 2)

| Field | Value |
|---|---|
| Where | `loader/reimpl/android_ndk.c`, `loader/reimpl/missing.c`, `loader/reimpl/sys.c` |
| What | Minimal ALooper/AInputQueue/ANativeWindow/ASensor/SHA1 implementations and the 38 libmono + 52 libunity import gaps (all in the combined dynlib table with `loader/reimpl/missing.h`). `getenv` table provides `MONO_DEBUG=explicit-null-checks`, `GC_DONT_GC=1`, heap limits, `HOME`, `TMPDIR`; config overrides in `ux0:data/nfh2/config.txt`. `pthread_kill` logs and returns 0 (G1). Fake `/proc` files under `ux0:data/nfh2/proc/`. |
| Evidence | `tools/check_imports.py` reports libmono 259/259, libunity 520/520, libmain-provided 0 missing; release/debug build link with zero warnings in our sources. |
| Rejected alternative | Compiling ETD2's `reimpl/egl.c` or Granny Smith's FalsoNDK pipe code unchanged (wrong ABI surface and duplicate EGL). |

## P7 - engine-behaviour override: Mono JIT code pool instead of mmap(PROT_EXEC) (APPLIED in loader code, Phase 3; untested on hardware)

| Field | Value |
|---|---|
| Where | `loader/reimpl/mem.c` (`mmap`/`munmap`), `loader/reimpl/jit.c`, `loader/main.c` |
| What | `mmap(..., PROT_EXEC, ...)` with `addr == NULL` returns a bump-allocated chunk from a 32 MB pool (`NFH2_JIT_POOL_SIZE`) created at startup by `jit_pool_init()`. The pool is zeroed, 16-byte aligned, never recycled. `munmap` of a pool pointer is a no-op; non-exec mappings use the heap. |
| Hardware path | `kuKernelAllocMemBlock("nfh2_jit", USER_RW, size, &opt)` at 0x9e000000 (NULL options fail on hardware with 0x80022005) + `kuKernelMemProtect(ptr, size, READ|WRITE|EXEC)`; failure aborts startup with a clear error dialog. |
| Vita3K path | `-DNFH2_VITA3K=ON` uses `malloc(size)` (Vita3K does not emulate the kubridge calls). |
| Reason | Newlib `mmap` is `malloc` and the Vita has no user-mode per-page permission model, so a heap allocation is non-executable; Mono's JIT needs executable memory. |
| Evidence | `libmono.so` imports `mmap`/`mprotect`/`munmap` and emits code through them; `so_util.c` uses the same `kuKernelAllocMemBlock(opt.field_C)` + `kuKernelMemProtect` pattern for its patch arena. `loader/reimpl/jit.c` logs `[P3] jit pool ready: base=... size=32 MB (RWX)`. |
| Rejected alternative | Reusing the so_util `rwx_block` patch arena: sized for branch trampolines (`PATCH_SZ`), not a 32 MB JIT pool, and private to the module loader. |
| Rejected alternative | Making the whole newlib heap executable: no user-mode API on Vita to do that for the SDK heap. |

## P8 - engine-behaviour override: Mono milestone hooks and bionic stack queries (APPLIED in loader code, Phase 3; untested on hardware)

| Field | Value |
|---|---|
| Where | `loader/java.c` (`install_mono_hooks`), `loader/reimpl/pthr.c` (`pthread_create_soloader`, `pthread_getattr_np_bionic`, `pthread_attr_getstack_bionic`, `pthread_attr_getdetachstate_bionic`, `pthread_kill_soloader`), `loader/reimpl/missing.c` (dynlib table entries) |
| What (hooks) | ARM entry hooks via `hook_arm()` on libmono exports: `mono_jit_init_version`, `mono_domain_assembly_open`, `mono_runtime_invoke`, `mono_gc_collect`. Each logs `[P3] ...` with `sceKernelGetThreadId()` and forwards via `SO_CONTINUE`. `mono_domain_assembly_open` also logs the assembly/image name. |
| What (stacks) | `pthread_getattr_np` returns a bionic `pthread_attr_t` (`uint32 flags; void* stack_base; size_t stack_size; size_t guard_size; int sched_policy; int sched_priority`). For pthreads created by `pthread_create_soloader`, stacks come from `malloc` + `pthread_attr_setstack`, tracked in a lock-free table; the main thread answers from `sceKernelGetThreadInfo`. `pthread_attr_getstack` reads the bionic struct; `pthread_attr_getdetachstate` converts newlib state values to bionic. |
| What (signals) | `pthread_kill` logs every call with target thread, signal number and `sceKernelGetThreadId()`; signals 32-35 (bionic GC suspend/restart range; libmono's abort signal is 33) are logged loudly as `GC pthread_kill`. Returns 0, no delivery (G1). |
| Reason | Mono's Boehm GC reads stack bounds to scan roots and uses SIG_SUSPEND (33) for stop-the-world; with `GC_DONT_GC=1` (G1) collections are disabled, so no suspend should be requested, but every attempt must be visible in `log.txt` for the Gate 3 GC report. Milestone hooks make runtime progress observable without patching Mono. |
| Evidence | `mono_thread_get_abort_signal` disassembly (`libmono+0x238d7c`) loads `#33`; `mono_register_bundled_assemblies` calls `pthread_getattr_np` then `pthread_attr_getstack`/`pthread_attr_getdetachstate`. `pthread_create` stacks under newlib are otherwise opaque to the GC table. |
| Rejected alternative | Leaving `pthread_getattr_np` returning `ENOSYS`: Boehm falls back to `GetCurrentThreadStackBase` heuristics that do not work for newlib pthreads. |
| Rejected alternative | Patching libmono to disable the hooks: hook_arm leaves original bytes in the loader and restores them around each call; no game binary bytes are modified beyond the same in-memory trampoline used by P1. |

All entries below were developed in Vita3K. The whole set has since run on one real Vita; the
measurements quoted here are from the emulator.

## P9 - cooperative stop-the-world for Mono's Boehm GC

| Field | Value |
|---|---|
| Where | `loader/reimpl/pthr.c`; blocking calls elsewhere use `GC_BLOCK_BEGIN/END` |
| What | Boehm's `tkill(30)` / `tkill(24)` are emulated. A thread inside a blocking shim counts as parked, with its registers on its stack; a running thread stops at its next shim call. |
| Reason | The Vita has no signals. Without collections memory only grows. |
| Evidence | The heartbeat's `used=` value rises and falls over thousands of frames; no crash in sessions of up to about 9,300 frames. |
| Known limitation | A thread that computes for long without calling the loader delays a collection until it does. |

## P10 - libunity.so: smaller zip read buffers

| Field | Value |
|---|---|
| Address | `libunity+0x406dd8` and `libunity+0x4075e4` |
| Original / new | `0xe3a02701` (`mov r2, #0x40000`) / `0xe3a02902` (`mov r2, #0x8000`); in memory only, refused with a log line if the original word differs |
| Reason | Every open compressed file holds two buffers of this size, and a level opens about 400 files: about 200 MB, which made level loading run out of memory. |
| Evidence | Before: `memalign(262163) failed` with a 196 MB arena. After: levels load, arena peak 117 MB, 75 MB in use. |

## P11 - vendor change: `lib/so_util`

The emulator build puts the libraries in one 32 MB normal block (VM blocks stop at 16 MB there, and
the JIT pool needs that one). `.ARM.exidx` is recorded for stack traces. The hardware path still uses kubridge blocks.

## P12 - own JNI environment instead of FalsoJNI

`loader/jni/`. Billing reports "unavailable" and never grants or restores anything; ads are never
ready; web requests end in the same "offline" error a phone without a network gives.

## P13 - vitaGL adaptation (`loader/utils/glutil.c`)

* Uniform locations are small integers per program: vitaGL returns raw pointers, Unity uses the value as an index.
* `glGetString(GL_EXTENSIONS)` returns a short list of what really works; program binaries are off.
* One cleared frame is shown straight after `vglInitExtended`. Vita3K stays black without it.
* Emulator build only: `HAVE_VITA3K_SUPPORT=1` (ETC1 decoded in software).

## P14 - memory and clocks

Newlib heap 192 MB, main thread stack 8 MB, JIT pool 16 MB, `VGL_RAM_THRESHOLD` 40 MB, thread
stacks 512 KB. CPU 444 MHz, bus 222, GPU 222, crossbar 166.

## P15 - system fonts

The game's fonts have almost no Cyrillic and no Chinese; Android fills those in from the system.
`/system/fonts`, `/etc/system_fonts.xml` and `/etc/fallback_fonts.xml` map to `app0:fonts/`, which holds
DejaVu Sans and Droid Sans Fallback (free licences, `extras/fonts/LICENSES.txt`).

## P16 - controls

The Android version scrolls only by finger, so the D-pad and right stick play a swipe
(`swipe_poll`). The stick pointer is drawn with scissored clears just before the swap.
