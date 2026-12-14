#!/usr/bin/env python3
"""每 draw 指令数检查的判定（tools/perf_draw_check.sh 调；只读 frame_bench.sh 的 runs.tsv，不跑回放）。

用法：perf_draw_judge.py <runs.tsv>…   每份 runs.tsv 是一份录像按树 0 = 基线、1 = 新树、2 = 基线（再跑一次，自检用）交替回放的读数
  runs.tsv 行：树号<TAB>第几次<TAB>最小周期<TAB>指令中位<TAB>ms 中位<TAB>周期 5% 分位（frame_bench.sh 写）

为什么这样判（11-28 实测，同树同帧）：单次回放的提交线程指令数随环境漂（批内 2–4%、批与批之间约 2.8%），单看绝对值会误报；
  同一批里交替跑两棵树、比各自多次的中位，环境漂移两边一起抵掉（两版 main 交替三帧，中位差 ≤ 0.3%）。周期数波动 15% 以上，不用。
判据（每份录像各判，任一红即红）：
  A/A 自检：树 2 对树 0（同一棵基线树）中位差的绝对值 ≥ 0.5% → 这批读数作废、报黄（退 75，不判红绿；perf_draw_check.sh 先自动重跑一批）
  新树对基线（树 0 与树 2 中位的均值）高 > 1.5% → 🔴；低 > 1.5% → 🟢 并写「省了」；其余 🟢
退出码：0 绿、1 红、75 黄（有录像作废、其余没红），2 用法 / 读数不全。"""
import statistics as st
import sys

LIMIT, AA_LIMIT = 1.5, 0.5


def medians(path):
    """runs.tsv → {树号: 各次指令中位的中位}；每棵树至少 2 次才算"""
    per = {}
    for line in open(path, encoding="utf-8"):
        f = line.rstrip("\n").split("\t")
        if len(f) >= 4 and f[0] in ("0", "1", "2"):
            per.setdefault(int(f[0]), []).append(float(f[3]))
    if sorted(per) != [0, 1, 2] or min(len(v) for v in per.values()) < 2:
        raise ValueError(f"{path}：要树 0 / 1 / 2 各至少 2 次，实得 " + "、".join(f"树 {k} {len(v)} 次" for k, v in sorted(per.items())))
    return {k: st.median(v) for k, v in per.items()}, min(len(v) for v in per.values())


def judge(path):
    """→ (结论 0 / 1 / 75, 一行说明)"""
    m, n = medians(path)
    aa = (m[2] / m[0] - 1) * 100
    base = (m[0] + m[2]) / 2
    d = (m[1] / base - 1) * 100
    head = f"{path}：基线 {base / 1e6:.2f} M、新树 {m[1] / 1e6:.2f} M 指令/遍（每臂 {n} 次中位），差 {d:+.2f}%；A/A 自检 {aa:+.2f}%"
    if abs(aa) >= AA_LIMIT:
        return 75, f"🟡 作废 {head}（A/A ≥ {AA_LIMIT}%：这批环境不稳，不判）"
    if d > LIMIT:
        return 1, f"🔴 {head}（> {LIMIT}%：提交路径每遍的活变多了）"
    return 0, f"🟢 {head}" + (f"（省了 {-d:.2f}%）" if d < -LIMIT else "")


def main(argv):
    if not argv:
        print(__doc__.split("\n")[2]); return 2
    worst = void = 0
    for p in argv:
        try:
            rc, line = judge(p)
        except (OSError, ValueError) as e:
            print(f"🔴 读数不全：{e}"); return 2
        print(line)
        void += rc == 75
        worst = 1 if 1 in (worst, rc) else max(worst, rc)
    print(f"射程：{len(argv)} 份录像，作废 {void} 份" + ("（不判红绿）" if void else ""))
    return worst


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
