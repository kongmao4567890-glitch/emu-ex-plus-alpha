#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
import-chn-cheats.py

Merges a Chinese emulator cheat pack ("Chnchts": the INI-style .cht files used
by 小鸡/悟饭-style front ends, plus VirtuaNES .vct and plain Saturn Action
Replay lists) into the bundled cheat databases.

Usage:
    python3 tools/import-chn-cheats.py <Chnchts-dir> [--out-root .]
                                       [--titles tools/chn-titles.json]
                                       [--dry-run] [--dump-titles <file>]

Source formats
--------------
INI .cht::

    [无限生命]
    ON=0040,09                  one byte
    [金钱]
    ON=07D0,FF,FF;07D2,0F       consecutive bytes from an address, ';' joins writes
    [选关]
    第1关=0030,00               option lines become separate cheats "选关：第1关"
    [GameInfo]
    Name=...  System=...  Text=...

VirtuaNES .vct (FC)::    #1 0140-01-3F    血不减

Saturn Action Replay text::   名称： 16053B38 6363 36053B3B 00FF

Addresses in the INI files are relative to each system's work RAM.  The bases
below were checked against games that are also in the existing database
(same cheat, same address after rebasing):

    FC   direct CPU address                   (915 games agree)
    SFC  +0x7E0000 below 0x20000              ( 37 games)
    MD   +0xFF0000 up to 0xFFFF               ( 51 games)
    GBA  +0x02000000 below 0x40000            ( 12 games), 02/03xxxxxx as is
    SS   +0x06000000 below 0x100000           (  7 games)
    GB   per file: if every address is below 0x2000 it is WRAM-relative
         (+0xC000), otherwise the file is SRAM-window relative (+0xA000) and
         only 0x2000-0x3FFF (-> C000-DFFF) is accepted

A cheat is dropped if any of its writes falls outside those ranges or its
code count would exceed 255 -- a half-applied cheat is worse than none.
Encrypted .chf files are skipped.

Titles
------
Every game gets a Chinese title.  It is taken from, in order: the file name,
the bracketed Chinese name in GameInfo Name, the leading Chinese phrase in
GameInfo Text, and finally the translation table (`--titles`, a JSON object
mapping the English title to Chinese).  When an English original name is
known the title is written "中文名 ｜ English" so ROM file names still
auto-match.  English cheat names are translated with cheat_i18n.
"""

import codecs
import importlib.util
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))


def _load(name, filename):
    spec = importlib.util.spec_from_file_location(name, os.path.join(HERE, filename))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


B = _load("build_cheat_db", "build-cheat-db.py")
E = _load("expand_cheat_db", "expand-cheat-db.py")

try:  # full traditional -> simplified table when available
    import opencc
    _CC = opencc.OpenCC("t2s")

    def simp(text):
        return _CC.convert(text)
except ImportError:  # pragma: no cover
    simp = B.to_simplified

# pack sub-directory -> platform
SOURCE_DIRS = {
    "Fc": "FC",
    "Sfc": "SFC",
    "Md": "MD",
    "Gba": "GBA",
    "Gb": "GBC",
    "Gbc": "GBC",
    "SS": "SS",
    "Sega Saturn": "SS",
    "SegaSaturn": "SS",
}

# Names are stored whole; the app clips them to what each core's cheat name
# buffer holds when a cheat is imported (option first, so pickers stay
# distinguishable).
NAME_LIMIT = 120

CJK = re.compile(r"[㐀-鿿豈-﫿]")
KANA = re.compile(r"[぀-ヿｦ-ﾟ]")

# ---------------------------------------------------------------- decoding

_GB_COMMON = None


def _common_hanzi():
    """The 3755 level-1 GB2312 characters: what real Chinese text is made of."""
    global _GB_COMMON
    if _GB_COMMON is None:
        s = set()
        for hi in range(0xB0, 0xD8):
            for lo in range(0xA1, 0xFF):
                try:
                    s.add(bytes([hi, lo]).decode("gb2312"))
                except UnicodeDecodeError:
                    pass
        _GB_COMMON = s
    return _GB_COMMON


def _score(text, enc):
    common = _common_hanzi()
    score = 0.0
    for ch in text:
        if ch < "\x80":
            continue
        if ch in common:
            score += 1
        elif CJK.match(ch):
            score -= 1
        elif KANA.match(ch):
            score += 0.8 if enc == "shift_jis" else -2
        elif ch in "，。、；：！？（）“”‘’《》【】～·…—":
            score += 0.5
        else:
            score -= 2
    return score


def decode(raw):
    """Decodes a cheat file whose encoding is anyone's guess."""
    if raw.startswith(codecs.BOM_UTF16_LE) or raw.startswith(codecs.BOM_UTF16_BE):
        return raw.decode("utf-16", "replace")
    if raw.startswith(codecs.BOM_UTF8):
        return raw[3:].decode("utf-8", "replace")
    if len(raw) > 8 and raw[1::2].count(0) > len(raw) // 4:
        try:
            return raw.decode("utf-16-le")
        except UnicodeDecodeError:
            pass
    try:
        return raw.decode("utf-8")
    except UnicodeDecodeError:
        pass
    best, best_score = None, None
    for enc in ("gb18030", "cp950", "big5hkscs", "cp932"):
        text = raw.decode(enc, "replace")
        s = _score(simp(text) if enc in ("cp950", "big5hkscs") else text,
                   "shift_jis" if enc == "cp932" else enc)
        s -= 3 * text.count("\ufffd")
        if best_score is None or s > best_score:
            best, best_score = text, s
    return best


# ---------------------------------------------------------------- parsing

SECTION = re.compile(r"^\s*\[(.*)\]\s*$")
WRITE = re.compile(r"^\s*([0-9A-Fa-f]{1,8})\s*,\s*([0-9A-Fa-f]{1,2}(?:\s*,\s*[0-9A-Fa-f]{1,2})*)\s*$")


def parse_writes(val):
    """'ADDR,V1,V2;ADDR,V' -> [(addr, [bytes])] or None if anything is off."""
    val = val.replace("，", ",").replace("；", ";")
    out = []
    for part in val.split(";"):
        part = part.strip()
        if not part:
            continue
        m = WRITE.match(part)
        if not m:
            return None
        out.append((int(m.group(1), 16), [int(x, 16) for x in re.split(r"\s*,\s*", m.group(2))]))
    return out or None


def parse_ini(text):
    """Returns (info, [(name, writes or None), ...])."""
    info = {}
    cheats = []
    section = None
    for line in text.replace("　", " ").splitlines():
        line = line.strip()
        if not line or line.startswith(";"):
            continue
        m = SECTION.match(line)
        if m:
            section = m.group(1).strip()
            continue
        if section is None or "=" not in line:
            continue
        key, _, val = line.partition("=")
        key, val = key.strip(), val.strip()
        if section.lower() == "gameinfo":
            info[key.lower()] = val
            continue
        name = section if key.upper() == "ON" else "%s：%s" % (section, key)
        cheats.append((name, parse_writes(val)))
    return info, cheats


VCT_LINE = re.compile(r"^#\d+\s+([0-9A-Fa-f]{1,4})-([0-9A-Fa-f]{1,2})-([0-9A-Fa-f]+)\s+(.+?)\s*$")


def parse_vct(text):
    cheats = []
    for line in text.splitlines():
        m = VCT_LINE.match(line.strip())
        if not m:
            continue
        addr, size, data = int(m.group(1), 16), int(m.group(2), 16), m.group(3)
        if len(data) != size * 2 or size < 1:
            cheats.append((m.group(4), None))
            continue
        # VirtuaNES stores multi-byte values little-endian, lowest byte last
        vals = [int(data[i:i + 2], 16) for i in range(0, len(data), 2)][::-1]
        cheats.append((m.group(4), [(addr, vals)]))
    return {}, cheats


AR_PAIR = re.compile(r"([0-9A-Fa-f]{8})\s+([0-9A-Fa-f]{4})")


def parse_ar_text(text):
    """Saturn Action Replay list: a label line, then 8+4 digit pairs."""
    cheats = []
    cur = None
    for line in text.replace("　", " ").splitlines():
        line = line.strip()
        if not line:
            continue
        label, codes = line, ""
        m = re.match(r"^(.*?)[：:]\s*(.*)$", line)
        if m:
            label, codes = m.group(1).strip(), m.group(2)
        elif AR_PAIR.match(line):
            label, codes = None, line
        if label:
            cur = [label, []]
            cheats.append(cur)
        if cur is None:
            continue
        rest = AR_PAIR.sub("", codes).strip()
        if rest:
            cur[1] = None
        if cur[1] is not None:
            cur[1].extend((a.upper(), v.upper()) for a, v in AR_PAIR.findall(codes))
    return {}, [(n, ("AR", c) if c else None) for n, c in cheats]


# ---------------------------------------------------------------- conversion

def conv_writes(platform, writes, gb_base):
    """Native codes for [(addr, [bytes])], or None if any byte can't be placed."""
    out = []
    for addr, vals in writes:
        for i, v in enumerate(vals):
            a = addr + i
            if platform == "FC":
                if a > 0xFFFF:
                    return None
                out.append((0, "%04X:%02X" % (a, v)))
            elif platform == "SFC":
                if a < 0x20000:
                    a += 0x7E0000
                if not 0x7E0000 <= a <= 0x7FFFFF:
                    return None
                out.append((0, "%06X%02X" % (a, v)))
            elif platform == "MD":
                if a <= 0xFFFF:
                    a += 0xFF0000
                if not 0xFF0000 <= a <= 0xFFFFFF:
                    return None
                out.append((0, "%06X:00%02X" % (a, v)))
            elif platform == "GBA":
                if a < 0x40000:
                    a += 0x02000000
                if not (0x02000000 <= a <= 0x0203FFFF or 0x03000000 <= a <= 0x03007FFF):
                    return None
                out.append((0, "3%07X 00%02X" % (a & 0x0FFFFFFF, v)))
            elif platform == "GBC":
                a += gb_base
                if not 0xC000 <= a <= 0xDFFF:
                    return None
                out.append((0, "01%02X%02X%02X" % (v, a & 0xFF, a >> 8)))
            elif platform == "SS":
                if a < 0x100000:
                    a += 0x06000000
                if not 0x06000000 <= a <= 0x060FFFFF:
                    return None
                out.append((0, "%08X %02X" % (a, v)))
    return out


def gb_base_for(cheats):
    addrs = [a for _n, w in cheats if w and w[0] != "AR" for a, _v in w]
    if addrs and max(addrs) < 0x2000:
        return 0xC000
    return 0xA000


def convert(platform, cheats, limit):
    gb_base = gb_base_for(cheats) if platform == "GBC" else 0
    out = []
    for name, writes in cheats:
        if not writes:
            continue
        if writes[0] == "AR":
            codes = []
            for a, v in writes[1]:
                got = B.conv_ss(a + " " + v)
                if not got:
                    codes = None
                    break
                codes.extend(got)
        else:
            codes = conv_writes(platform, writes, gb_base)
        if not codes or len(codes) > 255:
            continue
        name = cheat_name(name)
        name = B.clip_utf8(name, limit)
        if name:
            out.append((name, tuple(codes)))
    return out


def _zh(part):
    part = simp(B.clean_name(part))
    if not CJK.search(part) and re.search(r"[A-Za-z]{3}", part):
        part = simp(E.to_chinese(part))
    return part


def cheat_name(name):
    return "：".join(_zh(p) for p in name.split("：", 1))


# ---------------------------------------------------------------- titles

REGION = re.compile(r"\s*[（(]\s*(?:[JUEKCF]|JU|UE|JE|Unl|GBC|World|Japan|USA|Europe)\s*[）)]", re.I)
SERIAL = re.compile(r"\s*[\[(（]\s*(?:SF\d+|[TGM]K?-\d+[A-Z-]*|MDCD|MD-?CD)\s*[\])）]\s*", re.I)
PREFIX = re.compile(r"^(?:fc|nes|gb|gbc|gba|sfc|snes|md|ss)[_ ]", re.I)
NUMBER_PREFIX = re.compile(r"^\d{3,5}\s*-\s*")
TEXT_SPLIT = re.compile(r"[，,、！!。；;~～：:\s]+")
TEXT_JUNK = re.compile(r"制作|整理|提供|作者|修改|作弊|金手指|本作|游戏$|made|by|版权|测试|失败|注意|经典|不错|推荐")


def cjk_part(s):
    """The Chinese name inside a mixed string, brackets and all stripped."""
    if not s or not CJK.search(s):
        return ""
    # prefer a bracketed Chinese name: "Phalanx (E)（银河战机）（M）"
    for m in re.finditer(r"[（(]([^（）()]*)[）)]", s):
        inner = m.group(1).strip()
        if CJK.search(inner) and not re.fullmatch(r"[日美欧中港台韩]版|汉化版?|中文版?|完美版|修正版", inner):
            return inner
    return s


def ascii_part(s):
    s = re.sub(r"[（(][^（）()]*[㐀-鿿][^（）()]*[）)]", "", s)
    if CJK.search(s) or KANA.search(s):
        return ""
    return s.strip(" -_.")


def title_from_text(text, english):
    if not text:
        return ""
    segs = [x for x in TEXT_SPLIT.split(text) if x]
    for i, seg in enumerate(segs[:3]):
        if not CJK.search(seg):
            continue
        cand = re.sub(r"[（(].*?[）)]", "", seg).strip()
        if not cand or len(cand) > 16 or TEXT_JUNK.search(cand):
            return ""
        if i == 0 and len(segs) == 1 and not english:
            return ""
        return cand
    return ""


def tidy_cn(s):
    s = simp(B.clean_name(s))
    s = SERIAL.sub(" ", s)
    s = re.sub(r"\s*[（(]\s*(?:GBC|GB|SF\d+)\s*[）)]", "", s)
    return s.strip(" -_.")


def tidy_en(s):
    s = B.clean_name(s)
    s = NUMBER_PREFIX.sub("", s)
    s = SERIAL.sub(" ", s)
    s = re.sub(r"\s+", " ", s)
    s = re.sub(r"\s*(?:RPG|ACT|STG|SLG|AVG|SPG|FTG|RAC|PUZ|PZG|ETC|TAB|SIM|MIX)\s+\d+$", "", s)
    return s.strip(" -_.")


def derive_title(stem, info, table):
    stem = PREFIX.sub("", stem)
    name = info.get("name", "")
    text = info.get("text", "")
    english = ""
    for src in (stem, name):
        e = ascii_part(tidy_en(src))
        if re.search(r"[A-Za-z]{2}", e) and not re.fullmatch(r"[A-Z]?-?\d+", e):
            english = e
            break
    cn = ""
    for src in (stem, name):
        if CJK.search(src) and not KANA.search(src):
            cn = tidy_cn(cjk_part(src))
            if cn:
                break
    if not cn:
        cn = tidy_cn(title_from_text(text, english))
    if not cn and english:
        cn = table.get(english) or table.get(REGION.sub("", english).strip()) or ""
    if not cn and KANA.search(stem + name):
        cn = table.get(stem) or table.get(name) or ""
    return cn, english


def compose(cn, english):
    if cn and english:
        return "%s ｜ %s" % (cn, english)
    return cn or english


# ---------------------------------------------------------------- loading

def load_pack(root, table, stats, untranslated):
    """Returns {platform: [(title, cn, english, cheats)]}."""
    out = {p: [] for p in B.PLATFORMS}
    for sub, platform in SOURCE_DIRS.items():
        base = os.path.join(root, sub)
        if not os.path.isdir(base):
            continue
        limit = NAME_LIMIT
        for dirpath, _dirs, files in os.walk(base):
            for fname in sorted(files):
                ext = os.path.splitext(fname)[1].lower()
                if ext not in (".cht", ".vct"):
                    continue
                path = os.path.join(dirpath, fname)
                stats[platform]["files"] += 1
                text = decode(open(path, "rb").read())
                if ext == ".vct":
                    info, raw = parse_vct(text)
                elif "[" in text and "=" in text:
                    info, raw = parse_ini(text)
                elif platform == "SS":
                    info, raw = parse_ar_text(text)
                else:
                    continue
                stats[platform]["cheats_in"] += len(raw)
                cheats = convert(platform, raw, limit)
                if not cheats:
                    continue
                stats[platform]["cheats_out"] += len(cheats)
                stem = os.path.splitext(fname)[0]
                cn, english = derive_title(stem, info, table)
                out[platform].append([stem, cn, english, cheats])
    for platform, games in out.items():
        out[platform] = dedupe_files(games, untranslated.setdefault(platform, set()))
    return out


def dedupe_files(games, untranslated):
    """The pack carries many copies of one file under different names
    (Chinese, English, per-region); keep one, with the best title found."""
    by_sig = {}
    order = []
    for stem, cn, english, cheats in games:
        sig = frozenset(c for _n, c in cheats)
        if sig not in by_sig:
            by_sig[sig] = [stem, cn, english, list(cheats)]
            order.append(sig)
            continue
        g = by_sig[sig]
        if not g[1] and cn:
            g[1] = cn
        if not g[2] and english:
            g[2] = english
    result = []
    for sig in order:
        stem, cn, english, cheats = by_sig[sig]
        if not cn:
            untranslated.add(english or stem)
        result.append((compose(cn, english) or stem, cn, english, cheats))
    return result


# ---------------------------------------------------------------- merging

def merge(platform, existing, incoming, stats):
    """Folds incoming games into the database.

    A game already present under its English title (or the same Chinese
    title) takes the new cheats and gains the Chinese name; everything else
    becomes a new entry.
    """
    limit = NAME_LIMIT
    groups = {}
    order = []
    for title, cheats in existing:
        key = B.title_key(title)
        if key in groups:
            groups[key][1].extend(cheats)
            continue
        groups[key] = [title, list(cheats)]
        order.append(key)

    for title, cn, english, cheats in incoming:
        keys = [B.title_key(title)]
        if english:
            keys.append(B.title_key(english))
        if cn:
            keys.append(B.title_key(cn))
        hit = next((k for k in keys if k in groups), None)
        if hit is None:
            key = keys[0]
            groups[key] = [title, []]
            order.append(key)
            stats["new_games"] += 1
        else:
            key = hit
            old = groups[key][0]
            if cn and not CJK.search(old):
                groups[key][0] = "%s ｜ %s" % (cn, old)
                stats["renamed"] += 1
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


def main():
    args = sys.argv[1:]
    if not args:
        print(__doc__)
        return 1
    root = args[0]
    opt = lambda k, d=None: args[args.index(k) + 1] if k in args else d
    out_root = opt("--out-root", ".")
    titles_path = opt("--titles", os.path.join(HERE, "chn-titles.json"))
    dump = opt("--dump-titles")
    dry = "--dry-run" in args

    table = {}
    if os.path.isfile(titles_path):
        with open(titles_path, encoding="utf-8") as fh:
            table = json.load(fh)

    stats = {p: {"files": 0, "cheats_in": 0, "cheats_out": 0, "new_games": 0, "renamed": 0}
             for p in B.PLATFORMS}
    untranslated = {}
    pack = load_pack(root, table, stats, untranslated)

    if dump:
        with open(dump, "w", encoding="utf-8") as fh:
            json.dump({p: sorted(v) for p, v in untranslated.items()}, fh,
                      ensure_ascii=False, indent=1)

    total = 0
    for platform in B.PLATFORMS:
        targets = B.PLATFORM_TARGET[platform]
        first = os.path.join(out_root, targets[0], "res", "android", "assets", "cheats.db")
        existing = E.read_db(first)
        st = stats[platform]
        merged = merge(platform, existing, pack[platform], st)
        blob = B.serialize(merged)
        if not dry:
            for target_dir in targets:
                with open(os.path.join(out_root, target_dir, "res", "android", "assets",
                                       "cheats.db"), "wb") as fh:
                    fh.write(blob)
        total += len(blob)
        print("== %-4s files %5d  cheats %6d -> %6d  | games %5d -> %5d (+%d, %d 改为中文名)"
              "  cheats %6d -> %6d  %.2f MB  untitled %d"
              % (platform, st["files"], st["cheats_in"], st["cheats_out"],
                 len(existing), len(merged), st["new_games"], st["renamed"],
                 E.count_cheats(existing), E.count_cheats(merged), len(blob) / 1048576.0,
                 len(untranslated.get(platform, ()))))
    print("total %.2f MB" % (total / 1048576.0))
    return 0


if __name__ == "__main__":
    sys.exit(main())
