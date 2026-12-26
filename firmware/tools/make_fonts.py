#!/usr/bin/env python3
"""Turns the typeface and the icons into include/fonts_generated.h (smooth VLW fonts for LovyanGFX).

Only needed after changing ICONS or the sizes:  python3 firmware/tools/make_fonts.py   (needs Pillow)
To add an icon: pick one at https://fonts.google.com/icons, add it to ICONS with its code point, and download a new
subset of the font that contains it (the family=...&icon_names=... address is in the README, "For developers").
"""
import struct
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

HERE = Path(__file__).resolve().parent
TEXT, SYMBOLS = HERE / "fonts/Inter-SemiBold.ttf", HERE / "fonts/MaterialSymbols-subset.ttf"
LATIN = [chr(c) for c in range(0x21, 0x7F)] + [chr(c) for c in range(0xA1, 0x100) if c != 0xAD]

# name in config.json -> code point in Material Symbols
ICONS = {
    "bulb": 0xE0F0, "half": 0xE1AE, "bulb_off": 0xE9B8, "blackout": 0xE8F5, "sun": 0xE518, "moon": 0xEF44,
    "contrast": 0xEB37, "flare": 0xE3E4, "spotlight": 0xE25F, "power": 0xE8AC, "door": 0xEFFD, "people": 0xF233,
    "community": 0xF8D9, "music": 0xE405, "piano": 0xE521, "mic": 0xE029, "announce": 0xEF49, "book": 0xEA19,
    "pray": 0xF5ED, "church": 0xEAAE, "heart": 0xE87D, "star": 0xE838, "celebrate": 0xEA65, "theater": 0xEA66,
    "video": 0xE04B, "water": 0xE798, "fire": 0xEF55, "snow": 0xEB3B, "palette": 0xE40A, "coffee": 0xEFEF,
    "home": 0xE88A, "event": 0xE878, "play": 0xE037, "pause": 0xE034, "stop": 0xE047,
}
SYSTEM_ICONS = {"check": 0xE86C, "warning": 0xE000}  # used by the panel itself

FONTS = [  # name, file, pixels, characters
    ("TEXT_13", TEXT, 13, LATIN), ("TEXT_15", TEXT, 15, LATIN), ("TEXT_16", TEXT, 16, LATIN), ("TEXT_17", TEXT, 17, LATIN),
    ("TEXT_19", TEXT, 19, LATIN), ("TEXT_21", TEXT, 21, LATIN),
    ("ICONS_28", SYMBOLS, 28, None), ("ICONS_48", SYMBOLS, 48, None),
]


def vlw(path, size, chars):
    font = ImageFont.truetype(str(path), size)
    if chars is None:
        chars = [chr(c) for c in sorted({*ICONS.values(), *SYSTEM_ICONS.values()})]
        empty = bytes(font.getmask("\uffff"))  # what the font draws for a character it does not have
        missing = [f"0x{ord(c):X}" for c in chars if bytes(font.getmask(c)) == empty]
        if missing:
            raise SystemExit(f"not in {path.name}: {missing}")
    table, bitmaps = b"", b""
    for ch in sorted(chars):
        box = font.getbbox(ch, anchor="ls")
        w, h = max(box[2] - box[0], 1), max(box[3] - box[1], 1)
        glyph = Image.new("L", (w, h), 0)
        ImageDraw.Draw(glyph).text((-box[0], -box[1]), ch, font=font, fill=255, anchor="ls")
        table += struct.pack(">7i", ord(ch), h, w, round(font.getlength(ch)), -box[1], box[0], 0)
        bitmaps += glyph.tobytes()
    top, bottom = font.getbbox("d", anchor="ls"), font.getbbox("p", anchor="ls")
    ascent, descent = (-top[1], bottom[3]) if path == TEXT else (size, 0)
    return struct.pack(">6i", len(chars), 11, size, 0, ascent, descent) + table + bitmaps


def main():
    out = ["// Made by tools/make_fonts.py; do not edit.", "#pragma once", "#include <stdint.h>", ""]
    for name, path, size, chars in FONTS:
        data = vlw(path, size, chars)
        out.append(f"static const uint8_t {name}[{len(data)}] = {{")
        out += [",".join(map(str, data[i:i + 40])) + "," for i in range(0, len(data), 40)]
        out.append("};")
        print(name, len(data), "bytes")
    out += ["", "struct IconName {", "  const char *name;", "  uint16_t code;", "};", "static const IconName ICON_NAMES[] = {"]
    out += [f'    {{"{n}", 0x{c:X}}},' for n, c in ICONS.items()]
    out += ["};"] + [f"static const uint16_t ICON_{n.upper()} = 0x{c:X};" for n, c in SYSTEM_ICONS.items()]
    (HERE.parent / "include/fonts_generated.h").write_text("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
