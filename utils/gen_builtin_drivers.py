#!/usr/bin/env python3
"""Generate build/builtin_drivers.h from compiled user-space driver .plx binaries."""
import os
import sys

DRIVERS = [
    ("ide_drv", "build/ide_drv.plx"),
    ("virtio_drv", "build/virtio_drv.plx"),
]

def main():
    os.makedirs("build", exist_ok=True)
    out_path = "build/builtin_drivers.h"
    with open(out_path, "w") as f:
        f.write("#pragma once\n#include <stdint.h>\n\n")
        for name, path in DRIVERS:
            if os.path.exists(path):
                data = open(path, "rb").read()
                f.write(f"#define HAS_BUILTIN_{name.upper()} 1\n")
                f.write(f"static const uint8_t builtin_{name}_plx[] = {{\n")
                for i in range(0, len(data), 16):
                    chunk = ", ".join(f"0x{b:02X}" for b in data[i:i+16])
                    f.write(f"    {chunk},\n")
                f.write("};\n")
                f.write(f"static const int builtin_{name}_len = {len(data)};\n\n")
            else:
                f.write(f"#define HAS_BUILTIN_{name.upper()} 0\n")
                f.write(f"static const uint8_t builtin_{name}_plx[] = {{0}};\n")
                f.write(f"static const int builtin_{name}_len = 0;\n\n")
    print(f"Generated {out_path}")

if __name__ == "__main__":
    main()
