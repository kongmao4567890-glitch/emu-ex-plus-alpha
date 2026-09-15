# 本地金手指库 (Local cheat database)

游戏内路径：**金手指 → 本地金手指库**

- 进入后先显示与当前 ROM 自动匹配的游戏；也可以「搜索游戏名」（支持中文）或「浏览全部游戏」。
- 选中游戏后列出该游戏的全部金手指，可单条导入，也可「全部导入」。
- 导入的金手指会自动开启，并写入该游戏原有的金手指存档，之后可在金手指菜单里自由开关或删除。
- 列表每页 300 条，超出时出现上一页 / 下一页。

## 收录情况

| 平台 | 应用 | 游戏 | 金手指 | 资源大小 |
|---|---|---:|---:|---:|
| FC  | NES.emu | 2,343 | 51,692 | 2.15 MB |
| GBA | GBA.emu | 1,491 | 39,790 | 1.77 MB |
| GB/GBC | GBC.emu | 1,959 | 39,291 | 1.45 MB |
| MD  | MD.emu | 1,175 | 62,038 | 3.71 MB |
| SFC | Snes9x（含 1.43） | 1,412 | 61,812 | 2.53 MB |
| SS  | Saturn.emu | 250 | 2,734 | 0.27 MB |
| 合计 | | 8,630 | 257,357 | 14.41 MB |

名称汉化率：全中文 56.4%、中英混合 29.4%、仍为英文 14.3%
（HP/MP/EXP 等约定俗成的缩写保留，不计为英文）。

同一游戏的不同版本（地区版、汉化版、修正版）会合并为一条并去重，标题后用 `｜` 标出版本来源，
因此「游戏」数少于原始条目数，但每个条目的金手指更全。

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

`tools/cheat_i18n.py` 负责英文（及少量德文）金手指名的中译：先按
「Infinite X」「Max X」「X Modifier」「Start with N X」等句式模板翻译，
模板不匹配时才退回逐词替换；仍像整句英文的保持原文，避免半中半英读不通。
宝可梦相关名称（招式 / 宝可梦 / 道具，含德文原名）由 `tools/pokemon_zh.py`
提供的官方中文对照表翻译，该表从 PokeAPI 的公开 CSV 生成，覆盖第一至三代。

词典或模板更新后，可用下面的命令对已编译的 `cheats.db` 重译一遍
（已含中文的名称原样保留，因此可重复执行）：

```sh
python3 tools/retranslate-cheat-db.py
```

`_clean()` 还会顺带修复数据源里的常见乱码：单次或双重 UTF-8/latin-1
错码（`PokÃ©mon`、`Ã¢â¬Å`）、被替换字符截断的 `'s`，以及零宽字符等
影响搜索的不可见字符。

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
名称按各内核的缓冲区上限截断（GBA `char[32]`、GBC `StaticString<64>`、MD `StaticString<127>`），
截断时不会把一个汉字劈成两半。

## 来源与授权

- FC / GBA / MD / SFC / SS 及部分 GB/GBC：用户提供的金手指附件，原始压缩包未提交。
- 六个平台的扩充部分：[libretro-database](https://github.com/libretro/libretro-database)
  （提交 `92a7c5adf8c8362d7b88a35042f0211ae3d88316`，CC BY-SA 4.0）。
- GB/GBC 补充部分：[libretro-database](https://github.com/libretro/libretro-database)
  （提交 `92a7c5adf8c8362d7b88a35042f0211ae3d88316`，CC BY-SA 4.0）。
  授权全文与署名随 `GBC.emu/res/android/assets/cheats-LICENSE.txt`、`cheats-ATTRIBUTION.txt` 一起打包进 APK。
  英文金手指名称已尽量翻译为中文；过长的英文说明句保持原文以免翻译后反而读不通。

格式校验不等于每条金手指都已在对应 ROM 上实测；不同版本的 ROM 地址可能不同，导入前请先核对版本。
