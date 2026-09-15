#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
cheat_i18n.py -- English (and a little German) -> Chinese for cheat names.

Cheat descriptions are overwhelmingly formulaic: half of libretro's 184k
descriptions are under 20 characters, and a handful of shapes ("Infinite X",
"Max X", "X Modifier", "Start with N X") cover most of them.  So translation
runs as a small pipeline rather than a word-for-word swap:

  1. unescape HTML entities and normalise spacing / player suffixes
  2. try the sentence templates, whose object is looked up in the noun table
  3. fall back to longest-match phrase substitution
  4. leave anything still sentence-shaped in English -- a half-swapped English
     sentence reads worse than the original

`translate()` is the only entry point the build tools use.
"""

import html
import re

# ---------------------------------------------------------------- vocabulary

# Nouns and stats, written singular; plurals are matched automatically.
NOUNS = {
    # life & vitality
    "life": "生命", "lives": "生命", "leben": "生命",
    "health": "体力", "energy": "体力", "stamina": "耐力", "vitality": "体力",
    "hp": "HP", "mp": "MP", "sp": "SP", "tp": "TP", "fp": "FP", "pp": "PP",
    "hit point": "生命值", "life point": "生命值", "health point": "生命值",
    "energy bar": "体力条", "heart": "心", "heart container": "心之容器",
    "continue": "续关", "credit": "币", "chance": "机会", "retry": "重试",
    "ship": "飞机", "man": "小人", "character": "角色", "player": "玩家",
    # currency & resources
    "money": "金钱", "cash": "现金", "gold": "金币", "coin": "金币",
    "gold piece": "金币", "ring": "金环", "gem": "宝石", "diamond": "钻石",
    "crystal": "水晶", "point": "点数", "score": "分数", "star": "星",
    "token": "代币", "ticket": "票", "material": "材料", "resource": "资源",
    "food": "食物", "rice": "米", "wood": "木材", "stone": "石材",
    "fuel": "燃料", "gas": "汽油", "oil": "石油", "water": "水", "air": "空气",
    "population": "人口", "land": "土地", "soldier": "士兵", "horse": "马",
    "troop": "部队", "army": "军队", "unit": "单位",
    # combat
    "ammo": "弹药", "ammunition": "弹药", "bullet": "子弹", "shot": "射击",
    "shell": "炮弹", "rocket": "火箭弹", "missile": "导弹", "grenade": "手雷",
    "bomb": "炸弹", "mine": "地雷", "arrow": "箭", "bolt": "弩箭",
    "weapon": "武器", "gun": "枪", "sword": "剑", "knife": "小刀",
    "axe": "斧", "spear": "矛", "hammer": "锤", "shield": "护盾",
    "armor": "护甲", "armour": "护甲", "helmet": "头盔", "accessory": "饰品",
    "attack": "攻击", "defense": "防御", "defence": "防御",
    "magic attack": "魔法攻击", "magic defense": "魔法防御",
    "strength": "力量", "power": "能量", "speed": "速度", "agility": "敏捷",
    "intelligence": "智力", "luck": "幸运", "dexterity": "灵巧",
    "wisdom": "智慧", "charisma": "魅力", "defense power": "防御力",
    "damage": "伤害", "critical": "暴击", "accuracy": "命中",
    "str": "力量", "def": "防御", "int": "智力", "agi": "敏捷", "dex": "灵巧",
    # progression
    "level": "等级", "stage": "关卡", "round": "回合", "wave": "波次",
    "world": "世界", "area": "区域", "zone": "区域", "room": "房间",
    "floor": "层", "map": "地图", "course": "赛道", "track": "赛道",
    "lap": "圈", "checkpoint": "检查点", "mission": "任务", "quest": "任务",
    "experience": "经验", "exp": "经验", "skill": "技能", "ability": "能力",
    "spell": "法术", "magic": "魔法", "technique": "技能", "job": "职业",
    "class": "职业", "rank": "等阶", "medal": "勋章", "badge": "徽章",
    "trophy": "奖杯", "card": "卡牌", "key": "钥匙", "key item": "关键道具",
    "item": "道具", "equipment": "装备", "upgrade": "升级", "power up": "强化",
    "powerup": "强化", "part": "零件", "chip": "芯片", "subchip": "子芯片",
    "soul": "灵魂", "orb": "宝珠", "rune": "符文", "scroll": "卷轴",
    "potion": "药水", "herb": "草药", "bottle": "瓶", "letter": "信件",
    "paper": "纸", "book": "书", "page": "页",
    # time
    "time": "时间", "timer": "计时", "second": "秒", "minute": "分钟",
    "hour": "小时", "day": "天", "turn": "回合", "time limit": "时间限制",
    # misc
    "enemy": "敌人", "boss": "首领", "monster": "怪物", "team": "队伍",
    "music": "音乐", "sound": "音效", "audio": "声音", "background": "背景",
    "screen": "画面", "menu": "菜单", "difficulty": "难度", "mode": "模式",
    "option": "选项", "status": "状态", "condition": "状态",
    "status effect": "异常状态", "ailment": "异常状态",
    "status ailment": "异常状态", "random battle": "随机战斗",
    "random encounter": "随机遭遇", "battle": "战斗", "fight": "战斗",
    "jump": "跳跃", "jump height": "跳跃高度", "movement": "移动",
    "gravity": "重力", "wind": "风", "size": "体型", "color": "颜色",
    "colour": "颜色", "palette": "调色板", "name": "名称", "title": "标题",
    "ball": "球", "out": "出局", "strike": "好球", "strikeout": "三振",
    "draw": "平局", "win": "胜场", "loss": "败场", "goal": "进球",
    "penalty": "点球", "foul": "犯规", "stat": "属性", "loyalty": "忠诚度",
    "commerce": "商业", "industry": "工业", "agriculture": "农业",
    "hospital": "医院", "cannon": "火炮", "special": "必杀", "combo": "连招",
    "special attack": "必杀技", "super": "超必杀", "turbo": "加速",
    "boost": "加速", "nitro": "氮气", "shield energy": "护盾能量",
    # elements & damage types, common in RPG cheat lists
    "fire": "火", "ice": "冰", "cold": "冰", "water element": "水",
    "lightning": "雷", "thunder": "雷", "wind element": "风",
    "earth": "土", "light": "光", "dark": "暗", "holy": "圣",
    "poison": "毒", "physical": "物理", "magical": "魔法",
    # more objects
    "relic": "圣器", "artifact": "神器", "summon": "召唤兽",
    "materia": "魔石", "esper": "幻兽", "gil": "金币", "zenny": "金钱",
    "rupee": "卢比", "bolt": "弩箭", "dart": "飞镖", "bullet time": "子弹时间",
    "move": "招式", "command": "指令", "slot": "栏位", "inventory": "背包",
    "party": "队伍", "member": "成员", "pet": "宠物", "egg": "蛋",
    "seed": "种子", "fish": "鱼", "bait": "鱼饵", "fruit": "水果",
    "sufficiency": "充足度", "control": "控制", "flood control": "治水",
    "medical condition": "医疗状况", "people loyalty": "民心",
    "food sufficiency": "粮食充足度", "material sufficiency": "物资充足度",
    "cost": "花费", "price": "价格", "rate": "比率", "amount": "数量",
    "counter": "计数", "flag": "标记", "value": "数值",
    # German
    "energie": "体力", "zeit": "时间", "geld": "金钱", "munition": "弹药",
    "punkte": "点数", "waffen": "武器", "leben": "生命",
    # long tail that still shows up hundreds of times across the set
    "man": "小人", "men": "小人", "try": "尝试", "tries": "尝试",
    "hit": "命中", "apple": "苹果", "banana": "香蕉", "pie": "派",
    "balloon": "气球", "mana": "魔力", "spirit": "精神", "oxygen": "氧气",
    "endurance": "耐力", "dash": "冲刺", "laser": "激光", "flare": "照明弹",
    "dynamite": "炸药", "boomerang": "回旋镖", "shuriken": "手里剑",
    "batarang": "蝙蝠镖", "torpedo": "鱼雷", "chaff": "干扰弹",
    "smart bomb": "全屏炸弹", "energy tank": "能量罐", "power pill": "能量豆",
    "shotgun": "霰弹枪", "pistol": "手枪", "machine gun": "机枪",
    "rifle": "步枪", "cannon ball": "炮弹", "tank": "坦克",
    "town": "城镇", "castle": "城堡", "leadership": "统率", "planning": "谋略",
    "charm": "魅力", "opponent": "对手", "inning": "局", "timeout": "暂停",
    "time out": "暂停", "shot clock": "进攻时限", "lp": "LP", "gp": "GP",
    "agl": "敏捷", "inteligence": "智力", "pokemon": "宝可梦",
    "pokémon": "宝可梦", "trainer": "训练家", "medicine": "药品",
    "bandage": "绷带", "rope": "绳索", "ladder": "梯子", "torch": "火把",
    "bone": "骨头", "meat": "肉", "milk": "牛奶", "beer": "啤酒",
    "battery": "电池", "disk": "磁盘", "tape": "磁带", "film": "胶卷",
    "passenger": "乘客", "civilian": "平民", "hostage": "人质",
}

# Adjective / verb fragments that sit in front of a noun.
MODIFIERS = {
    "infinite": "无限", "unlimited": "无限", "endless": "无限",
    "unendlich": "无限", "unbegrenzt": "无限",
    "max": "最大", "maximum": "最大", "min": "最小", "minimum": "最小",
    "full": "满", "empty": "空", "free": "免费",
    "super": "超级", "mega": "超级", "hyper": "极限", "quick": "快速",
    "fast": "快速", "slow": "缓慢", "high": "高", "low": "低",
    "extra": "额外", "bonus": "奖励", "normal": "普通", "special": "特殊",
    "first": "第一", "second": "第二", "third": "第三", "final": "最终",
    "new": "新", "old": "旧", "big": "大", "small": "小",
    "red": "红", "blue": "蓝", "green": "绿", "yellow": "黄",
    "white": "白", "black": "黑",
}

# Whole descriptions that appear verbatim thousands of times.
EXACT = {
    "invincibility": "无敌", "invincible": "无敌", "invulnerability": "无敌",
    "invulnerable": "无敌", "untouchable": "无敌", "godmode": "无敌模式",
    "god mode": "无敌模式", "immortal": "不死", "immortality": "不死",
    "hit anywhere": "打哪都中", "master code": "主码",
    "enable code": "启用码", "enable code (must be on)": "启用码（必须开启）",
    "must be on": "必须开启", "must be enabled": "必须开启",
    "regional lockout bypass": "绕过区域锁", "region free": "无区域限制",
    "walk through walls": "穿墙", "walk thru walls": "穿墙",
    "moon jump": "月球跳跃", "jump in midair": "空中跳跃",
    "super jump": "超级跳", "high jump": "高跳",
    "one hit kill": "一击必杀", "one hit kills": "一击必杀",
    "one hit deaths": "一击必杀", "instant kill": "秒杀",
    "stop timer": "时间静止", "freeze timer": "时间静止",
    "freeze time": "时间静止", "timer stopped": "时间静止",
    "no random battles": "无随机战斗", "no random encounters": "无随机遭遇",
    "level select": "选关", "stage select": "选关", "sound test": "音效测试",
    "skip intro": "跳过开场", "skip intro screens": "跳过开场",
    "skip levels": "跳关", "skip level": "跳关",
    "always have": "始终拥有", "rapid fire": "连射", "auto fire": "自动射击",
    "no damage": "不受伤害", "no clip": "穿墙", "noclip": "穿墙",
    "debug mode": "调试模式", "widescreen": "宽屏",
    "play as": "扮演", "unlock all": "解锁全部",
    "all items": "全部道具", "all weapons": "全部武器",
    "never die": "不会死亡", "can't die": "不会死亡",
    "low gravity": "低重力", "no gravity": "无重力",
}

# Qualifiers that appear in "(...)" or "[...]" after a cheat name.
QUALIFIERS = {
    "smaller": "更小", "larger": "更大", "bigger": "更大", "lower": "更低",
    "higher": "更高", "longer": "更久", "shorter": "更短",
    "both players": "双人", "all players": "全体玩家",
    "alternate code": "备用码", "alt code": "备用码", "alternate": "备用",
    "one's digit": "个位", "ones digit": "个位", "ten's digit": "十位",
    "tens digit": "十位", "hundred's digit": "百位", "hundreds digit": "百位",
    "1st position": "第 1 栏", "2nd position": "第 2 栏",
    "3rd position": "第 3 栏", "4th position": "第 4 栏",
    "seconds": "秒", "minutes": "分钟", "hours": "小时",
    "must be on": "必须开启", "optional": "可选", "japan": "日版",
    "usa": "美版", "europe": "欧版", "world": "世界版",
}

PLAYER_RE = re.compile(
    r"\s*[\[(]?\s*(?:for\s+)?(?:p|player\s*)([1-4])\s*[\])]?\s*$", re.I)
PLAYER_BOTH_RE = re.compile(
    r"\s*[\[(]?\s*(?:both\s+players|all\s+players)\s*[\])]?\s*$", re.I)

_PLURAL_KEEP = {"lives", "status", "bonus", "class", "boss"}


def _noun(text):
    """Looks up a noun phrase, tolerating plurals and simple compounds."""
    t = text.strip().lower().strip(".")
    if not t:
        return None
    if t in NOUNS:
        return NOUNS[t]
    if t not in _PLURAL_KEEP:
        for suffix, base in (("ies", "y"), ("es", ""), ("s", "")):
            if t.endswith(suffix):
                cand = t[: -len(suffix)] + base
                if cand in NOUNS:
                    return NOUNS[cand]
    words = t.split()
    # "current hp", "max flood control", "magic defense" and friends: peel one
    # leading modifier or noun at a time and translate the rest.
    if 2 <= len(words) <= 4:
        head, rest = words[0], " ".join(words[1:])
        rest_zh = _noun(rest)
        if rest_zh:
            if head in MODIFIERS:
                return MODIFIERS[head] + rest_zh
            if head in ("current", "cur"):
                return "当前" + rest_zh
            head_zh = _noun(head)
            if head_zh:
                return head_zh + rest_zh
        # "spell 1", "relic 2", "slot 3"
        if len(words) == 2 and re.fullmatch(r"\d{1,3}", words[1]):
            head_zh = _noun(words[0])
            if head_zh:
                return head_zh + " " + words[1]
        # "team 1 score", "player 2 lives": a bare number inside a compound
        # stays put while the words around it are translated.
        if any(re.fullmatch(r"\d{1,3}", w) for w in words):
            parts = []
            for w in words:
                if re.fullmatch(r"\d{1,3}", w):
                    parts.append(w)
                    continue
                zh = MODIFIERS.get(w) or _noun(w)
                if not zh:
                    return None
                parts.append(zh)
            return "".join(parts)
    return None


def _quantifier(noun_en):
    t = noun_en.strip().lower()
    if t in ("life", "lives"):
        return "条命"
    if t in ("continue", "continues"):
        return "次续关"
    if t in ("second", "seconds"):
        return "秒"
    if t in ("minute", "minutes"):
        return "分钟"
    zh = _noun(t)
    return ("个" + zh) if zh else None


# ---------------------------------------------------------------- templates

def _t_infinite(m):
    zh = _noun(m.group("obj"))
    return ("无限" + zh) if zh else None


def _t_max(m):
    obj = m.group("obj").strip().lower()
    if obj == "score":
        return "最高分数"
    zh = _noun(obj)
    return ("最大" + zh) if zh else None


def _t_modifier(m):
    zh = _noun(m.group("obj"))
    return (zh + "修改") if zh else None


def _t_all(m):
    zh = _noun(m.group("obj"))
    if not zh:
        return None
    return ("拥有全部" + zh) if m.group("have") else ("全部" + zh)


def _t_no(m):
    zh = _noun(m.group("obj"))
    return ("无" + zh) if zh else None


def _t_start_with(m):
    q = _quantifier(m.group("obj"))
    return ("开局 %s %s" % (m.group("num"), q)) if q else None


def _t_always(m):
    zh = _noun(m.group("obj"))
    return ("始终拥有" + zh) if zh else None


def _t_level_n(m):
    return "等级 " + m.group("num")


def _t_enable(m):
    zh = _noun(m.group("obj"))
    return ((m.group("verb").lower() == "enable" and "开启" or "关闭") + zh) if zh else None


def _t_freeze(m):
    zh = _noun(m.group("obj"))
    return (zh + "锁定") if zh else None


def _t_start_instead(m):
    q = _quantifier(m.group("obj"))
    return ("开局 %s %s（原为 %s）" % (m.group("num"), q, m.group("orig"))) if q else None


def _t_have_n(m):
    zh = _noun(m.group("obj"))
    return ("拥有 %s %s" % (m.group("num"), zh)) if zh else None


def _t_num_noun(m):
    """"9999 Maximum HP", "999 Current MP" -> "最大HP 9999"."""
    zh = _noun(m.group("obj"))
    return ("%s %s" % (zh, m.group("num"))) if zh else None


def _t_comparative(m):
    zh = _noun(m.group("obj"))
    word = m.group("cmp").lower()
    table = {"higher": "更高", "longer": "更久", "faster": "更快",
             "slower": "更慢", "bigger": "更大", "larger": "更大",
             "smaller": "更小", "stronger": "更强", "lower": "更低"}
    return (zh + table[word]) if zh and word in table else None


def _t_walk_through(m):
    zh = _noun(m.group("obj"))
    return ("穿过" + zh) if zh else None


TEMPLATES = [
    (re.compile(r"^(?:infinite|unlimited|endless|unendlich|unbegrenzt)\s+(?P<obj>.{1,28})$", re.I), _t_infinite),
    (re.compile(r"^(?:max|maximum)\s+(?P<obj>.{1,28})$", re.I), _t_max),
    (re.compile(r"^(?P<obj>.{1,28})\s+modifier$", re.I), _t_modifier),
    (re.compile(r"^(?P<have>have\s+)?all\s+(?P<obj>.{1,28})$", re.I), _t_all),
    (re.compile(r"^no\s+(?P<obj>.{1,28})$", re.I), _t_no),
    (re.compile(r"^starts?\s+with\s+(?P<num>\d+)\s+(?P<obj>.{1,28})$", re.I), _t_start_with),
    (re.compile(r"^always\s+have\s+(?P<obj>.{1,28})$", re.I), _t_always),
    (re.compile(r"^level\s+(?P<num>\d+)$", re.I), _t_level_n),
    (re.compile(r"^(?P<verb>enable|disable)\s+(?P<obj>.{1,28})$", re.I), _t_enable),
    (re.compile(r"^(?:freeze|lock)\s+(?P<obj>.{1,28})$", re.I), _t_freeze),
    (re.compile(r"^have\s+(?P<num>\d+)\s+(?P<obj>.{1,28})$", re.I), _t_have_n),
    (re.compile(r"^(?P<num>\d+)\s+(?P<obj>.{1,28})$", re.I), _t_num_noun),
    (re.compile(r"^(?:walk|run|move)\s+(?:through|thru)\s+(?P<obj>.{1,28})$", re.I), _t_walk_through),
    (re.compile(r"^starts?\s+with\s+(?P<num>\d+)\s+(?P<obj>.{1,24}?)\s+instead\s+of\s+(?P<orig>\d+)$", re.I), _t_start_instead),
    (re.compile(r"^(?P<obj>.{1,24})\s+(?P<cmp>higher|longer|faster|slower|bigger|larger|smaller|stronger|lower)$", re.I), _t_comparative),
]

_ENGLISH_WORD = re.compile(r"[A-Za-z]{2,}")
_HAN = re.compile(r"[一-鿿]")


def _clean(text):
    text = html.unescape(html.unescape(text))
    text = text.replace(" ", " ")
    text = re.sub(r"\s+", " ", text).strip()
    return text


def translate(name, fallback=None):
    """English/German cheat description -> Chinese, or the original if unsure.

    `fallback` is the old word-substitution routine; it runs only when no
    template matched, so template output is never re-mangled by it.
    """
    text = _clean(name)
    if not text or _HAN.search(text):
        return text

    # A trailing "(...)" is a qualifier, not part of the phrase: translate the
    # phrase without it and re-attach the qualifier translated on its own.
    tail = ""
    m = re.search(r"\s*[(\[]([^()\[\]]{1,24})[)\]]\s*$", text)
    if m:
        inner = m.group(1).strip()
        pm = re.fullmatch(r"(?:p|player\s*)([1-4])", inner, re.I)
        if pm:
            tail = "（%sP）" % pm.group(1)
        else:
            inner_zh = (QUALIFIERS.get(inner.lower()) or EXACT.get(inner.lower())
                        or _noun(inner))
            tail = "（%s）" % (inner_zh or inner)
        text = text[: m.start()].strip()
        if not text:
            return tail.strip("（）")

    suffix = ""
    m = PLAYER_BOTH_RE.search(text)
    if m:
        suffix = "（双人）"
        text = text[: m.start()].strip()
    else:
        m = PLAYER_RE.search(text)
        if m:
            suffix = "（%sP）" % m.group(1)
            text = text[: m.start()].strip()
    text = text.strip(" -–—:")
    if not text:
        return (suffix or _clean(name)).strip("（）")

    low = text.lower().strip(" .!")
    if low in EXACT:
        return EXACT[low] + suffix + tail

    for rx, fn in TEMPLATES:
        m = rx.match(text)
        if not m:
            continue
        got = fn(m)
        if got:
            return got + suffix + tail

    whole = _noun(text)
    if whole:
        return whole + suffix + tail

    if fallback:
        out = fallback(text)
        # A long stretch of untouched English reads better than a half-swap.
        if out and (_HAN.search(out) or not _ENGLISH_WORD.search(out)):
            return out + suffix + tail
    return text + suffix + tail
