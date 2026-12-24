#!/usr/bin/env python3
"""Inspect Compás Now Playing (WPS) XML layouts.

Compás does not use a binary ".wps" format for its player. A player layout is
one LVGL XML <component> with specially named widgets (cover_img, title,
play_btn, ...). This tool checks those layouts against the public widget
contract so a Shelf port can be scoped before the XML engine is integrated.

Usage:
    python tools/compas_wps_check.py PATH [PATH ...] [--json] [--quiet]

PATH may be an XML file or a directory (searched recursively). The script only
uses the Python standard library and never loads or executes layout content.
Exit status is 1 when a layout is missing a required widget or has a required
widget of the wrong type, else 0.
"""

from __future__ import annotations

import argparse
import json
import re
import sys
import xml.etree.ElementTree as ET
from collections import Counter, defaultdict
from dataclasses import dataclass, field
from pathlib import Path

MAX_XML_BYTES = 256 * 1024

# Required roles and the LVGL widget classes Compas accepts.
REQUIRED = {
    "cover_card": None,  # any widget
    "cover_img": {"lv_image"},
    "title": {"lv_label"},
    "play_btn": {"lv_image"},
    "progress_slider": {"lv_slider", "lv_arc"},
}

# Optional roles (name -> accepted widget classes, None means any widget).
OPTIONAL = {
    "seek_style": {"lv_label"},
    "artist": {"lv_label"},
    "album": {"lv_label"},
    "pos_label": {"lv_label"},
    "dur_label": {"lv_label"},
    "song_count": {"lv_label"},
    "format_badge": {"lv_label"},
    "quality_pill": None,
    "favorite_circle": None,
    "favorite_icon": {"lv_image"},
    "order_btn": {"lv_image"},
    "prev_btn": {"lv_image"},
    "next_btn": {"lv_image"},
    "more_btn": {"lv_image"},
    "dismiss_btn": None,
    "overlay_panel": None,
    "background_img": {"lv_image"},
    "volume_slider": {"lv_slider"},
    "lyrics_backdrop": None,
    "lyrics_dim": None,
    "lyrics_area": None,
    "lyrics_active": {"lv_label"},
    "lyrics_toggle": None,
    "cover_thumbnail": {"lv_image"},
    "play_circle": None,
    "transport_color": {"lv_label"},
    "lyrics_marker": None,
    "cover_fade": {"lv_image"},
    "dismiss_icon": {"lv_image"},
    "lyrics_icon": {"lv_image"},
    "panorama_lyrics_dim": None,
}

# Stock image aliases exposed to layouts by Compas (API 17 documentation).
STOCK_IMAGES = {
    "default_cover", "btn_play", "btn_pause", "btn_play_s", "btn_pause_s",
    "btn_prev", "btn_prev_s", "btn_next", "btn_next_s", "ic_more",
    "ic_more_s", "collect_out", "collect_in", "collect_out_s",
    "quality_waveform", "order", "order_s", "loop", "loop_s", "single",
    "single_s", "random", "random_s", "btn_back", "speed", "speed_s",
    "topbar_bg", "bottom_panel", "progress", "progress_bg", "dlna",
}

FONTS = {
    "player_title", "player_meta", "font_16", "font_20", "font_22",
    "font_28", "lv_font_default",
}

TIMELINES = {"screen_enter", "track_change", "lyrics_open", "lyrics_close"}
LAYOUT_SUFFIX = re.compile(r"(?:@|_)(\d+)x(\d+)$")


@dataclass
class LayoutReport:
    path: str
    component: bool = True
    view_count: int = 0
    roles: dict[str, str] = field(default_factory=dict)
    duplicate_roles: list[str] = field(default_factory=list)
    missing_required: list[str] = field(default_factory=list)
    wrong_required_type: list[str] = field(default_factory=list)
    wrong_optional_type: list[str] = field(default_factory=list)
    widget_tags: Counter = field(default_factory=Counter)
    constants: dict[str, str] = field(default_factory=dict)
    timelines: list[str] = field(default_factory=list)
    event_callbacks: list[str] = field(default_factory=list)
    fonts: set[str] = field(default_factory=set)
    images: set[str] = field(default_factory=set)
    style_props: set[str] = field(default_factory=set)
    xml_bytes: int = 0

    @property
    def valid(self) -> bool:
        return (
            self.component
            and self.view_count == 1
            and not self.missing_required
            and not self.wrong_required_type
        )

    def to_json(self) -> dict:
        return {
            "path": self.path,
            "valid": self.valid,
            "component": self.component,
            "view_count": self.view_count,
            "missing_required": self.missing_required,
            "wrong_required_type": self.wrong_required_type,
            "wrong_optional_type": self.wrong_optional_type,
            "duplicate_roles": self.duplicate_roles,
            "widget_tags": dict(self.widget_tags),
            "constants": self.constants,
            "timelines": self.timelines,
            "event_callbacks": self.event_callbacks,
            "fonts": sorted(self.fonts),
            "images": sorted(self.images),
            "style_props": sorted(self.style_props),
            "xml_bytes": self.xml_bytes,
        }


def type_ok(tag: str, accepted: set[str] | None) -> bool:
    return accepted is None or tag in accepted


def analyze_file(path: Path) -> LayoutReport:
    report = LayoutReport(path=str(path))
    report.xml_bytes = path.stat().st_size

    try:
        root = ET.parse(path).getroot()
    except ET.ParseError as err:
        report.component = False
        report.missing_required = [f"XML parse error: {err}"]
        return report

    report.component = root.tag == "component"
    views = list(root.findall("view"))
    report.view_count = len(views)
    if not report.component:
        report.missing_required.append(f"root is <{root.tag}>, expected <component>")
    if report.view_count == 0:
        report.missing_required.append("missing <view>")

    consts = root.find("consts")
    if consts is not None:
        for item in consts:
            name = item.attrib.get("name")
            if name:
                report.constants[name] = item.attrib.get("value", "")

    animations = root.find("animations")
    if animations is not None:
        report.timelines = [
            tl.attrib["name"] for tl in animations.findall("timeline") if tl.attrib.get("name")
        ]

    for view in views:
        for elem in view.iter():
            tag = elem.tag
            report.widget_tags[tag] += 1
            name = elem.attrib.get("name")
            if name:
                if name in report.roles:
                    report.duplicate_roles.append(name)
                report.roles[name] = tag
            if tag == "event_cb":
                callback = elem.attrib.get("callback")
                if callback:
                    report.event_callbacks.append(callback)
            src = elem.attrib.get("src")
            if src and not src.startswith("#") and "/" not in src:
                report.images.add(src)
            font = elem.attrib.get("style_text_font")
            if font:
                report.fonts.add(font)
            report.style_props.update(k for k in elem.attrib if k.startswith("style_"))

    for role, accepted in REQUIRED.items():
        tag = report.roles.get(role)
        if tag is None:
            report.missing_required.append(role)
        elif not type_ok(tag, accepted):
            report.wrong_required_type.append(f"{role}: <{tag}>")

    for role, accepted in OPTIONAL.items():
        tag = report.roles.get(role)
        if tag is not None and not type_ok(tag, accepted):
            report.wrong_optional_type.append(f"{role}: <{tag}>")

    # Unknown font/image aliases are useful warnings, not hard failures: a
    # layout may declare its own <fonts>/<images> or ship a sibling PNG folder.
    return report


def describe(report: LayoutReport, show_details: bool) -> str:
    status = "OK" if report.valid else "INVALID"
    lines = [f"{status}  {report.path}"]
    if show_details:
        lines.append(
            "  roles: "
            + ", ".join(f"{r}=<{t}>" for r, t in sorted(report.roles.items()))
        )
        if report.constants:
            lines.append("  consts: " + ", ".join(f"{k}={v}" for k, v in report.constants.items()))
        lines.append(
            "  timelines: "
            + (", ".join(report.timelines) if report.timelines else "(none)")
            + "  callbacks: "
            + (", ".join(sorted(set(report.event_callbacks))) if report.event_callbacks else "(none)")
        )
        lines.append(
            "  tags: " + ", ".join(f"{k}x{v}" for k, v in report.widget_tags.items())
        )
        if report.images:
            lines.append("  images: " + ", ".join(sorted(report.images)))
        if report.fonts:
            lines.append("  fonts: " + ", ".join(sorted(report.fonts)))
        missing_imgs = sorted(report.images - STOCK_IMAGES)
        if missing_imgs:
            lines.append("  non-stock images (expect sibling PNG folder): " + ", ".join(missing_imgs))
        missing_fonts = sorted(report.fonts - FONTS)
        if missing_fonts:
            lines.append("  non-stock fonts (need own <fonts>): " + ", ".join(missing_fonts))
    if report.missing_required:
        lines.append("  missing required: " + ", ".join(report.missing_required))
    if report.wrong_required_type:
        lines.append("  wrong required type: " + ", ".join(report.wrong_required_type))
    if report.wrong_optional_type and show_details:
        lines.append("  wrong optional type (ignored by Compas): " + ", ".join(report.wrong_optional_type))
    return "\n".join(lines)


def collect(paths: list[Path]) -> list[Path]:
    files: list[Path] = []
    for path in paths:
        if path.is_dir():
            files.extend(sorted(path.rglob("*.xml")))
        elif path.is_file():
            files.append(path)
        else:
            print(f"warning: {path} does not exist", file=sys.stderr)
    return files


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("paths", nargs="+", type=Path, help="XML file(s) or directory(ies) to scan")
    parser.add_argument("--json", action="store_true", help="emit machine-readable JSON")
    parser.add_argument("--quiet", action="store_true", help="print only invalid layouts")
    parser.add_argument("--no-details", action="store_true", help="omit per-layout roles/styles")
    args = parser.parse_args(argv)

    files = collect(args.paths)
    if not files:
        print("No XML files found.", file=sys.stderr)
        return 2

    reports = [analyze_file(path) for path in files]

    if args.json:
        print(json.dumps([r.to_json() for r in reports], ensure_ascii=False, indent=2))
    else:
        for report in reports:
            if args.quiet and report.valid:
                continue
            print(describe(report, show_details=not args.no_details))
            print()

        tags = Counter()
        constants = Counter()
        timelines = Counter()
        styles = Counter()
        for report in reports:
            tags.update(report.widget_tags)
            constants.update(report.constants.keys())
            timelines.update(report.timelines)
            styles.update(report.style_props)

        print("Summary")
        print(f"  layouts: {len(reports)}")
        print(f"  valid layouts: {sum(r.valid for r in reports)}")
        print(f"  with lyrics timelines: {sum('lyrics_open' in r.timelines for r in reports)}")
        print(f"  with event callbacks: {sum(bool(r.event_callbacks) for r in reports)}")
        print(f"  widgets: {', '.join(f'{k}x{v}' for k, v in tags.most_common())}")
        print(f"  constants: {', '.join(f'{k}x{v}' for k, v in sorted(constants.items())) or '(none)'}")
        print(f"  timelines: {', '.join(f'{k}x{v}' for k, v in sorted(timelines.items())) or '(none)'}")
        print(f"  style attributes: {', '.join(f'{k}x{v}' for k, v in styles.most_common())}")

    return 0 if all(r.valid for r in reports) else 1


if __name__ == "__main__":
    raise SystemExit(main())
