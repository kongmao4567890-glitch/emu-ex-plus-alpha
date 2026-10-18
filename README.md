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
- **光栅掩膜（街机 CRT）**：特丽珑式垂直 RGB 荫栅条，配柔和扫描线。三倍中间纹理正好给每个源像素三列，一列一个荧光体。
- **槽状掩膜（电视 CRT）**：家用电视的错位荧光体三元组——相邻源行错开半个槽，形成砖墙状排布，槽间留暗缝。
- **LCD 网格（掌机）**：方形像素格加暗色边框，格内向边缘轻微衰减，适合 GB / GBA / WonderSwan / NGP。使用**四倍**中间纹理（见下）。
- **像素网格（清晰）**：只画像素栅格，不加荫罩、扫描线或偏色。分隔线只在右侧和下侧，因此一排亮像素读起来是连续的瓦片而不是孤立的点。
- **复合视频（色散）**：亮度全带宽、色度约三分之一带宽——当年 RF / 复合输出的抖动天空能读成渐变、相邻列能混出调色板里没有的颜色，就是这么来的。不含逐帧调制，所以没有点爬行和闪烁。

扫描线类滤镜（CRT 扫描线、光栅掩膜、槽状掩膜）的压暗在**线性光**下计算，并按光束自身面积归一化，
因此平均亮度基本不变；光束宽度随亮度加宽，高光处扫描线自然淡出而不是整片压上条纹。
LCD 网格用四倍而非三倍中间纹理：三倍时格内采样点位于 1/6、1/2、5/6，最靠边的一点距边缘 1/6 格，
细到能读成网格线的边框根本不会被采到；四倍的采样点在 1/8、3/8、5/8、7/8，正好留出 2×2 亮区外的一圈单像素边框。

CRT-Lottes 改编自 Timothy Lottes 的公有领域算法，来源为
[libretro/glsl-shaders](https://github.com/libretro/glsl-shaders/blob/master/crt/shaders/crt-lottes.glsl)。
这些是内置显示滤镜，除 LCD 网格用四倍外均使用三倍分辨率中间纹理，并沿用现有的图像插值设置。
原有 hq2x、Scale2x、预缩放及遮罩选项继续可用，已有配置编号保持不变。
Dot Clear 在三倍整数中间纹理上合并色彩调整和圆点渲染，再沿用模拟器的缩放；与 RetroArch 直接按屏幕尺寸渲染相比，非三倍缩放下的点阵大小和插值可能不同。
Dot Clear 保留作者的商业使用限制，来源和适配说明见 [第三方说明](EmuFramework/doc/dot-clear.md)。
这次实现不包含导入 DuckStation / ReShade / Slang 滤镜包的功能。

#### 游戏菜单（分页面板）

游戏中按返回键（或屏幕菜单键）打开深色圆角面板，顶部 **L / 常规 / 金手指 / 存档 / 倒带 / 虚拟按键 / R**，
点标签或按手柄 L1 / R1 切换，按返回关闭二级页或继续游戏。界面图标来自 Lucide（ISC 许可，见 `EmuFramework/res/ui/LICENSE-lucide.txt`），
图集由 `tools/gen-game-menu-atlas.mjs` 生成。

- **常规**：圆形图标网格——基本设置、截图、加速（关 → 各加速级别循环）、快捷设置、触屏设置、模拟器设置、
  重新加载（确认，支持软/硬重启）、退出游戏（确认）、悬浮标设置、系统信息、翻译设置、按键映射、游戏列表。
  - **基本设置**：屏幕方向、声音、音量、加速时播放声音、加速级别（多选 1.5x～8x）、自动存档间隔、覆盖存档前确认、刘海屏全屏。
  - **快捷设置**（悬浮标「设置」也打开这里）：显示比例、画面缩放、图像效果、图像插值、叠加效果及强度。
  - **触屏设置**：虚拟按键显示/隐藏/自动、透明度、按键大小、振动、触摸时显示、高亮按下的按键、自定义按键位置、调整画面位置。
  - **悬浮标设置**：显示/隐藏、左右位置、透明度；展开后显示哪些按钮（勾选，按住左侧拖动排序）。
  - **系统信息**：显示/隐藏、显示位置；时间、内存、电量、FPS、CPU 占用、温度各自勾选并可拖动排序。
- **存档**：缩略图（圆角、居中裁切）、名称（点铅笔图标改名）、`年/月/日 时:分`，读档 / 覆盖 / 删除均先确认；
  自动存档与快速存档也在列表里；底部「新建存档」与损坏风险提示。缩略图与名称保存在存档旁的 `.thumb` 文件。
- **倒带**：横向滑动的倒带缩略图（显示「N 秒前」），点一张确认后回到那一刻；启用倒带开关、倒带存档间隔、倒带长度滑条，
  并显示倒带数量（过大时红字提醒）。
- **金手指**：每条金手指一个开关；底部添加金手指、金手指库、批量删除。
- **虚拟按键**：当前屏幕方向的按键配置列表（默认竖屏/横屏配置，可复制出多套、改名、删除），每套可「使用」或「编辑」。
  编辑器为全屏网格：拖动按键调整位置，点按键可隐藏/删除；顶部工具栏（可收起）有 返回、复位、摇杆（死区/斜向灵敏度/禁用对角线）、
  自定义按键、连招键（2～3 个键同时按下）、连发键、触控范围、透明度、对齐辅助（网格对齐/网格数量）、按键皮肤、背景色；退出时询问是否保存。
- **手柄映射**：已连接设备列表，点击进入该设备的按键映射；以及全部按键映射、输入选项。
- **翻译**：与「翻译设置」相同。

游戏中屏幕边缘的 `>` 是悬浮标：按住可上下拖动、拖到另一侧；点一下展开为一排圆形按钮（默认：金手指、存档、倒带、
加速、截图、翻译、设置，另可勾选快速存档、快速读档、重新加载、声音、菜单、退出游戏），点 `<` 或空白处收起。

「系统信息」打开后在画面上显示 `时间 | MEM 内存 | BATT 电量 | FPS | CPU 占用 温度`，电量为绿色，文字带描边。

**翻译**：在 常规 → 翻译设置 中启用并填入百度翻译开放平台「图片翻译」的 APP ID 和密钥（「申请API」可打开申请页），
选择游戏语言、译文布局（原文定位 / 边框左上对齐）、字号与背景不透明度。游戏中点悬浮标的「翻译」，
当前画面会上传识别，译文覆盖在原文位置；双击译文清除。需要联网（应用因此新增网络权限）。

存档默认放在 ROM 所在文件夹（旧版本里改过的存档路径会重置一次，可在 选项 → 文件路径 → 存档 中再改）；
用系统文件选择器单独打开、所在位置不能写入的游戏，存档仍放在应用文件夹。

#### 搜索游戏

游戏列表顶部的灰色栏就是搜索框：点它在原位弹出输入框和键盘（键盘不全屏，不遮挡列表和预览），
每输入一个字列表即时筛选（多个词用空格分隔，英文不分大小写），按键盘的「搜索」或返回键收起键盘，
筛选保留；搜索栏右侧「清除」恢复全部游戏。筛选时只更新行数，不重新排版整张列表，几千个游戏也不卡。

#### 打开单个游戏

游戏列表顶部的「打开单个游戏（浏览文件）」调用系统文件选择器（不按文件类型过滤），选中后直接进入游戏，
任何 Android 版本都能看到所有文件。应用内的文件浏览器在 Android 11+ 上需要「所有文件访问权限」才能看到
其他应用存放的游戏文件：第一次浏览存储路径时会打开该权限的设置页，「文件位置」里重新列出内部存储与 SD 卡。

#### 超频 / 降频

在 **主机选项**（按游戏保存）中：

- **SFC（Snes9x 两个核心）**：主机选项 →「超频 / 降频」页里的 **CPU**、**SA-1 协处理器**，以及 Snes9x 1.6 核心的 **SuperFX 协处理器**。
  可选 50%～600%（CPU）/ 50%～1000%（SA-1、SuperFX）或自定义。
  - CPU 最高 600%：Snes9x 按整数主时钟计费，600% 时每次访问已降到 1～2 个时钟，再高不会更快。
  - CPU 超频按比例减少每次内存访问的主时钟数，每条扫描线能执行更多指令，消除画面忙碌时的拖慢。
    视频、音频节奏不变，DMA 随 CPU 一起加速。
  - SA-1 单独计算，不受 CPU 设置影响；SA-1 定时器仍按真实时间计时。
  - Snes9x 1.43 的 SuperFX 原本就不限周期，因此不提供 SuperFX 选项。
- **MD**：「68000 CPU 超频」100%～1000%，做法同 Genesis Plus GX 的 `m68k.cycle_ratio`（不足 1 个时钟的余数累计到下一条指令，各倍率严格成比例），立即生效。
- **PCE**：「CPU 超频（pce_fast 核心）」1～8 倍，即 Mednafen 的 `pce_fast.ocmultiplier`，重新载入游戏后生效。
- **FC**：原有的「超频」（追加扫描线）保持不变。

倍率越高越耗电、越吃手机性能；超频可能让个别依赖精确时序的游戏出错，这时请调回 100%。GBA、GB、土星等核心没有可调的时钟机制，未加入。

#### 点阵 / 液晶 / 扫描线图案的均匀度

手机上一个游戏像素约占 3.6～4.8 个屏幕像素（非整数），图案若逐屏幕像素计算，相邻圆点、格线会落在
不同相位上，明暗不一。Dot（三种）、zfast LCD、LCD1x、扫描线（正弦）改为与「叠加效果 → LCD 网格」
相同的做法：图案做成每个游戏像素一块的 mipmap 贴图（`tools/gen-filter-masks.py` 生成），按屏幕像素
覆盖面积由 GPU 三线性过滤取平均（与叠加网格一样用 GPU 自己选的 mip 层级）。1440×1080 下 Dot 圆点间的
亮度差从 42 级降到约 3 级，图案比逐像素计算略柔和。所有滤镜的纹理坐标改用 highp，避免 fp16 精度把图案位置抖动 1/3 像素。

#### 第二批滤镜（Dolphin / ReShade / 简易滤镜包）

滤镜引擎支持**多遍渲染**：一个效果可以由最多 5 遍组成，每遍有自己的中间纹理和尺寸，
并能读取原始画面、之前任一遍的输出、本遍上一帧的输出（余晖 / 累积）以及随附的图片（色彩查找表、电视边框），
还提供帧计数（逐帧变化的噪点、滚动扫描线）。附件中的滤镜据此移植为内置效果：

- **CRT Lottes（平面 / 辉光）**：Lottes 扫描线 + 荫罩 + 辉光，但不弯曲屏幕。
- **CRT Lottes 2018**、**CRT Hyllian**、**CRT NewPixie（余晖 / 重影）**、**CRT NewPixie（带电视边框）**。
- **Super-xBR（超分辨率）**（4 遍：对角 → 正交 → 去模糊 → Jinc2 缩放到屏幕）、**xBR-lv2（任意倍率）**、**DDT（三角插值）**、
  **FXAA（快速抗锯齿）**、**双三次**（Mitchell / Catmull-Rom / B-Spline / Hermite）、**Pixellate（均匀像素）**。
- **NTSC**（S 端子 / 复合视频 / 射频 RF，2 遍：4 倍横向分辨率调制解调 → 亮度 / 色度低通）。
- **扫描线（Dolphin）**、**扫描线（正弦）**。
- 色彩类：**Trinitron 色彩**（RGB / 复合视频两张查找表）、**色彩校准（YIQ）**、**增亮**、**Gamma 提亮暗部**、**锐化**、
  **去色带（Deband）**、**胶片颗粒**、**色盲辅助**（红 / 绿 / 蓝色弱）、**水平翻转**。

ReShade 的 DisplayDepth（需要游戏深度缓冲）和 UIMask（需要按游戏绘制的界面遮罩）在模拟器里没有对应的输入，未移植；
LUT.fx 自带的 `lut.png` 是恒等表（套上不改变画面），由带两张 Trinitron 查找表的 multi-LUT 代替。
各滤镜的原作者与许可见对应着色器文件开头的注释。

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
