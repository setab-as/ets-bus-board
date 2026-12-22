"""Makes bus_board/smooth_fonts.h: smooth-edged FreeSans letters for the new theme.

Only needed to change sizes or characters. Needs Pillow and the FreeSans .ttf files
(GNU FreeFont):  python make_fonts.py <folder with FreeSans.ttf and FreeSansBold.ttf>

Each letter is stored in flash with 16 shades (4 bits per pixel), so the fonts use no RAM.
"""
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ASCII = "".join(map(chr, range(32, 127)))
FONTS = [  # name, bold, pixel size, characters
    ("R12", 0, 12, ASCII), ("B12", 1, 12, ASCII), ("R13", 0, 13, ASCII), ("B13", 1, 13, ASCII),
    ("R15", 0, 15, ASCII), ("B15", 1, 15, ASCII), ("B16", 1, 16, ASCII), ("R17", 0, 17, ASCII),
    ("B17", 1, 17, ASCII), ("B20", 1, 20, ASCII), ("R42", 0, 42, "-0123456789"),
    ("B44", 1, 44, "0123456789:"), ("B62", 1, 62, "-0123456789Deu"), ("R80", 0, 80, "0123456789:"),
]
SS = 4  # draw big, then average down: smooth edges without squashed shapes


def main():
    folder = Path(sys.argv[1])
    out = ["// Made by firmware/make_fonts.py from GNU FreeSans. Don't edit by hand.", "#pragma once", '#include "types.h"', ""]
    total = 0
    for name, bold, size, chars in FONTS:
        ttf = ImageFont.truetype(str(folder / ("FreeSansBold.ttf" if bold else "FreeSans.ttf")), size * SS)
        data, glyphs = bytearray(), []
        for ch in chars:
            x0, y0, x1, y1 = ttf.getbbox(ch, anchor="ls")
            left, top = x0 // SS, y0 // SS
            w, h = -(-x1 // SS) - left, -(-y1 // SS) - top
            if ch == " " or w <= 0 or h <= 0:
                left = top = w = h = 0
            nibbles = []
            if w:
                im = Image.new("L", (w * SS, h * SS))
                ImageDraw.Draw(im).text((-left * SS, -top * SS), ch, font=ttf, fill=255, anchor="ls")
                nibbles = [(v * 15 + 127) // 255 for v in im.resize((w, h), Image.BOX).tobytes()]
            if len(nibbles) % 2:
                nibbles.append(0)
            glyphs.append((len(data), w, h, left, top, round(ttf.getlength(ch) * 16 / SS)))
            data += bytes(a << 4 | b for a, b in zip(nibbles[::2], nibbles[1::2]))
        assert len(data) < 65536
        out.append(f"static const uint8_t {name}_bits[] = {{")
        out += ["  " + ",".join(map(str, data[i:i + 40])) + "," for i in range(0, len(data), 40)]
        out.append("};")
        out.append(f"static const SmoothGlyph {name}_glyphs[] = {{")
        out += ["  " + " ".join("{%d,%d,%d,%d,%d,%d}," % g for g in glyphs[i:i + 6]) for i in range(0, len(glyphs), 6)]
        out.append("};")
        table = "nullptr" if chars == ASCII else '"' + chars + '"'
        out.append(f"static const SmoothFont {name} = {{{name}_bits, {name}_glyphs, {table}, {len(chars)}}};\n")
        total += len(data) + 10 * len(glyphs)
    target = Path(__file__).parent / "bus_board" / "smooth_fonts.h"
    target.write_text("\n".join(out), encoding="ascii", newline="\n")
    print(f"{target}: about {total / 1024:.0f} KB of flash")


main()
