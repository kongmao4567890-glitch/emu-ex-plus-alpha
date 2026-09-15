#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
expand-cheat-db.py

Grows the bundled cheat database ("EXCHTDB1", shipped as each emulator's
Android asset `cheats.db`) with entries from libretro-database's `cht` tree.

The original vendor JSON dump that produced the first database is not kept in
the repository, so this tool reads the *built* `cheats.db` back in, merges the
libretro entries into it and writes the file out again.  Running it twice is a
no-op: merging is keyed on the game title and on (cheat name, codes), so an
entry that is already present is not duplicated.

Usage:
    python3 tools/expand-cheat-db.py <libretro-database-dir> [--out-root .]
                                     [--dry-run] [--report <file>]

Only the six platforms whose cores actually implement a cheat engine are
built; the remaining emulators in this repository have no `newCheat()` and
could not import anything.

libretro stores a cheat's codes in one string joined by '+'.  How that string
splits into codes is platform-specific, so each platform gets its own reader:

    FC   Game Genie letters, or AAAA:VV memory patches
    GBA  (address, value) pairs -> CodeBreaker "AAAAAAAA VVVV"
    GBC  8-digit GameShark, Game Genie XXX-XXX-XXX
    MD   Game Genie ABCD-EFGH, or AAAAAA:VVVV
    SFC  8-digit Pro Action Replay, Game Genie XXXX-XXXX
    SS   12-digit or (address, value) pairs -> Action Replay writes

Codes the matching core cannot parse are dropped, and a cheat is only kept if
every one of its codes converted -- a half-applied cheat is worse than none.
"""

import os
import re
import struct
import sys
import importlib.util

HERE = os.path.dirname(os.path.abspath(__file__))


def _load_builder():
    """Reuse the converters, name clipping and writer from the original tool."""
    path = os.path.join(HERE, "build-cheat-db.py")
    spec = importlib.util.spec_from_file_location("build_cheat_db", path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


B = _load_builder()

_spec = importlib.util.spec_from_file_location(
    "cheat_i18n", os.path.join(HERE, "cheat_i18n.py"))
I18N = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(I18N)


def to_chinese(desc):
    """Template-driven translation, falling back to the old word swapper."""
    return I18N.translate(desc, B.translate_name)

# platform -> libretro cht sub-directories feeding it
LIBRETRO_DIRS = {
    "FC": ["Nintendo - Nintendo Entertainment System",
           "Nintendo - Family Computer Disk System"],
    "GBA": ["Nintendo - Game Boy Advance"],
    "GBC": ["Nintendo - Game Boy",
            "Nintendo - Game Boy Color"],
    # Master System codes use Genesis Plus GX's 8-bit "xxAAAA:DD" form, which
    # is not the Mega Drive form conv_md emits, and nothing in the database
    # records which system an entry belongs to -- so .sms content is left out.
    "MD": ["Sega - Mega Drive - Genesis"],
    "SFC": ["Nintendo - Super Nintendo Entertainment System",
            "Nintendo - Satellaview"],
    "SS": ["Sega - Saturn"],
}

CHEAT_DESC_RE = re.compile(r'^\s*cheat(\d+)_desc\s*=\s*"(.*)"\s*$')
CHEAT_CODE_RE = re.compile(r'^\s*cheat(\d+)_code\s*=\s*"(.*)"\s*$')
HEX8 = re.compile(r"[0-9A-F]{8}")
HEX4 = re.compile(r"[0-9A-F]{4}")


def parse_cht(path):
    """Returns [(desc, [raw code token, ...]), ...] for one libretro .cht."""
    descs, codes = {}, {}
    try:
        with open(path, encoding="utf-8", errors="replace") as fh:
            for line in fh:
                m = CHEAT_DESC_RE.match(line)
                if m:
                    descs[int(m.group(1))] = m.group(2).strip()
                    continue
                m = CHEAT_CODE_RE.match(line)
                if m:
                    codes[int(m.group(1))] = m.group(2).strip()
    except OSError:
        return []
    out = []
    for idx in sorted(descs):
        raw = codes.get(idx, "")
        if not raw:
            continue
        tokens = [t.strip().upper() for t in raw.split("+") if t.strip()]
        if tokens:
            out.append((descs[idx], tokens))
    return out


def pair_tokens(tokens):
    """Joins alternating 8-digit address / 4-digit value tokens."""
    out = []
    i = 0
    while i < len(tokens):
        t = tokens[i]
        if HEX8.fullmatch(t) and i + 1 < len(tokens) and HEX4.fullmatch(tokens[i + 1]):
            out.append(t + " " + tokens[i + 1])
            i += 2
        else:
            out.append(t)
            i += 1
    return out


def split_12(tokens):
    """Splits a bare 12-digit Action Replay code into address and value."""
    out = []
    for t in tokens:
        if re.fullmatch(r"[0-9A-F]{12}", t):
            out.append(t[:8] + " " + t[8:])
        else:
            out.append(t)
    return out


def tokens_for(platform, tokens):
    if platform in ("GBA", "SS"):
        tokens = pair_tokens(split_12(tokens) if platform == "SS" else tokens)
    return tokens


def convert_cheat(platform, tokens):
    """Returns the native codes, or None if any token failed to convert."""
    conv = B.CONVERTERS[platform]
    codes = []
    for token in tokens_for(platform, tokens):
        got = conv(token)
        if not got:
            return None
        codes.extend(got)
    if not codes or len(codes) > 255:
        return None
    return codes


# ---------------------------------------------------------------- db reading

def read_db(path):
    """Parses an EXCHTDB1 file back into [(title, [(name, codes), ...]), ...]."""
    with open(path, "rb") as fh:
        blob = fh.read()
    if len(blob) < 32 or blob[:8] != b"EXCHTDB1":
        raise ValueError("not an EXCHTDB1 file: %s" % path)
    _ver, game_count, index_off, _data_off, _total, _res = struct.unpack_from("<IIIIII", blob, 8)
    games = []
    for i in range(game_count):
        title_off, title_len, _cheat_count, blob_off, blob_len = struct.unpack_from(
            "<IHHII", blob, index_off + i * 16)
        title = blob[title_off:title_off + title_len].decode("utf-8", "replace")
        cheats = []
        pos = blob_off
        end = blob_off + blob_len
        while pos + 4 <= end:
            name_len, code_count, _pad = struct.unpack_from("<HBB", blob, pos)
            pos += 4
            name = blob[pos:pos + name_len].decode("utf-8", "replace")
            pos += name_len
            codes = []
            for _ in range(code_count):
                if pos + 2 > end:
                    break
                flags, code_len = struct.unpack_from("<BB", blob, pos)
                pos += 2
                codes.append((flags, blob[pos:pos + code_len].decode("ascii", "replace")))
                pos += code_len
            cheats.append((name, tuple(codes)))
        games.append((title, cheats))
    return games


# ---------------------------------------------------------------- merging

def merge(platform, existing, incoming, stats):
    """Merges incoming games into existing, keyed by the shared title key."""
    limit = B.PLATFORM_NAME_LIMIT[platform]
    order = []
    groups = {}
    for title, cheats in existing:
        key = B.title_key(title)
        if key in groups:
            groups[key][1].extend(cheats)
            continue
        groups[key] = [title, list(cheats)]
        order.append(key)
    for title, cheats in incoming:
        key = B.title_key(title)
        if key not in groups:
            groups[key] = [title, []]
            order.append(key)
            stats["new_games"] += 1
        groups[key][1].extend(cheats)

    out = []
    for key in order:
        title, cheats = groups[key]
        seen = set()
        uniq = []
        for name, codes in cheats:
            name = B.clip_utf8(name, limit)
            if not name:
                continue
            sig = (name, codes)
            if sig in seen:
                continue
            seen.add(sig)
            uniq.append((name, codes))
            if len(uniq) >= B.MAX_CHEATS_PER_GAME:
                break
        if uniq:
            out.append((title, uniq))
    out.sort(key=lambda g: B.title_key(g[0]))
    return out


def load_libretro(platform, root, stats):
    games = []
    limit = B.PLATFORM_NAME_LIMIT[platform]
    for sub in LIBRETRO_DIRS[platform]:
        base = os.path.join(root, "cht", sub)
        if not os.path.isdir(base):
            print("   ! missing libretro dir: %s" % sub)
            continue
        for dirpath, _dirs, files in os.walk(base):
            for fname in sorted(files):
                if not fname.endswith(".cht"):
                    continue
                stats["files"] += 1
                title = os.path.splitext(fname)[0]
                cheats = []
                for desc, tokens in parse_cht(os.path.join(dirpath, fname)):
                    stats["cheats_in"] += 1
                    codes = convert_cheat(platform, tokens)
                    if not codes:
                        continue
                    name = B.clip_utf8(to_chinese(desc), limit)
                    if not name:
                        continue
                    cheats.append((name, tuple(codes)))
                    stats["cheats_out"] += 1
                if cheats:
                    games.append((title, cheats))
    return games


def count_cheats(games):
    return sum(len(c) for _t, c in games)


def main():
    args = [a for a in sys.argv[1:]]
    if not args:
        print(__doc__)
        return 1
    root = args[0]
    out_root = "."
    if "--out-root" in args:
        out_root = args[args.index("--out-root") + 1]
    dry = "--dry-run" in args

    grand_bytes = 0
    report = []
    for platform in B.PLATFORMS:
        targets = B.PLATFORM_TARGET[platform]
        first = os.path.join(out_root, targets[0], "res", "android", "assets", "cheats.db")
        if not os.path.isfile(first):
            print("== %-4s  (no existing cheats.db, skipped)" % platform)
            continue
        existing = read_db(first)
        before_games, before_cheats = len(existing), count_cheats(existing)

        stats = {"files": 0, "cheats_in": 0, "cheats_out": 0, "new_games": 0}
        incoming = load_libretro(platform, root, stats)
        merged = merge(platform, existing, incoming, stats)
        after_games, after_cheats = len(merged), count_cheats(merged)

        blob = B.serialize(merged)
        if not dry:
            for target_dir in targets:
                target = os.path.join(out_root, target_dir, "res", "android", "assets")
                os.makedirs(target, exist_ok=True)
                with open(os.path.join(target, "cheats.db"), "wb") as fh:
                    fh.write(blob)
                grand_bytes += len(blob)

        pct = (100.0 * stats["cheats_out"] / stats["cheats_in"]) if stats["cheats_in"] else 0.0
        print("== %-4s files:%5d  libretro cheats %6d -> %6d (%5.1f%% 可转换)"
              % (platform, stats["files"], stats["cheats_in"], stats["cheats_out"], pct))
        print("   games  %5d -> %5d (+%d)   cheats %6d -> %6d (+%d)   %.2f MB"
              % (before_games, after_games, after_games - before_games,
                 before_cheats, after_cheats, after_cheats - before_cheats,
                 len(blob) / 1048576.0))
        report.append((platform, before_games, after_games, before_cheats, after_cheats,
                       len(blob)))

    if report:
        print("\n%-5s %8s %8s %10s %10s %8s" % ("平台", "游戏前", "游戏后", "金手指前", "金手指后", "大小MB"))
        for p, bg, ag, bc, ac, size in report:
            print("%-5s %8d %8d %10d %10d %8.2f" % (p, bg, ag, bc, ac, size / 1048576.0))
        print("总资源: %.2f MB" % (grand_bytes / 1048576.0))
    return 0


if __name__ == "__main__":
    sys.exit(main())
