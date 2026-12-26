"""Turns the app icon into the panels' start-up logo: include/splash_logo.h, 16-bit (RGB565) pixels on the panels'
background colour, in two sizes. Run after changing src-tauri/icons/icon.png: python3 tools/splash_logo.py"""
from pathlib import Path
from PIL import Image

here = Path(__file__).resolve().parent.parent
icon = Image.open(here / "../../src-tauri/icons/icon.png").convert("RGBA")
# The art sits in the middle 824/1024 of the icon; crop to it so the logo fills its box.
w = icon.width
icon = icon.crop((w * 100 // 1024, w * 100 // 1024, w * 924 // 1024, w * 924 // 1024))
back = (0x0B, 0x0E, 0x13, 255)

def rgb565(size):
    im = Image.new("RGBA", (size, size), back)
    im.alpha_composite(icon.resize((size, size), Image.LANCZOS))
    out = []
    for r, g, b, _ in im.getdata():
        out.append(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3))
    return out

lines = ["// Made by tools/splash_logo.py from the app icon. Do not edit by hand.", "#pragma once", "#include <stdint.h>", ""]
for size in (120, 88):
    data = rgb565(size)
    lines.append(f"static const int SPLASH_{size} = {size};")
    lines.append(f"static const uint16_t SPLASH_LOGO_{size}[{size * size}] = {{")
    for i in range(0, len(data), 16):
        lines.append("  " + ", ".join(f"0x{v:04X}" for v in data[i:i + 16]) + ",")
    lines.append("};")
    lines.append("")
(here / "include/splash_logo.h").write_text("\n".join(lines))
print("include/splash_logo.h written")
