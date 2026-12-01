#!/usr/bin/env python3
"""Calandria MK2 boot logo for the 128x64 OLED (BaseUI's OEM screen), from the CalandriApp mark.

Reuses the MK1 rasterizer (../../calandria_mk1_epaper/tools/calandriapp_logo.py) at OLED size, with
1-pixel strokes, and writes "CALANDRIA" under it in a 5x7 pixel font. On the OLED a 1 bit is a lit pixel.

BaseUI (128x64 = low resolution) centers the bitmap and writes the region (top left) and the version and
short name (top right) over the top 26 rows, so the bitmap is 56 wide and its drawing starts at screen row
16: below the yellow band of the bicolor 0.96" OLEDs, which keeps the status text.

Prints the #defines for variant.h and writes a x4 preview of the whole screen.
Usage, from the repo root:
  python variants/esp32s3/calandria_mk2/tools/oled_logo.py %USERPROFILE%/Downloads/calandriapp-marca.svg
Requires: pip install pillow
"""
import argparse
import sys
from pathlib import Path

from PIL import Image, ImageDraw

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "calandria_mk1_epaper" / "tools"))
import calandriapp_logo as mk1  # noqa: E402

W, H = 56, 62  # bitmap; BaseUI puts it at x = (128 - W) / 2, y = (64 - H) / 2 + 2
SCREEN_Y = (64 - H) // 2 + 2
TOP = 16 - SCREEN_Y  # first bitmap row in the blue zone
MARK_H = 36
TEXT = "CALANDRIA"

# 5x7 capitals, rows top to bottom, '#' = lit
GLYPHS = {
    "C": [" ### ", "#   #", "#    ", "#    ", "#    ", "#   #", " ### "],
    "A": [" ### ", "#   #", "#   #", "#####", "#   #", "#   #", "#   #"],
    "L": ["#    ", "#    ", "#    ", "#    ", "#    ", "#    ", "#####"],
    "N": ["#   #", "##  #", "# # #", "#  ##", "#   #", "#   #", "#   #"],
    "D": ["#### ", "#   #", "#   #", "#   #", "#   #", "#   #", "#### "],
    "R": ["#### ", "#   #", "#   #", "#### ", "# #  ", "#  # ", "#   #"],
    "I": ["###", " # ", " # ", " # ", " # ", " # ", "###"],
}


def mark(svg):
    mk1.LOGO_H = MARK_H
    mk1.LOGO_W = round(MARK_H * 172 / 144 / 2) * 2 + 2
    mk1.MARGIN = 0
    mk1.OUTLINE_W, mk1.EDGE_W = 1.3, 1.0
    mk1.NODE_D, mk1.EYE_D, mk1.EYE_DOT_D, mk1.EYE_HALO = 2.6, 6.0, 2.0, 1.0
    mk1.THRESHOLD = 0.4
    return mk1.render_logo(svg)


def build(svg):
    img = Image.new("1", (W, H), 0)
    m = mark(svg)
    img.paste(m, ((W - m.width) // 2, TOP))
    px = img.load()
    text_w = sum(len(GLYPHS[c][0]) + 1 for c in TEXT) - 1
    x, y = (W - text_w) // 2, TOP + MARK_H + 3
    for c in TEXT:
        for r, row in enumerate(GLYPHS[c]):
            for k, ch in enumerate(row):
                if ch == "#":
                    px[x + k, y + r] = 1
        x += len(GLYPHS[c][0]) + 1
    if y + 7 > H:
        sys.exit("does not fit")
    return img


def preview(img, path):
    yellow, blue, off = (255, 213, 74), (69, 184, 255), (8, 10, 14)
    scr = Image.new("RGB", (128, 64), off)
    d = ImageDraw.Draw(scr)
    d.text((0, 0), "AR", fill=yellow)  # stand-ins for BaseUI's region / version / short name
    d.text((98, 0), "2.8.3", fill=yellow)
    d.text((104, 12), "MC4", fill=yellow)
    ox, oy = (128 - W) // 2, SCREEN_Y
    p = img.load()
    for yy in range(H):
        for xx in range(W):
            if p[xx, yy]:
                scr.putpixel((ox + xx, oy + yy), yellow if oy + yy < 16 else blue)
    scr.resize((512, 256), Image.Resampling.NEAREST).save(path)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("svg")
    ap.add_argument("--preview", default="calandria-mk2-arranque.png")
    a = ap.parse_args()
    img = build(a.svg)
    preview(img, a.preview)
    data = ", ".join(f"0x{b:02X}" for b in mk1.to_xbm_bytes(img))
    print(f"#define USERPREFS_OEM_IMAGE_WIDTH {W}")
    print(f"#define USERPREFS_OEM_IMAGE_HEIGHT {H}")
    print(f"#define USERPREFS_OEM_IMAGE_DATA {{{data}}}")


if __name__ == "__main__":
    main()
