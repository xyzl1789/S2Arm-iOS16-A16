#!/usr/bin/env python3
"""每 draw 指令数检查判定（tools/perf_draw_judge.py）合成 runs.tsv 单测；期望值按下面手算，不跑被测实现推导。

读数单位：指令中位，M = 1e6。树 0 = 基线、1 = 新树、2 = 基线再跑一次。
  绿：树 0 [100, 100, 130] M（中位 100，离群一次不影响）、树 1 [101, 101]、树 2 [100.2, 100.2]
      A/A = 100.2 / 100 − 1 = +0.20%；基线 = (100 + 100.2) / 2 = 100.1；差 = 101 / 100.1 − 1 = +0.90% → 绿
  红：树 0 / 2 都 100，树 1 102 → 差 +2.00% > 1.5% → 红
  省：树 1 98 → 差 −2.00% → 绿并写「省了 2.00%」
  作废：树 2 100.6 → A/A +0.60% ≥ 0.5% → 退 75（树 1 102 也不判红）
  恰好 1.5%：树 1 101.5 → 差 +1.50%，不大于 1.5% → 绿
  多份：红 + 作废 → 红（1）；绿 + 作废 → 作废（75）
  读数不全：树 2 只有 1 次 → 退 2
"""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
JUDGE = ROOT / "tools/perf_draw_judge.py"


def tsv(d, name, trees):
    """trees：{树号: [指令中位（M）…]} → 按 frame_bench.sh 的列写 runs.tsv（周期 / ms 随便填，判定不看）"""
    p = Path(d) / f"{name}.tsv"
    rows = []
    for t, vals in trees.items():
        for r, v in enumerate(vals, 1):
            rows.append(f"{t}\t{r}\t{int(v * 3e6)}\t{int(v * 1e6)}\t1.23\t{int(v * 3.1e6)}")
    p.write_text("\n".join(rows) + "\n", encoding="utf-8")
    return str(p)


def run(*paths):
    r = subprocess.run([sys.executable, str(JUDGE), *paths], capture_output=True, text=True)
    return r.returncode, r.stdout


class JudgeTest(unittest.TestCase):
    def setUp(self):
        self.d = tempfile.mkdtemp()
        self.green = tsv(self.d, "green", {0: [100, 100, 130], 1: [101, 101], 2: [100.2, 100.2]})
        self.red = tsv(self.d, "red", {0: [100, 100], 1: [102, 102], 2: [100, 100]})
        self.void = tsv(self.d, "void", {0: [100, 100], 1: [102, 102], 2: [100.6, 100.6]})

    def test_green(self):
        rc, out = run(self.green)
        self.assertEqual(rc, 0, out)
        self.assertIn("🟢", out)
        self.assertIn("差 +0.90%", out)
        self.assertIn("A/A 自检 +0.20%", out)
        self.assertIn("射程：1 份录像，作废 0 份", out)

    def test_red(self):
        rc, out = run(self.red)
        self.assertEqual(rc, 1, out)
        self.assertIn("🔴", out)
        self.assertIn("差 +2.00%", out)

    def test_saving(self):
        rc, out = run(tsv(self.d, "save", {0: [100, 100], 1: [98, 98], 2: [100, 100]}))
        self.assertEqual(rc, 0, out)
        self.assertIn("省了 2.00%", out)

    def test_void(self):
        rc, out = run(self.void)
        self.assertEqual(rc, 75, out)
        self.assertIn("🟡 作废", out)
        self.assertIn("A/A 自检 +0.60%", out)
        self.assertNotIn("🔴", out)

    def test_boundary(self):
        rc, out = run(tsv(self.d, "edge", {0: [100, 100], 1: [101.5, 101.5], 2: [100, 100]}))
        self.assertEqual(rc, 0, out)
        self.assertIn("差 +1.50%", out)

    def test_multi(self):
        self.assertEqual(run(self.red, self.void)[0], 1)
        self.assertEqual(run(self.void, self.red)[0], 1)
        rc, out = run(self.green, self.void)
        self.assertEqual(rc, 75, out)
        self.assertIn("射程：2 份录像，作废 1 份（不判红绿）", out)

    def test_incomplete(self):
        rc, out = run(tsv(self.d, "short", {0: [100, 100], 1: [101, 101], 2: [100]}))
        self.assertEqual(rc, 2, out)
        self.assertIn("读数不全", out)
        self.assertEqual(run()[0], 2)


if __name__ == "__main__":
    unittest.main(verbosity=1)
