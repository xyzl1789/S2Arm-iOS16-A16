#!/bin/bash
# 每 draw 指令数检查（合入后，门禁外；方案见 graphics/nvn/docs/frame_replay.md「测速」节）：
#   bash tools/perf_draw_check.sh <基线树> <新树> <录像清单>
#   录像清单每行：款<TAB>录像目录<TAB>产物根目录（S2A_ROOTS）<TAB>根标签（S2A_ROOT_TAG）；# 开头的行不看。录像含游戏数据，清单与录像都在仓库外。
#   每份录像按「基线、新树、基线」三棵交替回放（tools/frame_bench.sh：A B A' A B A' …，抵掉机器升温漂移），再交 tools/perf_draw_judge.py 判：
#   同批中位比、A/A 自检（基线对基线）≥ 0.5% 作废（自动重跑一批，仍作废报黄、不判红绿）、新树高 > 1.5% 红。周期数随环境漂得太厉害，不判（frame_bench 自己的周期波动红不算）。
#   环境：S2A_BENCH_RUNS（每臂次数，缺省 12：11-28 实测 4 次时 A/A 差到 1.18%、6 份作废 3 份；12 次 6 份作废 1 份、其余 ≤ 0.1%）、S2A_BENCH_PASSES（每次遍数，缺省 60）、S2A_BENCH_WARM（丢前几遍，缺省 20）、S2A_PERF_OUT（输出目录，缺省临时目录）。
#   录与放都关 iPhone 地址约束（S2A_IPHONE_VA=0：Mac 缺省开，开着时部分内存池在远端别名区）。
# 退出码：0 绿、1 红、75 黄（有录像重跑后仍作废，其余没红）、2 用法 / 回放失败。
set -u
A=${1:?基线树}; B=${2:?新树}; L=${3:?录像清单}
R=$(cd "$(dirname "$0")/.." && pwd)
[ -f "$L" ] || { echo "🔴 录像清单 $L 不在"; exit 2; }
OUT=${S2A_PERF_OUT:-$(mktemp -d "${TMPDIR:-/tmp}/perf_draw.XXXXXX")}; mkdir -p "$OUT" || exit 2
export S2A_BENCH_RUNS=${S2A_BENCH_RUNS:-12} S2A_BENCH_PASSES=${S2A_BENCH_PASSES:-60} S2A_BENCH_WARM=${S2A_BENCH_WARM:-20} S2A_IPHONE_VA=0
bench() {   # $1 输出目录：录像按 基线、新树、基线 交替回放一批
  S2A_ROOTS="$roots" S2A_ROOT_TAG="$tag" S2A_BENCH_OUT="$1" bash "$R/tools/frame_bench.sh" "$g" "$rec" "$A" "$B" "$A" > "$1.log" 2>&1 < /dev/null; rc=$?
  [ $rc = 0 ] || [ $rc = 3 ] || { echo "🔴 $g $rec 回放失败（rc=${rc}，见 $1.log）"; tail -3 "$1.log"; exit 2; }
}
tsvs=(); k=0; again=0
while IFS=$'\t' read -r g rec roots tag; do
  case "$g" in ''|\#*) continue;; esac
  k=$((k + 1)); o="$OUT/r$k"; bench "$o"
  # A/A 作废（这批环境不稳）→ 同一份录像自动重跑一批，判定用重跑那批；重跑仍作废由判定报黄
  python3 "$R/tools/perf_draw_judge.py" "$o/runs.tsv" > /dev/null; jr=$?
  if [ $jr = 75 ]; then again=$((again + 1)); echo "🟡 $rec 第一批 A/A 作废，重跑一批"; o="${o}b"; bench "$o"; fi
  tsvs+=("$o/runs.tsv")
done < "$L"
[ ${#tsvs[@]} -gt 0 ] || { echo "🔴 录像清单 $L 里没有录像"; exit 2; }
echo "基线 ${A}；新树 ${B}；每臂 $S2A_BENCH_RUNS 次 × $S2A_BENCH_PASSES 遍（丢前 $S2A_BENCH_WARM 遍）；重跑 ${again} 份；输出 $OUT"
python3 "$R/tools/perf_draw_judge.py" "${tsvs[@]}"
