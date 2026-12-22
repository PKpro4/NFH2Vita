# Getting the game files onto the Vita

Extract the XAPK on your PC into a folder outside this repository (never
commit game files). The XAPK is a zip holding `com.nordigames.nfh2.apk`,
`manifest.json` and the OBB under `Android/obb/com.nordigames.nfh2/`.

```
com.nordigames.nfh2.apk                          -> rename to base.apk
Android/obb/com.nordigames.nfh2/main.14.com.nordigames.nfh2.obb
adb-extracted lib/armeabi-v7a/libmono.so
adb-extracted lib/armeabi-v7a/libunity.so
```

On the Vita, create `ux0:data/nfh2/` and copy these four files into it
(file names exactly as on the left below; `libmain.so` is **not** copied):

| File on the Vita | Comes from |
|---|---|
| `ux0:data/nfh2/libmono.so` | `lib/armeabi-v7a/libmono.so` inside `base.apk` |
| `ux0:data/nfh2/libunity.so` | `lib/armeabi-v7a/libunity.so` inside `base.apk` |
| `ux0:data/nfh2/base.apk` | `com.nordigames.nfh2.apk`, unmodified |
| `ux0:data/nfh2/main.14.com.nordigames.nfh2.obb` | the OBB, unmodified |

The `.so` files inside the APK are stored uncompressed, so they can be pulled
out with any zip tool (`unzip -j base.apk 'lib/armeabi-v7a/lib*.so'`).
The loader creates `save/`, `cache/` and `ux0:data/nfh2/log.txt` itself.

The OBB is used as it is; no repacking is needed.
