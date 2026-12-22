# Neighbours from Hell: Season 2 — PS Vita so-loader port

A fan-made PS Vita port of **Neighbours from Hell: Season 2** (Android 3.2.5,
Unity 5.3 / Mono) built as a so-loader: the loader loads the unmodified
`libmono.so`, `libunity.so` and `libmain.so` exports from your own copy of the
game and supplies the Android runtime layers (bionic libc, JNI, EGL/GLES via
vitaGL, audio, input). Unity's Mono JIT is the hard part of this port; see
[`docs/ANALYSIS.md`](docs/ANALYSIS.md).

## Screenshots

Taken in the Vita3K emulator.

| | |
|---|---|
| ![Title screen](docs/screenshots/title.jpg) | ![Main menu](docs/screenshots/menu.jpg) |
| ![Episode 1, on the ship](docs/screenshots/ship.jpg) | ![Episode 2, the beach](docs/screenshots/beach.jpg) |
| ![Episode 2, above the beach](docs/screenshots/china.jpg) | ![Pause menu](docs/screenshots/pause.jpg) |

## Status

Runs on a real PS Vita (one console so far) and in the Vita3K emulator. This is still a
test build: speed, long sessions and episodes 3 and later have not been checked. See
[`PROGRESS.md`](PROGRESS.md) for what was tested and the hardware test list.

## Controls

| Input | Action |
|---|---|
| Front touch | as on a phone; drag to scroll |
| Left stick + Cross | move the pointer, tap |
| D-pad / right stick | scroll the view |
| Circle or Start | back / pause menu |

## Requirements

* PS Vita on firmware 3.60–3.74 with **HENkaku / h-encore / Enso**.
* `kubridge.skprx` enabled in `ur0:tai/config.txt` under `*KERNEL` (from Phase 2).
* `libshacccg.suprx` at `ur0:/data/libshacccg.suprx` (or
  `ur0:/data/external/libshacccg.suprx`) — required by vitaGL's shader compiler.
* Your own copy of the game (`com.nordigames.nfh2`, v3.2.5, versionCode 14).

## Install and data files

1. Copy `nfh2.vpk` to the Vita and install it with VitaShell.
2. Copy the game files from your own APK/XAPK into `ux0:data/nfh2/` following
   [`tools/extract_instructions.md`](tools/extract_instructions.md):
   `libmono.so`, `libunity.so`, `base.apk` (the APK itself) and the OBB.
   `libmain.so` is **not** needed (its 9 exports are implemented by the loader).
3. Launch **Neighbours from Hell 2** from the LiveArea.

The loader writes `ux0:data/nfh2/log.txt` (truncated on every start). Send that
file back when reporting a problem on hardware.

## What this repository contains / does not contain

* **Contains**: loader source, vendored open-source libraries (`lib/`), analysis
  and build docs, original neutral placeholder LiveArea art (`sce_sys/`).
* **Also contains**: two free fonts for Russian and Chinese text (`extras/fonts/`).
* **Never contains**: game `.so` files, APK/XAPK, OBB, extracted or decompiled
  game assets, managed DLLs. Apart from the screenshots, no game art. All game data comes from the user's own
  copy. `.gitignore` enforces this before the first commit.

## Build

See [`docs/BUILD.md`](docs/BUILD.md). Short version (WSL2 Ubuntu 24.04 +
soft-float VitaSDK):

```bash
export VITASDK=$HOME/vitasdk-softfp
export PATH="$VITASDK/bin:/usr/local/bin:/usr/bin:/bin"
cmake -S . -B ~/build_nfh2 \
      -DCMAKE_TOOLCHAIN_FILE=$VITASDK/share/vita.toolchain.cmake
cmake --build ~/build_nfh2 -j"$(nproc)"
```

Outputs: `nfh2.vpk` (title ID `NFHS00002`, app name "Neighbours from Hell 2",
content ID `HB0001-NFHS00002_00-0000000000000000`) and `eboot.bin`.

Options:
* `-DNFH2_DEBUG=ON` — verbose log.
* `-DNFH2_VITA3K=ON` — emulator-only build (no kubridge). **Never install on
  hardware.**

### Icon and LiveArea artwork

The repository only has neutral placeholders. To use the game's own pictures, run this before building:
`python3 -I tools/make_livearea.py base.apk main.14.com.nordigames.nfh2.obb` (needs UnityPy and Pillow).
It writes to the git-ignored `sce_sys_local/`. A VPK built that way contains game art.

## Repository layout

```
CMakeLists.txt      Vita build (VPK, SELF, vitaGL from source, SceLibcBridge stubs)
loader/             port sources: config.h, main.c, so_loader.c/.h, utils/
lib/                vendored libraries: vitagl, kubridge, libc_bridge, so_util, falso_jni (unused),
                    fios, decoders, opensles headers, sha1
docs/               ANALYSIS.md PATCHES.md BUILD.md BUILD_SOFTFP.md
tools/              Phase 0 analysis scripts, placeholder art generator,
                    extract instructions
sce_sys/            neutral placeholder icon0.png + LiveArea bg/startup
extras/             cpuinfo/meminfo/urandom text fixtures packed into the VPK
PROGRESS.md         phase-by-phase status, untested hardware items, blockers
```

## Legal

Unofficial, non-commercial fan project, not affiliated with or endorsed by THQ Nordic.
Neighbours from Hell and its artwork are © their owners. The source contains no game code or
assets apart from screenshots; the icon and LiveArea pictures in the release VPKs are the game's own artwork. You must own
the game to use this port.

The loader is under the MIT licence ([`LICENSE`](LICENSE)). Libraries in `lib/` keep their own
licences; vitaGL is LGPL v3 (`lib/vitagl/COPYING.LESSER`). Fonts: `extras/fonts/LICENSES.txt`.
