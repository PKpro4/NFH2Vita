# Build instructions (WSL2 Ubuntu 24.04 + soft-float VitaSDK)

## Toolchain

* WSL2 distro `Ubuntu-24.04`. Build scripts run from Windows with
  `wsl -d Ubuntu-24.04 -- bash <script.sh>`.
* SDK: `~/vitasdk-softfp` (`version_info.txt`: `world vita_softfp
  (float-abi=softfp)`, GCC 15.2.0). The Android `.so` files are soft-float ARM
  EABI5 (`e_flags 0x5000000`), so the loader and every vendored library must
  match. See [`BUILD_SOFTFP.md`](BUILD_SOFTFP.md).
* Do not use `~/vitasdk` (hard-float default ABI) for this port.

```bash
export VITASDK=$HOME/vitasdk-softfp
export PATH="$VITASDK/bin:/usr/local/bin:/usr/bin:/bin"
```

## Build

Out-of-source (the Windows filesystem is slow for WSL; keep the build dir on
the Linux filesystem):

```bash
cd ~/NFH2Vita
cmake -S . -B ~/build_nfh2 \
      -DCMAKE_TOOLCHAIN_FILE=~/vitasdk-softfp/share/vita.toolchain.cmake
cmake --build ~/build_nfh2 -j"$(nproc)"
```

Options:

| Option | Effect |
|---|---|
| `-DNFH2_DEBUG=ON` | `l_debug` verbose log, `sceIoSync("ux0:")` after every log line so `log.txt` survives a hang/crash, build-flags line in the log |
| `-DNFH2_VITA3K=ON` | Vita3K emulator build: skips kubridge checks, disables kubridge crash handlers, uses the so_util VM-domain path (Phase 2+). Never install this VPK on hardware. |

Outputs in the build directory:

* `nfh2.vpk` — installable VPK. Title ID `NFHS00002`, app name "Neighbours from
  Hell 2", content ID `HB0001-NFHS00002_00-0000000000000000`, `ATTRIBUTE2=12`.
  It packs the placeholder `sce_sys/` art (or `sce_sys_local/` if present, never
  committed), plus `extras/cpuinfo`, `extras/meminfo`, `extras/urandom`.
* `eboot.bin` — the loader SELF (`vita-elf-create` must report no unresolved
  imports).
* `nfh2_vita.velf` — linked VELF.

`lib/vitagl/libvitaGL.a` is built from the vendored vitaGL sources by the
top-level CMake with `SOFTFP_ABI=1 HAVE_SHADER_CACHE=1 NO_SPLASHSCREEN=1
NO_DEBUG=1` (stamp file `vitagl_flags.stamp` forces a rebuild when flags
change). `lib/kubridge/libkubridge_stub.a` and `libkubridge_stub_weak.a` are
vendored prebuilt soft-float archives.

Clean rebuild from scratch:

```bash
rm -rf ~/build_nfh2
find lib/vitagl/source -name '*.o' -delete
rm -f lib/vitagl/libvitaGL.a
```

## Checks after a build

```bash
# warnings from our sources must be empty
grep -iE "warning:|error:" ~/build_nfh2.make.log | head

# unresolved imports reported by vita-elf-create (must be none)
cmake --build ~/build_nfh2 2>&1 | grep -i "unresolved" || echo "no unresolved imports"

# SFO fields
unzip -p ~/build_nfh2/nfh2.vpk sce_sys/param.sfo | strings
```

## Phase 1 test on hardware (Gate 1)

1. Install `nfh2.vpk` with VitaShell. The bubble must install and launch (it
   has its own title ID `NFHS00002`).
2. **Without** any data in `ux0:data/nfh2/`: launch. Expected: a message dialog
   "Missing required game files in ux0:data/nfh2/:" naming the four files
   (`libmono.so`, `libunity.so`, `base.apk`, `main.14...obb`), and
   `ux0:data/nfh2/log.txt` exists with the same list.
3. Copy `libmono.so`, `libunity.so`, `base.apk`, the OBB into `ux0:data/nfh2/`
   (see `tools/extract_instructions.md`), launch again. Expected: a dialog
   "NFH2 loader — Phase 1 skeleton ... Required files found ... ELF headers
   valid ... No game code is loaded in Phase 1. Press OK to exit.", and a
   `log.txt` with `libmono.so: ELF32 ARM ET_DYN ...`, `libunity.so: ELF32 ARM
   ET_DYN ...`, `mem[after file checks]` and `mem[startup]` lines.
4. Send `ux0:data/nfh2/log.txt` back.

Build the debug variant while bringing up hardware: `-DNFH2_DEBUG=ON`.

## Hardware prerequisites

1. HENkaku/Enso on firmware 3.60–3.74.
2. `ur0:tai/config.txt`: `*KERNEL` with `ur0:tai/kubridge.skprx` (the file name
   matching your install), a reboot after editing.
3. `libshacccg.suprx` installed at `ur0:/data/libshacccg.suprx` (or
   `ur0:/data/external/libshacccg.suprx`); ShaRKBR33D is the usual installer.
