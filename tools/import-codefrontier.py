#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
import-codefrontier.py

Adds the codefrontier.com "改造コード" archive (Japanese RAM cheats for SFC,
GB and GBA games, translated to Chinese) to the bundled cheat databases.

The archive's HTML pages are first turned into one JSON file per game (see the
"Input" section); this tool checks them against the original pages, expands
the values the player chooses into ready-to-use cheats and merges them.

Usage:
    python3 tools/import-codefrontier.py <json-dir> <source-text-dir>
                                         [--out-root .] [--dry-run]

Input
-----
<json-dir>/<system>__<dir>.json, system one of sfc / gb / gba::

    {"title_zh": "时空之轮", "title_en": "Chrono Trigger", "title_ja": "クロノ・トリガー",
     "tables": {"aa": [["00", "克罗诺"], ...]},
     "cheats": [
       {"name": "下次升级只差1点", "writes": [["7E262B", "01"], ["7E262C", "00"]]},
       {"name": "当前HP", "writes": [["7E2603", "xx"], ["7E2604", "xx"]],
        "value": {"type": "number", "encoding": "le", "presets": [999]}},
       {"name": "角色1", "writes": [["7E2600", "aa"]],
        "value": {"type": "table", "table": "aa"}}]}

`writes` are single bytes; a placeholder value (letters) is filled in from
`value`: one cheat per preset number ("当前HP：999"), table entry or listed
option ("角色1：克罗诺").  <source-text-dir>/<system>__<dir>.txt is the page
text the JSON was made from: every address must appear in it, except for
cheats marked "derived" (addresses the page gives as an offset rule, or a
multi-byte value split into bytes), which are only counted.

The codes are for the Japanese cartridges, whose RAM layout can differ from
the overseas releases, so every game becomes its own entry titled
"中文名（日版） ｜ English (Japan) ｜ 日本語" rather than being folded into
an existing one; ROM file names in English or Japanese still auto-match.
Re-running replaces the entries a previous run added.
"""

import json
import os
import re
import sys
import importlib.util

HERE = os.path.dirname(os.path.abspath(__file__))


def _load(name, filename):
    spec = importlib.util.spec_from_file_location(name, os.path.join(HERE, filename))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


B = _load("build_cheat_db", "build-cheat-db.py")
E = _load("expand_cheat_db", "expand-cheat-db.py")

SYSTEM_PLATFORM = {"sfc": "SFC", "gb": "GBC", "gba": "GBA"}
HEX = re.compile(r"^[0-9A-F]+$")
KANA = re.compile(r"[぀-ヿｦ-ﾟ]")


def code_for(platform, addr, value):
    """The core's own code text for one byte write, or None if out of range."""
    if platform == "SFC":
        if not (0x700000 <= addr <= 0x7FFFFF):
            return None
        return "%06X%02X" % (addr, value)
    if platform == "GBC":
        if not (0xA000 <= addr <= 0xDFFF or 0xFF80 <= addr <= 0xFFFE):
            return None
        return "01%02X%02X%02X" % (value, addr & 0xFF, addr >> 8)
    if platform == "GBA":
        if not (0x02000000 <= addr <= 0x0203FFFF or 0x03000000 <= addr <= 0x03007FFF):
            return None
        return "3%07X 00%02X" % (addr & 0x0FFFFFFF, value)
    return None


def is_byte(v):
    """A fixed value is two hex digits as the page prints them, in upper case;
    placeholders are lower-case letters ("aa", "xx"), which can look like hex."""
    return bool(re.fullmatch(r"[0-9A-F]{2}", v))


def number_bytes(n, count, encoding):
    """`n` as `count` bytes in write order, clamped to what fits."""
    if encoding == "bcd":
        n = min(n, 10 ** (2 * count) - 1)
        digits = "%0*d" % (2 * count, n)
        out = [int(digits[i:i + 2], 16) for i in range(0, len(digits), 2)]
        return out[::-1]  # least significant pair at the lowest address
    n = min(n, 256 ** count - 1)
    out = [(n >> (8 * i)) & 0xFF for i in range(count)]
    return out[::-1] if encoding == "be" else out


def options_for(cheat, tables):
    """[(label, fill)] where fill maps a placeholder write index to a byte."""
    writes = cheat["writes"]
    slots = [i for i, (_a, v) in enumerate(writes) if not is_byte(v)]
    if not slots:
        return [("", {})]
    spec = cheat.get("value") or {}
    kind = spec.get("type")
    if kind == "number":
        enc = spec.get("encoding", "le")
        out = []
        for n in spec.get("presets") or []:
            try:
                vals = number_bytes(int(n), len(slots), enc)
            except (TypeError, ValueError):
                continue
            out.append((str(n), dict(zip(slots, vals))))
        return out
    if kind in ("table", "options"):
        entries = tables.get(spec.get("table"), []) if kind == "table" else spec.get("options", [])
        out = []
        for val, label in entries:
            val = str(val).upper()
            if not HEX.match(val) or len(val) > 2 * len(slots):
                continue
            n = int(val, 16)
            vals = number_bytes(n, len(slots), "le")
            out.append((str(label).strip(), dict(zip(slots, vals)), val))
        # the pages' tables repeat names for different values (a male and a
        # female variant, unused slots), which only the value tells apart
        seen = {}
        for label, _fill, _val in out:
            seen[label] = seen.get(label, 0) + 1
        return [("%s（%s）" % (label, val) if seen[label] > 1 else label, fill)
                for label, fill, val in out]
    return []


def load_game(path, source_dir, stats):
    with open(path, encoding="utf-8") as fh:
        doc = json.load(fh)
    base = os.path.basename(path)[:-5]
    system = base.split("__", 1)[0]
    platform = SYSTEM_PLATFORM.get(system)
    if not platform:
        return None, None
    src_path = os.path.join(source_dir, base + ".txt")
    source = ""
    if os.path.isfile(src_path):
        with open(src_path, encoding="utf-8") as fh:
            source = re.sub(r"\s+", "", fh.read()).upper()
            source = re.sub(r"0X(?=[0-9A-F]{8})", "", source)
    limit = B.PLATFORM_NAME_LIMIT[platform]
    tables = doc.get("tables") or {}
    cheats = []
    for cheat in doc.get("cheats") or []:
        name = (cheat.get("name") or "").strip()
        writes = cheat.get("writes") or []
        stats["in"] += 1
        if not name or not writes:
            stats["dropped"] += 1
            continue
        try:
            addrs = [int(a, 16) for a, _v in writes]
        except (TypeError, ValueError):
            stats["dropped"] += 1
            continue
        if cheat.get("derived"):
            stats["derived"] += 1
        else:
            missing = [a for a, _v in writes if not address_in(a, system, source)]
            if missing:
                stats["unverified"] += 1
                stats["unverified_list"].append("%s: %s %s" % (base, name, missing[:3]))
                continue
        if KANA.search(name):
            stats["kana"] += 1
        opts = options_for(cheat, tables)
        if not opts:
            stats["no_value"] += 1
            continue
        for label, fill in opts:
            codes = []
            for i, ((_a, v), addr) in enumerate(zip(writes, addrs)):
                byte = fill.get(i)
                if byte is None:
                    if not is_byte(v):
                        codes = None
                        break
                    byte = int(v, 16)
                code = code_for(platform, addr, byte)
                if code is None:
                    codes = None
                    break
                codes.append((0, code))
            if not codes:
                stats["out_of_range"] += 1
                break
            full = "%s：%s" % (name, label) if label else name
            full = B.clip_utf8(full, limit)
            if full:
                cheats.append((full, tuple(codes)))
    zh = (doc.get("title_zh") or "").strip()
    en = (doc.get("title_en") or "").strip()
    ja = (doc.get("title_ja") or "").strip()
    parts = ["%s（日版）" % (zh or ja or en)]
    if en:
        parts.append("%s (Japan)" % en)
    if ja and ja != zh:
        parts.append(ja)
    return platform, (" ｜ ".join(parts), cheats)


def address_in(addr, system, source):
    a = addr.upper()
    if a in source:
        return True
    if system == "gb" and len(a) == 4:
        # GameShark codes give the address low byte first: 01VV LLHH
        return (a[2:] + a[:2]) in source
    if system == "gba" and len(a) == 8 and a.startswith("0") and a[1:] in source:
        return True
    # a letter O typed for a zero (7EOD11)
    if a in source.replace("O", "0"):
        return True
    # the page puts a placeholder in the address itself (7E0Eaa, 7E1aaa) and
    # gives what each value of it means in a table
    for k in range(1, 5):
        if re.search(re.escape(a[:-k]) + r"([A-Z])" + r"\1" * (k - 1), source):
            return True
    return False


def main():
    args = sys.argv[1:]
    if len(args) < 2:
        print(__doc__)
        return 1
    json_dir, source_dir = args[0], args[1]
    opt = lambda k, d=None: args[args.index(k) + 1] if k in args else d
    out_root = opt("--out-root", ".")
    dry = "--dry-run" in args

    incoming = {p: [] for p in SYSTEM_PLATFORM.values()}
    stats = {"in": 0, "dropped": 0, "derived": 0, "unverified": 0, "kana": 0,
             "no_value": 0, "out_of_range": 0, "unverified_list": []}
    for f in sorted(os.listdir(json_dir)):
        if not f.endswith(".json"):
            continue
        platform, game = load_game(os.path.join(json_dir, f), source_dir, stats)
        if platform and game[1]:
            incoming[platform].append(game)

    for platform, games in incoming.items():
        targets = B.PLATFORM_TARGET[platform]
        first = os.path.join(out_root, targets[0], "res", "android", "assets", "cheats.db")
        existing = E.read_db(first)
        titles = {t for t, _c in games}
        kept = [g for g in existing if g[0] not in titles]
        merged = sorted(kept + games, key=lambda g: B.title_key(g[0]))
        blob = B.serialize(merged)
        if not dry:
            for target_dir in targets:
                with open(os.path.join(out_root, target_dir, "res", "android", "assets",
                                       "cheats.db"), "wb") as fh:
                    fh.write(blob)
        print("== %-4s +%d games, +%d cheats  (database %d -> %d games, %.2f MB)"
              % (platform, len(games), sum(len(c) for _t, c in games),
                 len(existing), len(merged), len(blob) / 1048576.0))
    print("source cheats %(in)d: dropped %(dropped)d, address not on page %(unverified)d, "
          "derived %(derived)d, no value %(no_value)d, out of range %(out_of_range)d, "
          "kana left %(kana)d" % stats)
    for line in stats["unverified_list"][:40]:
        print("  unverified:", line)
    return 0


if __name__ == "__main__":
    sys.exit(main())
