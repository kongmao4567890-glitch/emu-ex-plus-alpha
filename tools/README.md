# 本地金手指库 (Local cheat database)

游戏内路径：**金手指 → 本地金手指库**

- 进入后先显示与当前 ROM 自动匹配的游戏；也可以「搜索游戏名」（支持中文）或「浏览全部游戏」。
- 选中游戏后列出该游戏的全部金手指，可单条导入，也可「全部导入」。
- 导入的金手指会自动开启，并写入该游戏原有的金手指存档，之后可在金手指菜单里自由开关或删除。
- 列表每页 300 条，超出时出现上一页 / 下一页。

## 收录情况

| 平台 | 应用 | 游戏 | 金手指 |
|---|---|---:|---:|
| FC  | NES.emu | 862 | 12,627 |
| GBA | GBA.emu | 989 | 33,407 |
| GB/GBC | GBC.emu | 1,322 | 22,938 |
| MD  | MD.emu | 133 | 27,048 |
| SFC | Snes9x（含 1.43） | 216 | 4,399 |
| SS  | Saturn.emu | 83 | 1,500 |
| 合计 | | 3,605 | 101,919 |

同一游戏的不同版本（地区版、汉化版、修正版）会合并为一条并去重，标题后用 `｜` 标出版本来源，
因此「游戏」数少于原始条目数，但每个条目的金手指更全。

## 生成

```sh
python3 tools/build-cheat-db.py <金手指JSON目录> --out-root . \
    [--libretro-gb <libretro GB/GBC TSV 目录>]
```

脚本会把结果写进各应用的 `res/android/assets/cheats.db`，
编译 APK 时随资源打包，运行时无需联网。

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
- GB/GBC 补充部分：[libretro-database](https://github.com/libretro/libretro-database)
  （提交 `92a7c5adf8c8362d7b88a35042f0211ae3d88316`，CC BY-SA 4.0）。
  授权全文与署名随 `GBC.emu/res/android/assets/cheats-LICENSE.txt`、`cheats-ATTRIBUTION.txt` 一起打包进 APK。
  英文金手指名称已尽量翻译为中文；过长的英文说明句保持原文以免翻译后反而读不通。

格式校验不等于每条金手指都已在对应 ROM 上实测；不同版本的 ROM 地址可能不同，导入前请先核对版本。
