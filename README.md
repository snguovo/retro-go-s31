# Retro-Go S31

中文 | [English](#english)

DNESP32S31 上的 Retro-Go 移植版，整理成了更接近 ESP-IDF 的工程结构。

本工程面向 DNESP32S31 开发板，使用 ATK-MD0240
2.4 寸 320x240 SPI LCD（ST7789）。固件会打包多个 Retro-Go 应用：

- `launcher`：游戏选择器和系统菜单
- `retro-core`：NES、Game Boy、Game Boy Color、Game & Watch、SNES 等核心
- `gbsp`：Game Boy Advance 核心

## 实机展示

| 中文 ROM 列表和游戏预览 | 虚拟按键和菜单 |
| --- | --- |
| <img src="https://raw.githubusercontent.com/PIGEON-SOFT/retro-go-s31/main/docs/media/retro-go-s31-game-list.jpg" alt="Retro-Go S31 game list" width="420"> | <img src="https://raw.githubusercontent.com/PIGEON-SOFT/retro-go-s31/main/docs/media/retro-go-s31-controls.jpg" alt="Retro-Go S31 controls" width="420"> |

[![Retro-Go S31 demo video](https://raw.githubusercontent.com/PIGEON-SOFT/retro-go-s31/main/docs/media/retro-go-s31-controls.jpg)](https://github.com/PIGEON-SOFT/retro-go-s31/releases/download/v0.1.1/retro-go-s31-demo.mp4)

[查看演示视频 / 下载 MP4](https://github.com/PIGEON-SOFT/retro-go-s31/releases/download/v0.1.1/retro-go-s31-demo.mp4)

## 当前状态

这是一个可以分享和继续开发的 S31 移植版本。

最近更新：

- 2026 年 12 月 3 日（snguovo）：完成 DNESP32S31 板级适配，整理 ESP-IDF v6.1.1 构建，修复 I²C 与编译告警，并设置默认静音。
- 已合入 [wu0uw/retro-go-s31](https://github.com/wu0uw/retro-go-s31) 的 ES8389
  音频修复和经典蓝牙手柄支持，原始更新由 oowu / wu0uw 完成。
- 2026 年 6 月 1 日已修复 GBA 游戏无法正常写入备份存档的问题。

已知问题：

- ES8389 音频使用 48 kHz、16-bit I2S，并通过 GPIO2 输出 MCLK。
  如果仍遇到噪声、无声或 BGM 异常，请提交 issue，并尽量附上游戏/核心名称和串口日志。
- 联机功能仍处在实验阶段，不建议把它当作稳定功能使用。

本仓库不包含商业 ROM、BIOS、封面包或 SD 卡游戏内容。

## 硬件

- DNESP32S31
- ATK-MD0240 2.4 寸 320x240 SPI LCD（ST7789）
- XL9555 扩展器上的按键、LCD 复位和背光控制
- FAT32 格式 SD 卡
- ES8389 音频和开发板扬声器输出

## 编译

需要使用 **ESP-IDF v6.1.1**，目标芯片为 `esp32s31`。

```sh
. $IDF_PATH/export.sh
export RG_BUILD_DIR="$PWD/build/idf611"
idf.py -B "$RG_BUILD_DIR" set-target esp32s31
idf.py -B "$RG_BUILD_DIR" build
```

顶层工程是 ESP-IDF 包装工程。`idf.py build` 会自动构建并打包完整的 Retro-Go
多应用镜像。将 `RG_BUILD_DIR` 放在 ASCII 路径下可避免 ESP-IDF 6.1.1 在中文路径下
生成错误的工具链参数；三个应用的构建产物会放在 `$RG_BUILD_DIR/apps/`。

常用自定义目标：

```sh
idf.py -B "$RG_BUILD_DIR" rg-build-apps   # 只构建 launcher、retro-core 和 gbsp
idf.py -B "$RG_BUILD_DIR" rg-image        # 构建并打包完整镜像
idf.py -B "$RG_BUILD_DIR" rg-flash        # 构建、打包并烧录
idf.py -B "$RG_BUILD_DIR" rg-monitor      # 打开串口监视器
idf.py -B "$RG_BUILD_DIR" rg-clean        # 清理子应用构建产物
```

## 镜像文件和烧录

完整全量镜像是：

```text
$RG_BUILD_DIR/retro-go-s31-full.img
```

它是从地址 `0x0` 开始烧录的整包镜像，适合发布到开发者社区。不要把
`$RG_BUILD_DIR/retro-go-s31.bin` 当成完整固件，它只是 ESP-IDF 包装工程的小 app bin。

自动烧录：

```sh
idf.py -B "$RG_BUILD_DIR" flash
```

指定串口：

```sh
idf.py -B "$RG_BUILD_DIR" -p /dev/cu.usbserial-10 flash
```

直接烧录完整镜像：

```sh
esptool.py --chip esp32s31 -p /dev/cu.usbserial-10 -b 1500000 \
  write_flash --flash_size detect 0x0 "$RG_BUILD_DIR/retro-go-s31-full.img"
```

如果 1500000 波特率不稳定，可以降低速度：

```sh
ESPBAUD=921600 idf.py -B "$RG_BUILD_DIR" flash
```

## 发布包下载

GitHub Release 提供两个常用附件：

- `retro-go-s31_*.bin`：完整全量固件镜像，从地址 `0x0` 烧录。
- `retro-go-s31-sdcard-template.zip`：SD 卡空目录模板，解压到 FAT32 SD 卡根目录。

Release 里的 `.bin` 和本地构建的 `$RG_BUILD_DIR/retro-go-s31-full.img` 是同类整包镜像，
只是为了兼容部分社区平台要求使用 `.bin` 后缀。

```sh
esptool.py --chip esp32s31 -p /dev/cu.usbserial-10 -b 1500000 \
  write_flash --flash_size detect 0x0 retro-go-s31_*.bin
```

## SD 卡目录

请把 SD 卡格式化为 FAT32。ROM、BIOS 和封面图放在 SD 卡里，不要提交到仓库。

推荐目录结构：

```text
/
├── retro-go/
│   ├── bios/
│   │   ├── gb_bios.bin
│   │   ├── gbc_bios.bin
│   │   ├── fds_bios.bin
│   │   └── msx/
│   ├── config/
│   └── saves/
├── roms/
│   ├── nes/
│   ├── gb/
│   ├── gbc/
│   ├── gba/
│   ├── gw/
│   ├── sms/
│   ├── gg/
│   ├── sg/
│   ├── coleco/
│   ├── pce/
│   ├── lynx/
│   ├── snes/
│   ├── md/
│   └── msx/
└── romart/
    ├── nes/
    ├── gb/
    ├── gbc/
    ├── gba/
    └── ...
```

说明：

- NES 游戏放到 `/roms/nes/`。
- Game Boy 游戏放到 `/roms/gb/`。
- Game Boy Color 游戏放到 `/roms/gbc/`。
- Game Boy Advance 游戏放到 `/roms/gba/`。
- Game & Watch 游戏放到 `/roms/gw/`，需要先用 LCD-Game-Shrinker 打包。
- 封面图放到 `/romart/<system>/`。
- BIOS 不是所有平台都必需，但某些系统或游戏需要 BIOS 才能正常运行。

封面图可以按文件名放置：

```text
/romart/nes/Super Mario Bros.png
```

也可以按 CRC32 放置：

```text
/romart/nes/A/ABCDE123.png
```

在这块板子上，按文件名放封面浏览会更快。

## Wi-Fi

如果构建时启用了网络功能，可以创建：

```text
/retro-go/config/wifi.json
```

示例：

```json
{
  "ssid0": "your-wifi-name",
  "password0": "your-wifi-password"
}
```

为了节省内存，移植调试阶段常用的构建方式会关闭网络：

```sh
python rg_tool.py --target dnesp32s31 install --no-networking launcher retro-core gbsp
```

## 作品简介

Retro-Go S31 是一个运行在 DNESP32S31 开发板上的复古掌机移植项目。
它把 Retro-Go 的多模拟器框架适配到 S31 开发板的 320x240 SPI 屏、XL9555 按键、
SD 卡存储和 ES8389 音频硬件上，目标是在官方开发板上实现一个可以从 SD 卡选择
NES、GB、GBC、GBA、Game & Watch 等游戏的开源复古游戏机。

当前版本已经可以启动菜单、扫描 SD 卡 ROM、运行多个平台的游戏，并整理成
ESP-IDF 风格的工程方便编译和分享。ES8389 音频修复和经典蓝牙手柄支持来自
oowu / wu0uw 的更新。GBA 备份存档问题已在 2026 年 6 月 1 日修复，欢迎社区
开发者继续提交 issue、测试日志和改进 PR。

## 开发说明

更多 S31 相关记录在 [README_S31.md](README_S31.md)。

原 Retro-Go 文档仍然适用于模拟器行为、主题和移植：

- [BUILDING.md](BUILDING.md)
- [PORTING.md](PORTING.md)
- [THEMING.md](THEMING.md)
- [LOCALIZATION.md](LOCALIZATION.md)

## 法律说明

本工程基于 Retro-Go 移植，根目录 `LICENSE` / `COPYING` 为 GPL v2 许可证文本。
第三方模拟器核心和库保留各自的许可证与版权声明，详见对应目录。

本仓库不包含商业 ROM 或受版权保护的游戏 dump。请只使用你有权使用和分发的文件。
发布固件镜像时，请同时提供源码仓库链接和许可证说明。

更多声明见 [NOTICE.md](NOTICE.md)。

## Issue

欢迎 issue 和 pull request，尤其是：

- ES8389 音频兼容性反馈
- 经典蓝牙手柄兼容性反馈
- DNESP32S31 板级支持改进
- SD 卡兼容性反馈
- 模拟器兼容性记录

---

## English

Retro-Go port for the DNESP32S31 board, packaged as an ESP-IDF-friendly
project.

This tree targets the DNESP32S31 board with the ATK-MD0240
2.4-inch 320x240 SPI LCD (ST7789). It builds a multi-app Retro-Go image
containing:

- `launcher`
- `retro-core` for NES, Game Boy, Game Boy Color, Game & Watch, SNES and other
  Retro-Go cores
- `gbsp` for Game Boy Advance

## Gallery

| Chinese ROM list and game preview | Virtual controls and menu |
| --- | --- |
| <img src="https://raw.githubusercontent.com/PIGEON-SOFT/retro-go-s31/main/docs/media/retro-go-s31-game-list.jpg" alt="Retro-Go S31 game list" width="420"> | <img src="https://raw.githubusercontent.com/PIGEON-SOFT/retro-go-s31/main/docs/media/retro-go-s31-controls.jpg" alt="Retro-Go S31 controls" width="420"> |

[![Retro-Go S31 demo video](https://raw.githubusercontent.com/PIGEON-SOFT/retro-go-s31/main/docs/media/retro-go-s31-controls.jpg)](https://github.com/PIGEON-SOFT/retro-go-s31/releases/download/v0.1.1/retro-go-s31-demo.mp4)

[Watch / download the MP4 demo](https://github.com/PIGEON-SOFT/retro-go-s31/releases/download/v0.1.1/retro-go-s31-demo.mp4)

## Status

This is a work-in-progress shareable S31 port.

Recent update:

- Dec 3, 2026 (snguovo): Added DNESP32S31 board support, aligned the ESP-IDF v6.1.1 build,
  fixed I2C and compiler warnings, and enabled default mute.
- The ES8389 audio fix and Classic Bluetooth gamepad support from
  [wu0uw/retro-go-s31](https://github.com/wu0uw/retro-go-s31) have been merged.
  The original update was made by oowu / wu0uw.
- GBA backup save writes were fixed on June 1, 2026.

Known issues:

- ES8389 audio uses 48 kHz, 16-bit I2S with MCLK routed to GPIO2.
  If you still hit noise, silence or BGM problems, please open an issue with
  the game/core name and a serial log if possible.
- Netplay is still experimental and should not be treated as stable.

ROMs, BIOS files, cover packs and SD card contents are not included.

## Hardware

- DNESP32S31
- ATK-MD0240 2.4-inch 320x240 SPI LCD (ST7789)
- XL9555 expander for buttons, LCD reset and backlight control
- FAT32 SD card
- ES8389 audio and the board speaker outputs

## Build

Use **ESP-IDF v6.1.1** with the `esp32s31` target support installed.

```sh
. $IDF_PATH/export.sh
export RG_BUILD_DIR="$PWD/build/idf611"
idf.py -B "$RG_BUILD_DIR" set-target esp32s31
idf.py -B "$RG_BUILD_DIR" build
```

The root project is an ESP-IDF wrapper. `idf.py build` builds and packs the full
Retro-Go multi-app image. Keep `RG_BUILD_DIR` on an ASCII-only path; ESP-IDF
6.1.1 can generate a broken toolchain response-file path when the build
directory contains non-ASCII characters. The app build trees are placed under
`$RG_BUILD_DIR/apps/`.

Useful custom targets:

```sh
idf.py -B "$RG_BUILD_DIR" rg-build-apps   # build launcher, retro-core and gbsp
idf.py -B "$RG_BUILD_DIR" rg-image        # build and pack the full image
idf.py -B "$RG_BUILD_DIR" rg-flash        # build, pack and flash
idf.py -B "$RG_BUILD_DIR" rg-monitor      # open serial monitor
idf.py -B "$RG_BUILD_DIR" rg-clean        # remove app build outputs
```

## Firmware Image And Flashing

The full flash image is:

```text
$RG_BUILD_DIR/retro-go-s31-full.img
```

It is a complete image flashed at offset `0x0`, suitable for community releases.
Do not use `$RG_BUILD_DIR/retro-go-s31.bin` as a full firmware image; that file is only
the small ESP-IDF wrapper app bin.

Auto-detect port:

```sh
idf.py -B "$RG_BUILD_DIR" flash
```

Explicit port example:

```sh
idf.py -B "$RG_BUILD_DIR" -p /dev/cu.usbserial-10 flash
```

Direct full-image flashing example:

```sh
esptool.py --chip esp32s31 -p /dev/cu.usbserial-10 -b 1500000 \
  write_flash --flash_size detect 0x0 "$RG_BUILD_DIR/retro-go-s31-full.img"
```

If 1500000 baud is unstable on your cable, try:

```sh
ESPBAUD=921600 idf.py -B "$RG_BUILD_DIR" flash
```

## Release Downloads

GitHub Releases provide two common assets:

- `retro-go-s31_*.bin`: complete full firmware image, flashed at offset `0x0`.
- `retro-go-s31-sdcard-template.zip`: empty SD card directory template, extracted
  to the root of a FAT32 SD card.

The Release `.bin` file is the same kind of full image as the locally built
`$RG_BUILD_DIR/retro-go-s31-full.img`; the `.bin` suffix is provided for community
platforms that require it.

```sh
esptool.py --chip esp32s31 -p /dev/cu.usbserial-10 -b 1500000 \
  write_flash --flash_size detect 0x0 retro-go-s31_*.bin
```

## SD Card Layout

Format the SD card as FAT32. Put ROMs, BIOS files and covers on the card; do not
commit them to this repository.

Recommended layout:

```text
/
├── retro-go/
│   ├── bios/
│   │   ├── gb_bios.bin
│   │   ├── gbc_bios.bin
│   │   ├── fds_bios.bin
│   │   └── msx/
│   ├── config/
│   └── saves/
├── roms/
│   ├── nes/
│   ├── gb/
│   ├── gbc/
│   ├── gba/
│   ├── gw/
│   ├── sms/
│   ├── gg/
│   ├── sg/
│   ├── coleco/
│   ├── pce/
│   ├── lynx/
│   ├── snes/
│   ├── md/
│   └── msx/
└── romart/
    ├── nes/
    ├── gb/
    ├── gbc/
    ├── gba/
    └── ...
```

Notes:

- NES games go in `/roms/nes/`.
- Game Boy games go in `/roms/gb/`.
- Game Boy Color games go in `/roms/gbc/`.
- Game Boy Advance games go in `/roms/gba/`.
- Game & Watch games go in `/roms/gw/`; they must be packed with
  LCD-Game-Shrinker before use.
- Cover images go under `/romart/<system>/`.
- BIOS files are optional except for systems or games that require them.

Cover art may be filename-based:

```text
/romart/nes/Super Mario Bros.png
```

or CRC32-based:

```text
/romart/nes/A/ABCDE123.png
```

Filename-based covers are faster to browse on this board.

## Wi-Fi

For builds with networking enabled, create:

```text
/retro-go/config/wifi.json
```

Example:

```json
{
  "ssid0": "your-wifi-name",
  "password0": "your-wifi-password"
}
```

The default shared build command used during bring-up disables networking to
save memory:

```sh
python rg_tool.py --target dnesp32s31 install --no-networking launcher retro-core gbsp
```

## Project Description

Retro-Go S31 is a retro handheld console port for the DNESP32S31
development board. It adapts Retro-Go's multi-emulator framework to the S31
board's 320x240 SPI display, XL9555 buttons, SD card storage and ES8389 audio
hardware, with the goal of turning the official board into an open-source retro
game console that can launch NES, GB, GBC, GBA, Game & Watch and other games
from an SD card.

The current version can boot the launcher, scan ROMs from the SD card and run
games on several cores. The project has also been reorganized as an ESP-IDF-style
tree for easier building and sharing. The ES8389 audio fix and Classic Bluetooth
gamepad support come from oowu / wu0uw's update. GBA backup save writes were
fixed on June 1, 2026. Issues, test logs and pull requests are welcome.

## Development Notes

More S31-specific details are in [README_S31.md](README_S31.md).

Original Retro-Go documentation is still useful for emulator behavior, theming
and porting:

- [BUILDING.md](BUILDING.md)
- [PORTING.md](PORTING.md)
- [THEMING.md](THEMING.md)
- [LOCALIZATION.md](LOCALIZATION.md)

## Legal

This project is a port based on Retro-Go. The root `LICENSE` / `COPYING` files
contain the GPL v2 license text. Third-party emulator cores and libraries keep
their own license and copyright notices in their respective directories.

This repository does not include commercial ROMs or copyrighted game dumps.
Only add files you have the right to redistribute. When distributing firmware
images, provide the source repository link and license notices together with the
binary.

See [NOTICE.md](NOTICE.md) for more details.

## Issues

Issues and pull requests are welcome, especially for:

- ES8389 audio compatibility feedback
- Classic Bluetooth gamepad compatibility feedback
- DNESP32S31 board support improvements
- SD card compatibility
- emulator compatibility notes
