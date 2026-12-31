#!/usr/bin/env python3
"""Build the demo app folders for the Shelf spike.

Each app is a directory with app.json + icon.png, which is exactly what the
launcher scans on the card. The icons are drawn here from the Material Symbols
font (white filled glyph on a coloured rounded tile) so the grid is consistent
with the system icon set without shipping proprietary artwork.
"""
import colorsys
import json
import os
import sys

from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
FONT = os.path.join(HERE, "..", "assets", "icons-src", "MaterialSymbolsOutlined.ttf")
CP = os.path.join(HERE, "..", "assets", "icons-src", "MaterialSymbolsOutlined.codepoints")

APPS = [
    ("music", "音乐", "music_note", "#4A7BF7", 1),
    ("photos", "图库", "photo_library", "#E86A5A", 2),
    ("video", "视频", "video_library", "#E0663C", 3),
    ("clock", "时钟", "schedule", "#2FA37E", 4),
    ("settings", "设置", "settings", "#6B7385", 5),
    ("files", "文件", "folder", "#E0A23C", 6),
    ("calculator", "计算器", "calculate", "#9B6BE8", 7),
    ("notes", "记事", "edit_note", "#D9A441", 8),
    ("weather", "天气", "wb_sunny", "#39A0C8", 9),
    ("calendar", "日历", "calendar_today", "#D95F8A", 10),
    ("recorder", "录音机", "mic", "#C0564F", 11),
    ("books", "电子书", "menu_book", "#6BA84C", 12),
    ("games", "游戏", "sports_esports", "#7D5BE0", 13),
    ("radio", "收音机", "radio", "#E0783C", 14),
    ("podcast", "播客", "podcasts", "#A35BD6", 15),
    ("store", "应用商店", "storefront", "#4E9A6A", 16),
    ("browser", "浏览器", "public", "#3C86C9", 17),
    ("maps", "地图", "map", "#2E9E8F", 18),
    ("health", "健康", "favorite", "#E05A7A", 19),
    ("downloads", "下载", "download", "#5C7C99", 20),
    ("timer", "计时器", "timer", "#B85C3C", 21),
    ("notif_demo", "通知测试", "notifications", "#5B6CC9", 22),
]

ICON = 84
SCALE = 4


def hex_rgb(value):
    value = value.lstrip("#")
    return tuple(int(value[i:i + 2], 16) for i in (0, 2, 4))


def lighten(rgb, amount):
    r, g, b = [c / 255.0 for c in rgb]
    h, l, s = colorsys.rgb_to_hls(r, g, b)
    l = min(1.0, l + amount)
    return tuple(int(c * 255) for c in colorsys.hls_to_rgb(h, l, s))


def darken(rgb, amount):
    r, g, b = [c / 255.0 for c in rgb]
    h, l, s = colorsys.rgb_to_hls(r, g, b)
    l = max(0.0, l - amount)
    return tuple(int(c * 255) for c in colorsys.hls_to_rgb(h, l, s))


def make_icon(base_hex, glyph_codepoint):
    size = ICON * SCALE
    base = hex_rgb(base_hex)
    top = lighten(base, 0.10)
    bottom = darken(base, 0.18)

    grad = Image.new("RGB", (size, size))
    d = ImageDraw.Draw(grad)
    for y in range(size):
        t = y / (size - 1)
        c = tuple(int(top[i] * (1 - t) + bottom[i] * t) for i in range(3))
        d.line([(0, y), (size, y)], fill=c)

    radius = int(size * 0.235)
    mask = Image.new("L", (size, size), 0)
    ImageDraw.Draw(mask).rounded_rectangle([0, 0, size - 1, size - 1], radius=radius, fill=255)

    img = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    img.paste(grad, (0, 0), mask)

    glyph = ImageFont.truetype(FONT, int(size * 0.56))
    # Material Symbols axes: FILL, GRAD, opsz, wght.  Launcher icons use the
    # filled app-identity style, while system action icons stay outlined.
    glyph.set_variation_by_axes([1.0, 0.0, 48.0, 500.0])
    d2 = ImageDraw.Draw(img)
    left, top_, right, bottom_ = d2.textbbox((0, 0), glyph_codepoint, font=glyph)
    w, h = right - left, bottom_ - top_
    d2.text(((size - w) / 2 - left, (size - h) / 2 - top_), glyph_codepoint,
            font=glyph, fill=(255, 255, 255, 245))

    return img.resize((ICON, ICON), Image.LANCZOS)


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else "apps"
    only = sys.argv[2] if len(sys.argv) > 2 else None
    with open(CP, encoding="utf-8") as f:
        points = {}
        for line in f:
            parts = line.split()
            if len(parts) == 2:
                points[parts[0]] = int(parts[1], 16)
    os.makedirs(out, exist_ok=True)
    for app_id, name, glyph, color, order in APPS:
        if only and app_id != only:
            continue
        folder = os.path.join(out, app_id)
        os.makedirs(folder, exist_ok=True)
        make_icon(color, chr(points[glyph])).save(os.path.join(folder, "icon.png"))
        with open(os.path.join(folder, "app.json"), "w", encoding="utf-8") as f:
            json.dump({
                "id": app_id,
                "name": name,
                "exec": app_id,
                "icon": "icon.png",
                "order": order,
                "color": color,
            }, f, ensure_ascii=False, indent=2)
        print("  ", app_id, name)
    print("apps written to", out)


if __name__ == "__main__":
    main()
