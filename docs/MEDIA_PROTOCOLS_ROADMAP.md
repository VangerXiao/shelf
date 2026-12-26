# Shelf 媒体协议/编解码规划：LHDC、AirPlay、DLNA

> 状态：规划记录，当前阶段不实现。
> 记录时间：2026-12-26
> 适用：R1 Shelf（Ingenic X1600E / MIPS32r2 / 480x800 / 64 MiB RAM）

---

## 1. LHDC：留到后续独立项目 `Hiby-LHDCport`

### 1.1 结论

LHDC **可以做**，但当前不并入 Shelf 主线。等现有 UI/稳定性工作结束后，单独开一个项目：

```text
项目名：Hiby-LHDCport
目标：做成所有第三方系统都能移植的 LHDC 编解码库，
      再把它接回 Shelf / R1 的 BlueALSA。
```

### 1.2 为什么单独开项目

- LHDC 不是 Shelf 应用层功能，它涉及：
  - LHDC 编解码核心；
  - A2DP vendor codec 协商（BlueALSA / BlueZ / 其他协议栈）；
  - 平台音频管线、PCM 格式、RTP 封装、ABR；
  - MIPS/ARM/RISC-V/ESP32 等多平台编译与性能验证；
  - 编解码认证与专利边界。
- 直接塞进 Shelf 会把系统、蓝牙协议栈、编码器、固件打包和 UI 混在一起，后续很难复用。

### 1.3 社区现状（2026-12 调研）

可用开源编码器：

- <https://github.com/WillyBilly06/LHDC-V5-Encoder>
  - 从 AOSP 的 Rust 实现移植的 **C99 LHDC V5 lossy 编码器**
  - Apache-2.0；FFT 部分含 BSD-3-Clause KISS FFT
  - 12 个 C 文件，无 OS 依赖，可不用 malloc
  - 44.1/48/96/192 kHz；S16/S24；400k~1Mbps
  - 编码上下文：192k 约 117 KB，96k 约 73 KB，48k 约 51 KB
  - 与 AOSP Rust 参考实现 bit-exact 的测试（项目 README 声明）
- 配套解码器：<https://github.com/WillyBilly06/LHDC-V5-Decoder>

本地已克隆：

```text
D:\r1fw\work\lhdc-v5-encoder
```

### 1.4 已做的验证

容器内用 gcc 和 `mipsel-linux-musl-gcc` 编译了 V5 编码器，并在 `qemu-mipsel-static` 下跑 10 秒 PCM 编码（非 R1 实机，仅作数量级验证）：

| 采样率 | 10s PCM 编码耗时（qemu-mipsel） | 输出大小 |
|---|---:|---:|
| 48 kHz / 16bit / 400kbps | 约 107 ms | 约 504 KB |
| 96 kHz / 16bit | 约 286 ms | 约 1008 KB |
| 192 kHz / 16bit | 约 247 ms | 约 504 KB |

结论：48k/96k 在 CPU 和内存上对 R1 是可行的候选；真机仍需实测。C99 编码器上下文只有几十 KB，不占 64 MiB RAM 的大头。

### 1.5 R1 当前 BlueALSA 的状态

本地源码：

```text
D:\r1fw\work\bluez-alsa
```

- BlueALSA 5.0 已经包含 LHDC 架构：
  - `src/a2dp-lhdc.c` / `.h`
  - `--enable-lhdc`
  - LHDC V2/V3/V5 的 SEP、caps、配置协商、RTP 头
- 但 V5 的 encoder/decoder 线程仍是占位：

```c
case A2DP_CODEC_VENDOR_ID(LHDC_V5_VENDOR_ID, LHDC_V5_CODEC_ID):
    error("LHDC v5 is not supported yet");
```

- 当前 Shelf `rootfs.squashfs` 里的 `bluealsad` **没有编入 LHDC**（只有 LHDC 名称字符串，没有 `a2dp-lhdc.c` 实现）；rootfs 也没有 `liblhdc`。
- rootfs 当前有 LDAC / aptX / aptX HD / AAC / SBC，没有 LHDC 库。

### 1.6 `Hiby-LHDCport` 建议架构

```text
Hiby-LHDCport/
├─ core/                 # 纯 C，无 OS 依赖
│  ├─ encoder/           # LHDC V5 编码
│  ├─ decoder/           # 后续可选
│  ├─ bitstream/         # 帧头、RTP payload、ABR 辅助
│  └─ tables/            # 常量表
├─ include/
│  ├─ lhdc_core.h        # 稳定 C API
│  └─ lhdc_platform.h    # 可选平台钩子
├─ adapters/
│  ├─ bluealsa/          # BlueALSA a2dp-lhdc.c V5 分支
│  ├─ bluez/             # 后续
│  ├─ pipewire/          # 后续
│  ├─ android-aosp/      # 后续
│  └─ esp32/             # 后续
├─ tests/
│  ├─ conformance/       # 与 AOSP/Rust 参考 bit-exact
│  ├─ loopback/          # encode -> decode
│  └─ bench/             # 各平台 CPU/RAM/延迟
├─ tools/
└─ docs/
   ├─ PORTING.md
   ├─ API.md
   └─ LICENSE_NOTES.md
```

设计原则：

- 核心库不依赖 LVGL、BlueALSA、SDL、GLib、pthread；只依赖 C99 和 `libm`（初始化时可用）。
- 允许无 malloc（静态上下文）和有 malloc 两种构建；R1 使用有界静态/一次性分配。
- 采样率上限编译期可裁剪：`48k / 96k / 192k`。
- 明确 little-endian 约束；若支持大端平台，要在 porting 层做字节序转换。
- 把 A2DP 协议相关（vendor codec ID、caps、RTP media header、ABR）留在 adapter，不污染核心。
- 单元测试必须包含：
  - 参考流 bit-exact；
  - 不同采样率/位深/bitrate；
  - 中途切换 bitrate；
  - 编码器输出帧边界与 RTP 帧数；
  - 48k/96k 实时性；
  - 内存占用和无 malloc 模式。

### 1.7 接回 R1 的步骤（后续项目阶段）

1. 把 `lhdc-v5-encoder` 作为 `third_party/lhdcv5` 或独立子模块放进 `Hiby-LHDCport`。
2. 在 `bluez-alsa/src/a2dp-lhdc.c` 补 V5 **source encoder** 分支：
   - 读 `a2dp_lhdc_v5_t` 的采样率、位深、max/min bitrate、low_latency、MTU；
   - `lhdcv5_enc_init_encoder(...)`；
   - 把 BlueALSA 的 int32 PCM 转 packed S16/S24 立体声；
   - 调 `lhdcv5_enc_encode()`，把输出写进现有 `rtp_lhdc_media_header`；
   - 补 ABR 策略（队列深度 -> bitrate index）。
3. 保留 V3/V4 的 `lhdcBT` 路径不动；V5 独立分支。
4. 交叉编译 `bluealsad`：
   - 使用 R1 的 MIPS 工具链和 rootfs sysroot；
   - 先只做 `a2dp-source` 的 V5 encoder，sink/decoder 可后置。
5. 把新的 `bluealsad` 放进 Shelf `rootfs.squashfs`，不要直接改可写分区；升级仍走 rootfs/OTA 流程。
6. 用 LHDC V5 耳机测：
   - 能否发现/协商 V5；
   - 44.1/48/96k 实际音质；
   - 切歌/暂停/断连重连；
   - CPU 占用、音频 underrun、延迟；
   - 与 LDAC/aptX 的切换和优先级。
7. 再决定是否进正式固件；先放实验分支/测试卡。

### 1.8 版本与兼容性

- C99 编码器是 **LHDC V5**；如果耳机只支持 LHDC V3/V4，不能直接使用它。
- BlueALSA 的 V5 caps 目前只暴露 44.1/48/96 kHz，不含 192 kHz；如需 192k，要同时改 caps/协商。
- V5 decoder / A2DP sink 可后置；R1 主要需求是 source（播放到 LHDC 耳机）。
- 最好向用户确认目标耳机型号和支持的 LHDC 版本。

### 1.9 许可/认证

- C99 编码器：Apache-2.0（FFT 部分 BSD-3-Clause）。
- **LHDC 本身是 Savitech/HWA 的专有编解码器**；开源实现不等于获得 LHDC 商标、认证或专利授权。
- 个人测试/研究可做；如果要对外销售或宣传“支持 LHDC”，需要单独做专利/认证评估；文档中不要默认把它当作可商用免授权项。

### 1.10 不当前做

- 不在 Shelf 当前 UI/稳定性收尾阶段实现 LHDC。
- 不改当前 BlueALSA/rootfs。
- 不把 LHDC 核心代码放进 Shelf 源码树，等 `Hiby-LHDCport` 独立项目稳定后再集成。

---

## 2. 前置基础：公共 HTTP/HTTPS 客户端层（先做）

### 2.1 为什么先做

DLNA 的媒体下载只是 HTTP 的第一种用途；后续至少还有：

- 接入大模型 API 的文字对话 App（HTTPS + JSON + SSE/流式响应 + 超时/取消）
- 网易云音乐等在线音乐/歌词/封面 API（HTTPS + JSON + Cookie/Headers）
- 天气、时间同步、固件/资源更新（HTTPS + JSON/二进制下载）
- 以后其他第三方服务

如果 DLNA 自己写一个裸 `socket + HTTP GET`，这些能力以后会重复实现。因此先把 HTTP/HTTPS 做成 Shelf 的公共基础模块，DLNA 只是它的第一个消费者。

### 2.2 当前状态

- Shelf 已有：
  - `src/cjson/`：cJSON；
  - `src/shelf_net.c`：网络/WiFi 辅助；
  - 原生 socket 代码（WiFi/蓝牙等）；
  - 没有通用 HTTP 客户端、没有 TLS 封装、没有 CA bundle 管理。
- Shelf 主程序是 **static musl** 构建，目标链接是 `-static`。
- R1 rootfs 有：
  - `/usr/bin/wget`
  - `/usr/lib/libssl.so.1.1`、`libcrypto.so.1.1`、`libz.so`
  - `/etc/ssl/certs`（目前没有可用的 CA bundle）
- 工具链/rootfs 里**没有** `libssl.a` / `libcrypto.a`，Shelf 作为静态二进制不能直接链接 rootfs 的动态 OpenSSL。

### 2.3 推荐架构

```text
src/shelf_http.c / .h        # 公共 HTTP/HTTPS 客户端
  ├─ URL 解析                # http/https, host, port, path/query, userinfo
  ├─ DNS / TCP / timeout     # getaddrinfo, connect timeout, read timeout, cancel
  ├─ TLS 后端（可插拔）      # mbedTLS 静态 / 或后续独立 helper
  ├─ HTTP/1.1 请求/响应      # GET/POST/PUT, headers, JSON/二进制 body
  ├─ chunked / Content-Length
  ├─ redirects（最大次数）
  ├─ SSE/流式回调            # 边收边回调，适合 LLM 流式输出
  ├─ 下载到文件              # DLNA / 固件下载复用
  └─ 错误码/日志             # 不打印 Authorization/Cookie 等敏感头
```

建议 API 形态（实现时可调整）：

```c
typedef size_t (*shelf_http_write_cb_t)(
    const uint8_t * data, size_t len, void * user);

typedef struct {
    const char * method;          /* "GET", "POST" */
    const char * url;             /* http:// 或 https:// */
    const char * content_type;    /* 可空 */
    const void * body;
    size_t body_len;
    const char * const * headers; /* "Name: value"，以 NULL 结尾 */
    int timeout_ms;
    int max_redirects;
    size_t max_body;
    shelf_http_write_cb_t on_data; /* 非空时流式输出，不保留大 body */
    void * user;
    volatile bool * cancel;
} shelf_http_request_t;

typedef struct {
    int status;
    char * headers;      /* 或提供 shelf_http_header_get() */
    uint8_t * body;
    size_t body_len;
} shelf_http_response_t;

bool shelf_http_request(const shelf_http_request_t * req,
                        shelf_http_response_t * resp);
bool shelf_http_download(const char * url, const char * dest_path,
                         shelf_http_progress_cb_t progress, void * user);
```

### 2.4 TLS 方案选择

**推荐方案：mbedTLS 静态编入 Shelf**

- 理由：Shelf 已是静态 musl；把一个小型 TLS 库静态编入最干净，不需要额外进程/IPC，适合流式 LLM 响应。
- mbedTLS 支持 TLS 1.2/1.3、证书校验、SNI；Apache-2.0。
- 需要增加 CA bundle，例如 `/opt/shelf/assets/ca-certificates.crt` 或 rootfs `/etc/ssl/certs/ca-certificates.crt`；默认严格校验证书，不默认跳过校验。
- 代价：Shelf 二进制/内存增加，需要交叉编译 mbedTLS；首次接入时要做证书/时间/域名验证测试。

备选方案：

1. **独立 helper 进程**：写一个动态链接 rootfs OpenSSL 1.1 的 `shelf-http-helper`，Shelf 通过管道/Unix socket 与它通信。  
   - 优点：不用静态 TLS；rootfs 已有 OpenSSL。
   - 缺点：多进程/IPC、流式/取消/重定向协议都要自己定义；工具链需要匹配 rootfs 的 glibc；维护复杂。
2. **只用 wget**：简单文件下载可以；不适合 JSON API、SSE、取消/超时/自定义 headers。
3. 静态 OpenSSL：能用，但体积和维护成本高于 mbedTLS，不作为首选。

### 2.5 设计约束

- 默认只发 HTTP/1.1；不实现 HTTP/2。
- 不主动发 `Accept-Encoding: gzip`；避免额外解压依赖。
- 支持 `Content-Length`、`Transfer-Encoding: chunked`、`Connection: close`；SSE 走 chunked/流式回调。
- 超时/取消必须覆盖 DNS、connect、TLS 握手、读响应全过程；不能卡死 UI 线程。
- 所有网络调用放到 worker 线程；UI 只通过回调/定时器消费结果；App 退出/切歌时要能取消。
- 限制：最大响应体、最大 header 大小、最大 redirect 次数；防止恶意/异常响应耗尽内存。
- 禁止在日志打印 `Authorization`、`Cookie`、API Key、完整 URL query。
- TLS 默认校验证书；CA bundle 随包/rootfs 提供；系统时间不正确时给出明确错误。
- JSON 使用现有 cJSON；流式 JSON/SSE 由上层解析。
- 不假设“所有 API 都是简单 GET”：预留 POST JSON、自定义 headers、Cookie 存储接口。

### 2.6 分阶段交付

- **阶段 0**：纯 HTTP（无 TLS）客户端 + URL 解析 + chunked + 超时/取消 + 单元测试/本地测试服务器。
- **阶段 1**：mbedTLS 接入 + CA bundle + HTTPS 测试（证书校验、SNI、重定向、超时）。
- **阶段 2**：`shelf_http_download()` 给 DLNA 使用；支持进度、取消、临时文件/原子重命名。
- **阶段 3**：上层 API 封装（JSON GET/POST、SSE 流式、Cookie），供后续 LLM/音乐/天气 App 使用。

---

## 3. AirPlay：可以补，优先做

### 3.1 现状

R1 Shelf rootfs **已经带 shairport**：

```text
/usr/bin/shairport
/usr/bin/shairport_on.sh
/usr/bin/shairport_off.sh
```

- shairport 自己带 `tinysvcmdns` mDNS，不依赖 Avahi；
- 支持 `-o pipe -- <fifo>` 输出；
- 支持 metadata FIFO（stock shairport 有 `AIRPLAY:...` 元数据协议）；
- Compas 原厂已有完整实现：
  - `D:\repos\compas-player\src\network\airplay\airplay_control.c`
  - `airplay_bridge.c`
  - `airplay_metadata.c`
  - 以及 UI 的 `gui_network_receivers.c`

Shelf 当前只有 shairport 二进制，没有 AirPlay 的启动/音频桥接/UI/元数据逻辑。

### 3.2 方案

移植 Compas 的 AirPlay 接收链路，但适配 Shelf 音频服务：

```text
shairport -a <设备名> -M /tmp -b 160 -o pipe -- /tmp/airplay_audio.fifo
        │
        ▼  raw s16le 44.1k stereo
airplay bridge thread
        │  shelf_audioc_stream_open(44100, 2, "s16le", "airplay", priority)
        ▼
shelf-audiod -> 内置扬声器 / 蓝牙 DAC / USB DAC
```

需要做：

1. AirPlay 开关（设置 → 网络/无线，或快捷抽屉）；
2. `shairport` 启停、FIFO 创建/清理、异常退出重试；
3. FIFO PCM 桥接到 `shelf_audioc`（44.1k/s16le/stereo）；
4. 本地音乐/蓝牙 DAC/AirPlay 的互斥与抢占；
5. AirPlay 播放中的 overlay/标题/艺人/封面（可选）；
6. WiFi 未连接时禁用/提示；
7. 测试 iPhone/Mac AirPlay 1 (RAOP) 投送。

### 3.3 工作量与风险

- **可行性高、风险低**：rootfs 不需要新增 daemon，shairport 已存在。
- 主要是把 Compas 的 3 个模块（约 30 KB 源码）接进 Shelf 的音频/UI 生命周期；`audio_output` 换成 `shelf_audioc` 的 PCM 流接口。
- 预计 1~2 天（不含真机网络环境调试）。
- 限制：
  - 是 AirPlay 1 / RAOP 接收，不是 AirPlay 2（多房间/HomeKit 等）;
  - 需要 WiFi 局域网；
  - 采样率固定 44.1k/s16le；
  - 与本地播放/蓝牙 DAC 的抢占需要处理好。

---

## 4. DLNA：只做接收端（Renderer），工作量大于 AirPlay

### 4.1 范围

- R1 **只作为 DLNA/UPnP-AV MediaRenderer 接收端**：手机/PC 把音频投送到 R1 播放。
- 不做 DLNA Server（R1 不对外提供媒体库），不做视频/图片 renderer。
- 音频格式以 `dmrd` 实际支持的 HTTP 媒体类型为准（`dmrd` 声明支持 audio/mpeg、audio/wav、audio/flac、audio/ape、audio/aac 等），复杂编码需要真机实测。

### 4.2 现状

- Compas 使用 stock `/usr/bin/dmrd` + `libupnp` 实现 **DLNA/UPnP-AV MediaRenderer（接收端）**：
  - `D:\repos\compas-player\src\network\services\dlna_control.c`
  - `dmrd` 通过 Unix socket `/data/dmr_streamer` 与伴侣进程通信；
  - 伴侣进程下载 HTTP 媒体、解析 DIDL-Lite、调用本地音频播放。
- Compas 原厂 rootfs：

```text
/usr/bin/dmrd
/usr/lib/libupnp.so.6.4.1
/usr/lib/libixml.so.2.0.8
/usr/lib/libthreadutil.so.6.0.4
/usr/resource/upnp/...
```

- Shelf rootfs：
  - 有 `libixml.so.2.0.8`、`libthreadutil.so.6.0.4`；
  - **没有 `dmrd`、没有 `libupnp.so.6`、没有 `/usr/resource/upnp`**；
  - 因此不能直接复用 Compas 的 `dlna_control`。

### 4.3 两条路线

#### 路线 A：复用原厂 `dmrd`（最快，接近原厂行为）

- 从 Compas 原厂 rootfs 取：
  - `/usr/bin/dmrd`
  - `/usr/lib/libupnp.so.6.4.1` + 软链
  - `/usr/resource/upnp/` 图标
- Shelf rootfs 已有匹配版本的 `libixml`/`libthreadutil`；把 `libupnp` 补进去即可。
- 移植 Compas `dlna_control.c` 的协议部分：
  - 监听 `/data/dmr_streamer`；
  - 处理 `set_uri@` / `play@` / `pause@` / `stop@` / `state@`；
  - 下载 HTTP 音频到临时目录；
  - 解析 DIDL-Lite 标题/艺人/专辑/封面；
  - 调用 Shelf 音频播放。
- HTTP 下载直接复用第 2 节的 `shelf_http_download()`；不要为 DLNA 单独写一套裸 socket 下载器。后续 LLM/音乐/天气 App 共用同一套 HTTP 栈。
- 可参考 Compas 的 `http_client`/`download`（约 80 KB）作为行为参考，但 Shelf 侧以 `shelf_http` 的 API 为准。
- 还要确认 `/data`、`/usr/resource/upnp` 在 Shelf rootfs 的写权限和挂载方式。
- 预计 2~4 天 + rootfs 改写 + 真机测试。
- 风险：`dmrd` 是 stock 二进制，不是开源代码；如果项目要完全开源/长期维护，需要评估再分发许可。

#### 路线 B：开源 DLNA Renderer（授权更干净，集成更多）

- 选 `gmediarender` / `upmpdcli` / 自研 libupnp renderer；
- 需要交叉编译、处理依赖、改音频输出、适配 R1 的 rootfs；
- 预计 3~5 天，且不一定比 stock `dmrd` 更稳定。
- 适合作为长期开源替代方案，不是最快上线方案。

### 4.4 建议

1. **先做 AirPlay**：rootfs 已有 shairport，改动集中在 Shelf 应用层，风险最低。
2. 再做 **DLNA 路线 A**：复用原厂 `dmrd`，最快接近原厂体验；同时保留以后切开源 renderer 的接口。
3. DLNA 只做 **音频 MediaRenderer（接收端）**，不做视频/图片/DLNA Server；范围明确。
4. 需要用户确认：
   - 想要“手机投送到 R1 播放”，还是“R1 作为服务器给其他设备播放”？
   - 目前按“接收端/Renderer”理解；如果是 DLNA Server，方案会完全不同（minidlna/gerbera 等）。

---

## 5. 推荐实施顺序

1. 现有 Shelf UI/稳定性收尾（Gemini 的 WPS/相册/视频工作）。
2. **公共 HTTP/HTTPS 基础层**（先做；DLNA 与后续 LLM/音乐/天气 App 共用）。
3. **AirPlay 接收**（1~2 天，低风险，rootfs 就绪）。
4. **DLNA 接收端**（仅 Renderer，路线 A，2~4 天，需要 rootfs 补 dmrd/libupnp）。
5. 收尾后启动 **Hiby-LHDCport** 独立项目；成熟后再把 LHDC V5 接到 BlueALSA/rootfs。
6. 最后再考虑多协议统一 UI（AirPlay / DLNA / 蓝牙 DAC / 本地播放互斥与状态展示）。

---

## 6. 参考位置

```text
Shelf:
  D:\repos\shelf
  D:\repos\shelf\src\shelf_audioc.c / .h
  D:\repos\shelf\src\app_settings.c        # 网络设置/快捷开关
  D:\repos\shelf\src\shelf_drawer.c        # 快捷抽屉
  D:\r1fw\work\shelf_card\rootfs.squashfs

Compas:
  D:\repos\compas-player\src\network\airplay\
  D:\repos\compas-player\src\network\services\dlna_control.c
  D:\repos\compas-player\src\ui\network\gui_network_receivers.c
  D:\repos\compas-player\src\ui\network\gui_network_services.c
  D:\r1fw\work\compas_card.squashfs        # 含 dmrd/libupnp/shairport

LHDC:
  D:\r1fw\work\lhdc-v5-encoder
  D:\r1fw\work\bluez-alsa\src\a2dp-lhdc.c
  D:\r1fw\work\shelf_card\rootfs.squashfs
```

---

## 7. 待确认

1. AirPlay 只需 AirPlay 1（RAOP）接收，还是必须 AirPlay 2？
2. LHDC 目标耳机型号和支持的 LHDC 版本（V5 / V3 / V4）？
3. DLNA 的 `dmrd` 是原厂闭源二进制：允许直接复用，还是必须走开源 Renderer 方案？
4. HTTP/HTTPS 基础层是否接受 **mbedTLS 静态编入 Shelf + 增加 CA bundle** 的方案？（推荐；如必须用 rootfs OpenSSL，则要走独立 helper 进程。）
