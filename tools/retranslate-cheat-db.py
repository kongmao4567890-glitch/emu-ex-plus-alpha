#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
retranslate-cheat-db.py

Re-runs the current cheat_i18n translation over every cheat *name* stored in
the already-built `cheats.db` assets.  The original vendor JSON is not kept in
the repository and the expand tool only translates names it newly imports, so
this pass is how names that stayed English in an earlier build get another
chance with the improved dictionary (pokemon_zh.py et al).

translate() leaves any name that already contains Han characters untouched,
so the pass is idempotent: only what is still English/German is converted,
nothing that was translated before is re-mangled.  Names that translate to
something identical to another cheat of the same game are de-duplicated.

Usage:
    python3 tools/retranslate-cheat-db.py [--out-root .] [--dry-run]
"""

import os
import sys
import importlib.util

HERE = os.path.dirname(os.path.abspath(__file__))


def _load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


E = _load("expand_cheat_db", os.path.join(HERE, "expand-cheat-db.py"))
B = E.B


def main():
    args = sys.argv[1:]
    out_root = "."
    if "--out-root" in args:
        out_root = args[args.index("--out-root") + 1]
    dry = "--dry-run" in args

    grand_changed = 0
    report = []
    for platform in B.PLATFORMS:
        targets = B.PLATFORM_TARGET[platform]
        first = os.path.join(out_root, targets[0], "res", "android", "assets", "cheats.db")
        if not os.path.isfile(first):
            print("== %-4s  (no cheats.db, skipped)" % platform)
            continue
        games = E.read_db(first)
        limit = B.PLATFORM_NAME_LIMIT[platform]

        changed = 0
        dropped_dups = 0
        out_games = []
        for title, cheats in games:
            seen = set()
            uniq = []
            for name, codes in cheats:
                new_name = E.to_chinese(name)
                new_name = B.clip_utf8(new_name, limit) or name
                if new_name != name:
                    changed += 1
                sig = (new_name, codes)
                if sig in seen:
                    dropped_dups += 1
                    continue
                seen.add(sig)
                uniq.append((new_name, codes))
                if len(uniq) >= B.MAX_CHEATS_PER_GAME:
                    break
            if uniq:
                out_games.append((title, uniq))

        blob = B.serialize(out_games)
        if not dry:
            for target_dir in targets:
                target = os.path.join(out_root, target_dir, "res", "android", "assets")
                os.makedirs(target, exist_ok=True)
                with open(os.path.join(target, "cheats.db"), "wb") as fh:
                    fh.write(blob)

        total = sum(len(c) for _t, c in out_games)
        print("== %-4s games:%5d  cheats:%6d (-%d dup)  retranslated:%6d  %.2f MB"
              % (platform, len(out_games), total, dropped_dups, changed,
                 len(blob) / 1048576.0))
        grand_changed += changed
        report.append((platform, len(out_games), total, changed))

    if report:
        print("\n%-5s %8s %10s %12s" % ("平台", "游戏", "金手指", "重新翻译"))
        for p, g, c, ch in report:
            print("%-5s %8d %10d %12d" % (p, g, c, ch))
        print("重新翻译名称合计: %d" % grand_changed)
    return 0


if __name__ == "__main__":
    sys.exit(main())
