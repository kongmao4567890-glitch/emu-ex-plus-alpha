# EX Emulators

The EX Emulator project is a series of emulators primarily targeting Android and Linux with a minimalist UI 
and a focus on low audio/video latency. They consist of 3 components:

1. Imagine, a platform abstraction library
2. EmuFramework, a common application framework library
3. The emulator applications themselves

## Requirements

Android: Any 64-bit device or a 32-bit device with at least Android 2.3 going as far back as the Xperia Play  
Linux: A desktop with OpenGL 3.3 support or the Pandora handheld

Saturn.emu requires a 64-bit device.

## Building

See doc/INSTALL in Imagine and EmuFramework

## Android builds

### 本分支：游戏列表与滤镜

点击列表中的新游戏会在上方预览区显示加载进度，列表、滚动位置和选中项保持可见。
加载期间暂停接收点击、返回键和导航栏操作，避免重复加载或提前关闭加载任务。
再次点击已加载的游戏仍会进入游戏。

在 **视频 → 图像效果** 中可以选择：

- **Dot Clear（荧光点）**：基于 Roc-Y（脑浆油条）Phosphor Dot v3.3 的 `Dot-clear.glslp` 默认参数，按亮度调整圆点大小。
- **锐利双线性**：平滑像素边缘，同时保留较清晰的像素轮廓。
- **CRT 扫描线（轻量）**：固定扫描线，无逐帧闪烁。
- **CRT Lottes（曲面 / 辉光）**：扫描线、RGB 荫罩、屏幕曲率及辉光。
- **CRT Lottes（快速 / 平面）**：保留 Lottes 扫描线和荫罩，关闭曲率及辉光以减少计算量。

CRT-Lottes 改编自 Timothy Lottes 的公有领域算法，来源为
[libretro/glsl-shaders](https://github.com/libretro/glsl-shaders/blob/master/crt/shaders/crt-lottes.glsl)。
这些是内置显示滤镜，使用三倍分辨率中间纹理，并沿用现有的图像插值设置。
原有 hq2x、Scale2x、预缩放及遮罩选项继续可用，已有配置编号保持不变。
Dot Clear 在三倍整数中间纹理上合并色彩调整和圆点渲染，再沿用模拟器的缩放；与 RetroArch 直接按屏幕尺寸渲染相比，非三倍缩放下的点阵大小和插值可能不同。
Dot Clear 保留作者的商业使用限制，来源和适配说明见 [第三方说明](EmuFramework/doc/dot-clear.md)。
这次实现不包含导入 DuckStation / ReShade / Slang 滤镜包的功能。

构建产物请使用[本仓库的 Actions](https://github.com/kongmao4567890-glitch/emu-ex-plus-alpha/actions/workflows/build.yml)
或[预发布下载](https://github.com/kongmao4567890-glitch/emu-ex-plus-alpha/releases/tag/Pre-release)。

### Google Play

The latest stable builds are available on the Play Store via my [developer page](https://play.google.com/store/apps/collection/cluster?gsr=SktqGFp2dmEzNmZEOXhIaXV4b2ZkYXBaTHc9PbICKwoOCgpjb20uUGNlRW11EAcSFwgCEhM1MDUxMDg2NTA4NjQ2MzQ4OTg2GACwEgA%3D:S:ANO1ljKaDG4&hl) 
and directly help fund development.

### Nightly builds

Latest builds from continuous integration:

| Name                    | Status                            | File                                       |
|-------------------------|-----------------------------------|--------------------------------------------|
| EX emulators            | [![Build Status][Build]][Actions] | [![Emulator][Download]][EX emulators]      |
| 2600 emu                | [![Build Status][Build]][Actions] | [![Emulator][Download]][2600 emu]          |
| C64 emu                 | [![Build Status][Build]][Actions] | [![Emulator][Download]][C64 emu]           |
| GBA emu                 | [![Build Status][Build]][Actions] | [![Emulator][Download]][GBA emu]           |
| GBC emu                 | [![Build Status][Build]][Actions] | [![Emulator][Download]][GBC emu]           |
| Lynx emu                | [![Build Status][Build]][Actions] | [![Emulator][Download]][Lynx emu]          |
| MD emu                  | [![Build Status][Build]][Actions] | [![Emulator][Download]][MD emu]            |
| MSX emu                 | [![Build Status][Build]][Actions] | [![Emulator][Download]][MSX emu]           |
| NEO emu                 | [![Build Status][Build]][Actions] | [![Emulator][Download]][NEO emu]           |
| NES emu                 | [![Build Status][Build]][Actions] | [![Emulator][Download]][NES emu]           |
| NGP emu                 | [![Build Status][Build]][Actions] | [![Emulator][Download]][NGP emu]           |
| PCE emu                 | [![Build Status][Build]][Actions] | [![Emulator][Download]][PCE emu]           |
| Saturn emu              | [![Build Status][Build]][Actions] | [![Emulator][Download]][Saturn emu]        |
| Snes9x EX 1.43          | [![Build Status][Build]][Actions] | [![Emulator][Download]][Snes9x EX 1.43  ]  |
| Snes9x EX Plus          | [![Build Status][Build]][Actions] | [![Emulator][Download]][Snes9x EX Plus]    |
| Swan emu                | [![Build Status][Build]][Actions] | [![Emulator][Download]][Swan emu]          |

[Actions]: https://github.com/Rakashazi/emu-ex-plus-alpha/actions/workflows/build.yml
[Build]: https://github.com/Rakashazi/emu-ex-plus-alpha/actions/workflows/build.yml/badge.svg
[Download]: https://img.shields.io/badge/Download-blue
[EX emulators]: https://github.com/Rakashazi/emu-ex-plus-alpha/releases/download/Pre-release/EX-Emulators.zip
[2600 emu]: https://github.com/Rakashazi/emu-ex-plus-alpha/releases/download/Pre-release/2600Emu.zip
[C64 emu]: https://github.com/Rakashazi/emu-ex-plus-alpha/releases/download/Pre-release/C64Emu.zip
[GBA emu]: https://github.com/Rakashazi/emu-ex-plus-alpha/releases/download/Pre-release/GbaEmu.zip
[GBC emu]: https://github.com/Rakashazi/emu-ex-plus-alpha/releases/download/Pre-release/GbcEmu.zip
[Lynx emu]: https://github.com/Rakashazi/emu-ex-plus-alpha/releases/download/Pre-release/LynxEmu.zip
[MD emu]: https://github.com/Rakashazi/emu-ex-plus-alpha/releases/download/Pre-release/MdEmu.zip
[MSX emu]: https://github.com/Rakashazi/emu-ex-plus-alpha/releases/download/Pre-release/MsxEmu.zip
[NEO emu]: https://github.com/Rakashazi/emu-ex-plus-alpha/releases/download/Pre-release/NeoEmu.zip
[NES emu]: https://github.com/Rakashazi/emu-ex-plus-alpha/releases/download/Pre-release/NesEmu.zip
[NGP emu]: https://github.com/Rakashazi/emu-ex-plus-alpha/releases/download/Pre-release/NgpEmu.zip
[PCE emu]: https://github.com/Rakashazi/emu-ex-plus-alpha/releases/download/Pre-release/PceEmu.zip
[Saturn emu]: https://github.com/Rakashazi/emu-ex-plus-alpha/releases/download/Pre-release/SaturnEmu.zip
[Snes9x EX 1.43]: https://github.com/Rakashazi/emu-ex-plus-alpha/releases/download/Pre-release/Snes9xEX.zip
[Snes9x EX Plus]: https://github.com/Rakashazi/emu-ex-plus-alpha/releases/download/Pre-release/Snes9xEXPlus.zip
[Swan emu]: https://github.com/Rakashazi/emu-ex-plus-alpha/releases/download/Pre-release/SwanEmu.zip
