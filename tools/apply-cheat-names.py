#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
apply-cheat-names.py

Replaces the English (and half-translated) cheat names left in the bundled
cheat databases with their Chinese translations.

Usage:
    python3 tools/apply-cheat-names.py [--names tools/cheat-names-zh.json.gz]
                                       [--out-root .] [--dry-run]

The table maps a name *segment* to Chinese.  Names from option pickers are
"分组：选项", and each side is looked up on its own, so one entry covers
every option of a group.  The template translator (cheat_i18n.py) handles
the formulaic names when the database is built; this table covers what it
had to leave in English -- free-form sentences, item and character names.

Running it again is harmless: names already in Chinese are not in the table.
"""

import gzip
import importlib.util
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))


def _load(name, filename):
    spec = importlib.util.spec_from_file_location(name, os.path.join(HERE, filename))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


B = _load("build_cheat_db", "build-cheat-db.py")
E = _load("expand_cheat_db", "expand-cheat-db.py")

SEP = "："


def load_table(path):
    opener = gzip.open if path.endswith(".gz") else open
    with opener(path, "rt", encoding="utf-8") as fh:
        return json.load(fh)


def rename(name, table):
    parts = name.split(SEP, 1)
    return SEP.join(table.get(p, p) for p in parts)


def apply(games, table, stats):
    out = []
    for title, cheats in games:
        seen = set()
        uniq = []
        for name, codes in cheats:
            new = rename(name, table)
            if new != name:
                stats["renamed"] += 1
            new = B.clip_utf8(new, 120)
            sig = (new, codes)
            if sig in seen:
                stats["merged"] += 1
                continue
            seen.add(sig)
            uniq.append((new, codes))
        out.append((title, uniq))
    return out


def main():
    args = sys.argv[1:]
    opt = lambda k, d=None: args[args.index(k) + 1] if k in args else d
    table = load_table(opt("--names", os.path.join(HERE, "cheat-names-zh.json.gz")))
    out_root = opt("--out-root", ".")
    dry = "--dry-run" in args
    for platform in B.PLATFORMS:
        targets = B.PLATFORM_TARGET[platform]
        first = os.path.join(out_root, targets[0], "res", "android", "assets", "cheats.db")
        games = E.read_db(first)
        stats = {"renamed": 0, "merged": 0}
        games = apply(games, table, stats)
        blob = B.serialize(games)
        if not dry:
            for target_dir in targets:
                with open(os.path.join(out_root, target_dir, "res", "android", "assets",
                                       "cheats.db"), "wb") as fh:
                    fh.write(blob)
        print("== %-4s renamed %6d  duplicates merged %5d  %.2f MB"
              % (platform, stats["renamed"], stats["merged"], len(blob) / 1048576.0))
    return 0


if __name__ == "__main__":
    sys.exit(main())
