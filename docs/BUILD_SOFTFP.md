# Soft-float toolchain note

The game's Android `.so` files are **soft-float** ARM EABI5
(`e_flags = 0x05000000`). The loader, its vendored libraries and vitaGL all use
the matching ABI, otherwise the link against the hard-float SDK archives fails
with a float-ABI mismatch.

* SDK: `~/vitasdk-softfp` (`world vita_softfp (float-abi=softfp)`,
  GCC 15.2.0). Build scripts must export:

  ```bash
  export VITASDK=$HOME/vitasdk-softfp
  export PATH="$VITASDK/bin:/usr/local/bin:/usr/bin:/bin"
  ```

* All loader TUs compile with `-mfloat-abi=softfp` (set in `CMakeLists.txt`).
* `lib/vitagl/libvitaGL.a` is **not committed**: CMake builds it from the
  vendored sources with `make SOFTFP_ABI=1 HAVE_SHADER_CACHE=1
  NO_SPLASHSCREEN=1 NO_DEBUG=1`.
* `lib/kubridge/libkubridge_stub.a` and `libkubridge_stub_weak.a` are vendored
  prebuilt soft-float archives (13 stub functions; no floating point crosses
  their boundary).
* `lib/libc_bridge` stubs are generated at build time by `vita-libs-gen` from
  `lib/libc_bridge/nids.yml`; no prebuilt hard-float archive is used.
