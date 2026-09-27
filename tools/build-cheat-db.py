#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
build-cheat-db.py

Converts an Aiwu-style cheat JSON dump into the compact binary cheat database
("EXCHTDB1") bundled with each EX Emulator as the Android asset `cheats.db`.

Usage:
    python3 tools/build-cheat-db.py <cheat-root-dir> [--out-root <repo-root>]

The <cheat-root-dir> must contain per-platform sub-directories named
FC, GBA, GBC, MD, SFC and SS holding the *.json game files.

Every code is rewritten into the exact text format the matching emulator core
parses, so the app can feed them straight into its cheat engine:

    FC   -> NES.emu       AAAA:VV memory patches, Game Genie codes kept as-is
    GBA  -> GBA.emu       CodeBreaker "AAAAAAAA VVVV", GameShark v3 16-digit
    GBC  -> GBC.emu       GameShark AAAAAAAA, Game Genie XXX-XXX-XXX
    MD   -> MD.emu        Action Replay FFAAAA:VV / AAAAAA:VVVV, Game Genie
    SFC  -> Snes9x        Pro Action Replay AAAAAAVV, Game Genie XXXX-XXXX
    SS   -> Saturn.emu    "AAAAAAAA VVVV" word / "AAAAAAAA VV" byte writes

Binary layout (all integers little-endian):

  Header (32 bytes)
    char  magic[8]   "EXCHTDB1"
    u32   version    1
    u32   gameCount
    u32   indexOff   byte offset of the game index
    u32   dataOff    byte offset of the data area
    u32   totalCheats
    u32   reserved

  Game index, gameCount * 16 bytes, sorted by title
    u32   titleOff   absolute offset of the UTF-8 title
    u16   titleLen
    u16   cheatCount
    u32   blobOff    absolute offset of the cheat blob
    u32   blobLen

  Cheat blob, cheatCount records
    u16   nameLen
    u16   codeCount          (was u8 + a zero reserved byte, so old files read the same)
    u8    name[nameLen]      UTF-8
    codeCount * { u8 flags; u8 codeLen; u8 code[codeLen] }   ASCII
"""

import json
import os
import re
import struct
import sys

HEXSET = set("0123456789ABCDEF")
# Game Genie alphabet used by the NES
NES_GG_ALPHABET = set("APZLGITYEOXUKSVN")
# Mega Drive Game Genie alphabet
MD_GG_ALPHABET = set("ABCDEFGHJKLMNPRSTVWXYZ0123456789")

PLATFORMS = ["FC", "GBA", "GBC", "MD", "SFC", "SS"]

# Several cores keep the cheat name in a fixed-size buffer, and writing past it
# either truncates or throws, so each platform gets the limit its core allows:
#   GBA  char desc[32]          -> 30 bytes
#   GBC  StaticString<64>       -> 60 bytes
#   MD   StaticString<127>      -> 120 bytes
#   FC / SFC / SS use std::string and are only limited for readability
PLATFORM_NAME_LIMIT = {
    "FC": 120,
    "GBA": 30,
    "GBC": 60,
    "MD": 120,
    "SFC": 120,
    "SS": 120,
}

# platform -> emulator directory that receives the asset
PLATFORM_TARGET = {
    "FC":  ["NES.emu"],
    "GBA": ["GBA.emu"],
    "GBC": ["GBC.emu"],
    "MD":  ["MD.emu"],
    "SFC": ["Snes9x", os.path.join("Snes9x", "1.43")],
    "SS":  ["Saturn.emu"],
}

# Merged games keep every variant's cheats, but a runaway merge would make the
# in-app list unusable, so cap what one entry may hold.
MAX_CHEATS_PER_GAME = 40000

SHARE_RE = re.compile(r"[（(]\s*由[^）)]{0,40}分享\s*[）)]")
WS_RE = re.compile(r"\s+")
JUNK_TAIL_RE = re.compile(r"[-=_*~·]{4,}.*$", re.S)

# Traditional -> Simplified for the characters that actually show up in cheat
# names, so the whole library reads as one language.
_T2S_PAIRS = (
    "萬万與与東东絲丝丟丢並并個个們们來来傷伤僅仅價价儀仪億亿優优償偿"
    "儘尽兒儿內内兩两冊册準准減减凍冻劉刘則则剛刚創创劍剑動动務务勝胜"
    "勞劳勢势匯汇區区協协單单賣卖南南參参叢丛員员問问啟启喪丧嘗尝噸吨"
    "嚴严國国圖图團团園园圓圆壓压壞坏壘垒壯壮壽寿夢梦夥伙夾夹奧奥奪夺"
    "獎奖獨独獲获獵猎獸兽玀猡環环現现琺珐瑪玛瑤瑶璉琏瓊琼產产畝亩異异"
    "當当疊叠瘋疯發发白白皺皱盜盗盡尽監监盤盘瞭了矯矫礙碍碼码磚砖礦矿"
    "祿禄禪禅離离種种稱称穀谷積积穩稳窮穷竊窃競竞筆笔筍笋節节範范築筑"
    "簡简籃篮籌筹籤签粵粤糧粮糾纠紀纪約约紅红納纳紐纽純纯紙纸級级紛纷"
    "素素索索紫紫細细紳绅終终組组結结絕绝給给絡络統统絲丝經经綠绿維维"
    "綜综綢绸網网緊紧緒绪線线締缔編编緩缓練练縣县縫缝總总績绩繁繁繞绕"
    "織织繼继纖纤缺缺罰罚羅罗義义習习翹翘耬耧聖圣聞闻聯联聰聪聲声職职"
    "肅肃脅胁腦脑腫肿膽胆臉脸臘腊臨临舉举舊旧艙舱艦舰藝艺藥药蘆芦蘇苏"
    "蘭兰虛虚號号蟲虫蟻蚁蠍蝎蠟蜡蠶蚕蠻蛮衝冲衛卫術术衹只裝装製制複复"
    "襬摆見见規规視视親亲覺觉覽览觀观觸触訂订計计訊讯討讨訓训託托記记"
    "訪访設设許许訴诉診诊註注証证詐诈評评詞词試试詩诗話话該该詳详誇夸"
    "認认誌志語语誠诚說说課课調调談谈請请諒谅論论諸诸講讲謀谋謊谎謝谢"
    "證证識识譜谱警警議议護护譯译讀读變变讓让豐丰貓猫財财貢贡貧贫貨货"
    "販贩貪贪貫贯責责貯贮貴贵買买貸贷費费貼贴賀贺資资賊贼賓宾賜赐賞赏"
    "賠赔賢贤賣卖賤贱賦赋質质賬账賭赌購购贈赠贊赞贏赢贖赎赤赤趕赶趨趋"
    "跡迹踴踊車车軌轨軍军軒轩軟软較较載载輔辅輕轻輛辆輝辉輪轮輸输轉转"
    "轟轰辦办辭辞農农迴回這这連连進进遊游運运過过達达違违遠远適适遲迟"
    "選选遺遗還还邊边郵邮鄉乡醜丑醫医釀酿釋释里里鉅巨鉛铅銀银銅铜銘铭"
    "鋒锋鋼钢錄录錢钱錦锦錶表鍊链鍋锅鍛锻鍵键鎖锁鎮镇鏡镜鐘钟鐵铁鑄铸"
    "鑰钥長长門门閃闪閉闭開开閒闲間间閣阁閩闽關关闆板陣阵陰阴陳陈隊队"
    "階阶隨随險险隱隐雖虽雙双雜杂雞鸡離离難难電电霧雾靈灵靜静韓韩頁页"
    "頂顶項项順顺須须預预頭头頻频顆颗題题額额顏颜願愿類类顧顾風风飛飞"
    "飯饭飲饮餅饼養养餐餐餘余館馆首首馬马駕驾騎骑騙骗驅驱驗验驚惊體体"
    "髮发鬥斗鬧闹魔魔鮮鲜鳥鸟鳳凤鴉鸦鵝鹅鷹鹰鹽盐麗丽麵面黃黄點点黨党"
    "鼓鼓齊齐齒齿龍龙龜龟極极樂乐機机權权歐欧歡欢歲岁歸归殺杀殼壳毀毁"
    "氣气決决沒没滅灭滿满漢汉潛潜濟济濤涛濱滨瀉泻災灾為为烏乌無无煙烟"
    "熱热爺爷爾尔牆墙狀状獅狮瑩莹產产"
)
T2S = {}
for _i in range(0, len(_T2S_PAIRS) - 1, 2):
    _t, _s = _T2S_PAIRS[_i], _T2S_PAIRS[_i + 1]
    if _t != _s:
        T2S[_t] = _s


def to_simplified(text):
    return "".join(T2S.get(c, c) for c in text)


def clean_name(s):
    if not s:
        return ""
    s = SHARE_RE.sub("", str(s))
    s = s.replace("\r", " ").replace("\n", " ").replace("\t", " ")
    s = WS_RE.sub(" ", s).strip()
    return to_simplified(s)


def is_hex(s):
    return bool(s) and all(c in HEXSET for c in s)


def repair(code):
    """Fixes the transcription slips the source database is full of."""
    code = code.strip().upper()
    code = JUNK_TAIL_RE.sub("", code).strip()
    # a capital O is never valid in any of these code formats
    body = code.replace("-", "").replace(":", "").replace(" ", "")
    if "O" in body and all(c in HEXSET or c == "O" for c in body):
        code = code.replace("O", "0")
    return code


def split_codes(raw):
    """Splits one database `Code` field into individual codes."""
    text = str(raw)
    for sep in ("，", "；", ";", "#", "、", "\r", "\n", "+"):
        text = text.replace(sep, ",")
    return [repair(p) for p in text.split(",") if p.strip()]


def split_bytes(value, want=None, little_endian=False):
    """Turns a hex string into a list of byte values.

    A run of hex digits with no separator is one number, so on a little-endian
    CPU (6502, ARM) its lowest byte goes to the lowest address.
    """
    v = value.upper()
    if not is_hex(v):
        return None
    if len(v) % 2:
        v = "0" + v
    if want and want * 2 > len(v):
        v = v.rjust(want * 2, "0")
    out = [int(v[i:i + 2], 16) for i in range(0, len(v), 2)]
    if little_endian:
        out.reverse()
    return out


def data_bytes(field, want=None, little_endian=False):
    """Parses the data part of a code: either 'AA:BB:CC' or 'AABBCC'.

    A colon-separated list is always one byte per address in order; only the
    unseparated form is a single number whose byte order depends on the CPU.
    """
    field = field.upper().strip()
    if not field:
        return None
    if ":" in field:
        out = []
        for part in field.split(":"):
            part = part.strip()
            if not is_hex(part) or len(part) > 2:
                return None
            out.append(int(part, 16))
        return out
    return split_bytes(field, want, little_endian)


# ----------------------------------------------------------------------------
# Per-platform converters: return a list of (flags, code-string) pairs
# ----------------------------------------------------------------------------

def conv_fc(code):
    c = code
    if len(c) in (6, 8) and all(ch in NES_GG_ALPHABET for ch in c):
        return [(1, c)]
    # ADDR-LEN-DATA, where LEN is sometimes a placeholder
    m = re.fullmatch(r"([0-9A-F]{1,4})-([0-9A-FX]{1,2})-([0-9A-F:]+)", c)
    want = None
    if m:
        addr = int(m.group(1), 16)
        if is_hex(m.group(2)):
            want = int(m.group(2), 16)
            if want < 1 or want > 8:
                want = None
        data = data_bytes(m.group(3), want, little_endian=True)
    else:
        m = re.fullmatch(r"([0-9A-F]{1,4})[-:]([0-9A-F:]+)", c)
        if not m:
            return []
        addr = int(m.group(1), 16)
        data = data_bytes(m.group(2), little_endian=True)
    if not data or addr > 0xFFFF:
        return []
    out = []
    for i, b in enumerate(data):
        a = addr + i
        if a > 0xFFFF:
            break
        out.append((0, "%04X:%02X" % (a, b)))
    return out


def conv_md(code):
    """Mega Drive codes.

    MD.emu runs the Genesis Plus GX decoder, whose 9-character "xxAAAA:DD"
    Action Replay form is 8-bit-system only (Master System / Game Gear).  A
    Mega Drive byte write must be written as the 11-character 16-bit form with
    a zero high byte, "AAAAAA:00DD" -- the decoder then applies the host
    endian swap itself and patches a single byte.
    """
    c = code
    if re.fullmatch(r"[0-9A-F]{6}:[0-9A-F]{4}", c):
        return [(0, c)]
    m = re.fullmatch(r"([0-9A-F]{6}):([0-9A-F]{2})", c)
    if m:
        return [(0, "%s:00%s" % (m.group(1), m.group(2)))]
    # Game Genie, written either ABCD-EFGH or ABCD EFGH
    m = re.fullmatch(r"([A-Z0-9]{4})[- ]([A-Z0-9]{4})", c)
    if m:
        body = m.group(1) + m.group(2)
        if all(ch in MD_GG_ALPHABET for ch in body):
            if any(ch not in HEXSET for ch in body) or " " in c:
                return [(0, m.group(1) + "-" + m.group(2))]
    m = re.fullmatch(r"([0-9A-F]{1,4})[-:]([0-9A-F:]+)", c)
    if not m:
        return []
    addr = int(m.group(1), 16)
    data = data_bytes(m.group(2))
    if not data:
        return []
    return [(0, "FF%04X:00%02X" % ((addr + i) & 0xFFFF, b)) for i, b in enumerate(data)]


def conv_gba(code):
    c = code
    m = re.fullmatch(r"([0-9A-F]{8})[- ]?([0-9A-F]{8})", c)
    if m:
        return [(1, m.group(1) + m.group(2))]
    m = re.fullmatch(r"([0-9A-F]{8})[- ]([0-9A-F]{4})", c)
    if m:
        return [(0, m.group(1) + " " + m.group(2))]
    m = re.fullmatch(r"([0-9A-F]{1,8})[-:]([0-9A-F:]+)", c)
    if not m:
        return []
    addr = int(m.group(1), 16)
    data = data_bytes(m.group(2), little_endian=True)
    if not data:
        return []
    if addr < 0x01000000:
        addr += 0x02000000
    return [(0, "3%07X 00%02X" % ((addr + i) & 0x0FFFFFFF, b)) for i, b in enumerate(data)]


def conv_gbc(code):
    c = code
    if re.fullmatch(r"[0-9A-F]{8}", c):
        return [(0, c)]
    if re.fullmatch(r"[0-9A-F]{3}-[0-9A-F]{3}-[0-9A-F]{3}", c):
        return [(0, c)]
    stripped = c.replace("-", "").replace(":", "").replace(" ", "")
    if re.fullmatch(r"[0-9A-F]{8}", stripped):
        return [(0, stripped)]
    if re.fullmatch(r"[0-9A-F]{9}", stripped):
        return [(0, stripped[:3] + "-" + stripped[3:6] + "-" + stripped[6:])]
    return []


def conv_sfc(code):
    c = code
    if re.fullmatch(r"[0-9A-F]{8}", c):
        return [(0, c)]
    if re.fullmatch(r"[0-9A-F]{4}-[0-9A-F]{4}", c):
        return [(0, c)]
    m = re.fullmatch(r"([0-9A-F]{6})[-: ]([0-9A-F:]+)", c)
    if m:
        addr = int(m.group(1), 16)
        data = data_bytes(m.group(2))
        if data:
            return [(0, "%06X%02X" % ((addr + i) & 0xFFFFFF, b)) for i, b in enumerate(data)]
    return []


def conv_ss(code):
    c = code
    m = re.fullmatch(r"([0-9A-F]{8})[- ]([0-9A-F]{4})", c)
    if not m:
        return []
    word = int(m.group(1), 16)
    val = int(m.group(2), 16)
    kind = word >> 28
    addr = word & 0x0FFFFFFF
    if kind in (0x0, 0x1):        # 16-bit write
        return [(0, "%08X %04X" % (addr, val))]
    if kind == 0x3:               # 8-bit write
        return [(0, "%08X %02X" % (addr, val & 0xFF))]
    return []                     # enable/master/conditional codes are skipped


CONVERTERS = {
    "FC": conv_fc,
    "GBA": conv_gba,
    "GBC": conv_gbc,
    "MD": conv_md,
    "SFC": conv_sfc,
    "SS": conv_ss,
}


def iter_cheats(doc):
    """Yields (name, raw-code-string) for every cheat in a game document."""
    for key in ("AiwuCheat", "UserCheat"):
        for item in (doc.get(key) or []):
            sub = item.get("list")
            if sub:
                group = clean_name(item.get("Title"))
                for s in sub:
                    name = clean_name(s.get("Title"))
                    if group and name:
                        name = group + " - " + name
                    elif group:
                        name = group
                    yield name, str(s.get("Code") or "")
            else:
                yield clean_name(item.get("Title")), str(item.get("Code") or "")


def clip_utf8(text, limit):
    """Truncates to at most `limit` bytes without splitting a UTF-8 sequence."""
    raw = text.encode("utf-8")
    if len(raw) <= limit:
        return text
    raw = raw[:limit]
    while raw:
        try:
            return raw.decode("utf-8")
        except UnicodeDecodeError:
            raw = raw[:-1]
    return ""


BRACKET_RE = re.compile(r"[（(\[【〔][^）)\]】〕]*[）)\]】〕]")
NONWORD_RE = re.compile(r"[^0-9A-Za-z一-鿿]")


def title_key(title):
    """Normalized title used to group the variants of one game."""
    s = BRACKET_RE.sub("", title)
    s = NONWORD_RE.sub("", s).lower()
    return s or NONWORD_RE.sub("", title).lower()


# region and genre markers say nothing about which variant a cheat set belongs
# to, so they never end up in a merged title
NOISE_TAGS = {
    "jp", "j", "u", "us", "usa", "ju", "e", "eu", "euro", "cn", "tw", "hk",
    "rpg", "act", "stg", "slg", "avg", "spg", "ftg", "rac", "pzg", "etc",
    "日版", "美版", "欧版", "中文", "汉化", "日", "美", "欧",
}


def variant_tag(title):
    """The bracketed parts that tell one variant from another."""
    parts = []
    for raw in BRACKET_RE.findall(title):
        t = raw.strip("（()）[]【】〔〕").strip()
        t = NONWORD_RE.sub("", t)
        if not t or t.lower() in NOISE_TAGS or len(t) > 14:
            continue
        if t not in parts:
            parts.append(t)
    return "/".join(parts[:2])


def read_game(path, conv, name_limit):
    try:
        with open(path, encoding="utf-8") as fh:
            doc = json.load(fh)
    except Exception as e:                          # noqa: BLE001
        print("  ! skipping %s: %s" % (os.path.basename(path), e))
        return None
    title = clean_name(doc.get("Title")) or os.path.splitext(os.path.basename(path))[0]
    rom = clean_name(doc.get("RomName"))
    if rom and not rom.isdigit() and rom.lower() not in title.lower():
        title = "%s [%s]" % (title, rom)
    cheats = []
    stats = {"cheats_in": 0, "codes_in": 0, "codes_out": 0}
    for name, raw in iter_cheats(doc):
        pieces = split_codes(raw)
        if not pieces:
            continue
        stats["cheats_in"] += 1
        # all or nothing: a half-applied cheat is worse than a missing one
        codes = []
        usable = True
        for piece in pieces:
            stats["codes_in"] += 1
            converted = conv(piece)
            if not converted:
                usable = False
                break
            for flags, text in converted:
                if len(text) >= 256:
                    usable = False
                    break
                codes.append((flags, text))
            if not usable:
                break
        if not usable or not codes or len(codes) > 255:
            continue
        if not name:
            name = "金手指 %d" % (len(cheats) + 1)
        cheats.append((clip_utf8(name, name_limit), tuple(codes)))
        stats["codes_out"] += len(codes)
    return title, cheats, stats



# ---------------------------------------------------------------------------
# libretro GB/GBC supplement
# ---------------------------------------------------------------------------

# Whole-name translations first, then phrases, then single words. Applied
# longest-first so "Infinite Lives" never degrades into "无限 Lives".
EN_PHRASES = [
    ("infinite lives", "无限生命"), ("infinite life", "无限生命"),
    ("infinite health", "无限体力"), ("infinite energy", "无限体力"),
    ("infinite hp", "无限HP"), ("infinite mp", "无限MP"), ("infinite pp", "无限PP"),
    ("infinite time", "无限时间"), ("infinite money", "无限金钱"),
    ("infinite ammo", "无限弹药"), ("infinite ammunition", "无限弹药"),
    ("infinite bombs", "无限炸弹"), ("infinite continues", "无限续关"),
    ("infinite jumps", "无限跳跃"), ("infinite magic", "无限魔法"),
    ("infinite gold", "无限金币"), ("infinite coins", "无限金币"),
    ("infinite rings", "无限金环"), ("infinite hearts", "无限心"),
    ("infinite fuel", "无限燃料"), ("infinite keys", "无限钥匙"),
    ("infinite items", "无限道具"), ("infinite shields", "无限护盾"),
    ("infinite credits", "无限币"), ("infinite power", "无限能量"),
    ("infinite stamina", "无限耐力"), ("infinite turbo", "无限加速"),
    ("infinite bullets", "无限子弹"), ("infinite score", "无限分数"),
    ("infinite exp", "无限经验"), ("infinite experience", "无限经验"),
    ("hit anywhere", "打哪都中"), ("moon jump", "月球跳跃"),
    ("one hit kill", "一击必杀"), ("one hit kills", "一击必杀"),
    ("stop timer", "时间静止"), ("timer stopped", "时间静止"),
    ("freeze timer", "时间静止"), ("no timer", "无计时"),
    ("skip intro screens", "跳过开场"), ("skip intro", "跳过开场"),
    ("skip level", "跳关"), ("level select", "选关"), ("stage select", "选关"),
    ("always have", "始终拥有"), ("have all", "拥有全部"),
    ("have everything", "拥有全部"), ("get all", "获得全部"),
    ("have all items", "拥有全部道具"), ("have all weapons", "拥有全部武器"),
    ("have all keys", "拥有全部钥匙"), ("start with all", "开局拥有全部"),
    ("no hit", "不被击中"), ("never die", "不会死亡"),
    ("all items", "全部道具"), ("all weapons", "全部武器"),
    ("all levels", "全部关卡"), ("all stages", "全部关卡"),
    ("all characters", "全部角色"), ("all cars", "全部车辆"),
    ("blink longer after taking damage", "受伤后无敌时间更长"),
    ("start with", "开局"), ("start at", "开局"),
    ("max score", "最高分数"), ("max hp", "满HP"), ("max mp", "满MP"),
    ("max health", "满血"), ("max energy", "满体力"), ("max money", "满金钱"),
    ("max level", "满等级"), ("max attack", "满攻击"), ("max defense", "满防御"),
    ("max speed", "满速度"), ("max power", "满能量"), ("max lives", "满生命"),
    ("max exp", "满经验"), ("max experience", "满经验"), ("max gold", "满金币"),
    ("max stats", "满属性"), ("max skill", "满技能"), ("max ammo", "满弹药"),
    ("no damage", "不受伤害"), ("no enemies", "无敌人"),
    ("no clip", "穿墙"), ("walk through walls", "穿墙"),
    ("rapid fire", "连射"), ("super jump", "超级跳"), ("super speed", "超级速度"),
    ("quick level up", "快速升级"), ("instant win", "瞬间胜利"),
    ("press select", "按 Select"), ("press start", "按 Start"),
    ("game speed", "游戏速度"), ("play as", "扮演"),
    ("modifier", "修改"), ("multiplier", "倍率"),
    ("invincibility", "无敌"), ("invincible", "无敌"),
    ("invulnerability", "无敌"), ("invulnerable", "无敌"),
    ("unlimited", "无限"), ("infinite", "无限"),
    ("always", "始终"), ("enable", "开启"), ("disable", "关闭"),
    ("current", "当前"), ("first", "第一"), ("second", "第二"), ("third", "第三"),
    ("slot", "栏位"), ("position", "位置"), ("quantity", "数量"),
    ("character", "角色"), ("weapon", "武器"), ("armor", "护甲"),
    ("shield", "护盾"), ("health", "体力"), ("energy", "体力"),
    ("lives", "生命"), ("life", "生命"), ("money", "金钱"), ("gold", "金币"),
    ("coins", "金币"), ("coin", "金币"), ("score", "分数"), ("time", "时间"),
    ("timer", "计时"), ("level", "等级"), ("stage", "关卡"), ("round", "回合"),
    ("speed", "速度"), ("power", "能量"), ("attack", "攻击"), ("defense", "防御"),
    ("damage", "伤害"), ("ammo", "弹药"), ("bullets", "子弹"), ("bomb", "炸弹"),
    ("bombs", "炸弹"), ("key", "钥匙"), ("keys", "钥匙"), ("item", "道具"),
    ("items", "道具"), ("skill", "技能"), ("magic", "魔法"), ("experience", "经验"),
    ("exp", "经验"), ("jump", "跳跃"), ("continue", "续关"), ("continues", "续关"),
    ("stamina", "耐力"), ("fuel", "燃料"), ("laps", "圈数"), ("lap", "圈"),
    ("stats", "属性"), ("status", "状态"), ("name", "名称"), ("mode", "模式"),
    ("game", "游戏"), ("player", "玩家"), ("enemy", "敌人"), ("boss", "首领"),
    ("start", "开始"), ("max", "最大"), ("min", "最小"), ("all", "全部"),
    ("larger", "更大"), ("smaller", "更小"), ("longer", "更久"),
    ("faster", "更快"), ("slower", "更慢"),
    ("mod", "修改"),
    # short function words are deliberately left untranslated: swapping them
    # one by one turns an English sentence into unreadable mixed text
]
EN_PHRASES.sort(key=lambda kv: -len(kv[0]))

EN_SMALL_WORDS = [
    ("always", "始终"), ("never", "从不"), ("press", "按"), ("open", "开启"),
    ("start", "开始"), ("have", "拥有"), ("none", "无"), ("with", "带"),
    ("all", "全部"), ("get", "获得"), ("win", "胜利"), ("and", "和"),
    ("off", "关"), ("no", "无"), ("of", "的"), ("to", "至"), ("on", "开"),
]
EN_SMALL_WORDS.sort(key=lambda kv: -len(kv[0]))
_WORD_BOUNDARY = re.compile(r"[A-Za-z]")


def translate_name(name):
    """Best-effort English -> Chinese for libretro cheat descriptions."""
    out = []
    i = 0
    low = name.lower()
    n = len(name)
    while i < n:
        matched = False
        if _WORD_BOUNDARY.match(name[i]) and (i == 0 or not _WORD_BOUNDARY.match(name[i - 1])):
            for src, dst in EN_PHRASES:
                j = i + len(src)
                if low.startswith(src, i) and (j >= n or not _WORD_BOUNDARY.match(name[j])):
                    out.append(dst)
                    i = j
                    matched = True
                    break
        if not matched:
            out.append(name[i])
            i += 1
    text = "".join(out)
    # Short function words are only safe to swap once the name is clearly no
    # longer an English sentence, so they run as a second pass gated on how
    # much English is left.
    leftover = re.findall(r"[A-Za-z]{2,}", text)
    if len(leftover) <= 3:
        low2 = text.lower()
        out2 = []
        i = 0
        n2 = len(text)
        while i < n2:
            matched = False
            if _WORD_BOUNDARY.match(text[i]) and (i == 0 or not _WORD_BOUNDARY.match(text[i - 1])):
                for src, dst in EN_SMALL_WORDS:
                    j = i + len(src)
                    if low2.startswith(src, i) and (j >= n2 or not _WORD_BOUNDARY.match(text[j])):
                        out2.append(dst)
                        i = j
                        matched = True
                        break
            if not matched:
                out2.append(text[i])
                i += 1
        text = "".join(out2)
    text = re.sub(r"\s{2,}", " ", text)
    # drop spaces that now sit between two CJK characters
    text = re.sub(r"(?<=[\u4e00-\u9fff]) (?=[\u4e00-\u9fff])", "", text)
    return text.strip()


def read_libretro(dir_path, conv, name_limit):
    """Reads the TSV form of the libretro GB/GBC cheat database."""
    games = []
    index = {}
    index_path = os.path.join(dir_path, "index.tsv")
    if os.path.isfile(index_path):
        with open(index_path, encoding="utf-8") as fh:
            for line in fh:
                parts = line.rstrip("\n").split("\t")
                if len(parts) >= 2:
                    index[parts[0]] = parts[1]
    for fname in sorted(os.listdir(dir_path)):
        if not fname.startswith("libretro-") or not fname.endswith(".tsv"):
            continue
        key = fname[:-4]
        title = index.get(key) or key
        cheats = []
        with open(os.path.join(dir_path, fname), encoding="utf-8") as fh:
            for line in fh:
                parts = line.rstrip("\n").split("\t")
                if len(parts) < 2 or not parts[0].strip():
                    continue
                codes = []
                usable = True
                for token in parts[1:]:
                    token = token.split(":", 1)[-1].strip().upper()
                    if not token:
                        continue
                    converted = conv(token)
                    if not converted:
                        usable = False
                        break
                    codes.extend(converted)
                if not usable or not codes or len(codes) > 255:
                    continue
                name = clip_utf8(translate_name(parts[0].strip()), name_limit)
                if name:
                    cheats.append((name, tuple(codes)))
        if cheats:
            games.append((title, cheats))
    return games


def build_platform(platform, src_dir, extra_dir=None):
    conv = CONVERTERS[platform]
    name_limit = PLATFORM_NAME_LIMIT[platform]
    stats = {"files": 0, "cheats_in": 0, "cheats_out": 0,
             "codes_in": 0, "codes_out": 0, "merged": 0}
    groups = {}
    order = []
    for fname in sorted(os.listdir(src_dir)):
        if not fname.endswith(".json"):
            continue
        got = read_game(os.path.join(src_dir, fname), conv, name_limit)
        if not got:
            continue
        title, cheats, st = got
        stats["files"] += 1
        stats["cheats_in"] += st["cheats_in"]
        stats["codes_in"] += st["codes_in"]
        stats["codes_out"] += st["codes_out"]
        if not cheats:
            continue
        key = title_key(title)
        if key not in groups:
            groups[key] = []
            order.append(key)
        groups[key].append((title, cheats))

    if extra_dir and os.path.isdir(extra_dir):
        for title, cheats in read_libretro(extra_dir, conv, name_limit):
            stats["files"] += 1
            stats["cheats_in"] += len(cheats)
            key = title_key(title)
            if key not in groups:
                groups[key] = []
                order.append(key)
            groups[key].append((title, cheats))

    games = []
    for key in order:
        variants = groups[key]
        if len(variants) > 1:
            stats["merged"] += len(variants) - 1
        # the variant carrying the most cheats leads, the rest supplement it
        variants.sort(key=lambda v: (-len(v[1]), len(v[0])))
        display = min((v[0] for v in variants), key=len)
        if len(variants) > 1:
            extra_tags = []
            for title, _ in variants:
                tag = variant_tag(title)
                if tag and tag not in extra_tags and tag not in display:
                    extra_tags.append(tag)
            if extra_tags:
                display += clip_utf8(" ｜ " + "/".join(extra_tags[:3]), 48)
        seen = set()
        used_names = {}
        merged = []
        for vi, (title, cheats) in enumerate(variants):
            tag = clip_utf8(variant_tag(title), 12) if vi else ""
            for name, codes in cheats:
                if (name, codes) in seen:
                    continue
                seen.add((name, codes))
                label = name
                if tag and label in used_names:
                    label = "[%s]%s" % (tag, name)
                label = clip_utf8(label, name_limit)
                if label in used_names:
                    used_names[label] += 1
                    mark = "#%d" % used_names[label]
                    label = clip_utf8(label, name_limit - len(mark)) + mark
                else:
                    used_names[label] = 1
                merged.append((label, list(codes)))
                if len(merged) >= MAX_CHEATS_PER_GAME:
                    break
            if len(merged) >= MAX_CHEATS_PER_GAME:
                break
        if merged:
            games.append((display, merged))
            stats["cheats_out"] += len(merged)
    games.sort(key=lambda g: g[0])
    return games, stats


def serialize(games):
    header_size = 32
    index_size = len(games) * 16
    data = bytearray()
    index = bytearray()
    data_off = header_size + index_size
    total_cheats = 0

    def put(chunk):
        off = data_off + len(data)
        data.extend(chunk)
        return off

    for title, cheats in games:
        title_b = title.encode("utf-8")
        title_off = put(title_b)
        blob = bytearray()
        for name, codes in cheats:
            name_b = name.encode("utf-8")
            # code count is a u16 split over the old count/reserved bytes (low byte first)
            blob.extend(struct.pack("<HH", len(name_b), min(len(codes), 0xFFFF)))
            blob.extend(name_b)
            for flags, text in codes:
                text_b = text.encode("ascii", "ignore")
                blob.extend(struct.pack("<BB", flags, len(text_b)))
                blob.extend(text_b)
        blob_off = put(blob)
        index.extend(struct.pack("<IHHII", title_off, len(title_b),
                                 min(len(cheats), 0xFFFF), blob_off, len(blob)))
        total_cheats += len(cheats)

    header = bytearray()
    header.extend(b"EXCHTDB1")
    header.extend(struct.pack("<IIIIII", 1, len(games), header_size,
                              data_off, total_cheats, 0))
    assert len(header) == header_size
    return bytes(header) + bytes(index) + bytes(data)


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 1
    src_root = sys.argv[1]
    out_root = "."
    if "--out-root" in sys.argv:
        out_root = sys.argv[sys.argv.index("--out-root") + 1]
    extra_dirs = {}
    if "--libretro-gb" in sys.argv:
        extra_dirs["GBC"] = sys.argv[sys.argv.index("--libretro-gb") + 1]

    grand = 0
    for platform in PLATFORMS:
        src_dir = os.path.join(src_root, platform)
        if not os.path.isdir(src_dir):
            print("== %-4s  (missing, skipped)" % platform)
            continue
        extra = extra_dirs.get(platform)
        games, stats = build_platform(platform, src_dir, extra)
        blob = serialize(games)
        for target_dir in PLATFORM_TARGET[platform]:
            target = os.path.join(out_root, target_dir, "res", "android", "assets")
            os.makedirs(target, exist_ok=True)
            with open(os.path.join(target, "cheats.db"), "wb") as fh:
                fh.write(blob)
            grand += len(blob)
        print("== %-4s -> %-16s games:%5d (合并%4d) cheats:%6d/%-6d codes:%6d/%-6d %6.2f MB"
              % (platform, ",".join(PLATFORM_TARGET[platform]), len(games), stats["merged"],
                 stats["cheats_out"], stats["cheats_in"],
                 stats["codes_out"], stats["codes_in"],
                 len(blob) / 1048576.0))
    print("total asset size: %.2f MB" % (grand / 1048576.0))
    return 0


if __name__ == "__main__":
    sys.exit(main())
