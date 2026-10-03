#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
export-cheats.py

Exports the bundled cheat databases (the apps' `cheats.db` assets) into
formats other projects can use.

Usage:
    python3 tools/export-cheats.py <out-dir> [--db-root .] [--zip]

Writes, per platform (FC, SFC, MD, GBA, GBC, SS):

    <out-dir>/cht/<平台>/<游戏名>.cht   RetroArch / libretro cheat file per game
    <out-dir>/json/<平台>.json         every game and cheat of the platform

plus <out-dir>/README.txt describing the code formats.  With --zip the
directory is also packed into <out-dir>.zip.

Codes are written exactly as the emulators here consume them (see README.txt);
a cheat with several codes joins them with '+' in the .cht files, the way
libretro's cheat files do.
"""

import importlib.util
import json
import os
import re
import shutil
import sys

HERE = os.path.dirname(os.path.abspath(__file__))


def _load(name, filename):
    spec = importlib.util.spec_from_file_location(name, os.path.join(HERE, filename))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


B = _load("build_cheat_db", "build-cheat-db.py")
E = _load("expand_cheat_db", "expand-cheat-db.py")

PLATFORM_LABEL = {
    "FC": "FC (NES)",
    "SFC": "SFC (SNES)",
    "MD": "MD (Mega Drive)",
    "GBA": "GBA",
    "GBC": "GB-GBC",
    "SS": "SS (Saturn)",
}

CODE_FORMATS = {
    "FC": "AAAA:VV 内存写入（6502 地址）；6/8 位字母为 Game Genie",
    "SFC": "AAAAAAVV Pro Action Replay（7E/7F 开头为内存）；XXXX-XXXX 为 Game Genie",
    "MD": "AAAAAA:DDDD Action Replay（FF 开头为内存，00DD 为单字节写入）；XXXX-XXXX 为 Game Genie",
    "GBA": "AAAAAAAA VVVV CodeBreaker（3 开头为 8 位写入）；16 位为 GameShark",
    "GBC": "01VVLLHH GameShark（地址低字节在前）；XXX-XXX-XXX 为 Game Genie",
    "SS": "AAAAAAAA VV / AAAAAAAA VVVV 内存写入（1 / 2 字节）",
}

BAD_CHARS = re.compile(r'[\\/:*?"<>|\x00-\x1f]')


def file_name(title, used):
    name = BAD_CHARS.sub("_", title).strip(" .") or "untitled"
    name = B.clip_utf8(name, 150)
    base, n = name, 2
    while name.lower() in used:
        name = "%s (%d)" % (base, n)
        n += 1
    used.add(name.lower())
    return name


def cht_escape(text):
    return text.replace("\\", "\\\\").replace('"', '\\"')


def write_cht(path, cheats):
    lines = ["cheats = %d" % len(cheats), ""]
    for i, (name, codes) in enumerate(cheats):
        lines.append('cheat%d_desc = "%s"' % (i, cht_escape(name)))
        lines.append('cheat%d_code = "%s"' % (i, "+".join(c for _f, c in codes)))
        lines.append("cheat%d_enable = false" % i)
        lines.append("")
    with open(path, "w", encoding="utf-8", newline="\n") as fh:
        fh.write("\n".join(lines))


README = """金手指导出（来自 EmuEx 中文版内置本地金手指库）

目录
  cht/<平台>/<游戏名>.cht   每款游戏一个 RetroArch / libretro 格式的金手指文件，
                            多条代码用 '+' 连接，默认全部关闭
  json/<平台>.json          整个平台的数据：
                            [{"title": 游戏名, "cheats": [{"name": 名称,
                              "codes": [代码, ...]}]}]

游戏名写作「中文名 ｜ 原名」，原名用于和 ROM 文件名对应。
名称为「分组：选项」的是多选一的金手指（道具、角色、关卡等），同组只应开启一项。
同一游戏常收录同一效果的多套代码（不同版本 / 不同作者），请按需开启，
全部同时开启会互相冲突。

代码格式（与各模拟器内核的解析方式一致）
{formats}

收录
{stats}

地址按原始资料的约定换算，未在每款 ROM 上实测；不同版本（日版 / 美版 / 汉化版）
的地址可能不同，Game Genie 这类修改 ROM 的代码尤其依赖版本。

来源：用户提供的金手指附件（含中文金手指包 Chnchts）及 libretro-database
（CC BY-SA 4.0，https://github.com/libretro/libretro-database）。
"""


def main():
    args = sys.argv[1:]
    if not args:
        print(__doc__)
        return 1
    out = args[0]
    db_root = args[args.index("--db-root") + 1] if "--db-root" in args else "."
    if os.path.exists(out):
        shutil.rmtree(out)
    os.makedirs(os.path.join(out, "json"))
    stats = []
    for platform in B.PLATFORMS:
        target = B.PLATFORM_TARGET[platform][0]
        games = E.read_db(os.path.join(db_root, target, "res", "android", "assets", "cheats.db"))
        label = PLATFORM_LABEL[platform]
        cht_dir = os.path.join(out, "cht", label)
        os.makedirs(cht_dir)
        used = set()
        data = []
        for title, cheats in games:
            write_cht(os.path.join(cht_dir, file_name(title, used) + ".cht"), cheats)
            data.append({"title": title,
                         "cheats": [{"name": n, "codes": [c for _f, c in codes]}
                                    for n, codes in cheats]})
        with open(os.path.join(out, "json", label + ".json"), "w", encoding="utf-8") as fh:
            json.dump(data, fh, ensure_ascii=False, separators=(",", ":"))
        count = sum(len(c) for _t, c in games)
        stats.append("  %-16s %6d 款游戏  %8d 条金手指" % (label, len(games), count))
        print("== %-16s %6d games %8d cheats" % (label, len(games), count))
    with open(os.path.join(out, "README.txt"), "w", encoding="utf-8") as fh:
        fh.write(README
                 .replace("{formats}", "\n".join("  %-16s %s" % (PLATFORM_LABEL[p], CODE_FORMATS[p])
                                                  for p in B.PLATFORMS))
                 .replace("{stats}", "\n".join(stats)))
    if "--zip" in args:
        path = shutil.make_archive(out, "zip", os.path.dirname(os.path.abspath(out)),
                                   os.path.basename(os.path.abspath(out)))
        print("zip:", path, "%.1f MB" % (os.path.getsize(path) / 1048576.0))
    return 0


if __name__ == "__main__":
    sys.exit(main())
