#!/usr/bin/env python3
"""Generate neutral placeholder LiveArea art for the repo's sce_sys/.

The real art is extracted from the user's own APK by tools/make_livearea.py
into sce_sys_local/ (git-ignored). These placeholders exist so a fresh clone
builds and installs. All PNGs are 8-bit indexed (palette) with no extra chunks,
otherwise VitaShell rejects the VPK with 0x8010113D.

Run: ~/nfh2/venv/bin/python -I tools/make_placeholder_art.py
"""
import os
import sys

from PIL import Image, ImageDraw

OUT = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "sce_sys")
BG = (24, 28, 40)
FG = (236, 232, 220)
ACCENT = (212, 98, 72)
ACCENT2 = (94, 140, 190)


def save_p(path: str, im: Image.Image) -> None:
    pal = im.convert("RGB").quantize(colors=256)
    assert pal.mode == "P", pal.mode
    pal.save(path, "PNG")
    with Image.open(path) as chk:
        assert chk.mode == "P" and chk.format == "PNG"


def card(w: int, h: int) -> Image.Image:
    im = Image.new("RGB", (w, h), BG)
    d = ImageDraw.Draw(im)
    # subtle diagonal stripes
    step = max(12, w // 28)
    for x in range(-h, w + h, step):
        d.line([(x, h), (x + h, 0)], fill=(30, 35, 50), width=max(2, step // 4))
    # simple house glyph on the left
    s = min(w, h) // 4
    cx, cy = s + s // 2, h // 2
    d.polygon([(cx - s * 3 // 4, cy), (cx, cy - s * 3 // 4), (cx + s * 3 // 4, cy)], fill=ACCENT)
    d.rectangle([cx - s // 2, cy, cx + s // 2, cy + s * 3 // 5], fill=FG)
    d.rectangle([cx - s // 10, cy + s // 5, cx + s // 5, cy + s * 3 // 5], fill=BG)
    # right-side bars (only when there is room beside the glyph)
    bx = cx + s
    x1 = w - max(8, w // 16)
    if x1 > bx + 6:
        bh = max(4, h // 40)
        d.rectangle([bx, cy - s // 2, x1, cy - s // 2 + bh], fill=FG)
        d.rectangle([bx, cy - s // 8, x1, cy - s // 8 + bh], fill=ACCENT2)
        d.rectangle([bx, cy + s // 5, x1, cy + s // 5 + bh], fill=ACCENT2)
    return im


def main() -> int:
    os.makedirs(os.path.join(OUT, "livearea", "contents"), exist_ok=True)
    save_p(os.path.join(OUT, "icon0.png"), card(128, 128))
    save_p(os.path.join(OUT, "livearea", "contents", "bg.png"), card(840, 500))
    save_p(os.path.join(OUT, "livearea", "contents", "startup.png"), card(280, 158))
    template = (
        '<?xml version="1.0" encoding="utf-8"?>\n'
        '<livearea style="a1" version="1.0">\n'
        '  <livearea-background>\n'
        '    <image>bg.png</image>\n'
        '  </livearea-background>\n'
        '  <gate>\n'
        '    <startup-image>startup.png</startup-image>\n'
        '  </gate>\n'
        '</livearea>\n'
    )
    with open(os.path.join(OUT, "livearea", "contents", "template.xml"), "w", newline="\n") as f:
        f.write(template)
    for rel in ("icon0.png", "livearea/contents/bg.png", "livearea/contents/startup.png"):
        p = os.path.join(OUT, rel)
        with Image.open(p) as im:
            print(f"{rel}: {im.size} mode={im.mode} bytes={os.path.getsize(p)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
