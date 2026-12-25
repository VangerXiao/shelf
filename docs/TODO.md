# Shelf TODO

## 蓝牙 DAC 模式：手机封面传输配套 App

状态：暂缓，当前阶段不实现。

### 背景

Shelf 已经支持 AVRCP 1.6 封面取图路径：

- 从 BlueZ `org.bluez.MediaPlayer1` 读取 `ObexPort` 和 `Track.ImgHandle`
- 通过 L2CAP/OBEX 拉取 BIP 封面
- 支持 Baseline / Progressive JPEG（libjpeg 回退）

但实机日志显示，手机虽然提供了播放器路径和标题/歌手元数据，却始终没有提供封面句柄：

```text
bt avrcp: remote target=D8:AD:49:A8:1F:AE
  player=/org/bluez/hci0/dev_D8_AD_49_A8_1F_AE/avrcp/player0
  available=1 handle=0 obex=0 title=...
```

也就是手机端没有通过 AVRCP/BIP 暴露 `ObexPort` / `ImgHandle`，Shelf 不会进入取图流程，日志中也没有 `received phone cover` 或 `phone cover download failed`。

### 后续方案

开发一个手机配套 App：

1. 从系统媒体会话读取当前播放的标题、歌手、专辑和封面。
2. 通过蓝牙把封面和元数据发送给 R1（候选通道：BLE GATT、经典蓝牙 RFCOMM 或已有 A2DP/AVRCP 连接上的自定义协议）。
3. Shelf 侧新增接收服务，把封面缓存到 `/usr/data/bt_cover/` 并通知蓝牙 DAC 页面刷新。
4. 保留现有 AVRCP/BIP 自动取图路径，优先使用手机直接提供的封面；配套 App 作为通用兜底。

### 不在当前阶段做

- 不改动当前蓝牙音频编码/传输链路。
- 不因为手机不支持 BIP 而继续扩展 AVRCP 取图逻辑。
