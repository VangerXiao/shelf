### This project is still in the prototype development stage and is currently unusable. Some parts that might not be under GPLv3 haven't had their full licenses listed yet. Please wait for me to organize the licenses when the project is finished. Really sorry about that.
# Shelf

A phone-style launcher / app shell for the HiBy R1, running on the stock 4.4.94
kernel and its drivers. This is a local prototype: it is not part of the public
five-system Mutiboot release.

## What runs where

```
TF card (.Firmware/shelf/)                device
  rootfs.squashfs   ── mounted by hook ──→ /   (stub + empty dirs only, ~53 KB)
  shelf             ── bind ─────────────→ /opt/shelf/shelf       (copied to /tmp, executed)
  shelf-audiod      ── same bind ────────→ /opt/shelf/shelf-audiod (system audio service)
  shelf-musicd      ── same bind ────────→ /opt/shelf/shelf-musicd (music service)
  assets/           ── same bind ────────→ /opt/shelf/assets/
  apps/<id>/        ── same bind ────────→ /opt/shelf/apps/
  music/            ── same bind ────────→ /opt/shelf/music/
  music.db          ── same bind ────────→ /opt/shelf/music.db    (library cache)
  audio.cfg         ── same bind ────────→ /opt/shelf/audio.cfg   (EQ settings)
  music.cfg         ── same bind ────────→ /opt/shelf/music.cfg   (queue mode, ReplayGain, last session)
  output.cfg        ── same bind ────────→ /opt/shelf/output.cfg  (output route preference)
  artist.cfg        ── same bind ────────→ /opt/shelf/artist.cfg  (artist splitting settings)
  artist_exceptions.txt ── same bind ────→ /opt/shelf/artist_exceptions.txt (names never split)
  music_ui.cfg      ── same bind ────────→ /opt/shelf/music_ui.cfg (music library/player style)
  debug (optional)                        shows fps/RSS in the status bar
```

The multi-boot hook (`S20switch`, in the compas-player repo, local branch
`shelf`) mounts the squashfs, binds the card directory over `/opt/shelf`, mounts
the whole card at `/card` inside the chroot and runs the stub as `/linuxrc`. The
stub mounts a tmpfs on `/tmp`, copies `shelf`, `shelf-audiod` and `shelf-musicd`
there, starts both daemons (in that order) and executes the UI. Card-only
content changes (apps, music, binaries, rootfs stub) do not need a new UPT; only
the hook/menu do.

## UI

- LVGL 9.5 with the framebuffer double-buffer patch.
- 480x800, RGB565, 4x4 app grid with two pages and a dock.
- Long-press a grid icon and drag to reorder it on the same page.
- Tap an icon: it zooms to full screen, then the app view opens. Swipe up from
  the bottom home pill or the app background to go back; tapping the bottom
  does not dismiss the app.
- Apps are folders under `/opt/shelf/apps`: `app.json` + an icon image.
  `music`, `settings`, `calculator` and `notes` have real in-process views; the
  other demo folders show a placeholder until the external app runtime is added.
- The launcher discovers built-in modules through `shelf_app_api.h`; it does
  not contain app-id branches.
- Sound effects are system settings now: **设置 → 音频 → 音效** owns the 10-band
  graphic EQ, **设置 → 音频 → 参数均衡** the 10-band PEQ, **设置 → 音频 → MSEB**
  the 10-control MSEB tone shaper, and **设置 → 音频 → 音质增强** crossfeed,
  stereo width, fade in/out, Haas surround, perceptual bass and anti-fatigue;
  **设置 → 音频 → 音频输出** owns system volume and output routing (internal / USB
  DAC); **设置 → 音乐与界面 → 播放** selects the ReplayGain mode;
  **设置 → 音乐与界面 → 歌手** configures multi-singer splitting; and
  **设置 → 音乐与界面 → 音乐界面** selects the music library/player style
  (`apple` / `qq` / `classic`, saved in `music_ui.cfg`); the light Music home
  layout is shared by all three. Settings, Notes, Calculator, Clock,
  Files, Gallery and Video share light surfaces, large titles and rounded
  controls. Settings keeps its four categories (音频 / 音乐与界面 / 连接 / 系统)
  and searches all 14 entries. Notes, Settings and Music use the same search
  field and Chinese/English keyboard.
- Pulling down from the top opens a single system centre over a Gaussian-blurred
  snapshot of the current screen. Its top tabs switch between **控制** and
  **通知**: the control tab has eight quick tiles (tone engine, fade, perceptual
  bass, Haas surround, crossfeed, anti-fatigue, stereo width, output route),
  system volume and screen brightness sliders and a compact now-playing card;
  the notifications tab embeds the notification list with per-row dismiss, clear
  all and tap-to-open. The header has WiFi, Bluetooth and close icon buttons.
  Swipe up, tap outside or press close to dismiss. The home status-bar bell and
  the heads-up banner open the notifications tab directly; tapping the home
  WiFi/Bluetooth status icons, the home top-edge gesture or an in-app downward
  swipe opens the control tab. The bell and top edge gesture are hidden inside
  app views so app headers stay touchable.
- System controls use Google's Material Symbols Outlined family at 24 dp in
  48×48 icon-button targets. The white PNG set under `assets/icons/` is generated
  from the variable font by `tools/make_ui_icons.py`; `src/shelf_icon.c` is the
  shared loader. Text glyphs such as `音`, `EQ`, `<`, `>` and `×` are no longer
  used as icons. Launcher app identity icons use the same family in its filled
  style and are generated by `tools/make_demo_apps.py`. Music transport
  controls (play/pause/previous/next) use filled variants; the WPS white play
  button uses a dark recolour of that filled icon for contrast.
- The status-bar power control writes `stock` to the next-boot marker before
  rebooting (short press) or powering off (long press).

## Apps and notifications

Built-in apps implement a small lifecycle ABI (`create/tick/destroy`) and
self-register at link time. The manifest (`app.json`) also reserves `version`,
`type` (`builtin` or future `external`), `exec` and `permissions`
(`notify`, `network`, `storage`, `audio`, `background`). App-private files live
in `<root>/data/<app id>/`.

MVP system apps: **计算器** (four-function calculator) and **记事** (local
note editor with auto-save, a Save button and an English on-screen keyboard;
a manual save posts a low-priority notification).

Notifications use a small file spool at `<root>/data/notify`: each app posts
JSON files through `shelf_notify_post()`, and the launcher polls them. The UI
has a global bell with an unread badge, a 3-second heads-up banner
(priority >= 1), and a notification tab inside the system centre with
dismiss/clear and tap-to-open. No separate notification shade remains. No daemon
is required, and future external apps can write the same spool or use the same
API; the public app interface is defined in `shelf_app_api.h`.

## Music

`music.db` is a persistent library cache built by `shelf-musicd` from two roots:

- `/card/Music` (the card's Music folder)
- `/opt/shelf/music` (files shipped with Shelf)

The scanner reads tags itself (ID3v2/ID3v1, FLAC Vorbis comments, MP4 `ilst`,
Ogg Opus/Vorbis comments, WAV headers, AIFF/AIFC `COMM` headers) and caches by
path + size + mtime. The Music app loads the whole library and uses a small
recycled row pool instead of creating one widget per song; the list is sorted
by album artist, album, disc, track, title and path, and rows show title,
artist and duration.

Supported extensions: `.wav`, `.flac`, `.mp3`, `.ogg`/`.oga`, `.aac` (ADTS),
`.m4a` (ALAC or AAC in MP4), `.opus` (Ogg Opus), `.aif`/`.aiff` (AIFF/AIFC PCM).
WAV/FLAC/MP3 use dr_libs, Ogg Vorbis uses stb_vorbis, ALAC uses the vendored
MIT-licensed decoder under `third_party/alac/`, AAC/HE-AAC uses FAAD2, Opus uses
libopusfile/libopus, and AIFF/AIFC uses Shelf's own PCM reader
(`NONE`/`twos`/`sowt`, 8/16/24/32-bit). The analyser also handles HE-AAC (SBR)
duration correctly.

CUE sheets (`*.cue`) in the music folders are parsed into virtual tracks:
`FILE`, `TRACK`, `TITLE`, `PERFORMER`, `REM GENRE/DATE` and `INDEX 01`
(`mm:ss:ff` at 75 fps) are supported. The referenced audio file is hidden from
the normal library list and each CUE track plays only its own range; seek,
repeat modes, gapless next-track advance and session restore work with CUE
tracks. CUE metadata is kept out of `music.db` so changing a `.cue` file takes
effect on the next scan.

Music opens on a light home page with four tabs (**音乐 / 艺人 / 曲库 / 文件夹**).
Tap the playback card to open the player. Its controls toggle shuffle, favorite
the first credited singer, skip, seek, play/pause and open the queue. The floating
bar shows the current title and artist during playback. Tap its center to open
the player, its arrow to scroll to the top or its right button to play/pause.

The home page shows up to eight favorite artists and the last eight distinct
tracks seen playing while Music was open. Names and paths are stored under
`data/music/` in `artists.txt` and `recent.txt`. Empty sections fall back to
library artists and albums. Thumbnails use local artwork or initials.

The three browse tabs search singers, song metadata and indexed music folders.
Tap an artist or folder to see its tracks. Selecting a song queues the filtered
list. The menu beside search opens the existing detailed library (**歌曲 / 专辑 /
艺术家 / 歌手**), with its three selectable styles and a 主页 button to return.

- **苹果风格 (Apple Music, default)**: dark library/list theme with red accent
  pills/progress and a list mini-player.
- **QQ 音乐风格**: teal-to-blue library/player palette with green capsule
  tabs/progress.
- **经典列表**: the previous compact blue-dark list layout.

The **音乐界面** setting continues to choose this library/player color variant;
the new light home layout is shared by all three. The previous home styles are
kept in code for reference but are no longer shown.
The album, artist and singer tabs list grouped entries and tapping one drills
down to its tracks (tap the active tab again to go back). Artist groups use the
album-artist tag (falling back to the track artist); singer groups use the
track's artist tag and can split multi-singer tags (`A & B`, `A feat. B`,
`A、B`, full-width symbols, with `AC/DC`-style exceptions in
`artist_exceptions.txt`) following Sonix's tokenizer rules. **设置 → 音乐与界面 → 歌手**
controls splitting and the enabled separators (`artist.cfg`).

The header shows the current track's cover: the picture embedded in the file's
tags first (ID3v2 APIC/PIC, FLAC PICTURE, Ogg/Opus
`METADATA_BLOCK_PICTURE`/`COVERART`, MP4 `covr`, WAV/AIFF ID3 chunk), then a
same-name image beside the file (e.g. `song.jpg`), then the folder cover
(`cover.*`, `folder.*`, `album.*`, `front.*`). The **歌词** button opens a
synced lyrics panel; lyrics come from `<name>.lrc`, `<title>.lrc`, then the
file's tags (Vorbis comments, ID3 USLT/SYLT/TXXX, MP4 `©lyr`), then
`<name>.txt`/`<title>.txt`. LRC timestamps, multiple stamps per line, `[offset:]`
and enhanced-LRC `<mm:ss.xx>` word stamps are supported; UTF-8/UTF-16/Latin-1
text is accepted.

Playback features in `shelf-musicd`:

- Queue modes: sequential (stops after the last track), repeat-all (default),
  repeat-one and shuffle (Fisher-Yates order; manual next/prev follow it).
  The mode is saved to `music.cfg` and toggled from the Music app's mode
  button.
- Seek: `seek <ms>` works while playing or paused; the Music app seeks by
  tapping or dragging on the progress bar.
- Gapless advance: when the next track has the same sample rate the open PCM
  stream is reused and the decoder is swapped; a rate change closes the
  stream, waits for the output to drain and opens a new one.
- ReplayGain: track/album gains from FLAC/Vorbis/Opus comments and ID3v2
  `TXXX` tags are cached in `music.db` (`REPLAYGAIN_TRACK_GAIN`,
  `REPLAYGAIN_ALBUM_GAIN`) and applied as a fixed-point gain with clamping.
  Mode `off`/`track`/`album` is saved in `music.cfg` and set in
  **设置 → 音乐与界面 → 播放**.
- Session persistence: `music.cfg` also stores the current track path, CUE
  start offset and playback position. After a restart or power cycle the last
  track is restored; if playback was active/paused it appears paused at the
  saved position and pressing play resumes from there. Explicit `stop` clears
  the saved position.
- Fade in/out: when enabled in **设置 → 音频 → 音质增强**, track starts, pause
  resumes and seeks ramp in over the configured duration, and the last frames
  of a track/CUE segment ramp out.

## Audio services

Two background processes are started by the boot stub:

- `shelf-audiod` — the system audio service. It owns ALSA output (card 0 /
  device 0 via tinyalsa, S16_LE stereo), system volume/mute, the global
  DSP/effects chain (graphic EQ, parametric PEQ, MSEB, crossfeed, stereo
  width, Haas surround, perceptual bass, anti-fatigue and limiting), audio
  focus, output routing and the PCM client socket. External USB
  Audio class devices are discovered from the raw ALSA playback nodes
  (`/dev/snd/pcmC<N>D0p`, with missing sysfs nodes recreated on demand), and
  the R1's TCS1421 Type-C role is kept at `NormalDRP` so a USB DAC can
  enumerate. For external cards tinyalsa has no `plughw` layer, so Shelf tries
  alternate period sizes and common DAC sample rates and resamples the PCM
  stream in software when the DAC accepts a different rate; USB Playback
  Volume/Switch mixer controls are also moved to an audible state on open.
  Selecting a device saves the route in `output.cfg`. The internal codec
  volume is driven through `Left Playback Volume` / `Right Playback Volume`
  (raw 49 for the 60% point); USB DACs use a software gain on the same dB curve
  (the same fallback applies when the codec controls are absent). Switching
  output reopens the PCM device without closing the client stream; unplugging
  an active USB DAC resets the stream and falls back to internal. The R1 has no
  speaker: wired headphones (or a Bluetooth output) are required to hear
  anything.
- `shelf-musicd` — the music service. It scans/tags the library, manages the
  queue and decodes WAV/FLAC/MP3/Vorbis/AAC/Opus/ALAC/AIFF into PCM frames, which it
  streams to `shelf-audiod`. It never opens ALSA itself.

Files on tmpfs:

- `/tmp/shelf-audiod.ctl` — versioned control socket (`v1 <cmd>\n` →
  `ok ...` / `err ...`): `get_status`, `set_volume <0..100>`, `set_mute <0|1>`,
  `set_output <internal|usb_dac>`, `eq on|off`, `eq preset <n>`, `eq band <b> <dB>`,
  `eq reset`, `stream_abort`, `quit`.
- `/tmp/shelf-audiod.pcm` — PCM client socket. Handshake
  `v1 open rate=<hz> channels=2 format=s16le app=<id> priority=<n>\n`,
  reply `ok stream=1 period=<frames>` or `err busy|bad_request|...`, then raw
  interleaved S16_LE frames until EOF. One active stream; a higher priority
  (or the same app id) preempts the current one.
- `/tmp/shelf-audiod.state` — volume, mute, output, `usb_dac`, `usb_dac_name`,
  EQ and stream state (written on change and every 500 ms).
- `/tmp/shelf-audiod.eq` — current equalizer snapshot.
- `/tmp/shelfd.fifo`, `/tmp/shelfd.state`, `/tmp/shelfd.list` — Music UI
  commands (`play [n]`, `toggle`, `pause`, `resume`, `stop`, `next`, `prev`,
  `seek <ms>`, `set_mode sequential|repeat_all|repeat_one|shuffle`,
  `rgain off|track|album`, `quit`), playback/scan state (including `mode=` and
  `rgain=`) and the metadata track list (path, title, artist, album, duration,
  format, track, album artist, disc).

## Audio effects and equalizer

All processing lives in `shelf-audiod` (DSP code in `shelf_dsp.c`) and is
configured from Settings or the quick drawer; settings persist in `audio.cfg`
(debounced) and are also mirrored to `/tmp/shelf-audiod.eq` (full config) and
`/tmp/shelf-audiod.state` (summary flags for the drawer).

Tone engines (mutually exclusive via `tone mode graphic|peq|mseb`):

- **Graphic EQ** (`设置 → 音频 → 音效`): 10 fixed bands 31 Hz..16 kHz, -12..+12 dB,
  eight presets (Flat/Pop/Rock/Jazz/Classical/Vocal/Bass Boost/Treble Boost),
  automatic pre-attenuation.
- **Parametric PEQ** (`设置 → 音频 → 参数均衡`): 10 bands with editable frequency
  (20 Hz..20 kHz log slider), gain (-12..+12 dB), Q (0.2..6.0) and type
  (peaking / low shelf / high shelf), plus preamp (-12..+12 dB). Band layout
  defaults to ISO frequencies with low/high shelves at the ends; reset restores
  those defaults.
- **MSEB** (`设置 → 音频 → MSEB`): the stock R1-style 10-control shaper (temperature,
  bass extension/texture, thickness, vocal position, female overtones, LF/HF
  sibilance, impulse, air), implemented as 13 cascaded shelves/peaks with
  weighted response-compensation headroom.

Independent enhancement stages (`设置 → 音频 → 音质增强`):

- **Crossfeed**: filtered-difference headphone blend (700 Hz one-pole low-pass,
  strength 0..100%, interaural delay angle 0/30/45/60/90 degrees); transparent
  for identical channels at zero delay.
- **Stereo width**: M/S matrix from mono (0%) through original (100%) to 200%.
- **Fade in/out**: 0..2000 ms ramp applied by `shelf-musicd` on track start,
  pause resume, seek and track/CUE end.
- **Haas surround**: opposite-channel delayed signal (10..18 ms) mixed by level.
- **Perceptual bass enhancement**: extracts the low band (~160 Hz one-pole)
  and adds harmonics (`low + local²`-style shaping) for perceived bass on small
  drivers.
- **Anti-fatigue**: gentle peaking cut around 3.15 kHz plus high-shelf cut at
  8.5 kHz, scaled by level.

A stereo-linked peak limiter (0.98 ceiling, fast attack, 0.5 ms release
coefficient) protects the chain. The graphic EQ test, DSP effect unit check and
`test_fx_host.sh` cover bypass/PEQ boost/MSEB/crossfeed/width/Haas/bass/
anti-fatigue, persistence and playback with every stage enabled.

## Audio output

**设置 → 音频 → 音频输出** owns system volume and the output route: internal
(headphone/line) or an external USB DAC. When a USB DAC is attached it appears
with its ALSA card name; selecting it routes playback (and any active stream)
to that card with software volume. The preference is saved in `output.cfg` and
is applied whenever the DAC is attached; without it playback falls back to
internal. The R1's USB host role and real USB DAC hotplug still need a hardware
pass.

## Video

The current video work is a foreground-only MPEG-1 player.  The input profile
matches the Rockbox R1 test clips: MPEG-PS, MPEG-1 video up to 800x480 at
24 fps, and an MP3 audio track.  It is not a background player; leaving the
video view stops playback.

`make video-test` builds a standalone decoder probe (`build_host/video_test`
and `build_target/video_test`) that demuxes the program stream and decodes it
with Shelf's vendored libmpeg2.  Video output, rotation, audio and the Shelf
UI are still being integrated.

## Dependencies

- LVGL v9.5.0 with the Compas framebuffer/evdev patches, placed in `lvgl/`
  beside the Makefile (not vendored here).
- `src/cjson` (MIT) for manifest parsing.
- `third_party/dr_libs` (public domain/MIT), `third_party/stb_vorbis`
  (public domain/MIT), `third_party/tinyalsa` (BSD), `third_party/faad2`
  (GPLv2), `third_party/opus`, `third_party/libogg` and `third_party/opusfile`
  (BSD), and `third_party/libmpeg2` (GPLv2). See the license files in each
  directory.
- `assets/icons-src/` holds the Material Symbols variable font and Material
  Icons font, with their Apache-2.0 license. Material Symbols is the UI and
  launcher icon family; action icons are rendered into `assets/icons/` by
  `tools/make_ui_icons.py`, and launcher icons by `tools/make_demo_apps.py`.
  Material Icons remains for the older status/demo utility scripts.
- The UI font is a Noto Sans CJK subset on the card (`assets/fonts/ui.ttf`);
  it is not stored in this repository. Missing glyphs fall back per character
  through `cjk.ttf` (full simplified/Japanese CJK + kana), `korean.ttf`,
  `thai.ttf`, `hebrew.ttf`, `arabic.ttf`, `emoji.ttf` and `latin.ttf`
  (Latin Extended, Greek, Cyrillic). The same fallback chain is used by the
  PyMO/ONS helpers and the video OSD. These font files live on the card, not
  in this repository; see `assets/fonts/NOTICE-fonts.txt` for notices.

## Build

Inside the build container, with the LVGL tree staged at `lvgl/`:

```sh
make host          # host preview UI, null-sink shelf-audiod and shelf-musicd in build_host/
make target        # cross-compile shelf, shelf-audiod, shelf-musicd for R1 (mipsel-linux-musl, static, no-pie)
make test-daemon   # target audiod/musicd with the null sink, for qemu tests
make video-test    # standalone MPEG-1 decode probe for host and target
```

The AAC/Opus libraries are compiled from the vendored sources; they no longer
come from another project's build tree. The host preview reads `SHELF_ROOT` and
writes `home.raw`, `page2.raw` and `app.raw` (480x800 RGB565) for inspection
with a small converter.

The target image and card installation use the project's separate build pipeline;
binary artifacts (`build_host/`, `build_target/`) are intentionally not tracked.

## Status

Working on the device: launcher and the initial WAV/FLAC/MP3 playback/Music app.
Split into `shelf-audiod` (system audio) and `shelf-musicd` (music), with the
10-band equalizer, volume/mute and AAC/HE-AAC/Opus/Vorbis decoding plus the
full Music-library scanner/cache, implemented and covered by host/QEMU tests
awaiting the next device pass. Music service Phase 2 (queue modes, seek,
gapless, ReplayGain with persistent `music.cfg`, Music app progress/mode
controls, Settings 音乐与界面 → 播放 page) is implemented and host/QEMU tested.
Phase 3 external USB DAC output (device discovery, selection, hotplug fallback,
persistent `output.cfg`, mid-stream route switch) and the Settings 音频 → 音频输出
page are implemented and host-tested. The R1 USB path was then revisited:
detection uses `/dev/snd` (with sysfs node repair), the TCS1421 role is kept
at `NormalDRP`, raw tinyalsa gains period/rate fallbacks with software
resampling and USB mixer unmute, so the remaining real-device check is the DAC
itself. Phase 4 music UI work is partly implemented and host-tested:
albums/artists/singers browsing tabs, Sonix-style multi-singer tokenizer with
Settings 音乐与界面 → 歌手 page, embedded cover extraction (ID3v2/FLAC/Ogg/MP4/WAV/AIFF)
with same-name and folder fallbacks, embedded and sidecar LRC/TXT lyrics,
AIFF/AIFC playback, and three selectable music home UI styles (Apple Music with
collapsing large title, QQ Music hero, classic) with the Settings 音乐与界面 → 音乐界面 page.
ALAC-in-MP4 decoding (vendored MIT decoder), CUE-sheet virtual tracks/segment
playback, and last-session track/position restore with resume are implemented
and host/QEMU tested. Audio quality/effects were extended with editable 10-band
PEQ, 10-control MSEB, crossfeed (with angle), stereo width, fade in/out, Haas
surround, perceptual bass harmonics, acoustic anti-fatigue, Settings pages for
all of them, and a Gaussian-blurred pull-down quick control drawer; changes are
host-tested and staged for the next device pass. Built-in app registry,
the calculator/notes MVP and the notification spool/centre are implemented and
host-tested; the external process runtime is the next platform step. Still
next: external app runtime (fork/exec, framebuffer and input hand-over), queue
add/remove UI, persisting icon order, search, MSEB/PEQ presets and profile
import, and verification of the full card library on the R1. Video (P0):
MPEG-1 480p MPEG-PS demuxing and decode are validated on host and QEMU;
framebuffer output, rotation, audio sync and the Shelf UI are next.
