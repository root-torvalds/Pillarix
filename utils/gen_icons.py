#!/usr/bin/env python3
"""
Генератор стандартных сглаженных .bin иконок (формат PICN + ARGB) в build/icons/.
Не требует сторонних библиотек.
"""
import math, os, struct

OUT_DIR = "build/icons"

def blend(dst, r, g, b, a):
    if a <= 0:
        return dst
    da, dr, dg, db = (dst >> 24) & 0xFF, (dst >> 16) & 0xFF, (dst >> 8) & 0xFF, dst & 0xFF
    if a >= 255:
        return (255 << 24) | (r << 16) | (g << 8) | b
    fa = a / 255.0
    fda = da / 255.0
    out_a = fa + fda * (1.0 - fa)
    if out_a <= 1e-6:
        return 0
    or_ = int((r * fa + dr * fda * (1.0 - fa)) / out_a)
    og_ = int((g * fa + dg * fda * (1.0 - fa)) / out_a)
    ob_ = int((b * fa + db * fda * (1.0 - fa)) / out_a)
    oa_ = int(out_a * 255.0 + 0.5)
    return (min(255, oa_) << 24) | (min(255, or_) << 16) | (min(255, og_) << 8) | min(255, ob_)

class Canvas:
    def __init__(self, w=44, h=44):
        self.w = w
        self.h = h
        self.px = [0] * (w * h)

    def put(self, x, y, r, g, b, a):
        if 0 <= x < self.w and 0 <= y < self.h:
            self.px[y * self.w + x] = blend(self.px[y * self.w + x], r, g, b, int(a))

    def fill_round_rect(self, x, y, w, h, rad, col):
        r, g, b, a = col
        for py in range(max(0, int(y) - 1), min(self.h, int(y + h) + 2)):
            for px in range(max(0, int(x) - 1), min(self.w, int(x + w) + 2)):
                cx = max(x + rad, min(px, x + w - 1 - rad))
                cy = max(y + rad, min(py, y + h - 1 - rad))
                dist = math.hypot(px - cx, py - cy) - rad
                if dist <= -0.5:
                    self.put(px, py, r, g, b, a)
                elif dist < 0.5:
                    self.put(px, py, r, g, b, a * (0.5 - dist))

    def fill_circle(self, cx, cy, rad, col):
        r, g, b, a = col
        for py in range(max(0, int(cy - rad) - 1), min(self.h, int(cy + rad) + 2)):
            for px in range(max(0, int(cx - rad) - 1), min(self.w, int(cx + rad) + 2)):
                dist = math.hypot(px - cx, py - cy) - rad
                if dist <= -0.5:
                    self.put(px, py, r, g, b, a)
                elif dist < 0.5:
                    self.put(px, py, r, g, b, a * (0.5 - dist))

    def save(self, name):
        os.makedirs(OUT_DIR, exist_ok=True)
        path = os.path.join(OUT_DIR, f"{name}.bin")
        with open(path, "wb") as f:
            f.write(struct.pack("<4sHH", b"PICN", self.w, self.h))
            f.write(struct.pack(f"<{len(self.px)}I", *self.px))
        print(f"Created {path} ({self.w}x{self.h})")

def make_files():
    c = Canvas()
    c.fill_round_rect(2, 2, 40, 40, 10, (46, 134, 222, 255))
    c.fill_round_rect(8, 10, 14, 7, 3, (164, 212, 255, 255))
    c.fill_round_rect(8, 13, 28, 21, 4, (116, 185, 255, 255))
    c.save("files")

def make_mon():
    c = Canvas()
    c.fill_round_rect(2, 2, 40, 40, 10, (34, 42, 58, 255))
    c.fill_round_rect(9, 26, 5, 10, 2, (61, 174, 233, 255))
    c.fill_round_rect(16, 18, 5, 18, 2, (46, 204, 165, 255))
    c.fill_round_rect(23, 22, 5, 14, 2, (154, 108, 255, 255))
    c.fill_round_rect(30, 14, 5, 22, 2, (255, 189, 46, 255))
    c.save("mon")

def make_term():
    c = Canvas()
    c.fill_round_rect(2, 2, 40, 40, 10, (22, 25, 32, 255))
    for i in range(6):
        c.fill_circle(11 + i, 17 + i, 1.3, (80, 250, 123, 255))
        c.fill_circle(11 + i, 27 - i, 1.3, (80, 250, 123, 255))
    c.fill_round_rect(21, 26, 11, 3, 1, (80, 250, 123, 255))
    c.save("term")

def make_settings():
    c = Canvas()
    c.fill_round_rect(2, 2, 40, 40, 10, (72, 82, 104, 255))
    for k in range(8):
        ang = k * math.pi / 4.0
        c.fill_circle(21.5 + math.cos(ang) * 11, 21.5 + math.sin(ang) * 11, 3.0, (220, 228, 240, 255))
    c.fill_circle(21.5, 21.5, 9.5, (220, 228, 240, 255))
    c.fill_circle(21.5, 21.5, 4.5, (72, 82, 104, 255))
    c.save("settings")

def make_about():
    c = Canvas()
    c.fill_round_rect(2, 2, 40, 40, 10, (61, 174, 233, 255))
    c.fill_circle(21.5, 14, 2.5, (255, 255, 255, 255))
    c.fill_round_rect(19, 19, 5, 14, 2, (255, 255, 255, 255))
    c.save("about")

def make_math():
    c = Canvas()
    c.fill_round_rect(2, 2, 40, 40, 10, (142, 68, 173, 255))
    c.fill_round_rect(11, 19, 22, 4, 2, (255, 255, 255, 255))
    c.fill_round_rect(20, 10, 4, 22, 2, (255, 255, 255, 255))
    c.save("math")

def make_default():
    c = Canvas()
    c.fill_round_rect(2, 2, 40, 40, 10, (90, 104, 128, 255))
    c.fill_round_rect(11, 11, 22, 22, 5, (220, 228, 240, 255))
    c.save("default")

if __name__ == "__main__":
    make_files()
    make_mon()
    make_term()
    make_settings()
    make_about()
    make_math()
    make_default()
