#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
cheat_i18n.py -- English (and a little German) -> Chinese for cheat names.

Cheat descriptions are overwhelmingly formulaic: half of libretro's 184k
descriptions are under 20 characters, and a handful of shapes ("Infinite X",
"Max X", "X Modifier", "Start with N X") cover most of them.  So translation
runs as a small pipeline rather than a word-for-word swap:

  1. unescape HTML entities, fix mojibake (PokÃ©mon) and normalise spacing
  2. try whole-phrase dictionaries: exact sentences, then the Pokemon tables
  3. try the sentence templates, whose object is looked up in the noun table
     (which also consults the Pokemon tables, so "Buy Rare Candy" works)
  4. fall back to longest-match phrase substitution
  5. leave anything still sentence-shaped in English -- a half-swapped English
     sentence reads worse than the original

The Pokemon layer comes from tools/pokemon_zh.py (generated from PokeAPI's
public csv dumps): generation 1-3 move / species / item names in English and
German, mapped to the official Chinese names.  The vendor dump predates a few
of Pokemon's official renamings, so POKEMON_MANUAL below patches the old
German move names, the one-word Gen-1 English spellings (Sonicboom,
Selfdestruct, ...) and assorted typos.

`translate()` is the only entry point the build tools use.
"""

import html
import os as _os
import re
import sys as _sys

# ---------------------------------------------------------------- pokemon data

_HERE = _os.path.dirname(_os.path.abspath(__file__))
if _HERE not in _sys.path:
    _sys.path.insert(0, _HERE)
try:
    from pokemon_zh import POKEMON_MOVES, POKEMON_SPECIES, POKEMON_ITEMS
except ImportError:  # pragma: no cover - data module missing, degrade quietly
    POKEMON_MOVES = POKEMON_SPECIES = POKEMON_ITEMS = {}

# Hand-reviewed translations for the highest-frequency names (compiled from
# multi-agent translation batches).  Keys are normalised full names (lowercase,
# accent-folded, separator-free variants), values the final Chinese wording.
try:
    from agent_zh import AGENT_ZH
except ImportError:  # pragma: no cover - data module missing, degrade quietly
    AGENT_ZH = {}

# Old-era official German names (renamed in later generations), Gen-1 one-word
# English spellings and vendor typos, all keyed like the generated tables.
POKEMON_MANUAL = {
    # old German move names
    "pfund": "拍击", "schnabel": "啄", "konfustrahl": "奇异之光",
    "eisstrahler": "冰冻光束", "giftblick": "大蛇瞪眼",
    # Gen-1 English spellings / vendor typos
    "vice grip": "紧束", "twin edle": "双针", "bird": "鸟", "hide": "隐身",
    # species typos from the vendor dump
    "ninetails": "九尾", "victreebell": "大食花", "slobro": "呆壳兽",
    "frearow": "大嘴雀", "articuro": "急冻鸟", "omanite": "菊石兽",
    "goldduck": "哥达鸭", "nindorino": "尼多力诺", "nindorina": "尼多娜",
    "exeggcutor": "椰蛋树", "farfetch d": "大葱鸭", "farfetch'd": "大葱鸭",
    "schauflerda": "地鼠", "schauflerdri": "三地鼠", "lektroball": "顽皮雷弹",
    # items the csv lacks, spells differently, or the dump mistyped
    "x defend": "防御强化", "x special": "特攻强化", "parlyz heal": "解麻药",
    "bike voucher": "自行车券", "itemfinder": "探宝机", "item finder": "探宝机",
    "poké flute": "宝可梦之笛", "gold teeth": "金牙",
    "silph scope": "西尔佛观测镜", "lift key": "电梯钥匙",
    "oak's parcel": "大木博士的包裹", "elixer": "ＰＰ多项小补剂",
    "vicycle": "自行车",
    # German items, old or space/hyphen variants the csv spells differently
    "fahrrad": "自行车", "top beleber": "活力块",
    "muenzen": "游戏币", "casino muenzen": "游戏币", "goldzaehne": "金牙",
    "x-abwehr": "防御强化", "x-tempo": "速度强化", "x-spezial": "特攻强化",
    "x-treffer": "命中强化", "x treffer": "命中强化",
    "x-angriff": "力量强化", "x angriff": "力量强化",
    "eichs paket": "大木博士的包裹", "detektor": "探宝机",
    "pokéflöte": "宝可梦之笛", "pokèfloete": "宝可梦之笛",
    "liftoeffner": "电梯钥匙", "rad-coupon": "自行车券",
    "tueroeffner": "钥匙卡", "?-oeffner": "？钥匙卡",
    "safaribaelle": "狩猎球",
}

POKEMON_ALL = {}
for _tbl in (POKEMON_ITEMS, POKEMON_SPECIES, POKEMON_MOVES):
    POKEMON_ALL.update(_tbl)
POKEMON_ALL.update(POKEMON_MANUAL)

# The dump writes "Pokè Ball" with a grave accent and drops umlauts to plain
# letters ("Saeure"), and spells compounds without the separator ("Pokèball",
# "Ultraballs"), so lookups fold accents and try a separator-free index.
_E_FOLD = {"é": "e", "è": "e", "ê": "e", "ë": "e"}
_UMASCII = {"ä": "ae", "ö": "oe", "ü": "ue", "ß": "ss",
            "Ä": "Ae", "Ö": "Oe", "Ü": "Ue"}
_STRIP_RE = re.compile(r"[\s.\-':&_]+")


def _fold(s):
    return "".join(_E_FOLD.get(c, c) for c in s)


def _umascii(s):
    return "".join(_UMASCII.get(c, c) for c in s)


def _build_nospace(table):
    out = {}
    for k, v in table.items():
        for variant in (k, _umascii(k), _fold(k)):
            idx = _STRIP_RE.sub("", variant)
            if idx and idx not in out:
                out[idx] = v
    return out


POKEMON_NOSPACE = _build_nospace(POKEMON_ALL)


def _pokemon(text):
    """Whole-phrase Pokemon lookup: exact, accent-folded, plural, no-space."""
    t = text.strip().lower().strip(".")
    if not t or len(t) > 40:
        return None
    for cand in (t, _fold(t), _umascii(t)):
        if cand in POKEMON_ALL:
            return POKEMON_ALL[cand]
        if cand.endswith("s") and not cand.endswith("ss") and len(cand) > 3:
            sing = cand[:-1]
            if sing in POKEMON_ALL:
                return POKEMON_ALL[sing]
    for cand in (t, _fold(t), _umascii(t)):
        if cand.endswith("s") and not cand.endswith("ss") and len(cand) > 3:
            cand = cand[:-1]
        idx = _STRIP_RE.sub("", cand)
        if idx in POKEMON_NOSPACE:
            return POKEMON_NOSPACE[idx]
    return None


# ---------------------------------------------------------------- vocabulary

# Nouns and stats, written singular; plurals are matched automatically.
NOUNS = {
    # life & vitality
    "life": "生命", "lives": "生命", "leben": "生命",
    "health": "体力", "energy": "体力", "stamina": "体力", "vitality": "体力",
    "hp": "HP", "mp": "MP", "sp": "SP", "tp": "TP", "fp": "FP", "pp": "PP",
    "kp": "HP", "kp plus": "ＨＰ增强剂",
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
    "helm": "头盔",
    "attack": "攻击", "defense": "防御", "defence": "防御",
    "magic attack": "魔法攻击", "magic defense": "魔法防御",
    "strength": "力量", "power": "能量", "speed": "速度", "agility": "敏捷",
    "intelligence": "智力", "luck": "幸运", "dexterity": "灵巧",
    "wisdom": "智慧", "charisma": "魅力", "defense power": "防御力",
    "damage": "伤害", "critical": "暴击", "accuracy": "命中",
    "str": "力量", "def": "防御", "int": "智力", "agi": "敏捷", "dex": "灵巧",
    # RPG stat abbreviations, US SNES era (Final Fantasy III/VI, Earthbound)
    "vigor": "力量", "guts": "气力", "evade": "回避", "stam": "体力",
    "vit": "体力", "atk": "攻击", "spd": "速度", "pow": "力量",
    "skil": "技能", "mag.pow": "魔力", "bat.pow": "攻击力", "mag.def": "魔防",
    "magic power": "魔力", "battle power": "攻击力",
    "lv": "等级", "lvl": "等级", "teleport": "瞬间移动",
    "home team": "主队", "away team": "客队",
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
    "orden": "徽章", "muenze": "游戏币", "muenzen": "游戏币",
    "casino muenzen": "游戏币", "safariball": "狩猎球",
    # strategy games (Nobunaga's Ambition and friends)
    "political stat": "政治", "war stat": "战争", "fame stat": "名声",
    "vassal": "家臣", "vassals": "家臣", "family relation": "家族关系",
    # long tail that still shows up hundreds of times across the set
    "men": "小人", "try": "尝试", "tries": "尝试",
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
    "master code--must be entered": "主码——必须输入",
    "enable code": "启用码", "enable code (must be on)": "启用码（必须开启）",
    "must be on": "必须开启", "must be enabled": "必须开启",
    "regional lockout bypass": "绕过区域锁", "region free": "无区域限制",
    "walk through walls": "穿墙", "walk thru walls": "穿墙",
    "walk anywhere": "任意行走", "moon jump": "月球跳跃",
    "jump in midair": "空中跳跃", "super jump": "超级跳", "high jump": "高跳",
    "one hit kill": "一击必杀", "one hit kills": "一击必杀",
    "one hit deaths": "一击必杀", "instant kill": "秒杀",
    "1-hit ko": "一击必杀", "1-hit death": "一击死亡",
    "auto-kill pokemon": "自动击倒宝可梦", "special ko's": "特殊击倒",
    "stop timer": "时间静止", "freeze timer": "时间静止",
    "freeze time": "时间静止", "timer stopped": "时间静止",
    "no random battles": "无随机战斗", "no random encounters": "无随机遭遇",
    "level select": "选关", "stage select": "选关", "sound test": "音效测试",
    "skip intro": "跳过开场", "skip intro screens": "跳过开场",
    "skip title screen": "跳过标题画面",
    "skip vs screen": "跳过对战画面",
    "skip story intro": "跳过剧情开场",
    "skip levels": "跳关", "skip level": "跳关",
    "always have": "始终拥有", "rapid fire": "连射", "auto fire": "自动射击",
    "no damage": "不受伤害", "no clip": "穿墙", "noclip": "穿墙",
    "debug mode": "调试模式", "debug menu": "调试菜单", "widescreen": "宽屏",
    "play as": "扮演", "unlock all": "解锁全部",
    "all items": "全部道具", "all weapons": "全部武器",
    "never die": "不会死亡", "can't die": "不会死亡",
    "low gravity": "低重力", "no gravity": "无重力",
    "slow motion": "慢动作", "view ending": "观看结局",
    "transparent": "透明", "invisible": "隐身", "invisibility": "隐身",
    "can't be hit": "不会被击中", "levitate": "漂浮",
    "save anywhere": "任意地点存档", "echo": "回声",
    # combat / enemies
    "enemies die automatically": "敌人自动死亡",
    "enemies can't touch you": "敌人碰不到你",
    "enemies die when you get close to them": "敌人靠近即死",
    "automatically beat levels": "自动过关",
    "cannot be tackled": "不会被擒抱",
    "shots pierce through enemies": "子弹穿透敌人",
    "don't flash after getting hit": "受击后不闪烁",
    "don't flash as long after getting hit": "受击后闪烁时间缩短",
    "special ko's": "特殊击倒",
    # sports
    "balls are strikes": "坏球算好球",
    "2 strikes and you're out": "两击即出局",
    "1 ball and you walk": "一坏球保送",
    "2 balls and you walk": "两坏球保送",
    "dunk and layup from anywhere": "任意位置扣篮上篮",
    "ball goes in from anywhere": "任意位置投篮命中",
    # audio / graphics glitch labels
    "dpcm pop reducer": "DPCM爆音消除", "bad buddy code": "坏伙伴码",
    "walk behind scenery": "走到背景后面",
    "funky colors": "迷幻色彩", "intro slowdown": "开场减速",
    "warp to other areas": "传送至其他区域",
    "graphics misplaced": "图形错位", "graphic glitches": "图形故障",
    "fake 1-hit kos": "假一击必杀", "instant freeze": "立即冻结",
    "some warps don't work": "部分传送点失效",
    "can't get to main menu": "无法进入主菜单", "reset at title": "标题画面重启",
    "sprites stuck, extras may appear": "精灵卡住，可能出现多余精灵",
    "sprites stuck, follow you everywhere": "精灵卡住，到处跟随你",
    "text lag": "文字延迟", "messed up scroll/text": "滚动/文字错乱",
    "text lag/messed up text": "文字延迟/文字错乱",
    "fudged scrolling": "滚动错乱", "weird sfx": "奇怪音效",
    "weird glitches": "奇怪故障", "weird glitch in music": "音乐故障",
    "expresso multijump": "Expresso连续跳", "both kongs return": "双金刚回归",
    "ny city complete": "纽约市已通关",
    # Final Fantasy VI (released as III in the US) specifics
    "equipped esper": "已装备的幻兽",
    "field commands": "场地指令", "equipment type": "装备类型",
    "face": "朝向", "l. hand": "左手", "r. hand": "右手",
    # Pokemon: whole sentences from the vendor lists
    "pokemon is shiny": "宝可梦为异色",
    "skip trainer battles": "跳过训练家对战",
    "get fruits from anywhere": "任何地方都能获得树果",
    "get fruit from anywhere": "任何地方都能获得树果",
    "catch any pokemon in the wild": "野外可捕捉任意宝可梦",
    "catch any pokémon": "可捕捉任意宝可梦",
    "catch any pokemon": "可捕捉任意宝可梦",
    "catch trainer pokemon": "捕获训练家的宝可梦",
    "catch trainers pokemon": "捕获训练家的宝可梦",
    "capture other trainer's pokemon": "捕获其他训练家的宝可梦",
    "fight any trainer": "可挑战任意训练家", "fight mew": "与梦幻对战",
    "find mew in red version": "红版遇到梦幻",
    "find mew in blue version": "蓝版遇到梦幻",
    "free masterballs at the cerulean city market": "华蓝市商店大师球免费",
    "free masterballs in the mart": "商店里大师球免费",
    "buy surfboard at poké mart": "在宝可梦商店购买冲浪板",
    "buy rare candy": "购买神奇糖果",
    "pacific pikachu": "太平洋皮卡丘", "surfing pikachu": "冲浪皮卡丘",
    "surfing": "冲浪", "pokerus": "宝可病毒",
    "catch the pokerus": "感染宝可病毒",
    "hero is invisible": "主角隐身",
    "egypt music": "埃及风音乐", "egyptian music": "埃及风音乐",
    "buzz music": "嗡嗡电子乐", "computer music": "电脑风音乐",
    "techno sounds": "电子音效", "static sounds": "静电噪音",
    "band music": "乐队音乐", "robot music": "机器人音乐",
    "unlock fly to cities": "解锁飞往各城市",
    "change pokémon pic": "更改宝可梦图像",
    "change pokemon pic": "更改宝可梦图像",
    "2 pokémon to bonus": "2只宝可梦进奖励关",
    "super saver": "超级护球",
    "two billion points when ball is lost": "丢球时得20亿分",
    "after eating a dot, ghosts stay vulnerable to be eaten":
        "吃掉豆子后幽灵保持可被吃状态",
    "stay super pacman": "保持超级吃豆人",
    "bladesaw babe makes enemies come out when she throws her saw":
        "电锯妹扔出电锯时敌人现身",
    "mobile phone feature": "手机功能",
    "shiny pokemon to catch": "可捕捉异色宝可梦",
    "reopen safari zone": "重新开放狩猎区",
    "safari zone": "狩猎区",
    "remove cut bush in fuschia city (can access whole area witho":
        "移除浅红市的斩树丛（无需居合斩即可通行）",
    "mega stuff code": "超级物品码", "even more stuff code": "更多物品码",
    "opponent starts with no hp (therefore he is dies right away)":
        "对手开局无HP（立即死亡）",
    "a little different gameplay": "略有不同的玩法",
    "skip the only for gbc screen": "跳过GBC专用画面",
    "never miss & have more criticals": "必定命中且更易击中要害",
    "no resistence to any moves": "所有招式无抗性",
    "person who blocks the center at pokécenter moves":
        "阻挡宝可梦中心的路人会让开",
    "look at the water": "看看水面",
    "people randomly disappear and walk around!": "行人随机消失并四处走动",
    "forever seen by unbeaten trainers": "被未击败的训练家永远看见",
    "number of options on main menu": "主菜单选项数量",
    "alternate number of options on main menu?": "主菜单选项数量（备用）",
    "number of options on most other menus": "其他菜单选项数量",
    "number of options on most menus": "多数菜单的选项数量",
    "which buttons are enabled at menus?": "菜单中启用的按键？",
    "option activated at main menu": "主菜单激活的选项",
    "option selected at most menus": "多数菜单选中的选项",
    "default option at main menu": "主菜单默认选项",
    "funny corners on main menu text box": "主菜单文本框趣味边角",
    "funny lines on main menu text box": "主菜单文本框趣味线条",
    "cursor x coords": "光标X坐标", "cursor y coords": "光标Y坐标",
    "symbol left behind by cursor": "光标留下的符号",
    "unown selected": "选中的未知图腾",
    "super gameboy features on/off": "Super Game Boy功能开关",
    "change your pokemon's gender to female": "将宝可梦性别改为雌性",
    "turn your pokemon back to normal": "将宝可梦恢复原状",
    "catch special colored pokemon": "捕捉特殊颜色宝可梦",
    "day convertor": "转换为白天", "night convertor": "转换为黑夜",
    "hidden pokemon - echioro": "隐藏宝可梦 - Echioro",
    "coocco move list": "Coocco招式列表",
    "direction facing": "面朝方向", "direction you're facing": "面朝方向",
    "super wacky map": "超级错乱地图",
    "move selected": "选中的招式", "default move": "默认招式",
    "pokémon attacking": "攻击中的宝可梦",
    "happiness": "亲密度", "unhappiness": "低亲密度",
    "find wild pokemon everywhere, can't enter buildings":
        "到处遇野生宝可梦，无法进入建筑",
    "water pokemon can be found in the grass": "草丛中能遇到水系宝可梦",
    "options only menu": "仅显示选项的菜单",
    "full data on pokemon, and badges set 1": "宝可梦全图鉴与徽章组合1",
    "full data on pokemon, and badges set 2": "宝可梦全图鉴与徽章组合2",
    "different music in the background": "背景音乐改变",
    "red only codes": "红版专用码", "blue only codes": "蓝版专用码",
    "type of pokémon": "宝可梦种类",
    "fourth ability": "第四招式", "fourth ability pp": "第四招式PP",
    "in the morning": "早晨", "in the evening": "傍晚",
    "auto-kill pokémon": "自动击倒宝可梦",
    "auto-kill pokemon": "自动击倒宝可梦",
    "pokèmon schwebt": "宝可梦漂浮",
    "pokémon schwebt": "宝可梦漂浮",
    "press a when facing up to activate a pc! (you can't move up)":
        "面朝上按A键启动电脑！（无法向上走）",
    "press a when facing up to activate a pc!（you can't move up":
        "面朝上按A键启动电脑！（无法向上走）",
    "151 pokemons gesehen": "已见到151只宝可梦",
    "151 pokemons besiegt": "已击败151只宝可梦",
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
    "5th position": "第 5 栏", "6th position": "第 6 栏",
    "7th position": "第 7 栏", "8th position": "第 8 栏",
    "9th position": "第 9 栏",
    "seconds": "秒", "minutes": "分钟", "hours": "小时",
    "must be on": "必须开启", "optional": "可选", "japan": "日版",
    "usa": "美版", "europe": "欧版", "world": "世界版",
    "safari zone": "狩猎区", "it's weird!": "很奇怪！",
    "them or you": "敌我双方", "note 1": "注1", "note 2": "注2",
    "turn xp off to walk again": "关闭经验码后可正常行走",
    "unowndex": "未知图腾图鉴", "normally 7f": "通常为 7f",
    "male": "♂", "female": "♀", "m": "♂", "f": "♀", "w": "♀",
}

# Place names for the "... Complete" stage-unlock pattern (Tony Hawk & co).
PLACES = {
    "ny city": "纽约市", "hanger": "机库", "school": "学校",
    "bullring": "斗牛场", "venice beach": "威尼斯海滩",
    "skate heaven": "滑板天堂", "skate park": "滑板公园", "mall": "商场",
    "warehouse": "仓库", "chicago": "芝加哥", "phoenix": "凤凰城",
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
    got = _pokemon(t)
    if got:
        return got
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


def _t_price_free(m):
    zh = _noun(m.group("obj"))
    if not zh:
        return None
    out = zh + " 免费"
    if m.group("orig"):
        out += "（原价 $%s）" % m.group("orig")
    return out


def _t_price_cost(m):
    zh = _noun(m.group("obj"))
    if not zh:
        return None
    out = "%s 售价 $%s" % (zh, m.group("price"))
    if m.group("orig"):
        out += "（原价 $%s）" % m.group("orig")
    return out


def _t_buy(m):
    zh = _noun(m.group("obj"))
    return ("购买" + zh) if zh else None


def _t_purchase(m):
    zh = _noun(m.group("obj"))
    if not zh:
        return None
    return "购买" + zh + (m.group("n") and (" - " + m.group("n")) or "")


def _t_hm(m):
    return "启用秘传学习器 " + m.group("num")


def _t_nth_letter(m):
    return "第%s个字母" % m.group("num")


def _t_one_hit(m):
    what = m.group("what")
    if what and what.startswith("boss"):
        return "一击必杀头目"
    if what:
        return "一击必杀敌人"
    return "一击必杀"


def _t_complete(m):
    low = m.group("place").strip().lower()
    zh = PLACES.get(low) or _noun(low)
    return (zh + " 已通关") if zh else None


def _t_team_scores(m):
    zh = "主队" if m.group("team").lower() == "home" else "客队"
    return "%s得%s分" % (zh, m.group("n"))


def _t_nme_lv(m):
    return "敌方等级 " + m.group("num")


def _t_gegenstaende(m):
    return "道具 ×" + m.group("num")


def _t_pkmn_seen(m):
    return "已见到%s只宝可梦" % m.group("n")


def _t_pkmn_beat(m):
    return "已击败%s只宝可梦" % m.group("n")


def _t_habe_alle(m):
    zh = _noun(m.group("obj"))
    return ("拥有全部" + zh) if zh else None


_TAIL = r"[（(【\[]([^()（）\[\]【】]{1,30})[）)】\]]"

TEMPLATES = [
    # Pokemon / shop price lists ("Poke Balls Are Free (Instead of $200)")
    (re.compile(r"^(?P<obj>.{1,32}?)\s+(?:are|is)\s+free"
                r"(?:\s*[（(]instead of \$(?P<orig>\d+)[）)])?$", re.I), _t_price_free),
    (re.compile(r"^(?P<obj>.{1,32}?)\s+(?:cost|costs)\s+\$?(?P<price>[\d,]+)"
                r"(?:\s*[（(]instead of \$(?P<orig>\d+)[）)])?$", re.I), _t_price_cost),
    # Pokemon German lists
    (re.compile(r"^habe\s+alle\s+(?P<obj>.{1,28})$", re.I), _t_habe_alle),
    (re.compile(r"^gegenst(?:ae|ä)nde\s*:\s*(?P<num>\d+)$", re.I), _t_gegenstaende),
    (re.compile(r"^(?P<n>\d+)\s+pok[eéè]mons?\s+gesehen$", re.I), _t_pkmn_seen),
    (re.compile(r"^(?P<n>\d+)\s+pok[eéè]mons?\s+besiegt$", re.I), _t_pkmn_beat),
    # generic
    (re.compile(r"^1[- ](?:hit|shot)s?\s+kills?(?:\s+(?P<what>bosses|boss|enemies))?$", re.I), _t_one_hit),
    (re.compile(r"^buy\s+(?P<obj>.{1,28})$", re.I), _t_buy),
    (re.compile(r"^(?P<obj>.{1,28})\s+purchase(?:\s*-\s*(?P<n>\d))?$", re.I), _t_purchase),
    (re.compile(r"^activate\s+hm\s*(?P<num>\d)$", re.I), _t_hm),
    (re.compile(r"^(?P<num>\d)(?:st|nd|rd|th)\s+letter$", re.I), _t_nth_letter),
    (re.compile(r"^(?P<place>.{2,28})\s+complete$", re.I), _t_complete),
    (re.compile(r"^(?P<team>home|away)\s+team\s+scores\s+(?P<n>\d+)$", re.I), _t_team_scores),
    (re.compile(r"^nme\s+lv\s*:\s*(?P<num>\d+)$", re.I), _t_nme_lv),
    (re.compile(r"^(?:infinite|unlimited|endless|unendlich|unbegrenzt|inf)\s+(?P<obj>.{1,28})$", re.I), _t_infinite),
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

# UTF-8 bytes misread as latin-1 ("PokÃ©mon") and the double-encoded form.
_MOJI = {
    "Ã©": "é", "Ã¨": "è", "Ã¤": "ä", "Ã¶": "ö", "Ã¼": "ü",
    "Ã„": "Ä", "Ã–": "Ö", "Ãœ": "Ü", "ÃŸ": "ß",
    "Â©": "©", "Â®": "®", "â„¢": "™",
    "â€™": "'", "â€˜": "'", "â€œ": "\"", "â€\x9d": "\"",
    "â€“": "-", "â€”": "—", "â€¦": "...",
}
_MOJI_LONE_E = re.compile(r"Ã\s*Â?\s*©")
# Double-encoded mojibake: the bytes went UTF-8 -> latin-1 -> UTF-8 -> latin-1
# (sometimes with a control byte replaced by a space or lost along the way).
_MOJI2 = (
    ("Ã\x83©", "é"),          # Pokémon's é after two rounds
    ("Ã\x82Â°", "°"),         # degree sign after two rounds
    ("Â°", "°"),              # degree sign after one round
    ("Ã¢â\x82¬Å\x93", "\""),   # “ after two rounds
    ("Ã¢â\x82¬Â\x9d", "\""),   # ” after two rounds
    ("Ã¢â\x82¬â\x84¢", "'"),   # ’ after two rounds
    ("Ã¢â ¬Å", "\""),          # “ with the control byte turned into a space
    ("Ã¢â ¬Â", "\""),          # ” with the control byte turned into a space
    ("Ã¢â", "\""),             # either quote, truncated by a name-length clip
    ("Â\xa0", " "),            # non-breaking space after one round
    ("Â ", " "),              # ditto, after the space was already normalized
)
_MOJI_MARK = re.compile(r"Ã|Â|â€|â„|Ã¢")
# A ’ that an even earlier decode already reduced to replacement characters.
_FFFD_APOS = re.compile(r"â\ufffd+s\b")
_FFFD_DASH = re.compile(r"â\ufffd+")
# Control bytes left over from mangled multi-byte runs, and zero-width
# joiners that break the in-game search: neither is ever wanted in a name.
_JUNK_CHARS = re.compile(r"[\x00-\x08\x0b\x0c\x0e-\x1f\x7f-\x9f\u200b\u200c\u200d\u2060\ufeff]+")


def _unmojibake_once(text):
    """Reverses one round of UTF-8 bytes misread as latin-1, when that
    demonstrably removes mojibake markers (never mangls clean text)."""
    before = len(_MOJI_MARK.findall(text))
    if not before:
        return text
    try:
        fixed = text.encode("latin-1").decode("utf-8")
    except (UnicodeEncodeError, UnicodeDecodeError):
        return text
    if len(_MOJI_MARK.findall(fixed)) < before:
        return fixed
    return text


def _clean(text):
    text = html.unescape(html.unescape(text))
    for _ in range(3):
        new = _MOJI_LONE_E.sub("é", text)
        for k, v in _MOJI.items():
            new = new.replace(k, v)
        for k, v in _MOJI2:
            new = new.replace(k, v)
        if new == text:
            new = _unmojibake_once(text)
        if new == text:
            break
        text = new
    text = _FFFD_APOS.sub("'s", text)
    text = _FFFD_DASH.sub("–", text)
    text = re.sub(r"\ufffd+", "", text)
    text = _JUNK_CHARS.sub("", text)
    # quotes that ended up as ì/î after an extra charset hop (rare)
    if text.startswith("ì") and "î" in text:
        text = text.replace("ì", '"').replace("î", '"')
    text = text.replace("’", "'").replace("‘", "'").replace("\xa0", " ")
    text = re.sub(r"\s+", " ", text).strip()
    return text


def _exact(text):
    low = text.lower().strip(" .!")
    if low in EXACT:
        return EXACT[low]
    folded = _fold(low)
    if folded != low and folded in EXACT:
        return EXACT[folded]
    return None


def translate(name, fallback=None):
    """English/German cheat description -> Chinese, or the original if unsure.

    `fallback` is the old word-substitution routine; it runs only when no
    template matched, so template output is never re-mangled by it.
    """
    text = _clean(name)
    if not text:
        return text

    # Hand-reviewed dictionary first: it covers the highest-frequency names
    # verbatim (including half-translated mixed ones), so its wording wins
    # over both the Han guard and the generic templates below.
    low = text.lower().strip(" .!")
    got = AGENT_ZH.get(low) or AGENT_ZH.get(_fold(low)) \
        or AGENT_ZH.get(_STRIP_RE.sub("", low))
    if got:
        return got

    if _HAN.search(text):
        return text

    # A trailing "(...)" is a qualifier, not part of the phrase: translate the
    # phrase without it and re-attach the qualifier translated on its own.
    # A "(Instead of $N)" tail belongs to the price templates, so it is kept.
    tail = ""
    tail_inner = ""
    m = re.search(r"\s*" + _TAIL + r"\s*$", text)
    if m and "$" not in m.group(1):
        tail_inner = m.group(1).strip()
        inner = tail_inner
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

    # "Nidoran (M)" / "Nidoran（female）": the qualifier picks the species
    if text.lower() == "nidoran":
        if re.fullmatch(r"(?:f|w|female)", tail_inner, re.I):
            return "尼多兰" + suffix
        if re.fullmatch(r"m|male", tail_inner, re.I):
            return "尼多朗" + suffix

    got = _exact(text)
    if got:
        return got + suffix + tail

    for rx, fn in TEMPLATES:
        m = rx.match(text)
        if not m:
            continue
        got = fn(m)
        if got:
            return got + suffix + tail

    # A bare name is more likely a Pokemon move/species/item than a stat noun
    got = _pokemon(text)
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
