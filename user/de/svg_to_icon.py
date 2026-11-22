#!/usr/bin/env python3
"""
Конвертер SVG -> C-массив (46x54 0xAARRGGBB) для меню Пуск Pillarix DE.
Сохраняет пропорции SVG (без сплющивания), центрируя на холсте WxH.
"""
import subprocess, sys, tempfile, os
from PIL import Image

if len(sys.argv) < 3:
    print("Usage: svg_to_icon.py <input.svg> <output.h> [width=46] [height=54]")
    sys.exit(1)

svg_path = sys.argv[1]
out_h = sys.argv[2]
w = int(sys.argv[3]) if len(sys.argv) > 3 else 46
h = int(sys.argv[4]) if len(sys.argv) > 4 else 54

with tempfile.NamedTemporaryFile(suffix=".png", delete=False) as tmp:
    png_path = tmp.name

try:
    try:
        subprocess.run(["rsvg-convert", "-w", str(w * 4), "-h", str(h * 4), "--keep-aspect-ratio", svg_path, "-o", png_path], check=True)
    except FileNotFoundError:
        subprocess.run(["magick", "-background", "none", svg_path, "-resize", f"{w*4}x{h*4}", png_path], check=True)

    src = Image.open(png_path).convert("RGBA")
    src.thumbnail((w, h), Image.LANCZOS)
    canvas = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    ox = (w - src.width) // 2
    oy = (h - src.height) // 2
    canvas.paste(src, (ox, oy), src)
    pixels = list(canvas.getdata())
finally:
    if os.path.exists(png_path):
        os.remove(png_path)

with open(out_h, "w") as f:
    f.write("#pragma once\n#include <stdint.h>\n")
    f.write(f"#define PILLARIX_ICON_W {w}\n")
    f.write(f"#define PILLARIX_ICON_H {h}\n")
    f.write("#define PILLARIX_ICON_CUSTOM 1\n\n")
    f.write(f"static const uint32_t pillarix_start_icon[{w * h}] = {{\n")
    for i, (r, g, b, a) in enumerate(pixels):
        val = (a << 24) | (r << 16) | (g << 8) | b
        f.write(f"0x{val:08X}" + (",\n" if i % 8 == 7 else ", "))
    f.write("};\n")

print(f"Generated {out_h} ({w}x{h}, {len(pixels)*4} bytes)")
