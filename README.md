<div align="center">

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/media/ariaos-logo-dark.png" />
  <source media="(prefers-color-scheme: light)" srcset="docs/media/ariaos-logo-light.png" />
  <img alt="AriaOS" src="docs/media/ariaos-logo-light.png" width="240" />
</picture>

**English** &nbsp;|&nbsp; [简体中文](README_ZH.md)

</div>

---

AriaOS is an operating system built for the **HiBy R1**, designed around smartphone-like interaction patterns, customizable UI components, and modular third-party extensibility to improve everyday usability on a compact portable player.

---

## Smartphone-Style Interaction

AriaOS adopts gesture and feedback conventions familiar to smartphone users to lower the learning curve on a dedicated audio player. It introduces a phone-style home screen with swipe-up-to-return navigation, unified notification management, and customizable quick-toggle tiles in the Control Center.

<table>
  <tr>
    <td align="center" width="50%">
      <img src="docs/media/demo-launcher.gif" width="240" alt="Home screen and app launch" /><br />
      <sub><b>Intuitive Home & App Launch</b></sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/media/demo-control-center.gif" width="240" alt="Control Center and notifications" /><br />
      <sub><b>Control Center & Notifications</b></sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="50%">
      <img src="docs/media/demo-interruptible.gif" width="240" alt="Switching across multiple apps" /><br />
      <sub><b>Continuous Multi-App Switching</b></sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/media/demo-edit-control-center.gif" width="240" alt="Customizing Control Center tiles" /><br />
      <sub><b>Customizable Control Center</b></sub>
    </td>
  </tr>
</table>

---

## Customization & Music Experience

AriaOS provides extensive UI customization across the home screen, lock screen, and music playback views.

- **Desktop widgets and icon themes** allow multi-page home screens to be arranged freely with live widgets. Icon packs can be installed via `.sipk` files or directly from AriaStore.
- **Lock screen and wallpaper settings** support switching between bundled wallpapers and photos from the Gallery independently for Home and Lock screens, alongside multiple lock-screen clock styles and music card layouts.
- **Native playback UI and Compás WPS compatibility** provide both AriaOS's built-in Now Playing view and support for standard Compás XML WPS themes.
- **Smart bilingual lyric line splitting** combines song-level language priors with timestamp alignment (80 ms tolerance) to automatically separate different languages sharing the same timestamp onto primary and translation lines.

<table>
  <tr>
    <td align="center" width="33%">
      <img src="docs/media/shot-personalize.png" width="230" alt="Personalize settings" /><br />
      <sub><b>Personalize Settings</b></sub>
    </td>
    <td align="center" width="33%">
      <img src="docs/media/shot-lockscreen.png" width="230" alt="Lock screen customization" /><br />
      <sub><b>Lock Screen Customization</b></sub>
    </td>
    <td align="center" width="33%">
      <img src="docs/media/shot-wps-themes.png" width="230" alt="Now Playing and Compas WPS themes" /><br />
      <sub><b>Now Playing & Compás WPS</b></sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="33%">
      <img src="docs/media/demo-widgets.gif" width="230" alt="Desktop widgets" /><br />
      <sub><b>Desktop Widgets</b></sub>
    </td>
    <td align="center" width="33%">
      <img src="docs/media/demo-lyrics-en.gif" width="230" alt="Segmented bilingual lyrics (EN/ZH)" /><br />
      <sub><b>Segmented Lyrics (EN / ZH)</b></sub>
    </td>
    <td align="center" width="33%">
      <img src="docs/media/demo-lyrics-jp.gif" width="230" alt="Segmented bilingual lyrics (JP/ZH)" /><br />
      <sub><b>Segmented Lyrics (JP / ZH)</b></sub>
    </td>
  </tr>
</table>

---

## Built-In Applications

Alongside local lossless audio playback, AriaOS includes a practical suite of everyday system applications.

- **Gallery** provides a photo grid with zoom-in and return animations, full-screen viewing, image deletion, and direct Home or Lock wallpaper assignment.
- **Video Player** supports local MPEG-1 / MPEG-PS video playback with synchronized audio and touch controls.
- **Aria Web** is built on LiteHTML and QuickJS-NG, offering a simplified Reader Mode and memory-protection guardrails for browsing web pages, online news, and web novels directly on the player.
- **Files, Clock, Calculator, and Notes** cover everyday utility needs in a consistent flat UI.

<table>
  <tr>
    <td align="center" width="33%">
      <img src="docs/media/demo-gallery-wallpaper.gif" width="230" alt="Gallery transitions and wallpaper setting" /><br />
      <sub><b>Gallery Transitions & Wallpaper</b></sub>
    </td>
    <td align="center" width="33%">
      <img src="docs/media/demo-video.gif" width="230" alt="Local video playback" /><br />
      <sub><b>Video Player</b></sub>
    </td>
    <td align="center" width="33%">
      <img src="docs/media/demo-ariaweb.gif" width="230" alt="Aria Web and Reader Mode" /><br />
      <sub><b>Aria Web & Reader Mode</b></sub>
    </td>
  </tr>
</table>

---

## Extensibility & AriaStore

AriaOS decouples third-party functionality from the core OS through open interfaces. **AriaStore** manages online discovery, installation, updates, and uninstallation of apps, system components, and icon themes.

- **Dual application runtimes** support both QuickJS-NG mini-apps (such as NetEase Cloud Music) and standalone MIPS native ELF applications (such as NetSurf, PyMO, and ONScripter) that take over display and input while background audio services remain active.
- **System-level extension interfaces** allow third-party apps to register desktop widgets, post banner and toast notifications with per-app toggles, register file-extension handlers and icons in Files (automatically reverted on uninstall), and configure background persistence.

AriaStore is under active development—contributions of apps and themes are welcome.

<table>
  <tr>
    <td align="center" width="50%">
      <img src="docs/media/demo-ariastore-themes.gif" width="240" alt="Downloading icon themes from AriaStore" /><br />
      <sub><b>AriaStore · Themes & App Management</b></sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/media/demo-galgame.gif" width="240" alt="Running PyMO visual novels on HiBy R1" /><br />
      <sub><b>Native ELF Apps · PyMO / ONScripter</b></sub>
    </td>
  </tr>
</table>

---

## Library Performance

To handle large local libraries within 58 MiB of RAM and a single-core MIPS CPU, AriaOS separates indexing, artwork caching, and UI rendering:

- **Incremental database** performs incremental scans on boot and after USB disconnection rather than full rescans, reducing wait time.
- **Background pre-baked `.pak` cover cache** decodes and packs embedded and sidecar artwork asynchronously into dual-mipmap archives, avoiding performance stalls caused by loading covers while browsing the library.
- **Virtualized list recycling and debounced A–Z index preview** reduce main-thread stalls during fast scrolling and index jumps, maintaining relatively consistent responsiveness on larger libraries.

<table>
  <tr>
    <td align="center" width="50%">
      <img src="docs/media/demo-music-home.gif" width="240" alt="Music home" /><br />
      <sub><b>Music Home</b></sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/media/demo-fast-scroll.gif" width="240" alt="Fast library scroll and cover loading" /><br />
      <sub><b>Library Scrolling & Cover Cache</b></sub>
    </td>
  </tr>
</table>

---

## Multi-Boot & One-Tap Uninstall

> #### AriaOS is still evolving. You can keep AriaOS installed alongside the system you are most comfortable with and switch between them at any time.

AriaOS includes a built-in multi-boot framework that allows multiple operating systems to be installed side by side. Hold **Volume Down + Power** at startup to open the multi-boot menu and switch between installed systems.

- **In-OS multi-boot management** in *Settings → System & Updates* allows installing, updating, and removing other community systems directly on the device.
- **One-tap Uninstall AriaOS** replaces AriaOS with stock HibyOS or another mainstream firmware while preserving songs, photos, and personal media stored on the TF card.

> [!IMPORTANT]
> The alternate systems available through the multi-boot manager have been modified to work with the multi-boot framework and may introduce unexpected issues. Please report any multi-boot-related problems in **this repository's Issues**—**do not** file multi-boot issues on the upstream projects' GitHub repositories.

<table>
  <tr>
    <td align="center" width="33%">
      <img src="docs/media/shot-multiboot-menu.png" width="230" alt="Boot-time multi-boot menu" /><br />
      <sub><b>Boot-Time Multi-Boot Menu</b></sub>
    </td>
    <td align="center" width="33%">
      <img src="docs/media/shot-multiboot.png" width="230" alt="Multi-boot management inside AriaOS" /><br />
      <sub><b>Multi-Boot Manager</b></sub>
    </td>
    <td align="center" width="33%">
      <img src="docs/media/shot-uninstall.png" width="230" alt="One-tap Uninstall AriaOS" /><br />
      <sub><b>Uninstall AriaOS</b></sub>
    </td>
  </tr>
</table>

---

## Built on the Shelf Architecture

AriaOS is built on the **Shelf** architecture—a lightweight, multi-process runtime tailored to low-memory embedded audio devices:

- **Process separation**: The UI shell (`shelf`, built on LVGL 9.5 with double-buffered `/dev/fb0`), the system audio/DSP daemon (`shelf-audiod`, managing ALSA output, USB DAC routing, volume, and effects), and the library/decoder daemon (`shelf-musicd`) run as independent processes communicating over lightweight UNIX sockets and FIFOs. UI rendering, web browsing, or foreground ELF apps do not directly contend with ALSA output.
- **Asynchronous services**: Incremental library scanning, `.pak` cover baking, wallpaper decoding/writing, network tasks (AriaStore, OTA updates, AirPlay / DLNA), and file-backed notification delivery execute on background threads to minimize UI-thread blocking.
- **Audio focus & priority preemption**: `shelf-audiod` maintains a single active PCM pipeline where clients declare an app identifier and priority on connect; higher-priority or same-app streams preempt the active stream without tearing down ALSA. At the system level, audio focus coordinates local music, online mini-apps, AirPlay, DLNA, Bluetooth DAC, and foreground native apps (Video, PyMO, ONS), automatically pausing or suspending the previous audio source when a new one starts.
- **Independent architecture & kernel compatibility**: AriaOS is implemented on the independent Shelf architecture. It is compatible with both the **Compas / Sonix community kernel** (enabling 24 MiB ZRAM swap) and the **stock HiBy kernel** (which runs normally without ZRAM swap).

---

## Installation & Updates

### First-Time Installation

> Both **exFAT** and **FAT32** TF (microSD) cards are supported—reformatting is not required (exFAT is recommended for cards larger than 32 GB; NTFS is not supported).

1. Download the latest release (`r1.upt` and `AriaOS.zip`) from the [Releases](https://github.com/VangerXiao/AriaOS/releases) page.
2. Copy `r1.upt` to the **root directory** of the TF card, and extract `AriaOS.zip` into the TF card root.
3. Power off the HiBy R1, then hold **Volume Up + Power** to enter Recovery and install `r1.upt`.
4. After installation, the device boots into the first-time setup wizard while indexing the music library in the background.

### Updates & Reset
- **Online Update** (*Settings → System & Updates*) automatically distinguishes incremental `.sup` system packages (verified via per-file SHA-256) from major `r1.upt` firmware updates.
- **Local Update** detects and verifies a `.sup` package or `r1.upt` placed in the TF card root.
- **Reset AriaOS** restores default system settings and databases while preserving user media, built-in wallpapers, and built-in icon packs.

---

## Building from Source

Cross-compilation uses the `mipsel-linux-musl` toolchain with LVGL 9.5.0 placed in `lvgl/`:

```sh
# Core system binaries
make -j8 build_target/shelf build_target/shelf-audiod build_target/shelf-musicd

# Optional components and native apps
make -j8 build_target/shelf-web build_target/shelf-video build_target/shelf-netsurf build_target/shelf-pymo build_target/shelf-ons
```

---

## Acknowledgements & Licenses

Thanks to the following open-source audio player projects:

- **[Compas Player](https://github.com/Starnished66/compas-player)**
- **[SonixOS](https://github.com/Tartarus6/sonix-player)**
- **[Rockbox](https://github.com/rockbox/rockbox)**

Full license texts for all open-source components and bundled assets are also available on-device under **Settings → About → Open-Source Licenses**.

| Component / Asset | License | Project / Author |
| --- | --- | --- |
| [LVGL](https://github.com/lvgl/lvgl) & `lv_xml` | MIT | LVGL Kft |
| [QuickJS-NG](https://github.com/quickjs-ng/quickjs) | MIT | Fabrice Bellard & QuickJS-NG contributors |
| [LiteHTML](https://github.com/litehtml/litehtml) & [Gumbo](https://github.com/google/gumbo-parser) | BSD-3-Clause / Apache-2.0 | Yuri Kobets / Google LLC |
| [NetSurf](https://github.com/netsurf-browser/netsurf) | GPL-2.0 | The NetSurf Developers |
| [CPyMO](https://github.com/Strrationalism/CPyMO) & [ONScripter](https://github.com/ogapee/onscripter) | AGPL-3.0 / GPL-2.0 | Strrationalism / Ogapee |
| [uMTP-Responder](https://github.com/viveris/uMTP-Responder) | GPL-3.0 | Viveris Technologies |
| [dr_libs](https://github.com/mackron/dr_libs), [stb](https://github.com/nothings/stb), ALAC, [TinyALSA](https://github.com/tinyalsa/tinyalsa) | Public Domain / MIT / BSD | David Reid, Sean Barrett, David Hammerton, AOSP |
| [FAAD2](https://github.com/FreewareAdvancedAudio/faad2), [Opus / opusfile / libogg](https://github.com/xiph/opus), libmpeg2 | GPL-2.0 / BSD-3-Clause | FAAD2, Xiph.Org, libmpeg2 contributors |
| [curl](https://github.com/curl/curl), [Mbed TLS](https://github.com/Mbed-TLS/mbedtls), [FreeType](https://github.com/freetype/freetype), [libpng](https://github.com/pnggroup/libpng), [zlib](https://github.com/madler/zlib), [cJSON](https://github.com/DaveGamble/cJSON), Expat, IJG JPEG, D-Bus | Permissive / Dual | Respective upstream projects |
| [Material Symbols](https://github.com/google/material-design-icons), Noto & Outfit Fonts | Apache-2.0 / OFL-1.1 | Google LLC / Outfit authors |
| Store Icon Themes (`MacTahoe`, `McMojave Circle`, `Tela Circle`, `Delta`) | GPL-3.0 / CC BY-NC-ND 4.0 | vinceliuice / Delta-Icons |
| Bundled Preset Wallpapers | Public Domain / CC BY-SA 3.0 | NASA / ESA / STScI / ISS Crew; Half Dome, Yosemite by David Iliff (Diliff) |

### Support & Feedback

If you find AriaOS useful, consider giving this repository a **Star** or sharing it with others. Bug reports and suggestions are welcome via [GitHub Issues](https://github.com/VangerXiao/AriaOS/issues) or email at `z3195253397@163.com`.
