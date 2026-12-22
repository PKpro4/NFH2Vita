#!/usr/bin/env python3
"""Unity 5.3 asset inventory for the user's XAPK (APK + OBB), read-only.

Parses untrusted game data as bytes with UnityPy; never executes or extracts
anything into the repository. Only aggregated counts and names of formats are
written (docs/asset_inventory.txt).

Usage (isolated interpreter):
    /path/to/venv/bin/python -I tools/inventory_assets.py \
        --apk /path/outside/repo/com.nordigames.nfh2.apk \
        --obb /path/outside/repo/main.14.com.nordigames.nfh2.obb \
        --out docs/asset_inventory.txt
"""
import argparse
import collections
import io
import json
import os
import re
import sys
import time
import zipfile

import UnityPy

TEX_FORMAT = {
    1: "Alpha8", 2: "ARGB4444", 3: "RGB24", 4: "RGBA32", 5: "ARGB32",
    7: "RGB565", 10: "DXT1", 12: "DXT5", 13: "RGBA4444", 14: "BGRA32",
    24: "RHalf", 25: "RGBAHalf", 26: "RGBHalf", 28: "RGBA32_2", 29: "RGB9e5Float",
    30: "BC6H", 31: "BC7", 32: "BC4", 33: "BC5",
    34: "DXT1Crunched", 35: "DXT5Crunched", 41: "PVRTC_RGB2", 42: "PVRTC_RGBA2",
    43: "PVRTC_RGB4", 44: "PVRTC_RGBA4", 45: "ETC_RGB4", 47: "ATC_RGB4",
    48: "ATC_RGBA8", 49: "EAC_R", 50: "EAC_R_SIGNED", 51: "EAC_RG",
    52: "EAC_RG_SIGNED", 53: "ETC2_RGB", 54: "ETC2_RGBA1", 55: "ETC2_RGBA8",
    56: "ASTC_RGB_4x4", 57: "ASTC_RGB_5x5", 58: "ASTC_RGB_6x6", 59: "ASTC_RGB_8x8",
    60: "ASTC_RGB_10x10", 61: "ASTC_RGB_12x12", 62: "ASTC_RGBA_4x4",
    63: "ASTC_RGBA_5x5", 64: "ASTC_RGBA_6x6", 65: "ASTC_RGBA_8x8",
    66: "ASTC_RGBA_10x10", 67: "ASTC_RGBA_12x12", 70: "ETC_RGB4Crunched",
    71: "ETC2_RGBA8Crunched",
}
AUDIO_COMP = {
    0: "PCM", 1: "Vorbis", 2: "ADPCM", 3: "MP3", 4: "VAG", 5: "HEVAG",
    6: "XMA", 7: "AAC", 8: "GCADPCM", 9: "ATRAC9",
}
AUDIO_LOAD = {0: "DecompressOnLoad", 1: "CompressedInMemory", 2: "Streaming"}


def process_serialized(label, data, agg, top, errors):
    """Parse one SerializedFile blob and fold its objects into agg."""
    try:
        env = UnityPy.load(io.BytesIO(data))
    except Exception as e:  # noqa: BLE001 - report, do not crash the sweep
        errors.append(f"{label}: load {type(e).__name__}: {str(e)[:100]}")
        return
    for f in env.files.values():
        if not hasattr(f, "objects"):
            errors.append(f"{label}: not a SerializedFile ({type(f).__name__})")
            continue
        agg["files"] += 1
        for o in f.objects.values():
            t = o.type.name
            agg["types"][t] += 1
            try:
                if t == "Texture2D":
                    tt = o.read_typetree()
                    fmt = tt.get("m_TextureFormat", -1)
                    w = tt.get("m_Width", 0)
                    h = tt.get("m_Height", 0)
                    size = tt.get("m_CompleteImageSize", 0)
                    name = tt.get("m_Name", "")
                    agg["tex_fmt"][TEX_FORMAT.get(fmt, f"fmt{fmt}")] += 1
                    agg["tex_fmt_bytes"][TEX_FORMAT.get(fmt, f"fmt{fmt}")] += size
                    agg["tex_bytes"] += size
                    sd = tt.get("m_StreamData") or {}
                    if sd.get("path"):
                        agg["tex_streamed"] += 1
                        agg["tex_stream_paths"].add(os.path.basename(sd["path"]))
                        name = tt.get("m_Name", "") or os.path.basename(sd["path"])
                    top["textures"].append((w * h, w, h, TEX_FORMAT.get(fmt, fmt), size, name, label))
                elif t == "AudioClip":
                    tt = o.read_typetree()
                    comp = tt.get("m_CompressionFormat", -1)
                    name = tt.get("m_Name", "")
                    res = tt.get("m_Resource") or {}
                    src = res.get("m_Source", "")
                    agg["audio"][AUDIO_COMP.get(comp, f"comp{comp}")] += 1
                    agg["audio_bytes"][AUDIO_COMP.get(comp, f"comp{comp}")] += res.get("m_Size", 0)
                    agg["audio_load"][AUDIO_LOAD.get(tt.get("m_LoadType", -1), str(tt.get("m_LoadType")))] += 1
                    agg["audio_res_ext"][os.path.splitext(src)[1] or "<none>"] += 1
                    agg["audio_len"] += tt.get("m_Length", 0.0)
                    agg["audio_channels"][tt.get("m_Channels", 0)] += 1
                    agg["audio_freq"][tt.get("m_Frequency", 0)] += 1
                    top["audio"].append(
                        (tt.get("m_Length", 0.0), tt.get("m_Frequency", 0),
                         tt.get("m_Channels", 0), AUDIO_COMP.get(comp, comp),
                         res.get("m_Size", 0), name, label, tt.get("m_LoadType", -1)))
                elif t == "Shader":
                    tt = o.read_typetree()
                    name = tt.get("m_Name", "")
                    script = tt.get("m_Script", "") or ""
                    agg["shaders"] += 1
                    for tag in re.findall(r'SubProgram\s+"([^"]+)"', script):
                        agg["shader_subprograms"][tag.strip()] += 1
                    if "GpuProgramID" in script:
                        agg["shader_gpuprog_ids"] += script.count("GpuProgramID")
                    blob = tt.get("m_SubProgramBlob") or []
                    agg["shader_blob_bytes"] += len(blob)
                    if tt.get("m_ShaderIsBaked"):
                        agg["shaders_baked"] += 1
                    top["shaders"].append((len(blob), tt.get("decompressedSize", 0), name,
                                           ",".join(sorted(set(re.findall(r'SubProgram\s+"([^"]+)"', script)))), label))
                elif t == "Mesh":
                    tt = o.read_typetree()
                    agg["mesh_verts"] += tt.get("m_VertexCount", 0) or 0
                    agg["mesh_count"] += 1
                elif t == "TextAsset":
                    agg["textassets"] += 1
            except Exception as e:  # noqa: BLE001
                errors.append(f"{label} {t} {getattr(o, 'path_id', '?')}: {type(e).__name__}: {str(e)[:90]}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--apk", required=True)
    ap.add_argument("--obb", required=True)
    ap.add_argument("--out", default="docs/asset_inventory.txt")
    ap.add_argument("--max-files", type=int, default=0, help="debug cap on OBB entries (0 = all)")
    args = ap.parse_args()

    agg = {
        "files": 0, "types": collections.Counter(), "tex_fmt": collections.Counter(),
        "tex_fmt_bytes": collections.Counter(), "tex_bytes": 0, "tex_streamed": 0,
        "tex_stream_paths": set(), "audio": collections.Counter(),
        "audio_bytes": collections.Counter(), "audio_load": collections.Counter(),
        "audio_res_ext": collections.Counter(), "audio_len": 0.0,
        "audio_channels": collections.Counter(), "audio_freq": collections.Counter(),
        "shaders": 0, "shaders_baked": 0, "shader_blob_bytes": 0,
        "shader_gpuprog_ids": 0, "shader_subprograms": collections.Counter(),
        "mesh_verts": 0, "mesh_count": 0, "textassets": 0,
        "resource_blobs": 0, "resource_bytes": 0, "resource_split_groups": 0,
    }
    top = {"textures": [], "audio": [], "shaders": []}
    errors = []
    t0 = time.time()

    # ---- Collect every asset entry from APK + OBB, reassembling `.splitN`
    # chunks (Android ExpansionFile splits) by base name before parsing.
    SPLIT_RE = re.compile(r"^(.*)\.split(\d+)$")
    groups = collections.defaultdict(list)   # base name -> [(idx, zip_path, entry)]
    zips = {"apk": zipfile.ZipFile(args.apk), "obb": zipfile.ZipFile(args.obb)}
    for zk, z in zips.items():
        for info in z.infolist():
            if not info.filename.startswith("assets/bin/Data/"):
                continue
            if info.filename.endswith((".dll", ".mdb", ".xml", ".png")):
                continue
            m = SPLIT_RE.match(info.filename)
            if m:
                groups[m.group(1)].append((int(m.group(2)), zk, info))
            else:
                groups[info.filename].append((None, zk, info))

    n_obb = len(groups)
    processed = 0
    for base in sorted(groups):
        parts = sorted(groups[base], key=lambda p: (-1 if p[0] is None else p[0]))
        chunks = [zips[zk].read(info) for _, zk, info in parts]
        if base.endswith(".resource"):
            # Raw resource blobs referenced by AudioClip/Texture2D/etc.;
            # counted here only, never parsed as SerializedFiles.
            agg["resource_blobs"] += 1
            agg["resource_bytes"] += sum(len(c) for c in chunks)
            agg["resource_split_groups"] += len(parts)
            continue
        processed += 1
        if args.max_files and processed > args.max_files:
            break
        label = os.path.basename(base) + (f"[{len(parts)} parts]" if len(parts) > 1 else "")
        process_serialized(label, b"".join(chunks), agg, top, errors)
        if processed % 500 == 0:
            print(f"  ... {processed} asset files, {time.time() - t0:.1f}s", flush=True)
    for z in zips.values():
        z.close()

    lines = []
    w = lines.append
    w("== Unity 5.3 asset inventory (aggregates only) ==")
    w(f"asset groups (split chunks reassembled): {n_obb}  raw .resource blobs: "
      f"{agg['resource_blobs']} ({agg['resource_bytes']} bytes, {agg['resource_split_groups']} chunks)")
    w(f"SerializedFiles parsed: {agg['files']}  meshes={agg['mesh_count']} verts={agg['mesh_verts']}")
    w("")
    w("-- object type counts --")
    for k, v in agg["types"].most_common():
        w(f"  {k:28s} {v}")
    w("")
    w("-- Texture2D --")
    w(f"total payload bytes: {agg['tex_bytes']}  streamed (in .resS/.resource via streamdata): {agg['tex_streamed']}")
    w(f"streamdata referenced files: {sorted(agg['tex_stream_paths'])[:10]}")
    for k, v in agg["tex_fmt"].most_common():
        w(f"  {k:28s} count={v:5d} bytes={agg['tex_fmt_bytes'][k]}")
    w("top 25 textures by pixels:")
    for px, tw, th, fmt, size, name, label in sorted(top["textures"], reverse=True)[:25]:
        w(f"  {tw:5d}x{th:<5d} {fmt:14s} {size:9d}B  {name[:50]:50s} [{label}]")
    w("")
    w("-- AudioClip --")
    w(f"total audio length: {agg['audio_len'] / 3600.0:.2f} hours")
    w(f"compression: {dict(agg['audio'])}")
    w(f"bytes by compression: {dict(agg['audio_bytes'])}")
    w(f"load type: {dict(agg['audio_load'])}")
    w(f"resource ext: {dict(agg['audio_res_ext'])}")
    w(f"channels: {dict(agg['audio_channels'])}  frequencies: {dict(agg['audio_freq'])}")
    w("top 20 audio clips by length:")
    for length, freq, ch, comp, size, name, label, lt in sorted(top["audio"], reverse=True)[:20]:
        w(f"  {length:8.2f}s {freq}Hz {ch}ch {comp:7s} {size:9d}B load={AUDIO_LOAD.get(lt, lt):20s} {name[:45]:45s} [{label}]")
    w("")
    w("-- Shader --")
    w(f"shaders: {agg['shaders']}  baked: {agg['shaders_baked']}  "
      f"SubProgramBlob bytes: {agg['shader_blob_bytes']}  GpuProgramID entries: {agg['shader_gpuprog_ids']}")
    w(f"SubProgram language tags: {dict(agg['shader_subprograms'])}")
    w("shaders (first 60 by blob size):")
    for blobbytes, dsize, name, tags, label in sorted(top["shaders"], reverse=True)[:60]:
        w(f"  {name[:50]:50s} langs=[{tags}] blob={blobbytes} decomp={dsize} [{label}]")
    w("")
    w("-- errors --")
    w(f"count: {len(errors)}")
    for e in errors[:60]:
        w(f"  {e}")
    w("")
    w(f"elapsed: {time.time() - t0:.1f}s")

    os.makedirs(os.path.dirname(args.out) or ".", exist_ok=True)
    with open(args.out, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")

    # Remove the raw texture-name top list from console; keep the summary.
    for line in lines:
        if line.startswith(("OBB asset", "SerializedFiles", "-- Shader", "shaders:", "SubProgram", "elapsed", "count: ")):
            print(line)


if __name__ == "__main__":
    main()
