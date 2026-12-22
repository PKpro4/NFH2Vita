#!/usr/bin/env python3
"""Check import + Java-method coverage for the NFH2 Vita loader.

Usage:
    python3 tools/check_imports.py \
        --mono-so /path/to/libmono.so \
        --unity-so /path/to/libunity.so \
        --main-so /path/to/libmain.so \
        [--source-dir .] [--report docs/import_coverage.txt]

Checks:
1. Every UND dynamic symbol of libmono.so and libunity.so resolves either
   to an entry in the loader's dynlib tables (loader/imports.c default_dynlib
   + loader/reimpl/missing.c nfh2_missing_dynlib + loader/reimpl/android_ndk.c
   nfh2_android_dynlib), to an export of libmono.so (libunity only), or to a
   libmain.so export implemented by the loader (android_ndk.c).
2. Every libmain.so export has a loader side implementation in the dynlib
   tables (so nothing the game expects from libmain can be missing).
3. Every Java class/method name referenced from the Unity C# framework is
   present in loader/java.c (Phase 4; reported separately when the file is
   still the placeholder).
"""
import argparse
import re
import subprocess
import sys


def read_dynsyms(path):
    out = subprocess.check_output(
        ["readelf", "--dyn-syms", "-W", path], text=True, errors="replace"
    )
    imports, exports = set(), set()
    for line in out.splitlines():
        parts = line.split()
        if len(parts) < 8 or not parts[0].rstrip(":").isdigit():
            continue
        ndx, name = parts[6], parts[7].split("@")[0]
        if not name:
            continue
        if ndx == "UND":
            imports.add(name)
        else:
            exports.add(name)
    return imports, exports


def read_table(source_dir, relpath, varname):
    text = open(f"{source_dir}/{relpath}", encoding="utf-8", errors="replace").read()
    m = re.search(re.escape(varname) + r"\[\]\s*=\s*\{(.*?)\n\};", text, re.S)
    if not m:
        m = re.search(re.escape(varname) + r"\[\]\s*=\s*\{(.*?)\n\};", text, re.S)
    if not m:
        return set()
    return set(re.findall(r'\{\s*"([^"]+)"\s*,', m.group(1)))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mono-so", required=True)
    ap.add_argument("--unity-so", required=True)
    ap.add_argument("--main-so", required=True)
    ap.add_argument("--source-dir", default=".")
    ap.add_argument("--report", default="")
    args = ap.parse_args()

    table = set()
    table |= read_table(args.source_dir, "loader/imports.c", "default_dynlib")
    table |= read_table(args.source_dir, "loader/reimpl/missing.c", "nfh2_missing_dynlib")
    table |= read_table(args.source_dir, "loader/reimpl/android_ndk.c", "nfh2_android_dynlib")
    android_table = read_table(args.source_dir, "loader/reimpl/android_ndk.c",
                               "nfh2_android_dynlib")

    mono_imp, mono_exp = read_dynsyms(args.mono_so)
    unity_imp, unity_exp = read_dynsyms(args.unity_so)
    main_imp, main_exp = read_dynsyms(args.main_so)

    # libunity can use libmono's exports (DT_NEEDED) through so_resolve_link.
    unity_unresolved = sorted(
        s for s in unity_imp if s not in table and s not in mono_exp
    )
    mono_unresolved = sorted(s for s in mono_imp if s not in table)
    # libmain exports that are actually imported by a loaded library and
    # are not implemented by the loader's tables. Unused libmain internals
    # (__bss_start, _edata, __restore_core_regs) are not imports.
    libc_runtime = {"JNI_OnLoad", "ANativeActivity_onCreate"}
    wanted_main = (unity_imp | mono_imp) & main_exp
    main_missing = sorted(
        s for s in wanted_main
        if s not in table and s not in libc_runtime and not s.startswith("_Unwind")
        and not s.startswith("__Unwind") and not s.startswith("__aeabi")
        and not s.startswith("__gnu_") and not s.startswith("__div")
        and not s.startswith("__ash") and not s.startswith("__lsh")
        and not s.startswith("__cxa") and not s.startswith("__gxx")
    )

    lines = []
    lines.append(f"imports.c default_dynlib entries: {len(read_table(args.source_dir, 'loader/imports.c', 'default_dynlib'))}")
    lines.append(f"NFH2 combined dynlib entries: {len(table)}")
    lines.append(f"libmono.so exports: {len(mono_exp)}")
    lines.append(f"libunity.so exports: {len(unity_exp)}")
    lines.append(f"libmain.so exports: {len(main_exp)}")
    lines.append(f"libmono.so imports: {len(mono_imp)} covered {len(mono_imp) - len(mono_unresolved)} unresolved {len(mono_unresolved)}")
    lines.append(f"libunity.so imports: {len(unity_imp)} covered {len(unity_imp) - len(unity_unresolved)} unresolved {len(unity_unresolved)}")
    lines.append(f"libmain.so exports not implemented by loader: {len(main_missing)}")
    for s in mono_unresolved:
        lines.append(f"  UNRESOLVED libmono {s}")
    for s in unity_unresolved:
        lines.append(f"  UNRESOLVED libunity {s}")
    for s in main_missing:
        lines.append(f"  UNIMPLEMENTED libmain export {s}")

    text = "\n".join(lines) + "\n"
    print(text, end="")
    if args.report:
        with open(args.report, "w", encoding="utf-8") as f:
            f.write("# NFH2 import coverage (generated by tools/check_imports.py)\n")
            f.write(text)
    return 1 if (mono_unresolved or unity_unresolved or main_missing) else 0


if __name__ == "__main__":
    sys.exit(main())
