# Compás Now Playing (WPS) compatibility notes

Research date: 2026-12-25. This document records what Compás player layouts
actually are, what Shelf currently does, and a concrete path to either import
Compás layouts or reproduce the Compás player screen.

Line references and the "current UI" section describe committed `HEAD`
(`8b85feb`). The working tree may contain concurrent WPS work; the XML format
facts and the recommended phases are independent of those edits.

## Feasibility proof (2026-12-25)

A temporary worktree (`D:/repos/shelf-xml-poc`) vendored Compas's
`third_party/lv_xml` (97 files, ~900 KB of source, including Expat) and enabled
`LV_USE_XML=1`. Shelf's target build compiled and linked unchanged.

- Compas itself uses the same LVGL v9.5.0 baseline as Shelf, which is why the
  LVGL 9.4 XML engine backport works without porting.
- Stripped target binary grew from 2,765,012 to 2,979,528 bytes: **+214,516
  bytes (~210 KB)**, matching Compas's documented ~220 KB.
- No new external library is needed; Expat is bundled with the XML engine.
- The worktree only proves engine integration. Layout scanning, role binding,
  asset aliases, timelines, and the picker are not implemented yet.

## Implementation status (2026-12-25)

Shelf now loads Compas XML player layouts directly:

- `third_party/lv_xml` is vendored and `LV_USE_XML=1`; target binary grows by
  roughly 210 KB.
- `src/shelf_wps_xml.c` scans `/card/.plugins/<plugin>/player_layouts/` (and
  `SHELF_ROOT/.plugins`) for base (R1 480x800) XML layouts.
- Settings → 播放界面 → **Compas XML 布局** lists discovered layouts and saves
  the choice to `/wps_xml.cfg`.
- The role binder covers `cover_card`, `cover_img`, `title`, `artist`,
  `album`, `play_btn`, `play_circle`, `prev_btn`, `next_btn`, `order_btn`,
  `more_btn`, `dismiss_btn`, `progress_slider` (slider/arc), `pos_label`,
  `dur_label`, `song_count`, `format_badge`, `quality_pill`, `favorite_*`,
  `background_img`, `cover_thumbnail`, `lyrics_area`, `lyrics_active`,
  `lyrics_dim`, and `lyrics_toggle`.
- `lyrics_open`/`lyrics_close` timelines play on cover tap; layouts without a
  `lyrics_area` get a fallback lyrics overlay.
- Built-in Compas/classic/minimal layouts remain as fallback. Invalid XML falls
  back automatically.
- Known limits: `compas_action` plugin actions are no-ops; only the standard
  transport/mode/queue/close actions are bound; custom images are read from the
  `<layout>/` folder next to the XML; `compas_scrim_*` constants have defaults
  and layouts that rely on newer scrim animations are only approximated.

## Short answer

- Compás WPS layouts are **not `.wps` files**. They are **LVGL XML
  `<component>` files** with widgets named by role (`cover_img`, `title`,
  `play_btn`, `progress_slider`, ...). The XML is loaded by the LVGL XML
  engine; Compás then binds behavior by looking up those names.
- Shelf's `layout=compas` entry in `src/shelf_wps.c` is a **hard-coded internal
  screen**, not a Compás layout loader. Shelf has no XML engine, no layout
  discovery, and no role binder. It cannot read or render a Compás layout.
- Compás **themes** are a separate feature: a `key=value` `.theme` file with
  `name` and five required colors. Shelf's `music_ui.cfg` `apple`/`qq`/
  `classic` values are library/player color styles, not Compás themes, and the
  WPS screen ignores them.
- Full compatibility is technically feasible but is a real subsystem, not a
  parser tweak: vendor the LVGL XML engine, add a layout registry and role
  binder, map Compás assets to Shelf assets, and optionally add themes/actions.
  A native "Compás-like" screen can be done faster, but it will not run third
  party XML layouts.

## Evidence in the local repositories

Compás reference checkout: `D:/repos/compas-player` (branch `shelf`, upstream
`main`). Relevant files:

- `src/plugins/manager/plugin_layout.c`: `plugin.set_player_layout()` XML
  registration/validation, `plugin.register_player_action()`, action limits.
- `src/ui/player/layout/player_layouts.h`: registry API; XML layouts are
  discovered under `.plugins`; C/exported layouts are separate.
- `src/ui/player/layout/player_layouts.c`: XML component load, globals such as
  `screen_w`/`screen_h`, `compas_lyrics_enabled`, `compas_artist_action`,
  `compas_album_action`, image aliases, named timelines.
- `src/ui/player/screen/gui_player.c`: `player_find_roles()` defines the
  required/optional role contract; `player_bind_lyrics_look()` handles
  `lyrics_area`/`lyrics_active`; cover tap is bound in `player_bind_*`.
- `src/ui/player/lyrics/player_inline_lyrics.c`: cover/tap behavior,
  `lyrics_open`/`lyrics_close` timelines, cover shrink and lyrics toggle.
- `src/core/themes/theme_file.c`: `theme_file_parse()` for `.theme` files.

Compás public docs checked:

- <https://compasplayer.org/layouts.html> — file locations, required/optional
  roles, fonts/images, timelines, the XML engine size note (~220 KB).
- <https://github.com/Starnished66/compas-plugins> — published player layouts
  and examples. Layouts downloaded on 2026-12-25 were used for the statistics
  below.

No Compás player-layout assets were found in `D:/repos/shelf` or
`D:/r1fw/work`; `D:/r1fw/work/gabagoolos_ref` contains Rockbox `.wps` themes
(`%` tag language and `.bmp` sprites), which are a completely different format.

Shelf evidence:

- `src/shelf_wps.c:7-15`: only three hard-coded keys/titles
  (`classic`, `compas`, `minimal`); `src/shelf_wps.c:19-38` reads a single
  `layout=` line from `wps_ui.cfg`; `src/shelf_wps.c:64-77` writes it.
- `src/shelf_music_style.c:11-38`: `music_ui.cfg` `style=` parser; only
  `apple`/`qq`/`classic`.
- `src/shelf_music_ui.c:6100-6661`: the entire WPS. `wps_build()` creates a
  fixed widget tree; `wps_update()` moves fixed fields. The screen never reads
  an XML file.
- `src/shelf_music_ui.c:6198-6214`: WPS backgrounds/accents are fixed literals
  per layout; `g_style` is not consulted.
- `lv_conf.h:214-221`: comments mention `third_party/lv_xml` and
  `LV_USE_XML`, but the value is `0` and that directory is not in the repo.
  LVGL itself is an external `lvgl/` tree (Makefile:1-4); this checkout has no
  `third_party/lv_xml` or Expat source.
- A host preview build was verified with stock LVGL 9.5.0 in a temporary build
  tree (`make host`), but that tree has no XML engine. It does not prove Compás
  layout rendering.

## 1. What format Compás uses, and can Shelf parse it?

A Compás player layout is one LVGL XML component, up to 256 KB, generally:

```xml
<component>
  <consts>
    <int name="compas_layout_version" value="1"/>
  </consts>
  <animations>
    <timeline name="lyrics_open"> ... </timeline>
    <timeline name="lyrics_close"> ... </timeline>
  </animations>
  <view extends="lv_obj" width="#screen_w" height="#screen_h">
    ...
    <lv_obj name="cover_card" ...>
      <lv_image name="cover_img" src="default_cover" .../>
    </lv_obj>
    <lv_label name="title" text="" .../>
    <lv_image name="play_btn" src="btn_play" .../>
    <lv_slider name="progress_slider" .../>
  </view>
</component>
```

Required roles (rejected if missing or wrong type):

| Role | Widget type |
| --- | --- |
| `cover_card` | any |
| `cover_img` | `lv_image` |
| `title` | `lv_label` |
| `play_btn` | `lv_image` |
| `progress_slider` | `lv_slider` or `lv_arc` |

Optional roles include `artist`, `album`, `pos_label`, `dur_label`,
`song_count`, `format_badge`, `quality_pill`, `favorite_circle`,
`favorite_icon`, `order_btn`, `prev_btn`, `next_btn`, `more_btn`,
`dismiss_btn`, `overlay_panel`, `background_img`, `volume_slider`,
`lyrics_backdrop`, `lyrics_dim`, `lyrics_area`, `lyrics_active`,
`lyrics_toggle`, `cover_thumbnail`, `play_circle`, `transport_color`,
`lyrics_marker`, `cover_fade`, `seek_style`.

Layout files are discovered in the Compás resource/theme-override folders and
under `<SD card>/.plugins` (plugin root, `player_layouts/`, and bundle
`player_layouts/`). Resolution variants use `@WxH` (preferred) or `_WxH`.
Timelines are optional `screen_enter`, `track_change`, `lyrics_open`, and
`lyrics_close`.

Statistics from the 77 published/example layouts downloaded on 2026-12-25
(all parsed as standard XML, all contain the five required roles):

- 77 layout files, all valid by the required-role contract.
- Required progress control: 73 `lv_slider`, 4 `lv_arc`.
- 47 layouts define both `lyrics_open` and `lyrics_close`.
- 44 `event_cb` elements, all using `compas_action`, spread over 18 layouts;
  18 layouts declare `compas_lyrics_enabled` and 14 declare the artist/album
  action constants.
- Widget types used: `lv_obj`, `lv_label`, `lv_image`, `lv_slider`, `lv_arc`,
  `lv_button` only.
- Common style attributes: padding, background opacity/color, border width,
  text font/align/color, radius, clip corner, flex placement, image recolor,
  shadow width, arc width.
- Newer plugin layouts also use `compas_scrim_*` constants and
  `compas_layout_version`; the local Compás checkout predates the scrim
  support. A port should tolerate/ignore unknown constants unless it wants
  scrim backgrounds too.

Shelf can currently **not** parse any of this: it has no LVGL XML engine and no
role binder. It does not even have a generic XML parser in the app. Its
`compas` WPS variant is a name, not a format.

## 2. What compatibility would require

1. **XML engine.** Vendor the LVGL 9.4 XML engine plus Expat (Compás uses
   `third_party/lv_xml` and builds `LV_USE_XML=1`). Confirm it against Shelf's
   LVGL 9.5 source. The engine is roughly 900 KB of source and the Compás docs
   quote ~220 KB of binary. `src/shelf_*.c` currently compiles with
   `LV_USE_OBJ_NAME=1` only.
2. **Global registration.** Register fonts (`player_title`, `player_meta`,
   `font_16`, `font_20`, `font_22`, `font_28`, `lv_font_default`), constants
   (`screen_w`, `screen_h`, `compas_lyrics_enabled`, `compas_artist_action`,
   `compas_album_action`, optionally scrim constants), image aliases, and the
   `compas_action` callback. Shelf's font sizes differ from Compás's, so the
   aliases need mapping, not copying.
3. **Layout discovery and picker.** Scan Shelf's accessible plugin roots
   (on the device the card is mounted at `/card`, so check
   `<root>/.plugins` if intended, and Shelf's own config root). Build stable
   IDs, names, resolution variants, previews, and fall back to the built-in
   screen on invalid XML. Shelf's current settings page is hard-coded to three
   rows and needs a dynamic list.
4. **Role binder.** After `lv_xml` creates the tree, use
   `lv_obj_find_by_name()` and attach Shelf behavior:
   - cover art: `cover_img`/`cover_card`, cover click -> lyrics toggle;
   - metadata: `title`, `artist`, `album`, labels clipped/marquee;
   - transport: `play_btn`, `prev_btn`, `next_btn`, `order_btn`, `more_btn`,
     `favorite_*`, `dismiss_btn`;
   - progress: `progress_slider` (`lv_slider` and `lv_arc`), seek handling,
     `pos_label`/`dur_label`, `song_count`, `format_badge`;
   - lyrics: `lyrics_area`, `lyrics_active`, `lyrics_toggle`,
     `cover_thumbnail`, `lyrics_backdrop`/`lyrics_dim`;
   - layout: percentages, `#screen_w`/`#screen_h`, flex, hidden/clickable.
5. **Asset mapping.** Compás uses stock `playing_plane/*.png` icons. Shelf's
   icons are Material Symbols PNGs under `assets/icons`. Map at least:
   `default_cover` -> Shelf default/cover, `btn_play`/`btn_pause` ->
   `play_arrow_fill`/`pause_fill`, `btn_prev`/`btn_next` ->
   `skip_previous_fill`/`skip_next_fill`, `ic_more` -> `more_vert`,
   `btn_back` -> `chevron_left`/`expand_more`, `collect_out`/`collect_in` ->
   `thumb_up`/`thumb_up_fill`, `order` -> play-mode icon, `quality_waveform`
   -> `waves`/`graphic_eq`. Other aliases can fall back to empty. Layout
   folders can supply their own PNGs.
6. **Timelines.** Play XML style timelines for `lyrics_open`/`lyrics_close`
   and apply `screen_enter`/`track_change`. Shelf currently has one 220 ms
   rectangle animation and a slide-in for the whole WPS.
7. **Actions (optional).** `event_cb callback="compas_action"` needs a callback
   registry. Shelf has no Lua plugin runtime, so actions can be no-ops with a
   clear "not available" result; static layouts still render.
8. **Themes (separate).** A `.theme` reader and a theme-aware color pipeline
   are needed only if Shelf should look like Compás theming. Compás themes use
   `name` plus required `screen`, `card`, `list_row`, `text_primary`,
   `text_muted`; optional `icon_root`, `drawer_root`, `icon.*`, `tile.*`,
   `home_order`, `home_mode`, `home_tile_gap`, `home_row_gap`,
   `submenu_mode`. They are not player layouts.

## 3. What Shelf's current WPS does

### Cover click

`wps_cover_clicked_cb()` (`src/shelf_music_ui.c:6257-6262`) calls
`wps_set_lyrics_mode(!g_wps_lyrics_mode, true)`. `wps_set_lyrics_mode()`
(`:6239-6255`) shows/hides the lyrics panel and calls `wps_apply_layout()`.
The whole WPS root also has press/pressing/release handlers
(`:6278-6338`) that implement a vertical drag gesture: drag up from normal
mode or drag down from lyrics mode; releasing past 64 px toggles lyrics,
otherwise it springs back. Horizontal swipes switch tracks (`:6264-6276`).

### Cover animation

There is no layout timeline or mode-aware layout script. `wps_cover_target()`
(`:6136-6148`) chooses a fixed rectangle: normal mode depends on the selected
built-in layout (e.g. 340x340 at (70,126) for `compas`); lyrics mode always
moves the cover to 92x92 at (346,86), i.e. top-right. `wps_cover_move()`
(`:6151-6175`) animates x/y/width/height over 220 ms with ease-out; dragging
moves the cover by a fraction of the finger delta and snaps back. Opening WPS
slides the root from y=140 over 220 ms; closing slides it down 180 ms
(`:6618-6660`). Track changes do not animate.

### Lyrics

`wps_render_lyrics()` (`:6520-6558`) shares `shelf_lyrics` loaded for the
current track. If stopped or no lyrics it shows `暂无播放歌曲` / `暂无歌词`.
Otherwise it centers the active synchronized line and renders up to
`LYRIC_SLOTS` labels (fixed 7 slots in this revision), highlighting the
current line with `g_font_18`/white and dimming others. There is no animated
scrolling, no line-tap seek, no word-level highlight, and no `lyrics_area`
position override. The in-list lyrics panel is a separate, similar renderer.

Other WPS facts:

- Built-in controls: close/back, queue, previous/play/next, elapsed/total and a
  progress fill. The WPS progress bar is **not seekable**; the list player has
  that behavior.
- No album line (artist and album are joined into one label), no format badge,
  favorite, play-mode button, or overflow menu.
- `g_style` (`apple`/`qq`/`classic`) affects library/list colors, but the WPS
  uses fixed white/purple/minimal palettes (`:6198-6214`).
- The `compas` key means the purple built-in variant ("Compas 滑动"), not a
  Compás XML layout. It is closer to the "cover tap -> top-right mini cover +
  lyrics" interaction than to a Compás layout's XML-defined geometry.

So the existing "Compas" screen covers a subset of the interaction (cover tap
toggles lyrics, cover shrinks, lyrics show) but **does not cover the Compás
layout format**. Plugins that rely on required-role positions, custom styles,
timelines, or optional controls would not work.

## 4. Recommended implementation plan

If the goal is actual plugin compatibility, the lowest-risk route is staged:

1. **Decide/engine spike (1-2 days).** Vendor `third_party/lv_xml` + Expat from
   the Compás tree, set `LV_USE_XML 1`, add it to the Makefile, and prove one
   known layout builds/renders in host preview. Do not touch the existing WPS
   until this passes. Keep the current WPS as the fallback.
2. **Registry and picker (1-2 days).** Add a dynamic Compás-layout registry
   with the Compás ID/folder rules, reject invalid/oversized files, and show
   them in Settings. Persist the selected ID in `wps_ui.cfg`. The existing
   three built-ins can remain as `classic`/`compas`/`minimal`.
3. **Role binding (2-4 days).** Port the required-role contract plus metadata,
   cover, transport, seek, queue count, format badge, and lyrics area. Use
   Shelf's existing cover/lyrics/audio code. Start with static layouts; add
   flex/percent support and the image/font aliases.
4. **Timelines and polish (2-3 days).** Add `lyrics_open`/`lyrics_close`,
   `screen_enter`, `track_change`, and the standard fallback animation. Test
   the bundled Gallery/Panorama/Orbit layouts and the example
   `HiByStockPlayer`.
5. **Later, optional.** `compas_action` callbacks (needs a plugin runtime or a
   Shelf-specific action API), scrim constants, waveform seek bars, `.theme`
   reading, and plugin-supplied custom widgets via `plugin.now_playing`.

If the goal is only "look like Compás", a faster alternative is to improve the
built-in `compas` layout in `shelf_music_ui.c`: separate album/artist labels,
seekable WPS progress, format badge, favorite/order/more controls, a blurred
cover backdrop, and the standard cover-to-top-left lyrics animation. This does
not make third-party XML layouts run and is not recommended if plugin
compatibility is a goal.

Ambiguities to settle before implementing:

- Should third-party Compás layouts be supported (requires `lv_xml`), or is a
  closer native replica sufficient?
- Is adding the LVGL XML engine (+ Expat) acceptable for target size/flash?
- Should plugin actions be no-ops, or does Shelf need a Lua plugin runtime?
- Should layouts be scanned only from `<root>/.plugins`, or also from
  `/card/.plugins` on the device?
- Should WPS follow the active Shelf theme/style, or keep its current fixed
  palettes?
- Which Compás version is the target: the local Nov 2026 checkout or the
  current plugin layouts that add `compas_scrim_*` constants?

## Tooling added

`tools/compas_wps_check.py` validates layout XML against the role/type contract
and reports timelines, constants, image/font aliases, and style features. It
was run against all 77 downloaded public layouts: 77 parsed, 77 satisfied the
required-role contract, 47 define lyrics timelines, and 18 use plugin action
callbacks.

Example:

```sh
python tools/compas_wps_check.py /path/to/.plugins
python tools/compas_wps_check.py path/to/layout.xml --json
```
