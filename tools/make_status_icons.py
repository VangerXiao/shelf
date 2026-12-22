"""Generate the small white status-bar bell used by the notification UI."""
import os
import sys
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
FONT = os.path.join(HERE, "..", "assets", "icons-src", "MaterialIcons-Regular.ttf")
CP = os.path.join(HERE, "..", "assets", "icons-src", "codepoints")


def codepoint(name):
    with open(CP, encoding="utf-8") as f:
        for line in f:
            parts = line.split()
            if len(parts) == 2 and parts[0] == name:
                return int(parts[1], 16)
    raise SystemExit("missing glyph: " + name)


def make_icon(size=28, glyph="notifications"):
    font = ImageFont.truetype(FONT, size - 2)
    ch = chr(codepoint(glyph))
    im = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    box = d.textbbox((0, 0), ch, font=font)
    w = box[2] - box[0]
    h = box[3] - box[1]
    x = (size - w) // 2 - box[0]
    y = (size - h) // 2 - box[1]
    d.text((x, y), ch, font=font, fill=(255, 255, 255, 255))
    return im


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "..", "assets", "notify.png")
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    make_icon().save(out)
    print("wrote", out)


if __name__ == "__main__":
    main()
