# Shelf

A phone-style launcher / app shell for the HiBy R1, running on the stock 4.4.94
kernel and its drivers. This is a local prototype: it is not part of the public
five-system Mutiboot release.

## What runs where

```
TF card (.Firmware/shelf/)                device
  rootfs.squashfs   ── mounted by hook ──→ /   (stub + empty dirs only, ~53 KB)
  shelf             ── bind ─────────────→ /opt/shelf/shelf  (copied to /tmp, executed)
  assets/           ── same bind ────────→ /opt/shelf/assets/
  apps/<id>/        ── same bind ────────→ /opt/shelf/apps/
  debug (optional)                        shows fps/RSS in the status bar
```

The multi-boot hook (`S20switch`, in the compas-player repo, local branch
`shelf`) mounts the squashfs, binds the card directory over `/opt/shelf` and
runs the stub as `/linuxrc`. The stub mounts a tmpfs on `/tmp`, copies the UI
binary there and executes it. Only a handful of card files need to change while
iterating; neither a new UPT nor a reflash is required after the first one.

## UI

- LVGL 9.5 with the framebuffer double-buffer patch from the Compas tree.
- 480x800, RGB565, 4x4 app grid with two pages and a dock.
- Long-press a grid icon and drag to reorder it on the same page.
- Tap an icon: it zooms to full screen, then a demo app view opens. Tap the Home
  pill or swipe up to go back.
- The status-bar power control writes `stock` to the next-boot marker before
  rebooting (short press) or powering off (long press).
- Apps are folders under `/opt/shelf/apps`: `app.json` + an icon image. The
  current build shows an in-process placeholder; running external binaries is
  the next step.

## Dependencies

- LVGL v9.5.0 with the Compas framebuffer/evdev patches, placed in `lvgl/`
  beside the Makefile (not vendored here).
- `src/cjson` (MIT) for manifest parsing.
- `assets/icons-src/` holds the Material Icons font and its Apache-2.0 license,
  used only by `tools/make_demo_apps.py` to draw the demo icons.
- The UI font is a Noto Sans CJK subset on the card (`assets/fonts/ui.ttf`);
  it is not stored in this repository.

## Build

Inside the build container, with the LVGL tree staged at `lvgl/`:

```sh
make host      # host preview into build_host/shelf_host
make target    # cross-compile for R1 (mipsel-linux-musl, static, no-pie)
```

The host preview reads `SHELF_ROOT` and writes `home.raw`, `page2.raw` and
`app.raw` (480x800 RGB565) for inspection with a small converter.

The card image is built by `D:\r1fw\build-scripts\build_shelf_image.sh`; the
card is installed by `D:\r1fw\build-scripts\install_shelf.ps1`.

## Status

Spike / layout validation. The next pieces are an external app protocol
(fork/exec, framebuffer and input hand-over, host snapshot for transitions),
persisting the icon order, and connecting the music engine.
