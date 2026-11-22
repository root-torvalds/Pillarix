#!/usr/bin/env python3
"""
Конвертер SVG/PNG -> C-массив (.h) или бинарная иконка (.bin, PICN + ARGB) для Pillarix DE.
"""
import subprocess, sys, tempfile, os, struct
from PIL import Image

if len(sys.argv) < 3:
    print("Usage: svg_to_icon.py <input.svg|png> <output.h|output.bin> [width=44] [height=44]")
    sys.exit(1)

src_path = sys.argv[1]
out_path = sys.argv[2]
w = int(sys.argv[3]) if len(sys.argv) > 3 else (46 if out_path.endswith(".h") else 44)
h = int(sys.argv[4]) if len(sys.argv) > 4 else (54 if out_path.endswith(".h") else 44)

tmp_png = None
try:
    if src_path.lower().endswith(".svg"):
        with tempfile.NamedTemporaryFile(suffix=".png", delete=False) as tmp:
            tmp_png = tmp.name
        try:
            subprocess.run(["rsvg-convert", "-w", str(w * 4), "-h", str(h * 4), "--keep-aspect-ratio", src_path, "-o", tmp_png], check=True)
        except FileNotFoundError:
            subprocess.run(["magick", "-background", "none", src_path, "-resize", f"{w*4}x{h*4}", tmp_png], check=True)
        img_path = tmp_png
    else:
        img_path = src_path

    src = Image.open(img_path).convert("RGBA")
    src.thumbnail((w, h), Image.LANCZOS)
    canvas = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    ox = (w - src.width) // 2
    oy = (h - src.height) // 2
    canvas.paste(src, (ox, oy), src)
    pixels = list(canvas.getdata())
finally:
    if tmp_png and os.path.exists(tmp_png):
        os.remove(tmp_png)

argb_vals = [(a << 24) | (r << 16) | (g << 8) | b for (r, g, b, a) in pixels]

if out_path.endswith(".bin"):
    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    with open(out_path, "wb") as f:
        f.write(struct.pack("<4sHH", b"PICN", w, h))
        f.write(struct.pack(f"<{len(argb_vals)}I", *argb_vals))
    print(f"Generated {out_path} ({w}x{h}, {8 + len(argb_vals)*4} bytes)")
else:
    with open(out_path, "w") as f:
        f.write("#pragma once\n#include <stdint.h>\n")
        f.write(f"#define PILLARIX_ICON_W {w}\n")
        f.write(f"#define PILLARIX_ICON_H {h}\n")
        f.write("#define PILLARIX_ICON_CUSTOM 1\n\n")
        f.write(f"static const uint32_t pillarix_start_icon[{w * h}] = {{\n")
        for i, val in enumerate(argb_vals):
            f.write(f"0x{val:08X}" + (",\n" if i % 8 == 7 else ", "))
        f.write("};\n")
    print(f"Generated {out_path} ({w}x{h}, {len(argb_vals)*4} bytes)")
