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

## Audio

`shelfd` is a separate background process started by the boot stub. It owns
ALSA (card 0 / device 0 via tinyalsa, S16_LE stereo) and plays the files under
`/opt/shelf/music` (WAV, FLAC and MP3 through dr_libs). The UI talks to it with
a FIFO and two small files on tmpfs:

- `/tmp/shelfd.fifo` — commands (`play [n]`, `toggle`, `pause`, `resume`,
  `stop`, `next`, `prev`, `quit`)
- `/tmp/shelfd.state` — current state, rewritten every 250 ms
- `/tmp/shelfd.list` — the sorted track list

The Music app lists the tracks, highlights the current one and provides
previous / play-pause / next controls. Playback continues when the app view is
closed and the launcher returns home.

On the R1 the codec volume is driven through `Left Playback Volume` and
`Right Playback Volume` (raw 49 for the 60% point). If those controls are not
present the daemon falls back to a 50% software gain. The R1 has no speaker:
wired headphones (or a Bluetooth output) are required to hear anything.

## Status

Launcher and basic audio: the home grid and app transition work on the device;
the background audio service, WAV/FLAC/MP3 decoding and the Music app are
implemented and tested on a host build with a null sink, but still need their
first real-device sound test. The next pieces are the external app protocol
(fork/exec, framebuffer and input hand-over), persisting the icon order, a
real library (tags, cover art, the card's Music folder) and volume/seek.
