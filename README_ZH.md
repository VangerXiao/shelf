<div align="center">

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/media/ariaos-logo-dark.png" />
  <source media="(prefers-color-scheme: light)" srcset="docs/media/ariaos-logo-light.png" />
  <img alt="AriaOS" src="docs/media/ariaos-logo-light.png" width="240" />
</picture>

[English](README.md) &nbsp;|&nbsp; **简体中文**

</div>

---

AriaOS 是为 **HiBy R1** 开发的操作系统，旨在以贴近智能手机的交互逻辑、可自定义的界面组件与开放的应用扩展机制，改善便携播放器的日常使用体验。

---

## 智能手机式的操作体验

AriaOS 延续了智能手机上常见的手势与反馈逻辑，降低从手机迁移至播放器的学习成本。系统引入了与智能手机高度相似的桌面与上滑返回交互，并支持消息通知管理及控制中心快捷开关的自定义编排。

<table>
  <tr>
    <td align="center" width="50%">
      <img src="docs/media/demo-launcher.gif" width="240" alt="直观的桌面与应用启动" /><br />
      <sub><b>直观的桌面与应用启动</b></sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/media/demo-control-center.gif" width="240" alt="控制中心与消息管理" /><br />
      <sub><b>控制中心与消息管理</b></sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="50%">
      <img src="docs/media/demo-interruptible.gif" width="240" alt="多应用连续切换" /><br />
      <sub><b>多应用连续切换</b></sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/media/demo-edit-control-center.gif" width="240" alt="控制中心快捷开关自定义" /><br />
      <sub><b>自定义控制中心快捷开关</b></sub>
    </td>
  </tr>
</table>

---

## 高度可自定义的 UI 与音乐体验

AriaOS 提供了高度可自定义的 UI 体验，覆盖桌面布局、锁屏界面与音乐播放视图。

- **丰富的桌面小组件与图标主题**允许自由编排多页桌面和组件。AriaOS 支持通过安装 `.sipk` 文件或直接在 AriaStore 中下载并更换图标包。
- **可定制的锁屏与壁纸**允许您在内置壁纸与图库喜爱的图片之间自由切换，并分别设置桌面与锁屏壁纸；同时提供多种锁屏时钟风格与音乐卡片样式。
- **原生播放界面与兼容 Compás WPS 引擎**既包含 AriaOS 自带播放界面，也支持加载标准的 Compás XML WPS 主题。
- **歌词智能分行**结合曲目级语言先验与时间窗对齐（80 ms 容差），自动识别并分行显示同一时间戳下的不同语言歌词。

<table>
  <tr>
    <td align="center" width="33%">
      <img src="docs/media/shot-personalize.png" width="230" alt="个性化设置主页" /><br />
      <sub><b>个性化设置</b></sub>
    </td>
    <td align="center" width="33%">
      <img src="docs/media/shot-lockscreen.png" width="230" alt="锁屏样式定制" /><br />
      <sub><b>锁屏样式定制</b></sub>
    </td>
    <td align="center" width="33%">
      <img src="docs/media/shot-wps-themes.png" width="230" alt="正在播放与 Compas WPS 主题" /><br />
      <sub><b>正在播放与 Compás WPS 主题</b></sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="33%">
      <img src="docs/media/demo-widgets.gif" width="230" alt="桌面小组件编排" /><br />
      <sub><b>桌面小组件编排</b></sub>
    </td>
    <td align="center" width="33%">
      <img src="docs/media/demo-lyrics-en.gif" width="230" alt="弹性分割歌词（英/中）" /><br />
      <sub><b>弹性分割歌词（英 / 中）</b></sub>
    </td>
    <td align="center" width="33%">
      <img src="docs/media/demo-lyrics-jp.gif" width="230" alt="弹性分割歌词（日/中）" /><br />
      <sub><b>弹性分割歌词（日 / 中）</b></sub>
    </td>
  </tr>
</table>

---

## 实用的内置应用

在本地无损音频播放之外，AriaOS 亦内置了一组常用的系统应用。

- **图库**提供照片墙浏览、点击放大预览与返回照片墙的过渡动画，支持删除图片及一键设为桌面或锁屏壁纸。
- **视频播放器**支持本地 MPEG-1 / MPEG-PS 视频播放，提供音画同步与触控播放控制。
- **Aria Web** 基于 LiteHTML 与 QuickJS-NG 构建，内置净化排版的阅读模式与内存保护机制，支持在播放器上浏览网页、阅读在线新闻和小说。
- **文件管理、时钟、计算器与记事本**等内置小工具覆盖日常基础使用需求。

<table>
  <tr>
    <td align="center" width="33%">
      <img src="docs/media/demo-gallery-wallpaper.gif" width="230" alt="图库进出动画与壁纸设置" /><br />
      <sub><b>图库进出动画与壁纸设置</b></sub>
    </td>
    <td align="center" width="33%">
      <img src="docs/media/demo-video.gif" width="230" alt="本地视频播放" /><br />
      <sub><b>本地视频播放</b></sub>
    </td>
    <td align="center" width="33%">
      <img src="docs/media/demo-ariaweb.gif" width="230" alt="Aria Web 浏览器与阅读模式" /><br />
      <sub><b>Aria Web 与阅读模式</b></sub>
    </td>
  </tr>
</table>

---

## 扩展性与 AriaStore

AriaOS 通过开放接口将应用生态与系统核心解耦。内置的 **AriaStore** 支持在线检索、安装、更新与卸载第三方应用、系统组件及图标主题。

- **双应用运行时**同时支持运行于 QuickJS-NG 引擎中的轻应用（如网易云音乐）以及独立编译的 MIPS 原生 ELF 程序（如 NetSurf、PyMO 与 ONScripter）；原生程序在前台接管帧缓冲与输入的同时，后台音频服务可保持持续运行。
- **系统级扩展接口**允许第三方应用向桌面注册小组件、通过系统通知队列推送可独立开关的横幅与气泡通知、在文件管理器中注册文件格式关联与专属图标（卸载后自动恢复为普通文件），并按应用管理后台持久化状态。

AriaStore 仍在持续完善中，欢迎贡献应用与主题。

<table>
  <tr>
    <td align="center" width="50%">
      <img src="docs/media/demo-ariastore-themes.gif" width="240" alt="从 AriaStore 下载主题与应用" /><br />
      <sub><b>AriaStore · 主题与应用管理</b></sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/media/demo-galgame.gif" width="240" alt="通过 PyMO 运行视觉小说" /><br />
      <sub><b>原生 ELF 应用 · PyMO / ONScripter</b></sub>
    </td>
  </tr>
</table>

---

## 曲库加载与滚动性能

针对 58 MiB 内存与单核 MIPS 平台上的大曲库浏览场景，AriaOS 在存储索引与渲染调度上做了以下分离设计：

- **增量数据库**在开机与断开 USB 传输后执行增量扫描而非全量扫描，以减少等待时间。
- **后台预烘焙 `.pak` 封面缓存**将内嵌与外置封面异步生成双级纹理包，避免了预览曲库时加载封面导致的性能问题。
- **列表项对象复用与防抖字母索引**在快速滑动与字母表跳转时减少主线程阻塞，使得较大曲库下仍能有相对良好的性能体现。

<table>
  <tr>
    <td align="center" width="50%">
      <img src="docs/media/demo-music-home.gif" width="240" alt="音乐主界面" /><br />
      <sub><b>音乐主界面</b></sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/media/demo-fast-scroll.gif" width="240" alt="曲库快速滚动与封面加载" /><br />
      <sub><b>曲库快速滚动与封面加载</b></sub>
    </td>
  </tr>
</table>

---

## 多启动与一键卸载

> #### AriaOS 仍在不断完善中。您可以在保留 AriaOS 的同时继续使用最顺手的系统，并随时一键切换。

AriaOS 内置多启动框架，允许您同时安装多套操作系统。开机时按住 **音量下键 + 电源键** 即可进入多启动菜单，随时在已安装的系统之间切换。

- **系统内多启动管理**支持在「设置 → 系统与更新」中直接安装、更新与移除其他社区系统。
- **一键卸载 AriaOS** 支持直接替换回原厂海贝系统或其他主流固件，卸载过程仅清理 AriaOS 系统数据，TF 卡上的歌曲、照片与个人文件均会保留。

> [!IMPORTANT]
> 这些系统经过了修改以兼容多启动框架，因此可能引入未知的问题，欢迎随时在本仓库的 Issue 中提出；对于多启动引发的问题，请不要在原系统的 GitHub 仓库提 Issue。

<table>
  <tr>
    <td align="center" width="33%">
      <img src="docs/media/shot-multiboot-menu.png" width="230" alt="开机多启动菜单" /><br />
      <sub><b>开机多启动菜单</b></sub>
    </td>
    <td align="center" width="33%">
      <img src="docs/media/shot-multiboot.png" width="230" alt="AriaOS 内置多启动管理" /><br />
      <sub><b>多启动管理</b></sub>
    </td>
    <td align="center" width="33%">
      <img src="docs/media/shot-uninstall.png" width="230" alt="一键卸载 AriaOS" /><br />
      <sub><b>一键卸载 AriaOS</b></sub>
    </td>
  </tr>
</table>

---

## AriaOS 基于 Shelf 架构

AriaOS 建立在 **Shelf** 架构之上，这是一套面向低内存嵌入式音频设备设计的轻量多进程运行时架构：

- **多进程职责隔离**：界面宿主进程（`shelf`，基于 LVGL 9.5 双缓冲 `/dev/fb0`）、系统音频与 DSP 守护进程（`shelf-audiod`，统一托管 ALSA 输出、USB DAC 路由、音量及音效链）与曲库解码守护进程（`shelf-musicd`）相互独立，通过轻量 UNIX Socket 与 FIFO 通信。前端界面交互、网页渲染或前台原生应用运行不会直接抢占底层音频输出链路。
- **异步任务与公共服务**：曲库增量扫描、`.pak` 封面烘焙、壁纸解码与落盘、网络请求（AriaStore、OTA 更新、AirPlay / DLNA）以及基于文件队列的系统通知服务均在后台线程异步处理，减少对 UI 主线程的阻塞。
- **音频焦点与优先级抢占机制**：`shelf-audiod` 维护单一活跃 PCM 通道，客户端连接时声明应用标识与优先级，高优先级或同应用的新音频流会自动抢占当前通道而无需重建 ALSA 设备；同时在系统层协调本地音乐、在线轻应用、AirPlay、DLNA、蓝牙 DAC 与前台原生应用（视频、PyMO、ONS）之间的音频焦点，启动新播放源时自动暂停或挂起原有音频源，避免多路音频冲突。
- **独立架构与内核兼容**：AriaOS 采用独立的 Shelf 架构实现。系统兼容 **Compas / Sonix 社区内核**（可启用 24 MiB ZRAM 交换空间），也兼容 **海贝原厂内核**（可正常运行，但无法启用 ZRAM 交换空间）。

---

## 安装与更新

### 首次安装

> TF（microSD）卡同时支持 **exFAT** 与 **FAT32** 格式，无需强制格式化（大于 32 GB 的存储卡推荐使用 exFAT；暂不支持 NTFS）。

1. 前往 [Releases](https://github.com/VangerXiao/AriaOS/releases) 下载最新安装包（`r1.upt` 与 `AriaOS.zip`）。
2. 将 `r1.upt` 复制到 TF 卡**根目录**，并将 `AriaOS.zip` 解压到 TF 卡根目录。
3. 将 HiBy R1 关机，按住 **音量上键 + 电源键** 进入恢复模式完成刷入。
4. 刷入完成后开机将进入首次启动向导，同时在后台执行曲库初始化。

### 更新与重置
- **在线更新**位于「设置 → 系统与更新」，可自动区分增量系统更新（`.sup`，逐文件 SHA-256 校验）与重大固件更新（`r1.upt`）。
- **本地更新**支持将 `.sup` 更新包或 `r1.upt` 放入 TF 卡根目录后，在设置中校验并安装。
- **重置 AriaOS** 可清除个人配置与数据库恢复初始状态，同时保留用户媒体文件、内置壁纸与内置图标包。

---

## 从源码编译

使用 `mipsel-linux-musl` 交叉编译工具链，并将 LVGL 9.5.0 置于 `lvgl/` 目录：

```sh
# 编译核心系统二进制
make -j8 build_target/shelf build_target/shelf-audiod build_target/shelf-musicd

# 编译可选组件与原生扩展应用
make -j8 build_target/shelf-web build_target/shelf-video build_target/shelf-netsurf build_target/shelf-pymo build_target/shelf-ons
```

---

## 致谢与开源许可

谨向以下开源播放器项目致谢：

- **[Compas Player](https://github.com/Starnished66/compas-player)**
- **[SonixOS](https://github.com/Tartarus6/sonix-player)**
- **[Rockbox](https://github.com/rockbox/rockbox)**

完整的开源组件许可文本亦可直接在设备的 **设置 → 关于本机 → 开源许可证** 中查阅。

| 组件 / 资源 | 许可证 | 项目 / 作者 |
| --- | --- | --- |
| [LVGL](https://github.com/lvgl/lvgl) 与 `lv_xml` | MIT | LVGL Kft |
| [QuickJS-NG](https://github.com/quickjs-ng/quickjs) | MIT | Fabrice Bellard & QuickJS-NG contributors |
| [LiteHTML](https://github.com/litehtml/litehtml) 与 [Gumbo](https://github.com/google/gumbo-parser) | BSD-3-Clause / Apache-2.0 | Yuri Kobets / Google LLC |
| [NetSurf](https://github.com/netsurf-browser/netsurf) | GPL-2.0 | The NetSurf Developers |
| [CPyMO](https://github.com/Strrationalism/CPyMO) 与 [ONScripter](https://github.com/ogapee/onscripter) | AGPL-3.0 / GPL-2.0 | 弦语梦蝶独立游戏工作室 / Ogapee |
| [uMTP-Responder](https://github.com/viveris/uMTP-Responder) | GPL-3.0 | Viveris Technologies |
| [dr_libs](https://github.com/mackron/dr_libs)、[stb](https://github.com/nothings/stb)、ALAC、[TinyALSA](https://github.com/tinyalsa/tinyalsa) | Public Domain / MIT / BSD | David Reid、Sean Barrett、David Hammerton、AOSP |
| [FAAD2](https://github.com/FreewareAdvancedAudio/faad2)、[Opus / opusfile / libogg](https://github.com/xiph/opus)、libmpeg2 | GPL-2.0 / BSD-3-Clause | FAAD2、Xiph.Org、libmpeg2 贡献者 |
| [curl](https://github.com/curl/curl)、[Mbed TLS](https://github.com/Mbed-TLS/mbedtls)、[FreeType](https://github.com/freetype/freetype)、[libpng](https://github.com/pnggroup/libpng)、[zlib](https://github.com/madler/zlib)、[cJSON](https://github.com/DaveGamble/cJSON)、Expat、IJG JPEG、D-Bus | 各类开源协议 | 各上游开源项目 |
| [Material Symbols](https://github.com/google/material-design-icons)、Noto 与 Outfit 字体 | Apache-2.0 / OFL-1.1 | Google LLC / Outfit 作者 |
| 商店图标主题（`MacTahoe`、`McMojave Circle`、`Tela Circle`、`Delta`） | GPL-3.0 / CC BY-NC-ND 4.0 | vinceliuice / Delta-Icons |
| 内置预设壁纸 | Public Domain / CC BY-SA 3.0 | NASA / ESA / STScI / ISS Crew；Half Dome, Yosemite by David Iliff (Diliff) |

### 支持与反馈

如果您觉得 AriaOS 对您有帮助，欢迎点一个 **Star** 或分享给其他用户。任何建议与问题均可通过 [GitHub Issues](https://github.com/VangerXiao/AriaOS/issues) 提交，或发邮件至 `z3195253397@163.com`。
