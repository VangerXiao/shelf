#!/usr/bin/env python3
"""Generate the small white glyph PNGs used by the Shelf UI chrome.

The Material Icons font (assets/icons-src) supplies the glyphs; the output
directory is the card's assets/ folder.
"""
import os
import sys

from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
FONT = os.path.join(HERE, "..", "assets", "icons-src", "MaterialIcons-Regular.ttf")
CODEPOINTS = os.path.join(HERE, "..", "assets", "icons-src", "codepoints")


def load_points():
    points = {}
    with open(CODEPOINTS, encoding="utf-8") as f:
        for line in f:
            parts = line.split()
            if len(parts) == 2:
                points[parts[0]] = int(parts[1], 16)
    return points


def make_icon(points, name, size, glyph_px, out_dir):
    img = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    f = ImageFont.truetype(FONT, glyph_px)
    ch = chr(points[name])
    left, top, right, bottom = d.textbbox((0, 0), ch, font=f)
    w, h = right - left, bottom - top
    d.text(((size - w) / 2 - left, (size - h) / 2 - top), ch, font=f,
           fill=(255, 255, 255, 245))
    img.save(os.path.join(out_dir, name + ".png"))


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else "."
    os.makedirs(out, exist_ok=True)
    p = load_points()
    make_icon(p, "power_settings_new", 28, 22, out)
    os.replace(os.path.join(out, "power_settings_new.png"), os.path.join(out, "power.png"))
    make_icon(p, "play_arrow", 48, 30, out)
    os.replace(os.path.join(out, "play_arrow.png"), os.path.join(out, "music_play.png"))
    make_icon(p, "pause", 48, 30, out)
    os.replace(os.path.join(out, "pause.png"), os.path.join(out, "music_pause.png"))
    make_icon(p, "skip_next", 48, 28, out)
    os.replace(os.path.join(out, "skip_next.png"), os.path.join(out, "music_next.png"))
    make_icon(p, "skip_previous", 48, 28, out)
    os.replace(os.path.join(out, "skip_previous.png"), os.path.join(out, "music_prev.png"))
    print("assets written to", out)


if __name__ == "__main__":
    main()
