#!/usr/bin/env python3
"""Render the UI icon set from the Material Symbols variable font.

The generated PNGs are white, 48 px, and meant to be shown at 24 px (or
scaled down by LVGL).  Outlined is the default style; *_fill variants are
used for selected/active toggle states.
"""
from __future__ import annotations

import os
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "assets" / "icons-src"
OUT = ROOT / "assets" / "icons"

FONT_PATH = SRC / "MaterialSymbolsOutlined.ttf"
CODEPOINTS_PATH = SRC / "MaterialSymbolsOutlined.codepoints"

# Every icon that is rendered into assets/icons. Keep this list explicit so
# the generated set stays reviewable and does not silently grow.
ICONS = [
    "graphic_eq",
    "tune",
    "waves",
    "surround_sound",
    "speaker",
    "balance",
    "groups",
    "palette",
    "queue_music",
    "keyboard",
    "wifi",
    "bluetooth",
    "usb",
    "lock",
    "headphones",
    "music_note",
    "folder",
    "video_library",
    "photo_library",
    "description",
    "image",
    "broken_image",
    "devices",
    "settings",
    "arrow_back",
    "chevron_left",
    "chevron_right",
    "close",
    "search",
    "notifications",
    "play_arrow",
    "pause",
    "power_settings_new",
    "skip_next",
    "skip_previous",
    "gradient",
    "swap_horiz",
    "self_improvement",
    "spatial_audio",
    "brightness_6",
    "volume_up",
    "home",
    "edit",
    "delete",
    "delete_sweep",
    "expand_more",
    "expand_less",
    "library_music",
    "album",
    "explore",
    "shuffle",
    "thumb_up",
    "menu",
    "list",
    "note_add",
    "alarm_add",
    "create_new_folder",
    "more_vert",
    "refresh",
    "inventory_2",
    "drag_handle",
    "repeat",
    "repeat_one",
    "trending_flat",
    "favorite",
    "cast",
    "system_update",
]

FILLED = ["thumb_up", "favorite", "wifi", "bluetooth", "notifications", "play_arrow", "pause",
          "skip_previous", "skip_next"]

# Transport & playback bar icons are normalized to a uniform optical bounding
# box (36 px inside 48x48, centered on actual alpha ink) so mode, heart,
# prev/next, and queue sit with identical visual weight and alignment.
OPTICAL_NORMALIZE = {
    "shuffle",
    "repeat",
    "repeat_one",
    "trending_flat",
    "list",
    "favorite",
    "skip_previous",
    "skip_next",
    "play_arrow",
    "pause",
    "more_vert",
    "queue_music",
}

# Material Symbols variable axes: FILL, GRAD, opsz, wght.
AXES_OUTLINED = (0.0, 0.0, 24.0, 400.0)
AXES_FILLED = (1.0, 0.0, 24.0, 400.0)


def load_codepoints() -> dict[str, int]:
    points: dict[str, int] = {}
    with CODEPOINTS_PATH.open(encoding="utf-8") as fh:
        for line in fh:
            parts = line.split()
            if len(parts) == 2:
                points[parts[0]] = int(parts[1], 16)
    return points


def render(font_path: Path, codepoint: int, axes: tuple[float, float, float, float],
           normalize: bool = False) -> Image.Image:
    if normalize:
        font = ImageFont.truetype(str(font_path), 112)
        font.set_variation_by_axes(list(axes))
        hi = Image.new("RGBA", (160, 160), (255, 255, 255, 0))
        draw = ImageDraw.Draw(hi)
        char = chr(codepoint)
        bbox = draw.textbbox((0, 0), char, font=font)
        x = (160 - (bbox[2] - bbox[0])) / 2 - bbox[0]
        y = (160 - (bbox[3] - bbox[1])) / 2 - bbox[1]
        draw.text((x, y), char, font=font, fill=(255, 255, 255, 255))
        ink = hi.getbbox()
        image = Image.new("RGBA", (48, 48), (255, 255, 255, 0))
        if ink:
            crop = hi.crop(ink)
            cw, ch = crop.size
            target = 36.0
            scale = target / float(max(cw, ch))
            nw = max(1, int(round(cw * scale)))
            nh = max(1, int(round(ch * scale)))
            resized = crop.resize((nw, nh), Image.Resampling.LANCZOS)
            ox = (48 - nw) // 2
            oy = (48 - nh) // 2
            image.alpha_composite(resized, (ox, oy))
        return image

    font = ImageFont.truetype(str(font_path), 48)
    font.set_variation_by_axes(list(axes))
    image = Image.new("RGBA", (48, 48), (255, 255, 255, 0))
    draw = ImageDraw.Draw(image)
    char = chr(codepoint)
    bbox = draw.textbbox((0, 0), char, font=font)
    x = (48 - (bbox[2] - bbox[0])) / 2 - bbox[0]
    y = (48 - (bbox[3] - bbox[1])) / 2 - bbox[1]
    draw.text((x, y), char, font=font, fill=(255, 255, 255, 255))
    return image


def main() -> None:
    if not FONT_PATH.exists():
        raise SystemExit(
            f"missing {FONT_PATH}; download MaterialSymbolsOutlined.ttf into assets/icons-src"
        )
    points = load_codepoints()
    missing = [name for name in ICONS if name not in points]
    if missing:
        raise SystemExit("missing Material Symbols names: " + ", ".join(missing))
    OUT.mkdir(parents=True, exist_ok=True)
    for name in ICONS:
        norm = name in OPTICAL_NORMALIZE
        render(FONT_PATH, points[name], AXES_OUTLINED, normalize=norm).save(OUT / f"{name}.png")
        if name in FILLED:
            render(FONT_PATH, points[name], AXES_FILLED, normalize=norm).save(OUT / f"{name}_fill.png")
    print(f"wrote {len(ICONS) + len(FILLED)} icons to {OUT}")


if __name__ == "__main__":
    main()
