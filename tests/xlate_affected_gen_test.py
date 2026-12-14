#!/usr/bin/env python3
"""translator/xlate_affected_gen.scan：两版各翻一遍、逐键比指纹，翻完即删产物。
假 dsh_cmp（本文件自己按参数扮演）：改后那版对序号是 7 的倍数的键出不同的 metal、对序号 5 结尾的键改前出不成；xfp 两版不同（不该算变）。
期望手写：1203 键里 7 的倍数 172 个（0、7 … 1197），序号个位是 5 的 120 个，其中同时是 7 的倍数的 17 个（除 70 余 35：35、105 … 1155）→ 变了 172 + 120 − 17 = 275；
改前翻出 1203 − 120 = 1083、改后 1203；盘上同时存在的产物目录不超过并行块数，跑完一个不剩"""
import json
import os
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "translator"))

if __name__ == "__main__" and len(sys.argv) > 1 and sys.argv[1] in ("old", "new"):   # 假 dsh_cmp
    side, a = sys.argv[1], sys.argv[2:]
    keys = Path(a[a.index("--keys") + 1].removeprefix("file:")).read_text().split()
    out = Path(a[a.index("--out") + 1]); game = out.parent
    live = [p for p in game.iterdir() if p.is_dir() and p.name.startswith((".old.", ".new."))]
    with open(game / "peak.txt", "a") as f: f.write(f"{len(live) + 1}\n")
    out.mkdir()
    for k in keys:
        n = int(k, 16)
        if side == "old" and n % 10 == 5: continue
        (out / f"{k}_b.metal").write_text(f"m{n}" + ("x" if side == "new" and n % 7 == 0 else ""))
        (out / f"{k}_b.json").write_text(json.dumps({"xfp": side, "s": n}))
    print(f"{side} {len(keys)}")
    sys.exit(0)

import xlate_affected_gen as gen  # noqa: E402


class Scan(unittest.TestCase):
    def test_changed_keys_and_products_do_not_pile_up(self):
        with tempfile.TemporaryDirectory() as t:
            gd = Path(t); (gd / "in").mkdir(); (gd / "tables").mkdir()
            for n in range(1203): (gd / "in" / f"{n:016x}.ctl").write_bytes(b"c")
            me = [sys.executable, os.path.abspath(__file__)]
            fps = gen.scan(me + ["old"], me + ["new"], gd, 3)
            keys = sorted(fps["old"])
            self.assertEqual(len(keys), 1203)
            self.assertEqual(sum(fps["old"][k] is not None for k in keys), 1083)
            self.assertEqual(sum(fps["new"][k] is not None for k in keys), 1203)
            self.assertEqual(sum(fps["old"][k] != fps["new"][k] for k in keys), 275)
            self.assertEqual(sorted(p.name for p in gd.iterdir()), ["in", "new.log", "old.log", "peak.txt", "tables"])
            self.assertLessEqual(max(map(int, (gd / "peak.txt").read_text().split())), 3)
            self.assertIn("old 500", (gd / "old.log").read_text())


if __name__ == "__main__":
    unittest.main()
