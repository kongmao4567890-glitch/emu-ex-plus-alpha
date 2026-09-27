# 本地金手指库 (Local cheat database)

游戏内路径：**金手指 → 本地金手指库**

- 进入后先显示与当前 ROM 自动匹配的游戏；也可以「搜索游戏名」（支持中文）或「浏览全部游戏」。
- 选中游戏后列出该游戏的全部金手指，可单条导入，也可「全部导入」。
- 单条导入的金手指会自动开启；「全部导入」的默认关闭——同一游戏常收录同一效果的多套代码
  （不同版本、不同作者），全部同时开启会互相冲突，请在金手指菜单里按需开启。
- 导入的金手指写入该游戏原有的金手指存档，之后可在金手指菜单里自由开关或删除。
- 列表每页 300 条，超出时出现上一页 / 下一页。

## 收录情况

| 平台 | 应用 | 游戏 | 金手指 | 资源大小 |
|---|---|---:|---:|---:|
| FC  | NES.emu | 3,130 | 257,602 | 11.34 MB |
| GBA | GBA.emu | 3,247 | 184,021 | 14.52 MB |
| GB/GBC | GBC.emu | 2,074 | 54,565 | 2.15 MB |
| MD  | MD.emu | 1,466 | 154,121 | 9.23 MB |
| SFC | Snes9x（含 1.43） | 1,636 | 252,993 | 13.41 MB |
| SS  | Saturn.emu | 354 | 5,801 | 0.47 MB |
| 合计 | | 11,907 | 909,103 | 51.12 MB |

全部游戏都有中文名，写作「中文名 ｜ 原名」（原名保留，用 ROM 文件名自动匹配时仍能命中）；
金手指名称 99.5% 为中文；剩下的是游戏内的道具代号（如重装机兵的 `84.HUN2: Act+50`）
和 HP/MP/EXP 等约定俗成的缩写。

同一游戏的不同版本（地区版、汉化版、修正版）会合并为一条并去重，标题后用 `｜` 标出版本来源，
因此「游戏」数少于原始条目数，但每个条目的金手指更全。

道具、角色、职业、关卡这类「选择一项」的金手指（名称为「分组：选项」，一组可达数百项）
在游戏的金手指列表里折叠成一行，点进去再挑选其中一项；「全部导入」不会导入选项组。

## 生成

首次生成（需要原始金手指 JSON 目录）：

```sh
python3 tools/build-cheat-db.py <金手指JSON目录> --out-root . \
    [--libretro-gb <libretro GB/GBC TSV 目录>]
```

用 libretro-database 扩充已生成的库（原始 JSON 未提交，因此此脚本直接
读回已编译的 `cheats.db` 再合并写出；可重复执行，重复条目不会累加）：

```sh
git clone --depth 1 https://github.com/libretro/libretro-database
python3 tools/expand-cheat-db.py libretro-database --out-root . [--dry-run]
```

脚本会把结果写进各应用的 `res/android/assets/cheats.db`，
编译 APK 时随资源打包，运行时无需联网。

导入中文金手指包（小鸡/悟饭等使用的 INI 格式 `.cht`、VirtuaNES `.vct`、土星 AR 文本）：

```sh
python3 tools/import-chn-cheats.py <Chnchts 目录> --out-root .
```

- 自动识别每一行的编码（GBK / Big5 / Big5-HKSCS / Shift-JIS / UTF-8 / UTF-16 混用的文件也能读），
  繁体统一转为简体（装有 `opencc-python-reimplemented` 时使用完整转换表）。
- 内容完全相同的文件只保留一份。
- 地址按各机种内存基址换算（换算规则经与库内已有同款金手指逐一比对验证，见脚本说明；
  GBA 的 0x40000–0x47FFF 为 IWRAM），超出可写内存范围的整条丢弃。
- 数值可为多字节（`9C,FFFF`，FC/SFC/GBA/GB 按小端、MD/SS 按大端拆分），
  兼容值前的说明括号、行尾乱码、同一行多个「名称=值」等写法。
- 游戏中文名依次取自：文件名、`[GameInfo] Name` 括号内的中文、`Text` 开头的中文，
  最后查 `tools/chn-titles.json`（英文/日文原名 → 中文名对照表，同时用于给库内原有的英文标题补中文名）。
- 脚本应在导入前的库上执行一次（导入会改写标题，重复执行不保证完全等价）。

导出给其他项目使用（每款游戏一个 RetroArch 格式 `.cht`，外加每个平台一个 JSON）：

```sh
python3 tools/export-cheats.py <输出目录> --zip
```

`tools/cheat_i18n.py` 按句式模板翻译英文金手指名；模板覆盖不到的自由句子、道具名和人物名
由 `tools/cheat-names-zh.json.gz`（约 8.8 万条「英文片段 → 中文」对照）补全，
「分组：选项」的两侧分别查表：

```sh
python3 tools/apply-cheat-names.py --out-root .
```

`tools/cheat_i18n.py` 负责英文（及少量德文）金手指名的中译：先按
「Infinite X」「Max X」「X Modifier」「Start with N X」等句式模板翻译，
模板不匹配时才退回逐词替换；仍像整句英文的保持原文，避免半中半英读不通。

仅为 6 个有金手指引擎（`newCheat()`）的内核生成，其余模拟器没有金手指功能，
生成了也无处导入。Master System 的码走 Genesis Plus GX 的 8 位
`xxAAAA:DD` 形式，与 MD 的形式不同且库内无法区分系统，因此未收录 `.sms`。

## 代码格式

每条代码都会转换成对应内核能直接解析的原生格式，不做任何猜测式补造：

| 平台 | 生成格式 | 说明 |
|---|---|---|
| FC | `AAAA:VV` / Game Genie | 多字节数值按 6502 小端拆分 |
| GBA | `AAAAAAAA VVVV` (CodeBreaker)、16 位 GameShark v3 | 裸地址码转为 CodeBreaker 8 位写入 |
| GB/GBC | `AAAAAAAA` (GameShark)、`XXX-XXX-XXX` (Game Genie) | |
| MD | `AAAAAA:00DD` / `AAAAAA:DDDD` / Game Genie | Genesis Plus GX 的 9 位 `xxAAAA:DD` 只适用于 SMS/GG，MD 必须用 11 位形式 |
| SFC | `AAAAAAVV` (PAR)、`XXXX-XXXX` (Game Genie) | |
| SS | `AAAAAAAA VVVV` / `AAAAAAAA VV` | 按 Action Replay 的 `addr>>28` 区分字/字节写入；主码与条件码不导入 |

一条金手指里只要有任何一行无法确定格式，整条都不会收录，避免只生效一半。
每条金手指最多 65535 条代码（「全部道具」「全卡片」这类一次写整张道具表的金手指常有上千条）；
导入时各内核只在最后保存一次金手指文件，不会因代码多而卡顿。
名称按各内核的缓冲区上限截断（GBA `char[32]`、GBC `StaticString<64>`、MD `StaticString<127>`），
截断时不会把一个汉字劈成两半。中文包导入的名称在库里保留全文，导入到内核时才截断，
选项组的名称截断时把选项放在前面（「选项·分组」），保证同组的不同选项仍能区分。

## 来源与授权

- FC / GBA / MD / SFC / SS 及部分 GB/GBC：用户提供的金手指附件，原始压缩包未提交。
- 中文金手指包（Chnchts）：用户提供的附件，原始压缩包未提交。
- 六个平台的扩充部分：[libretro-database](https://github.com/libretro/libretro-database)
  （提交 `92a7c5adf8c8362d7b88a35042f0211ae3d88316`，CC BY-SA 4.0）。
- GB/GBC 补充部分：[libretro-database](https://github.com/libretro/libretro-database)
  （提交 `92a7c5adf8c8362d7b88a35042f0211ae3d88316`，CC BY-SA 4.0）。
  授权全文与署名随 `GBC.emu/res/android/assets/cheats-LICENSE.txt`、`cheats-ATTRIBUTION.txt` 一起打包进 APK。
  英文金手指名称已尽量翻译为中文；过长的英文说明句保持原文以免翻译后反而读不通。

格式校验不等于每条金手指都已在对应 ROM 上实测；不同版本的 ROM 地址可能不同，导入前请先核对版本。
