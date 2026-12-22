#!/usr/bin/env python3
"""Build the bubble icon and LiveArea images from your own copy of the game.

    python3 -I tools/make_livearea.py base.apk main.14.com.nordigames.nfh2.obb

Needs UnityPy and Pillow. Writes to sce_sys_local/, which is git-ignored: this
is game art and must never be committed. CMake uses that folder when it exists.
"""
import collections
import io
import re
import shutil
import sys
import zipfile
from pathlib import Path

import UnityPy
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "sce_sys_local"
WANTED = {("mainmenu", 800): "menu", ("logo_main", 512): "logo", ("loading2", 1024): "splash"}
ICON = "res/drawable-xxxhdpi-v4/app_icon.png"


def find_textures(archives):
    found = {}
    for path in archives:
        with zipfile.ZipFile(path) as z:
            groups = collections.defaultdict(list)
            for n in z.namelist():
                if "/Data/" not in n or "/Managed/" in n or n.endswith((".resource", ".resS", ".xml", ".config")):
                    continue
                m = re.match(r"(.*)\.split(\d+)$", n)
                groups[m.group(1) if m else n].append((int(m.group(2)) if m else 0, n))
            for parts in groups.values():
                try:
                    env = UnityPy.load(b"".join(z.read(n) for _, n in sorted(parts)))
                except Exception:
                    continue
                for o in env.objects:
                    if o.type.name != "Texture2D":
                        continue
                    t = o.read()
                    key = WANTED.get((t.m_Name, t.m_Width))
                    if key and key not in found:
                        found[key] = t.image.convert("RGBA")
                        if len(found) == len(WANTED):
                            return found
    sys.exit("not found: %s" % (set(WANTED.values()) - set(found)))


def save(im, name):
    """The Vita only takes 8-bit indexed PNGs here."""
    path = OUT / name
    path.parent.mkdir(parents=True, exist_ok=True)
    if im.mode == "RGBA":
        im = im.quantize(256, method=Image.Quantize.FASTOCTREE, dither=Image.Dither.NONE)
    else:
        im = im.quantize(256, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.FLOYDSTEINBERG)
    im.save(path, bits=8, optimize=False)
    print(name, im.size, path.stat().st_size, "bytes")


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    tex = find_textures([sys.argv[2], sys.argv[1]])
    with zipfile.ZipFile(sys.argv[1]) as z:
        icon = Image.open(io.BytesIO(z.read(ICON))).convert("RGBA")
    lz = Image.Resampling.LANCZOS

    flat = Image.new("RGBA", icon.size, (40, 150, 215, 255))
    save(Image.alpha_composite(flat, icon).convert("RGB").resize((128, 128), lz), "icon0.png")

    # The game stretches this 4:3 picture to the whole screen; stretch less, crop the rest.
    save(tex["menu"].convert("RGB").resize((840, 530), lz).crop((0, 15, 840, 515)), "livearea/contents/bg.png")

    # Gate: the system draws "Start" over the lower edge, so the logo sits at the top.
    logo = tex["logo"].crop(tex["logo"].getbbox())
    logo.thumbnail((250, 118), lz)
    gate = Image.new("RGBA", (280, 158), (0, 0, 0, 0))
    gate.paste(logo, ((280 - logo.width) // 2, 5))
    save(gate, "livearea/contents/startup.png")

    save(tex["splash"].convert("RGB").resize((1088, 544), lz).crop((64, 0, 1024, 544)), "pic0.png")
    shutil.copy(ROOT / "sce_sys/livearea/contents/template.xml", OUT / "livearea/contents/template.xml")


main()
