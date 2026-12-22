# Status: runs on a real Vita (reported by the owner); test build

## Seen working in Vita3K

* Title, menus, level map; episodes 1 and 2 load and play.
* Sound (confirmed by the user by ear).
* Touch, dragging to scroll, stick pointer with Cross, D-pad scrolling, back button.
* Progress is still there after a restart.
* Menu text in English, French, Russian and Chinese.
* Garbage collection; longest session about 9,300 frames.

## On a real Vita (22 December 2026)

* First run stopped at the JIT pool: `kuKernelAllocMemBlock` returned 0x80022005 because the options
  pointer was NULL. The LiveArea was ignored because of wrong template attributes. Both fixed.
* Second run, with the fixes: works, as reported by the owner. No log was read from that run.

## Not checked

* On the Vita: frame rate, free memory, sleep and resume, sessions over a few minutes.
* Episodes 3 and later. Some use single images of up to 37 MB, so memory there is the main risk.

## Known oddities

* The neighbour's thought bubble is sometimes empty and the log then says `DrawGUITexture: texture is null`.
  The game asks for an icon that is not set for that action; whether Android does the same is unknown.
* `log.txt` lines `drawstats ... GL error 0x500` and `dlsym: Unknown symbol "getauxval"` have shown no visible effect.

## Hardware test list

Needs `kubridge.skprx`, `libshacccg.suprx` and the four game files (`tools/extract_instructions.md`).
Start with `nfh2_debug.vpk`. Never install `nfh2_vita3k.vpk` on a Vita.

1. **Start.** `ux0:data/nfh2/log.txt` should show, in order: `kubridge module detected`,
   `jit: patched cacheflush`, `jit pool ready`, `audio: 24000 Hz`, then `heartbeat` lines.
   The first start is slower because shaders are compiled.
2. **Title screen** appears, colours are right, music plays without crackling.
3. **Memory.** Note the `mem[after vitaGL init]` and `mem[frame]` lines (`free_user`, `free_cdram`).
4. **Episode 1** loads. Walk by touch, scroll by finger and D-pad, move the stick pointer and press Cross.
5. **Back**: Circle or Start opens the pause menu.
6. **Save**: finish episode 1, close the game, start again; it must still be completed.
7. **Sleep** with the power button for a minute, then resume.
8. **Later episodes**, above all those with large animations; watch for `failed, caller` in the log.
9. Play 30 minutes and note slowdowns, then install `nfh2.vpk` and compare the speed.

If it stops: send `log.txt` and the newest `ux0:data/psp2core-*.psp2dmp`.

---

# History: Phase 3 report (out of date, kept for reference)

## Status: Phase 3 — Mono comes up (JIT pool, FalsoJNI boot, libunity JNI_OnLoad, Mono milestone hooks, heartbeat); awaiting Gate 3 hardware run

### Done (verified how)
- **JIT code pool** (`loader/reimpl/jit.c/.h`, `mem.c`): 32 MB
  (`NFH2_JIT_POOL_SIZE`) pool created at startup after the libraries load.
  Hardware path: `kuKernelAllocMemBlock` + `kuKernelMemProtect(READ|WRITE|EXEC)`,
  base taken from the kernel block (`field_C` is not pinned). Vita3K path:
  plain `malloc`. `mmap(addr=NULL, PROT_EXEC)` returns zeroed, 16-byte aligned
  chunks; `mmap` with fixed `addr` logs and fails; `munmap` ignores pool pointers.
  Log: `[P3] jit pool ready: base=0x... size=32 MB (RWX)`. Exhaustion logs
  `[P3] jit pool exhausted: request N used N/N` and returns `MAP_FAILED`.
- **pthread stack bounds for Boehm** (`loader/reimpl/pthr.c`, `missing.c`):
  `pthread_getattr_np` / `pthread_attr_getstack` / `pthread_attr_getdetachstate`
  now use bionic `pthread_attr_t` layout. Threads created through
  `pthread_create_soloader` get a `malloc`'d stack with `pthread_attr_setstack`
  and are recorded in a lock-free table (128 entries); main thread answers from
  `sceKernelGetThreadInfo`. `pthread_attr_getdetachstate` maps newlib detach
  values to bionic. Logs `[P3] pthread_create stack=... size=...` per thread and
  `[P3] pthread_getattr_np(thread=...) stack=... size=...` per query.
- **Signals** (`loader/reimpl/pthr.c`): `pthread_kill` returns 0 without
  delivery (G1), logs every call with target thread, signal number and current
  `sceKernelGetThreadId()`. Signals 32–35 are additionally logged as
  `GC pthread_kill`; libmono's abort/suspend signal was confirmed as **33** in
  `mono_thread_get_abort_signal` (`libmono+0x238d7c: mov r3, #33`).
- **FalsoJNI boot** (`loader/java.c/.h`, FalsoJNI sources added to CMake):
  `jni_init()` then `JNI_OnLoad` of libunity is called via `so_symbol`
  (`[P3] calling libunity JNI_OnLoad(...)`, `[P3] JNI_OnLoad returned 0x...`).
  The FalsoJNI method/field tables are empty placeholders in Phase 3; every
  lookup is logged by FalsoJNI and returns a safe default.
- **Mono milestone hooks** (`loader/java.c`, `docs/PATCHES.md` P8): ARM entry
  hooks on `mono_jit_init_version`, `mono_domain_assembly_open`,
  `mono_runtime_invoke`, `mono_gc_collect`; all log with `sceKernelGetThreadId()`
  and forward through `SO_CONTINUE`. Logs: `[P3] hook <name> at 0x...`,
  `[P3] mono_jit_init_version(...)`, `[P3] mono_domain_assembly_open(...)`,
  `[P3] assembly loaded: <name> (image=...)`, `[P3] mono_runtime_invoke #N ...`,
  `[P3] mono_gc_collect gen=N count=N tid=N`.
- **Unity native startup** (`loader/main.c`): after `JNI_OnLoad`, the loader
  resolves and calls `initJni(NULL)`, `nativeFile(BASE_APK_PATH)`,
  `nativeInitWWW(FindClass(...))`, `nativeInitWebRequest(FindClass(...))`,
  `nativeRecreateGfxState(0, NULL)`, `nativeResume()`, then loops
  `nativeRender()` (first return logged `[P3] first nativeRender -> N`; loop
  breaks if it returns false).
- **Heartbeat** (every 60th `nativeRender`): `[P3] heartbeat frames=...
  mono heap=...KB used=...KB jit=.../...KB free=...KB cdram=...KB`, using
  `mono_gc_get_heap_size`/`mono_gc_get_used_size`, the JIT pool counters and
  `sceKernelGetFreeMemorySize`.
- **Builds** (WSL Ubuntu-24.04, `~/vitasdk-softfp` GCC 15.2.0 softfp):
  release, `-DNFH2_DEBUG=ON`, and `-DNFH2_VITA3K=ON` all build with zero errors
  and zero warnings from our sources. Release VPK `~/build_nfh2_p1/nfh2.vpk`
  (733,959 B), debug `~/build_nfh2_p1_debug/nfh2.vpk` (735,039 B),
  Vita3K `~/build_nfh2_p1_vita3k/nfh2.vpk` (731,256 B; only the two
  pre-existing vendored `so_util.c` warnings on the VM-domain path).
  `vita-elf-create` clean.
- **Import coverage**: `tools/check_imports.py` re-run against the user's libs:
  libmono imports 259/259, libunity 520/520, libmain-provided 0 missing,
  0 unresolved (`docs/import_coverage.txt`).

### Stubbed (what it returns, why that's safe)
- `pthread_kill` returns 0, logs thread/sig/tid; no signal handler is invoked
  (G1). Under `GC_DONT_GC=1` Boehm collections are disabled; any GC-signal
  attempt is logged loudly.
- FalsoJNI tables are empty: any `GetMethodID`/`GetFieldID`/`FindClass`-driven
  Java call logs "not found" and returns NULL/0/default. This is expected to
  stop Unity's managed startup early in Phase 3; Phase 4 fills the tables.
- `nativeRecreateGfxState` is called with a NULL Surface; no EGL/vitaGL window
  exists yet (Phase 6). `nativeInitWWW`/`nativeInitWebRequest` receive
  FalsoJNI class-name strings, not class objects.
- `sigaction`/`sigprocmask`/`sigsuspend`/`setitimer` remain record-only/stub
  from Phase 2.

### Untested on hardware (exact steps for the user, expected log lines)
Nothing in Phase 3 has been run on a PS Vita yet. Built files:
`~/build_nfh2_p1/nfh2.vpk` (debug: `~/build_nfh2_p1_debug/nfh2.vpk`).

1. Install `nfh2.vpk` in VitaShell. Game files as for Gate 2 in
   `ux0:data/nfh2/`: `libmono.so`, `libunity.so`, `base.apk`,
   `main.14.com.nordigames.nfh2.obb`.
2. Launch with the debug VPK if the release build crashes before the heartbeat.
3. Expected `ux0:data/nfh2/log.txt` lines, in order:
   * `[P2] loading libraries`
   * `jit: patched cacheflush svc at libmono+0x10dcf4`
   * `[ok] libraries loaded: libmono=0x98000000 libunity=0x9c000000`
   * `[P3] jit pool ready: base=0x... size=32 MB (RWX)`
   * `[P3] hook mono_jit_init_version at 0x...` (and the other three hook lines)
   * `[P3] FalsoJNI ready (jvm=... env=...)`
   * `[P3] calling libunity JNI_OnLoad(...)` / `[P3] JNI_OnLoad returned 0x...`
   * `[P3] UnityPlayer.initJni()` / `nativeFile(...)` / `nativeInitWWW()` /
     `nativeInitWebRequest()` / `nativeRecreateGfxState(0, NULL)` / `nativeResume()`
   * `[P3] entering nativeRender loop`
   * At least one of: `[P3] mono_jit_init_version(...)`, `[P3] mmap(PROT_EXEC, N) -> ...`,
     `[P3] mono_domain_assembly_open(...)`, `[P3] assembly loaded: ...`,
     `[P3] mono_runtime_invoke #N ...`
   * `[P3] first nativeRender -> ...` and `[P3] heartbeat frames=... mono heap=...KB used=...KB jit=.../...KB free=...KB cdram=...KB`
4. Gate 3 passes when the log shows Mono runtime initialised, mscorlib/other
   assemblies opened, managed code invoked (`mono_runtime_invoke`), and any
   `[JNI]` or `__android_log_print` output from managed code. Save and send
   `log.txt` plus the full list of `pthread_kill`/signal lines.
5. If it stops before `jit pool ready`, the error dialog names memory/JIT
   failure; send a photo and `log.txt`. If it crashes, send `log.txt` and the
   newest `ux0:data/psp2core-*.psp2dmp`.

### BLOCKED (problem, attempts, exact errors)
- None. No hardware available in this environment; every Gate 3 item is
  untested on a Vita.

### GC plan status — G1 numbers and the G2/G3 tradeoff (do not start G2/G3 yet)
- **G1 (current, only mode enabled):** `GC_DONT_GC=1` in the `getenv` table;
  every stop-the-world/liveness/`pthread_kill` attempt is logged with thread id.
  Starting numbers: `GC_INITIAL_HEAP_SIZE=32MB`, `GC_MAXIMUM_HEAP_SIZE=128MB`;
  JIT pool 32 MB; newlib heap 256 MB; main thread stack 8 MB. Boehm collects
  nothing, so memory grows monotonically until the game's first scene loading
  fits or exhausts the heap; good enough to prove JIT + assembly load + managed
  execution and to collect the signal log.
- **G2 (design only, not enabled):** kernel plugin (`kubridge`-style) that
  implements real asynchronous thread suspend/restart in user-visible threads
  (bionic `pthread_kill` SIG_SUSPEND=33 / restart=34 semantics), so Boehm's
  existing stop-the-world works unmodified. Cost: a `.suprx`/`.skprx` plugin,
  kernel-mode code for suspend/resume of arbitrary user threads, and a rebuild
  of the loader to talk to it. Risk: thread contexts of JIT code and newlib
  pthreads must be walkable from the kernel; largest engineering surface.
- **G3 (design only, not enabled):** rebuild Unity's Mono 5.3 runtime for Vita
  with cooperative stop-the-world (GC safepoints / polled suspend instead of
  signals) and a proper `__clear_cache` for Vita. Cost: a whole Unity-Mono fork
  build and updated `libmono.so`; no game binary patch. Risk: must match the
  exact Unity Mono ABI expected by libunity and Unity's managed assemblies.
- **Tradeoff:** G1 is zero-code and proves the port's feasibility but cannot
  reclaim managed memory; the full game will eventually need either real
  suspend (G2, smaller code delta to Mono but kernel plugin) or cooperative GC
  (G3, cleanest but a large runtime fork). The Gate 3 signal log and heap
  counter decide which one is required. Do not start G2 or G3 until the user
  reviews the Gate 3 results.

### Deviations from NFH2_VITA_PORT_PROMPT.md (and why)
- JIT pool base is taken from `sceKernelGetMemBlockBase` rather than pinned via
  `opt.field_C`: Mono does not need a fixed JIT address, and asking the kernel
  for an exact base can fail on a fragmented 32 MB region.
- `nativeRecreateGfxState` is called with `(0, NULL)` in Phase 3 because no
  EGL surface exists yet; Phase 6 will pass a real `ANativeWindow` surface.
- `FalsoJNI` method/field tables are empty in Phase 3 (Phase 4 work); the
  Java bridge (`loader/java.c`) now exists and grows per phase.
