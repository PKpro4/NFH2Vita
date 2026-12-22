#!/usr/bin/env python3
"""Static analysis of the user's own Neighbours from Hell 2 XAPK/APK.

Treats every input as untrusted data: it only parses bytes, never executes or
imports anything from the game files. Run isolated, e.g.:

    /path/to/venv/bin/python -I tools/analyze_apk.py \
        --apk  /path/outside/repo/com.nordigames.nfh2.apk \
        --obb  /path/outside/repo/main.14.com.nordigames.nfh2.obb \
        --out  docs

Outputs (text findings only, no game data):
    docs/analysis_raw.txt        - ELF facts, scans, dex entry points, zip stats
    docs/imports_libmain.so.txt  - undefined dynamic symbols
    docs/imports_libmono.so.txt
    docs/imports_libunity.so.txt
    docs/exports_libmain.so.txt  - defined dynamic symbols
    docs/exports_libmono.so.txt
    docs/exports_libunity.so.txt
    docs/unity_gl_names.txt      - GL/EGL names referenced by libunity
"""
import argparse
import io
import os
import re
import struct
import sys
import zipfile

from elftools.elf.elffile import ELFFile
from elftools.elf.sections import SymbolTableSection
from elftools.elf.relocation import RelocationSection

LIBS = ("libmain.so", "libmono.so", "libunity.so")

# Linux ARM kuser helper literal addresses (see ETD2 loader docs/PATCHES.md).
KUSER_HELPERS = {
    0xFFFF0F60: "cmpxchg64",
    0xFFFF0FC0: "cmpxchg",
    0xFFFF0FA0: "memory_barrier",
    0xFFFF0FE0: "get_tls",
    0xFFFF0FFC: "helper_version",
}

JNI_SIG_RE = re.compile(rb"^\((?:[ZBCSIJFD]|L[^;]+;|\[[ZBCSIJFD])*\)(?:[VZBCSIJFD]|L[^;]+;|\[.+)?$")
JAVA_DESC_RE = re.compile(rb"L(?:com|org|android|java|javax|bitter|net|dalvik)/[A-Za-z0-9_/$]+;")


def read_symbols(elf):
    """Return (imports, exports) from .dynsym as lists of dicts."""
    dyn = elf.get_section_by_name(".dynsym")
    imports, exports = [], []
    if dyn is None:
        return imports, exports
    for sym in dyn.iter_symbols():
        name = sym.name.split("@")[0]
        if not name:
            continue
        rec = {
            "name": name,
            "type": sym["st_info"]["type"],
            "bind": sym["st_info"]["bind"],
            "value": sym["st_value"],
            "size": sym["st_size"],
        }
        if sym["st_shndx"] == "SHN_UNDEF":
            imports.append(rec)
        else:
            exports.append(rec)
    return imports, exports


def segments_and_needed(elf):
    phdrs = []
    for seg in elf.iter_segments():
        if seg["p_type"] == "PT_LOAD":
            phdrs.append((
                seg["p_flags"], seg["p_offset"], seg["p_vaddr"],
                seg["p_filesz"], seg["p_memsz"], seg["p_align"]))
    needed, soname = [], []
    dyn = elf.get_section_by_name(".dynamic")
    if dyn is not None:
        for t in dyn.iter_tags():
            if t.entry.d_tag == "DT_NEEDED":
                needed.append(t.needed)
            elif t.entry.d_tag == "DT_SONAME":
                soname.append(t.soname)
    return phdrs, needed, soname


def fmt_flags(f):
    s = ""
    if f & 4:
        s += "R"
    if f & 2:
        s += "W"
    if f & 1:
        s += "X"
    return s or "-"


def scan_svc(data, elf):
    """Find real ARM `svc #0` encodings (0xEF000000) inside executable segments.

    The compiler also emits `svc<cond>` as an undefined-instruction trap and the
    EHABI unwinder embeds 0xEF000000-like words; we report every candidate with
    its section so the caller can see which ones are real call sites.
    """
    hits = []
    for seg in elf.iter_segments():
        if seg["p_type"] != "PT_LOAD":
            continue
        if not (seg["p_flags"] & 1):
            continue
        off = seg["p_offset"]
        va = seg["p_vaddr"]
        blob = data[off:off + seg["p_filesz"]]
        for i in range(0, len(blob) - 3, 4):
            w = struct.unpack_from("<I", blob, i)[0]
            if w == 0xEF000000:
                hits.append((va + i, "svc #0"))
            elif (w & 0xFF000000) == 0xEF000000 and (w & 0x0FFFFFFF) == 0:
                hits.append((va + i, "svc<cond> 0"))
    return hits


def scan_kuser(data, elf):
    hits = []
    for s in elf.iter_sections():
        if s["sh_type"] == "SHT_NOBITS":
            continue
        blob = s.data()
        for i in range(0, len(blob) - 3, 4):
            w = struct.unpack_from("<I", blob, i)[0]
            if w in KUSER_HELPERS:
                hits.append((s["sh_addr"] + i, s.name, KUSER_HELPERS[w]))
    return hits


def section_strings(elf, wanted):
    out = []
    for name in wanted:
        s = elf.get_section_by_name(name)
        if s is None:
            continue
        blob = s.data()
        i = 0
        n = len(blob)
        while i < n:
            j = blob.find(b"\0", i)
            if j < 0:
                break
            st = blob[i:j]
            if len(st) >= 3 and all(32 <= c < 127 for c in st):
                out.append((s["sh_addr"] + i, st.decode("ascii", "replace")))
            i = j + 1
    return out


def find_jni_signatures(strings):
    seen = {}
    for va, s in strings:
        b = s.encode("ascii", "replace")
        if JNI_SIG_RE.match(b) and (b.startswith(b"(") or b.startswith(b"L")):
            seen.setdefault(s, va)
    return seen


def find_java_classes(strings):
    seen = {}
    for va, s in strings:
        for m in JAVA_DESC_RE.finditer(s.encode("ascii", "replace")):
            d = m.group(0).decode()
            seen.setdefault(d, va)
    return seen


def find_dlopen_names(strings, imports):
    names = []
    for va, s in strings:
        if s.endswith(".so") and len(s) < 64 and re.match(r"^[A-Za-z0-9_+.-]+\.so(\.\d+)?$", s):
            names.append((s, va))
    return names


def decompress_zip_entries(path, suffixes):
    """Read only entries whose name ends with one of suffixes into memory."""
    out = {}
    with zipfile.ZipFile(path) as z:
        for info in z.infolist():
            for suf in suffixes:
                if info.filename.endswith(suf):
                    out[os.path.basename(info.filename)] = z.read(info)
    return out


def dex_native_methods(dex_bytes):
    """Use androguard to list classes, native methods and fields of interest."""
    from loguru import logger
    logger.remove()
    from androguard.core.dex import DEX
    d = DEX(dex_bytes)
    classes = sorted(d.get_classes_names())
    natives = []
    for cls in d.get_classes():
        cname = cls.get_name()
        for m in cls.get_methods():
            if m.get_access_flags() & 0x100:  # ACC_NATIVE
                natives.append(f"{cname}->{m.get_name()}{m.get_descriptor()}")
    return classes, natives


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--apk", required=True, help="path to the APK file")
    ap.add_argument("--obb", default=None, help="path to the OBB (zip) file")
    ap.add_argument("--out", default="docs", help="output directory for findings")
    args = ap.parse_args()

    os.makedirs(args.out, exist_ok=True)
    report = []
    w = report.append

    # ---- Load the three ARM libraries straight out of the APK (untrusted data).
    lib_bytes = decompress_zip_entries(
        args.apk, [f"lib/armeabi-v7a/{n}" for n in LIBS] + ["classes.dex"])

    w("== APK zip ==")
    with zipfile.ZipFile(args.apk) as z:
        infos = z.infolist()
        w(f"apk entries: {len(infos)}")
        for info in infos:
            if info.filename.startswith("lib/armeabi-v7a/") or info.filename in (
                    "classes.dex", "AndroidManifest.xml", "resources.arsc"):
                w(f"  {info.filename:45s} comp={info.compress_type} cs={info.compress_size} sz={info.file_size}")
        w("")

    # ---- Runtime env strings inside libmono (sanity check for getenv table).
    w("== zip / OBB ==")
    if args.obb:
        with zipfile.ZipFile(args.obb) as z:
            infos = z.infolist()
            total = sum(i.file_size for i in infos)
            stored = sum(1 for i in infos if i.compress_type == zipfile.ZIP_STORED)
            deflated = sum(1 for i in infos if i.compress_type == zipfile.ZIP_DEFLATED)
            w(f"obb entries: {len(infos)} stored={stored} deflated={deflated} "
              f"uncompressed={total} compressed={sum(i.compress_size for i in infos)}")
            w("obb non-asset entries:")
            for i in infos:
                if not i.filename.startswith("assets/"):
                    w(f"  {i.filename} sz={i.file_size}")
            w("")

    # ---- ELF analysis.
    all_info = {}
    for fn in LIBS:
        if fn not in lib_bytes:
            w(f"MISSING {fn} in APK")
            continue
        data = lib_bytes[fn]
        fopen = io.BytesIO(data)
        elf = ELFFile(fopen)
        imports, exports = read_symbols(elf)
        phdrs, needed, soname = segments_and_needed(elf)
        svc = scan_svc(data, elf)
        kuser = scan_kuser(data, elf)
        strings = section_strings(elf, (".rodata", ".data", ".data.rel.ro", ".data.rel.ro.local"))
        w(f"== {fn} ==")
        w(f"size={len(data)} e_flags=0x{elf['e_flags']:x} e_type={elf['e_type']} e_machine={elf['e_machine']}")
        w(f"soname={soname} needed={' '.join(needed)}")
        for fl, off, va, fsz, msz, al in phdrs:
            w(f"  PT_LOAD {fmt_flags(fl)} off=0x{off:x} va=0x{va:x} filesz=0x{fsz:x} memsz=0x{msz:x} align=0x{al:x}")
        secs = [(s.name, hex(s["sh_addr"]), hex(s["sh_size"])) for s in elf.iter_sections()
                if s.name in (".text", ".rodata", ".data", ".bss", ".data.rel.ro", ".init_array", ".fini_array")]
        w(f"sections: {secs}")
        rel = []
        for s in elf.iter_sections():
            if isinstance(s, RelocationSection):
                rel.append((s.name, s.num_relocations()))
        w(f"relocations: {rel}")
        init_sz = elf.get_section_by_name(".init_array")
        w(f"init_array entries: {init_sz['sh_size'] // 4 if init_sz else 0}")
        w(f"dynsym: imports={len(imports)} exports={len(exports)}")
        w(f"svc candidates ({len(svc)}): " + ", ".join(f"0x{a:x} {k}" for a, k in svc[:20]))
        w(f"kuser helper literal hits: {len(kuser)}")
        for a, sn, k in kuser[:40]:
            w(f"  0x{a:x} {sn} {k}")
        w(f"dlopen name strings: {sorted(set(n for n, va in find_dlopen_names(strings, imports)))}")
        w(f"java descriptor strings found in this lib: {len(find_java_classes(strings))}")
        w("")
        all_info[fn] = dict(data=data, elf=elf, imports=imports, exports=exports,
                            strings=strings, needed=needed)

        with open(os.path.join(args.out, f"imports_{fn}.txt"), "w", encoding="utf-8") as f:
            for r in sorted(imports, key=lambda r: r["name"]):
                f.write(r["name"] + "\n")
        with open(os.path.join(args.out, f"exports_{fn}.txt"), "w", encoding="utf-8") as f:
            for r in sorted(exports, key=lambda r: r["name"]):
                f.write(r["name"] + "\n")

    # ---- libunity: JNI signature strings + Java classes + GL names + env/file strings.
    if "libunity.so" in all_info:
        uni = all_info["libunity.so"]
        sigs = find_jni_signatures(uni["strings"])
        jclasses = find_java_classes(uni["strings"])
        w("== libunity.so JNI signature strings ==")
        w(f"count={len(sigs)}")
        for s in sorted(sigs):
            w(f"  {s}")
        w("")
        w("== libunity.so Java class descriptors ==")
        for c in sorted(jclasses):
            w(f"  {c}")
        w("")
        # Exact-name lookup strings only (the dlsym table); drop prose that
        # merely starts with a GL name such as "eglChooseConfig(...)".
        gl = sorted(set(s for va, s in uni["strings"]
                        if re.fullmatch(r"(?:gl|egl)[A-Z][A-Za-z0-9]*", s)))
        with open(os.path.join(args.out, "unity_gl_names.txt"), "w", encoding="utf-8") as f:
            f.write("\n".join(gl) + "\n")
        w(f"== libunity.so GL/EGL strings: {len(gl)} (written to unity_gl_names.txt) ==")
        w("")

    # ---- libmono env/GC strings.
    if "libmono.so" in all_info:
        mono = all_info["libmono.so"]
        envnames = sorted(set(s for va, s in mono["strings"]
                              if re.match(r"^(GC_|MONO_|G_|TMPDIR|HOME$|LD_|MALLOC)", s) and len(s) < 48))
        w("== libmono.so env-looking strings ==")
        w(" ".join(envnames))
        w("")

    # ---- classes.dex native methods.
    if "classes.dex" in lib_bytes:
        classes, natives = dex_native_methods(lib_bytes["classes.dex"])
        w(f"== classes.dex: classes={len(classes)} native methods={len(natives)} ==")
        for n in sorted(natives):
            w(f"  {n}")
        w("")

    with open(os.path.join(args.out, "analysis_raw.txt"), "w", encoding="utf-8") as f:
        f.write("\n".join(report) + "\n")

    # Short console summary.
    for fn in LIBS:
        if fn in all_info:
            i, e = all_info[fn]["imports"], all_info[fn]["exports"]
            print(f"{fn}: imports={len(i)} exports={len(e)}")
    print(f"wrote {args.out}/analysis_raw.txt, imports_*.txt, exports_*.txt")


if __name__ == "__main__":
    main()
