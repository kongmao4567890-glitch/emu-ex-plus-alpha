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

A cheat is dropped if any of its writes falls outside those ranges -- a half-applied cheat is worse than none.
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

# the database stores a cheat's code count as u16; "all items" style cheats in
# the Chinese packs write whole inventory tables (1000+ bytes)
MAX_CODES = 0xFFFF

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
        elif "\uff61" <= ch <= "\uff9f":
            score -= 1        # halfwidth katakana: GBK read as Shift-JIS
        elif KANA.match(ch):
            score += 0.8
        elif ch in "，。、；：！？（）“”‘’《》【】～·…—─ㄧ":
            score += 0.5
        else:
            score -= 2
    return score - 3 * text.count("\ufffd")


def _big5_kana_in_gbk(raw_line):
    """Big5 kana (lead byte C6/C7) read as GBK turn into runs of q-pinyin
    hanzi (千洽秋腔...), which the common-character score can't tell apart."""
    run = best = 0
    i = 0
    while i < len(raw_line):
        c = raw_line[i]
        if c >= 0x81 and i + 1 < len(raw_line):
            run = run + 1 if c in (0xC6, 0xC7) else 0
            best = max(best, run)
            i += 2
        else:
            run = 0
            i += 1
    return best >= 3


def _low_leads(raw):
    n = i = 0
    while i < len(raw):
        if raw[i] >= 0x81:
            n += raw[i] < 0xA1
            i += 2
        else:
            i += 1
    return n


def _decode_line(raw):
    if raw.isascii():
        return raw.decode("ascii")
    try:
        return raw.decode("utf-8")
    except UnicodeDecodeError:
        pass
    if _big5_kana_in_gbk(raw):
        text = raw.decode("big5hkscs", "replace")
        if len(KANA.findall(text)) >= 3:
            return text
    best, best_score = None, None
    for enc in ("gb18030", "cp950", "big5hkscs", "cp932"):
        text = raw.decode(enc, "replace")
        sc = _score(simp(text) if enc in ("cp950", "big5hkscs") else text, enc)
        if enc == "big5hkscs":
            # lead bytes below 0xA1 are HKSCS extensions in Big5, but they are
            # where Shift-JIS keeps its kana
            sc -= 2 * _low_leads(raw)
        if best_score is None or sc > best_score:
            best, best_score = text, sc
    return best


def decode(raw):
    """Decodes a cheat file whose encoding is anyone's guess -- line by line,
    since some files were edited in several encodings."""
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
    return "\n".join(_decode_line(line) for line in raw.split(b"\n"))


# ---------------------------------------------------------------- parsing

SECTION = re.compile(r"^\s*\[(.*)\]\s*$")
WRITE = re.compile(r"^\s*([0-9A-Fa-f]{1,8})\s*,\s*([0-9A-Fa-f]{1,8}(?:\s*,\s*[0-9A-Fa-f]{1,8})*)\s*$")
# "name=value" pairs that ended up on one line: "严峻=851,40 严纲=851,41"
NEXT_PAIR = re.compile(r"^([^=]*=[0-9A-Fa-f][0-9A-Fa-f,;]*)\s+([^\s=,;]+=.*)$")


def split_pairs(line):
    out = []
    while True:
        m = NEXT_PAIR.match(line)
        if not m:
            out.append(line)
            return out
        out.append(m.group(1))
        line = m.group(2)

# CPUs whose multi-byte values the packs write most-significant byte first
BIG_ENDIAN = {"MD", "SS"}


def value_bytes(tok, big_endian):
    """'3F' is one byte; wider tokens ('FFFF', '100') are little- or big-endian
    words, as wide as their digits ('100' -> 2 bytes)."""
    v = int(tok, 16)
    if len(tok) <= 2:
        return [v]
    n = (len(tok) + 1) // 2
    raw = v.to_bytes(n, "big")
    return list(raw if big_endian else raw[::-1])


def clean_value(val):
    """Strips what the packs put around the numbers."""
    val = val.replace("，", ",").replace("；", ";").strip()
    # a note in front: "(范围1~3敌方一体速度和防御各减10)9D01,4"
    if val[:1] in "(（":
        end = max(val.rfind(")"), val.rfind("）"))
        if end > 0:
            val = val[end + 1:].lstrip("=").strip()
    # separators mangled by re-encoding, stray brackets, trailing commas
    val = re.sub(r"[^0-9A-Fa-f,;\s]+$", "", val).strip().rstrip(",;").strip()
    # several writes separated by spaces: "8b6,e7,03 8b8,e7,03"
    val = re.sub(r"(?<=[0-9A-Fa-f])\s+(?=[0-9A-Fa-f]+\s*,)", ";", val)
    return val


def parse_writes(val, big_endian=False):
    """'ADDR,V1,V2;ADDR,V' -> [(addr, [bytes])] or None if anything is off."""
    val = clean_value(val)
    out = []
    for part in val.split(";"):
        part = part.strip()
        if not part:
            continue
        m = WRITE.match(part)
        if not m:
            return None
        toks = re.split(r"\s*,\s*", m.group(2))
        # a wide value is only unambiguous on its own ("9C,FFFF"); mixed
        # widths ("F718,F718,2") could mean anything
        if len(toks) > 1 and any(len(t) > 2 for t in toks):
            return None
        data = []
        for tok in toks:
            data.extend(value_bytes(tok, big_endian))
        out.append((int(m.group(1), 16), data))
    return out or None


def parse_ini(text, big_endian=False):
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
        pairs = [line] if section.lower() == "gameinfo" else split_pairs(line)
        for pair in pairs:
            key, _, val = pair.partition("=")
            key, val = key.strip(), val.strip()
            if section.lower() == "gameinfo":
                info[key.lower()] = val
                continue
            name = section if key.upper() == "ON" else "%s：%s" % (section, key)
            cheats.append((name, parse_writes(val, big_endian)))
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
                # the packs' address space: 0x00000-0x3FFFF is EWRAM, and
                # 0x40000-0x47FFF is IWRAM (checked against 364 games whose
                # IWRAM codes are also in the existing database)
                if a < 0x40000:
                    a += 0x02000000
                elif a < 0x48000:
                    a = 0x03000000 + (a - 0x40000)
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
        if not codes or len(codes) > MAX_CODES:
            continue
        name = cheat_name(name)
        name = B.clip_utf8(name, limit)
        if name:
            out.append((name, tuple(codes)))
    return out


KANA_DASH = re.compile(r"(?<=[\u3040-\u30ff])[\ue775ㄧ─—一](?=[\u3040-\u30ff]|$|\s)")
PUA = re.compile(r"[\ue000-\uf8ff]")


def _zh(part):
    # GBK files spell the katakana long vowel with whatever looked alike
    part = KANA_DASH.sub("ー", part)
    part = PUA.sub("", part)
    part = simp(B.clean_name(part))
    if not CJK.search(part) and re.search(r"[A-Za-z]{3}", part):
        part = simp(E.to_chinese(part))
    return part


def cheat_name(name):
    return "：".join(_zh(p) for p in name.split("：", 1))


# ---------------------------------------------------------------- titles

REGION = re.compile(r"\s*[（(]\s*(?:[JUEKCF]|JU|UE|JE|Unl|GBC|World|Japan|USA|Europe)\s*[）)]", re.I)
SERIAL = re.compile(r"\s*[\[(（]\s*(?:SF\d+|[TGM]K?-\d+[A-Z-]*|MDCD|MD-?CD)\s*[\])）]\s*", re.I)
PREFIX = re.compile(r"^(?:fc|nes|gb|gbc|gba|sfc|snes|md|ss)(?:[-_ ]|(?=[\u3400-\u9fff]))", re.I)
REGION_TAIL = re.compile(r"[-_ ]*[（(]?[日美欧港台中韩][版]?[）)]?$")
SERIAL_ONLY = re.compile(r"(?i)^(?:sf\d+|[tgm]k?-?\d+.*|\d+|[a-z]?-?\d+)$")
NUMBER_PREFIX = re.compile(r"^\d{3,5}\s*-\s*")
TEXT_SPLIT = re.compile(r"[，,、！!。；;~～：:]+")
TEXT_JUNK = re.compile(r"制作|整理|提供|作者|修改|作弊|金手指|本作|游戏$|made|by|版权|测试|失败|注意|经典|不错|推荐")


def cjk_part(s):
    """The Chinese name inside a mixed string, brackets and all stripped."""
    if not s or not CJK.search(s):
        return ""
    # prefer a bracketed Chinese name: "Phalanx (E)（银河战机）（M）"
    for m in re.finditer(r"[（(\[【]([^（）()\[\]【】]*)[）)\]】]", s):
        inner = m.group(1).strip()
        if CJK.search(inner) and not re.fullmatch(r"[日美欧中港台韩]版?|汉化版?|中文版?|完美版|修正版", inner):
            return inner
    # "Kidou Keisatsu Patlabor (J) 机动警察": the Chinese run itself
    m = re.search(r"[\u3400-\u9fff][\u3400-\u9fff0-9A-Za-zⅠ-Ⅻ·：:！!～ -]*", s)
    return m.group(0).strip() if m else s


def ascii_part(s):
    s = re.sub(r"[（(\[【][^（）()\[\]【】]*[㐀-鿿][^（）()\[\]【】]*[）)\]】]", "", s)
    s = re.sub(r"\s*（[A-Z]{1,3}）", "", s)
    if CJK.search(s) or KANA.search(s):
        # an English name leading a mixed one: "Metalmax 重装机兵"
        m = re.match(r"^([0-9A-Za-z][0-9A-Za-z ,.'&!:+-]*?(?:\s*\([A-Za-z]{1,5}\))?)\s*[㐀-鿿぀-ヿ]", s)
        if not m or not re.search(r"[A-Za-z]{3}", m.group(1)):
            return ""
        s = m.group(1)
    return s.strip(" -_.")


def title_from_text(text, english):
    if not text:
        return ""
    segs = [x for x in TEXT_SPLIT.split(text) if x]
    for i, seg in enumerate(segs[:4]):
        if not CJK.search(seg):
            continue
        cand = re.sub(r"[（(].*$", "", seg).strip(" )）")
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
    s = PREFIX.sub("", s.strip())
    s = REGION_TAIL.sub("", s)
    return s.strip(" -_.")


def tidy_en(s):
    s = B.clean_name(s)
    s = NUMBER_PREFIX.sub("", s)
    s = SERIAL.sub(" ", s)
    s = re.sub(r"\s+", " ", s)
    s = re.sub(r"\s*(?:RPG|ACT|STG|SLG|AVG|SPG|FTG|RAC|PUZ|PZG|ETC|TAB|SIM|MIX)\s+\d+$", "", s)
    return s.strip(" -_.")


def derive_title(stem, info, table):
    orig_stem = stem
    stem = PREFIX.sub("", stem)
    name = info.get("name", "")
    text = info.get("text", "")
    english = ""
    for src in (stem, name):
        e = ascii_part(tidy_en(src))
        if re.search(r"[A-Za-z]{2}", e) and not SERIAL_ONLY.match(e):
            english = e
            break
    cn = ""
    for src in (stem, name):
        if CJK.search(src) and not KANA.search(src):
            cn = tidy_cn(cjk_part(src))
            if cn:
                break
    if cn and english and len(cn) <= 2:
        # "Fire Emblem 外传": the Chinese is only a suffix of the name
        base = table.get(english) or table.get(B.title_key(english)) or english
        cn = base.split(" ｜ ")[0] + " " + cn
    if not cn:
        cn = tidy_cn(title_from_text(text, english))
    if not cn:
        for key in (english, orig_stem, stem, name):
            hit = key and (table.get(key) or table.get(B.title_key(key)))
            if hit:
                # "中文 ｜ English" in the table also fixes a junk English name
                if " ｜ " in hit:
                    hit, english = hit.split(" ｜ ", 1)
                cn = tidy_cn(hit)
                break
    return cn, english


def compose(cn, english):
    if cn and not CJK.search(cn):
        cn = ""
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
                    info, raw = parse_ini(text, platform in BIG_ENDIAN)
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
            # nothing names the game ("aaa", "ACT"): it could never be matched
            untranslated.add(english or stem)
            continue
        result.append((compose(cn, english) or stem, cn, english, cheats))
    return result


# ---------------------------------------------------------------- merging

def aliases(title):
    """Keys a database title answers to: itself and, for "中文 ｜ English", the
    English part, so re-running the import after a rename stays a no-op."""
    keys = [B.title_key(title)]
    parts = title.split(" ｜ ")
    if CJK.search(parts[0]) and len(parts) > 1:
        parts = parts[1:]
    keys.append(B.title_key(" ｜ ".join(parts)))
    keys.append(B.title_key(parts[0]))
    return keys


def chinese_title(title, table):
    """Chinese name for an English-only database title, from the table."""
    if CJK.search(title):
        return title
    base = title.split(" ｜ ")[0]
    for key in (title, base, B.title_key(title), B.title_key(base)):
        hit = table.get(key)
        if hit and CJK.search(hit):
            return "%s ｜ %s" % (hit.split(" ｜ ")[0], title)
    return title


def merge(platform, existing, incoming, stats, table=None):
    """Folds incoming games into the database.

    A game already present under its English title (or the same Chinese
    title) takes the new cheats and gains the Chinese name; everything else
    becomes a new entry.  English-only titles left over get their Chinese
    name from the title table.
    """
    limit = NAME_LIMIT
    groups = {}
    alias = {}
    order = []
    for title, cheats in existing:
        key = B.title_key(title)
        if key in groups:
            groups[key][1].extend(cheats)
            continue
        groups[key] = [title, list(cheats)]
        order.append(key)
        for k in aliases(title):
            alias.setdefault(k, key)

    for title, cn, english, cheats in incoming:
        keys = [B.title_key(title)]
        if english:
            keys.append(B.title_key(english))
        if cn:
            keys.append(B.title_key(cn))
        hit = next((alias[k] for k in keys if k in alias), None)
        if hit is None:
            key = keys[0]
            groups[key] = [title, []]
            order.append(key)
            for k in aliases(title):
                alias.setdefault(k, key)
            stats["new_games"] += 1
        else:
            key = hit
            old = groups[key][0]
            if cn and CJK.search(cn) and not CJK.search(old):
                groups[key][0] = "%s ｜ %s" % (cn, old)
                stats["renamed"] += 1
        groups[key][1].extend(cheats)

    if table:
        for key in order:
            old = groups[key][0]
            groups[key][0] = chinese_title(old, table)
            if groups[key][0] != old:
                stats["renamed"] += 1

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
        # also match titles that differ only in region tags or punctuation
        for k, v in list(table.items()):
            table.setdefault(B.title_key(k), v)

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
        merged = merge(platform, existing, pack[platform], st, table)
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
